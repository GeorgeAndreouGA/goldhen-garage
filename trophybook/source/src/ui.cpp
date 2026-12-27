#include "ui.h"
#include "ui_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
#include <sys/time.h>
#include <atomic>
#include <map>
#include <deque>

#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "../third_party/stb_truetype.h"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "../third_party/stb_image_write.h"

#ifdef __PS4__
#include <SDL2/SDL.h>
#include <pthread.h>
#include <orbis/Pad.h>
#include <orbis/UserService.h>
#include "padevents.h"
#include "platform.h"
#endif

// ---------------------------------------------------------------- framebuffer

uint32_t* g_px = nullptr;
int g_pitch = SCREEN_W;
int g_blend = BL_NORMAL;
bool g_grain = false;
uint8_t g_grain_tile[512 * 512];
static std::vector<uint32_t> g_bg;   // the picture every frame starts from (until a backdrop is set)
static const std::vector<uint32_t>* g_bgp = nullptr;
static bool g_cross_confirms = true;

#ifdef __PS4__
static SDL_Window* g_win = nullptr;
static SDL_Surface* g_surf = nullptr;
static int g_pad = -1;
#else
static std::vector<uint32_t> g_host_fb;
#endif

void ui_blend(int mode) { g_blend = mode; }
int ui_blend_mode() { return g_blend; }
void ui_grain(bool on) { g_grain = on; }
void ui_set_confirm_cross(bool c) { g_cross_confirms = c; }

float ui_time()
{
    struct timeval tv;
    gettimeofday(&tv, nullptr);
    static double t0 = 0;
    double t = tv.tv_sec + tv.tv_usec / 1e6;
    if (t0 == 0) t0 = t;
    return (float)(t - t0);
}

uint32_t ui_hash(uint32_t a, uint32_t b, uint32_t c)
{
    uint32_t h = a * 374761393u + b * 668265263u + c * 2246822519u + 0x9E3779B9u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    h *= 2246822519u;
    return h ^ (h >> 15);
}

static float hash01(int x, int y, uint32_t seed) { return (ui_hash((uint32_t)x, (uint32_t)y, seed) & 0xFFFFFF) / 16777215.0f; }

float ui_noise(float x, float y, uint32_t seed)
{
    int ix = (int)floorf(x), iy = (int)floorf(y);
    float fx = x - ix, fy = y - iy;
    fx = fx * fx * (3 - 2 * fx);
    fy = fy * fy * (3 - 2 * fy);
    float a = hash01(ix, iy, seed), b = hash01(ix + 1, iy, seed), c = hash01(ix, iy + 1, seed), d = hash01(ix + 1, iy + 1, seed);
    float v = a + (b - a) * fx + (c - a) * fy + (a - b - c + d) * fx * fy;
    return v * 2 - 1;
}

// ---------------------------------------------------------------- fonts

struct Font {
    std::string data;
    stbtt_fontinfo info;
    bool ok = false;
    bool has_ellipsis = false;
};
static Font g_font[F_FACES];
// None of the book's faces has Greek. GFS Didot, a Greek face of the same family of design, fills in whatever they lack.
static Font g_alt;

struct Glyph {
    int w = 0, h = 0, xoff = 0, yoff = 0, adv = 0, idx = 0;
    bool alt = false;       // from the fallback face (no kerning against the book face)
    std::vector<unsigned char> bmp;
};
static std::map<uint64_t, Glyph> g_glyphs;

int ui_face_ok(int face) { return face >= 0 && face < F_FACES && g_font[face].ok ? face : (int)F_BODY; }
static int face_of(int face) { return ui_face_ok(face); }

// How much to scale the fallback face so its small letters are as tall as those of the face it stands in for. The title face
// draws small letters as small capitals and the pen face has a tiny x, so those two are matched on capitals.
static float alt_scale(int face, int size)
{
    static float ratio[F_FACES] = {0};
    if (ratio[face] == 0) {
        const int probe = face == F_TITLE || face == F_HAND ? 'H' : 'x';
        int x0, y0, x1, y1, a0, b0, a1, b1;
        stbtt_GetCodepointBox(&g_font[face].info, probe, &x0, &y0, &x1, &y1);
        stbtt_GetCodepointBox(&g_alt.info, probe, &a0, &b0, &a1, &b1);
        ratio[face] = y1 > 0 && b1 > 0 ? (float)y1 / b1 : 1.0f;
    }
    return stbtt_ScaleForPixelHeight(&g_font[face].info, (float)size) * ratio[face];
}

static bool alt_has(uint32_t cp) { return cp > 127 && g_alt.ok && stbtt_FindGlyphIndex(&g_alt.info, (int)cp) != 0; }

static const Glyph& glyph(uint32_t cp, int size, int face)
{
    face = face_of(face);
    uint64_t key = ((uint64_t)face << 40) | ((uint64_t)size << 24) | cp;
    auto it = g_glyphs.find(key);
    if (it != g_glyphs.end()) return it->second;
    Font& f = g_font[face];
    Glyph g;
    float sc = stbtt_ScaleForPixelHeight(&f.info, (float)size);
    int idx = stbtt_FindGlyphIndex(&f.info, (int)cp);
    Font* from = &f;
    float gsc = sc;
    if (idx == 0 && cp > 127) {
        if (alt_has(cp)) {
            from = &g_alt;
            gsc = alt_scale(face, size);
            idx = stbtt_FindGlyphIndex(&g_alt.info, (int)cp);
            g.alt = true;
        } else
            idx = stbtt_FindGlyphIndex(&f.info, '?');
    }
    g.idx = idx;
    int adv, lsb;
    stbtt_GetGlyphHMetrics(&from->info, idx, &adv, &lsb);
    g.adv = (int)(adv * gsc + 0.5f);
    int x0, y0, x1, y1;
    stbtt_GetGlyphBitmapBox(&from->info, idx, gsc, gsc, &x0, &y0, &x1, &y1);
    g.w = x1 - x0;
    g.h = y1 - y0;
    g.xoff = x0;
    int asc, desc, gap;
    stbtt_GetFontVMetrics(&f.info, &asc, &desc, &gap);   // the baseline stays the book face's
    g.yoff = (int)(asc * sc) + y0;
    if (g.w > 0 && g.h > 0) {
        g.bmp.resize((size_t)g.w * g.h);
        stbtt_MakeGlyphBitmap(&from->info, g.bmp.data(), g.w, g.h, g.w, gsc, gsc, idx);
    }
    if (g.alt && (face == F_BODY_B || face == F_TYPE_B) && g.w > 0 && g.h > 0) {
        // the fallback face has one weight: for bold text each stroke is laid twice, a little apart
        const int extra = std::max(1, size / 28), w = g.w + extra;
        std::vector<unsigned char> heavy((size_t)w * g.h, 0);
        for (int y = 0; y < g.h; y++)
            for (int x = 0; x < w; x++)
                for (int k = 0; k <= extra; k++)
                    if (x - k >= 0 && x - k < g.w) heavy[(size_t)y * w + x] = std::max(heavy[(size_t)y * w + x], g.bmp[(size_t)y * g.w + x - k]);
        g.bmp.swap(heavy);
        g.w = w;
        g.adv += extra;
    }
    return g_glyphs[key] = g;
}

static uint32_t next_cp(const std::string& s, size_t& i)
{
    unsigned char c = (unsigned char)s[i++];
    if (c < 0x80) return c;
    int extra = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
    uint32_t cp = c & (0x3F >> extra);
    for (int k = 0; k < extra && i < s.size(); k++) cp = (cp << 6) | ((unsigned char)s[i++] & 0x3F);
    return cp;
}

static bool load_font(Font& f, const std::string& path)
{
    if (!read_binary_file(path, f.data)) return false;
    const unsigned char* d = (const unsigned char*)f.data.data();
    f.ok = stbtt_InitFont(&f.info, d, stbtt_GetFontOffsetForIndex(d, 0)) != 0;
    if (f.ok) f.has_ellipsis = stbtt_FindGlyphIndex(&f.info, 0x2026) != 0;
    return f.ok;
}

const std::string& ui_font_data(int face) { return g_font[face_of(face)].data; }

template <class Sink>
static int text_run(const std::string& s, int x, int y, int size, int face, int tracking, Sink sink)
{
    face = face_of(face);
    float sc = stbtt_ScaleForPixelHeight(&g_font[face].info, (float)size);
    int pen = x, prev = 0;
    for (size_t i = 0; i < s.size();) {
        const Glyph& g = glyph(next_cp(s, i), size, face);
        if (prev && !g.alt) pen += (int)floorf(stbtt_GetGlyphKernAdvance(&g_font[face].info, prev, g.idx) * sc + 0.5f);
        for (int gy = 0; gy < g.h; gy++)
            for (int gx = 0; gx < g.w; gx++) {
                unsigned a = g.bmp[(size_t)gy * g.w + gx];
                if (a) sink(pen + g.xoff + gx, y + g.yoff + gy, a);
            }
        pen += g.adv + tracking;
        prev = g.alt ? 0 : g.idx;
    }
    return pen - x - (s.empty() ? 0 : tracking);
}

int ui_glyph_run(const std::string& s, int x, int y, int size, int face, int tracking, const std::function<void(int, int, unsigned)>& sink)
{
    return text_run(s, x, y, size, face, tracking, [&](int px, int py, unsigned a) { sink(px, py, a); });
}

int ui_text_width(const std::string& s, int size, int face, int tracking)
{
    face = face_of(face);
    float sc = stbtt_ScaleForPixelHeight(&g_font[face].info, (float)size);
    int w = 0, prev = 0;
    for (size_t i = 0; i < s.size();) {
        const Glyph& g = glyph(next_cp(s, i), size, face);
        if (prev && !g.alt) w += (int)floorf(stbtt_GetGlyphKernAdvance(&g_font[face].info, prev, g.idx) * sc + 0.5f);
        w += g.adv + tracking;
        prev = g.alt ? 0 : g.idx;
    }
    return s.empty() ? 0 : w - tracking;
}

int ui_text_height(int size, int face)
{
    face = face_of(face);
    int asc, desc, gap;
    stbtt_GetFontVMetrics(&g_font[face].info, &asc, &desc, &gap);
    float sc = stbtt_ScaleForPixelHeight(&g_font[face].info, (float)size);
    return (int)((asc - desc + gap) * sc + 0.5f);
}

void ui_text_ink_box(const std::string& s, int size, int face, int& top, int& bottom)
{
    int t = 1 << 28, b = -(1 << 28);
    ui_glyph_run(s, 0, 0, size, face, 0, [&](int, int py, unsigned a) { if (a > 80) { t = std::min(t, py); b = std::max(b, py); } });
    if (t > b) { t = 0; b = size; }
    top = t;
    bottom = b + 1;
}

std::string ui_printable(const std::string& s, int face)
{
    face = face_of(face);
    std::string o;
    for (size_t i = 0; i < s.size();) {
        size_t j = i;
        uint32_t cp = next_cp(s, i);
        if (cp < 0x20) continue;
        if (cp < 0x80 || stbtt_FindGlyphIndex(&g_font[face].info, (int)cp) || alt_has(cp)) o.append(s, j, i - j);
    }
    // collapse the gaps left by removed glyphs
    std::string r;
    for (char c : o) { if (c == ' ' && !r.empty() && r.back() == ' ') continue; r += c; }
    return trim(r);
}

// ---------------------------------------------------------------- shapes

void ui_fill(int x, int y, int w, int h, uint32_t color)
{
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > SCREEN_W) w = SCREEN_W - x;
    if (y + h > SCREEN_H) h = SCREEN_H - y;
    if (w <= 0 || h <= 0) return;
    Rgb c(color);
    if (g_blend == BL_NORMAL && c.a == 255) {
        for (int yy = y; yy < y + h; yy++) {
            uint32_t* row = g_px + (size_t)yy * g_pitch + x;
            for (int xx = 0; xx < w; xx++) row[xx] = color;
        }
        return;
    }
    for (int yy = y; yy < y + h; yy++)
        for (int xx = x; xx < x + w; xx++) blend_px(xx, yy, c, c.a);
}

void ui_frame_rect(int x, int y, int w, int h, uint32_t color, int t)
{
    ui_fill(x, y, w, t, color);
    ui_fill(x, y + h - t, w, t, color);
    ui_fill(x, y + t, t, h - 2 * t, color);
    ui_fill(x + w - t, y + t, t, h - 2 * t, color);
}

static inline float sd_rrect(float px, float py, float x, float y, float w, float h, float r)
{
    float qx = fabsf(px - (x + w * 0.5f)) - (w * 0.5f - r);
    float qy = fabsf(py - (y + h * 0.5f)) - (h * 0.5f - r);
    float ox = qx > 0 ? qx : 0, oy = qy > 0 ? qy : 0;
    float m = qx > qy ? qx : qy;
    return sqrtf(ox * ox + oy * oy) + (m < 0 ? m : 0) - r;
}

void ui_rrect(int x, int y, int w, int h, int r, uint32_t color)
{
    if (w <= 0 || h <= 0) return;
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    if (r <= 0) { ui_fill(x, y, w, h, color); return; }
    ui_fill(x + r, y, w - 2 * r, h, color);
    ui_fill(x, y + r, r, h - 2 * r, color);
    ui_fill(x + w - r, y + r, r, h - 2 * r, color);
    struct C { int cx, cy, x0, y0; } cs[4] = {
        {x + r, y + r, x, y}, {x + w - r, y + r, x + w - r, y}, {x + r, y + h - r, x, y + h - r}, {x + w - r, y + h - r, x + w - r, y + h - r}};
    for (auto& c : cs)
        sdf_fill(c.x0, c.y0, c.x0 + r, c.y0 + r, color, [&](float px, float py) {
            float dx = px - c.cx, dy = py - c.cy;
            return sqrtf(dx * dx + dy * dy) - r;
        });
}

void ui_rrect_outline(int x, int y, int w, int h, int r, float t, uint32_t color)
{
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    auto d = [&](float px, float py) { return fabsf(sd_rrect(px, py, (float)x, (float)y, (float)w, (float)h, (float)r) + t * 0.5f) - t * 0.5f; };
    int ti = (int)ceilf(t) + 1;
    int band = std::max(ti, r);
    sdf_fill(x, y, x + w, y + band, color, d);
    sdf_fill(x, y + h - band, x + w, y + h, color, d);
    sdf_fill(x, y + band, x + ti, y + h - band, color, d);
    sdf_fill(x + w - ti, y + band, x + w, y + h - band, color, d);
}

// A blurred rectangle is the product of two one-dimensional fades, so the shadow needs no square roots per pixel.
void ui_shadow(int x, int y, int w, int h, int r, int blur, int dy, int alpha)
{
    Rgb c(0xFF3A2A1Cu);   // warm brown shadow, never pure black
    int y2 = y + dy;
    int xa = std::max(0, x - blur), xb = std::min(SCREEN_W, x + w + blur);
    int ya = std::max(0, y2 - blur), yb = std::min(SCREEN_H, y2 + h + blur);
    if (xa >= xb || ya >= yb) return;
    auto fade = [&](float d) {
        float u = (d + blur * 0.5f) / (blur * 1.5f);
        u = u < 0 ? 0 : u > 1 ? 1 : u;
        return 1.0f - u * u * (3 - 2 * u);
    };
    std::vector<float> fx(xb - xa), fy(yb - ya);
    for (int xx = xa; xx < xb; xx++) fx[xx - xa] = fade((float)std::max(x - xx - 0.5f, xx + 0.5f - (x + w)));
    for (int yy = ya; yy < yb; yy++) fy[yy - ya] = fade((float)std::max(y2 - yy - 0.5f, yy + 0.5f - (y2 + h)));
    int saved = g_blend;
    g_blend = BL_NORMAL;
    for (int yy = ya; yy < yb; yy++) {
        float ky = fy[yy - ya] * alpha;
        for (int xx = xa; xx < xb; xx++) {
            if (yy >= y && yy < y + h && xx >= x + r && xx < x + w - r && yy >= y + r && yy < y + h - r) { xx = x + w - r - 1; continue; }
            uint32_t a = (uint32_t)(ky * fx[xx - xa]);
            if (a) blend_px(xx, yy, c, a);
        }
    }
    g_blend = saved;
}

void ui_circle(float cx, float cy, float r, uint32_t color)
{
    sdf_fill((int)floorf(cx - r - 1), (int)floorf(cy - r - 1), (int)ceilf(cx + r + 1), (int)ceilf(cy + r + 1), color, [&](float px, float py) {
        float dx = px - cx, dy = py - cy;
        return sqrtf(dx * dx + dy * dy) - r;
    });
}

void ui_ring(float cx, float cy, float r, float t, uint32_t color)
{
    float o = r + t * 0.5f + 1;
    sdf_fill((int)floorf(cx - o), (int)floorf(cy - o), (int)ceilf(cx + o), (int)ceilf(cy + o), color, [&](float px, float py) {
        float dx = px - cx, dy = py - cy;
        return fabsf(sqrtf(dx * dx + dy * dy) - r) - t * 0.5f;
    });
}

void ui_line(float x0, float y0, float x1, float y1, float t, uint32_t color)
{
    float m = t * 0.5f + 1;
    sdf_fill((int)floorf(fminf(x0, x1) - m), (int)floorf(fminf(y0, y1) - m), (int)ceilf(fmaxf(x0, x1) + m), (int)ceilf(fmaxf(y0, y1) + m), color,
             [&](float px, float py) { return seg_dist(px, py, x0, y0, x1, y1) - t * 0.5f; });
}

void ui_dashed(float x0, float y0, float x1, float y1, float t, float dash, float gap, uint32_t color)
{
    float dx = x1 - x0, dy = y1 - y0, len = sqrtf(dx * dx + dy * dy);
    if (len < 1) return;
    float ux = dx / len, uy = dy / len;
    for (float s = 0; s < len; s += dash + gap) {
        float e = std::min(len, s + dash);
        ui_line(x0 + ux * s, y0 + uy * s, x0 + ux * e, y0 + uy * e, t, color);
    }
}

void ui_polyline(const float* xy, int n, float t, uint32_t color)
{
    for (int i = 0; i + 1 < n; i++) ui_line(xy[2 * i], xy[2 * i + 1], xy[2 * i + 2], xy[2 * i + 3], t, color);
}

void ui_poly(const float* xy, int n, uint32_t color)
{
    if (n < 3) return;
    float minx = xy[0], maxx = xy[0], miny = xy[1], maxy = xy[1];
    for (int i = 1; i < n; i++) {
        minx = fminf(minx, xy[2 * i]); maxx = fmaxf(maxx, xy[2 * i]);
        miny = fminf(miny, xy[2 * i + 1]); maxy = fmaxf(maxy, xy[2 * i + 1]);
    }
    int x0 = std::max(0, (int)floorf(minx - 1)), x1 = std::min(SCREEN_W, (int)ceilf(maxx + 1));
    int y0 = std::max(0, (int)floorf(miny - 1)), y1 = std::min(SCREEN_H, (int)ceilf(maxy + 1));
    if (x0 >= x1 || y0 >= y1) return;
    Rgb c(color);
    auto dist = [&](float px, float py) {
        float best = 1e9f;
        bool inside = false;
        for (int i = 0, j = n - 1; i < n; j = i++) {
            float ax = xy[2 * i], ay = xy[2 * i + 1], bx = xy[2 * j], by = xy[2 * j + 1];
            best = fminf(best, seg_dist(px, py, ax, ay, bx, by));
            if ((ay > py) != (by > py) && px < (bx - ax) * (py - ay) / (by - ay) + ax) inside = !inside;
        }
        return inside ? -best : best;
    };
    auto edge_px = [&](int x, int y) {
        float cov = 0.5f - dist(x + 0.5f, y + 0.5f);
        if (cov <= 0) return;
        if (cov > 1) cov = 1;
        uint32_t a = (uint32_t)(cov * c.a + 0.5f);
        if (a) blend_px(x, y, c, a);
    };
    // Row by row: only the pixels within a pixel or two of an edge need the exact distance; what lies between the
    // crossings of the edges is plain fill. (A big rotated slip used to cost 40 ms in the exact way.)
    std::vector<float> cross;
    std::vector<std::pair<int, int>> near;
    const bool solid = c.a == 255 && g_blend == BL_NORMAL;
    const uint32_t solid_px = 0xFF000000u | (c.r << 16) | (c.g << 8) | c.b;
    for (int y = y0; y < y1; y++) {
        const float py = y + 0.5f;
        cross.clear();
        near.clear();
        for (int i = 0, j = n - 1; i < n; j = i++) {
            float ax = xy[2 * i], ay = xy[2 * i + 1], bx = xy[2 * j], by = xy[2 * j + 1];
            if ((ay > py) != (by > py)) cross.push_back((bx - ax) * (py - ay) / (by - ay) + ax);
            if (fmaxf(ay, by) < py - 1.5f || fminf(ay, by) > py + 1.5f) continue;
            float xa, xb, dy = by - ay;
            if (fabsf(dy) < 1e-4f) { xa = fminf(ax, bx); xb = fmaxf(ax, bx); }
            else {
                float t0 = (py - 1.5f - ay) / dy, t1 = (py + 1.5f - ay) / dy;
                if (t0 > t1) std::swap(t0, t1);
                t0 = t0 < 0 ? 0 : t0 > 1 ? 1 : t0;
                t1 = t1 < 0 ? 0 : t1 > 1 ? 1 : t1;
                float xs = ax + t0 * (bx - ax), xe = ax + t1 * (bx - ax);
                xa = fminf(xs, xe); xb = fmaxf(xs, xe);
            }
            near.push_back({(int)floorf(xa - 2.0f), (int)ceilf(xb + 2.0f)});
        }
        std::sort(near.begin(), near.end());
        std::vector<std::pair<int, int>> zones;     // merged, clipped to the box
        for (auto& r : near) {
            int a = std::max(r.first, x0), b = std::min(r.second, x1);
            if (a >= b) continue;
            if (!zones.empty() && a <= zones.back().second) zones.back().second = std::max(zones.back().second, b);
            else zones.push_back({a, b});
        }
        for (auto& z : zones)
            for (int x = z.first; x < z.second; x++) edge_px(x, y);
        std::sort(cross.begin(), cross.end());
        for (size_t k = 0; k + 1 < cross.size(); k += 2) {
            int a = std::max(x0, (int)ceilf(cross[k] - 0.5f)), b = std::min(x1, (int)floorf(cross[k + 1] - 0.5f) + 1);
            int cur = a;
            auto fill = [&](int fa, int fb) {
                if (solid) {
                    uint32_t* row = g_px + (size_t)y * g_pitch;
                    for (int x = fa; x < fb; x++) row[x] = solid_px;
                } else
                    for (int x = fa; x < fb; x++) blend_px(x, y, c, c.a);
            };
            for (auto& z : zones) {
                if (z.second <= cur) continue;
                if (z.first >= b) break;
                if (z.first > cur) fill(cur, z.first);
                cur = std::max(cur, z.second);
            }
            if (cur < b) fill(cur, b);
        }
    }
}

// ---------------------------------------------------------------- text drawing

std::string ui_fit(const std::string& s0, int size, int face, int max_w, int tracking)
{
    std::string s = s0;
    if (max_w <= 0 || ui_text_width(s, size, face, tracking) <= max_w) return s;
    const char* dots = g_font[face_of(face)].has_ellipsis ? "\xE2\x80\xA6" : "...";
    int ell = ui_text_width(dots, size, face, tracking);
    while (!s.empty() && ui_text_width(s, size, face, tracking) + ell > max_w) {
        // a whole letter at a time: its trailing bytes first, then the byte that starts it
        while (!s.empty() && ((unsigned char)s.back() & 0xC0) == 0x80) s.pop_back();
        if (!s.empty()) s.pop_back();
    }
    while (!s.empty() && s.back() == ' ') s.pop_back();
    return s + dots;
}

int ui_text(int x, int y, const std::string& s0, int size, uint32_t color, int face, int max_w, int tracking)
{
    std::string s = max_w > 0 ? ui_fit(s0, size, face, max_w, tracking) : s0;
    Rgb c(color);
    return text_run(s, x, y, size, face, tracking, [&](int px, int py, unsigned a) {
        if (px < 0 || px >= SCREEN_W || py < 0 || py >= SCREEN_H) return;
        if (c.a != 255) a = div255(a * c.a);
        blend_px(px, py, c, a);
    });
}

void ui_text_center(int cx, int y, const std::string& s, int size, uint32_t color, int face, int tracking)
{
    ui_text(cx - ui_text_width(s, size, face, tracking) / 2, y, s, size, color, face, 0, tracking);
}

void ui_text_right(int rx, int y, const std::string& s, int size, uint32_t color, int face, int tracking)
{
    ui_text(rx - ui_text_width(s, size, face, tracking), y, s, size, color, face, 0, tracking);
}

std::vector<std::string> ui_wrap(const std::string& s, int w, int size, int face)
{
    std::vector<std::string> lines;
    std::string cur;
    size_t i = 0;
    auto flush = [&]() { lines.push_back(cur); cur.clear(); };
    while (i <= s.size()) {
        size_t j = s.find_first_of(" \n", i);
        if (j == std::string::npos) j = s.size();
        std::string word = s.substr(i, j - i);
        bool nl = j < s.size() && s[j] == '\n';
        std::string trial = cur.empty() ? word : cur + " " + word;
        if (!cur.empty() && ui_text_width(trial, size, face) > w) { flush(); cur = word; }
        else cur = trial;
        // a single word wider than the line (a path, a list of column names) is cut, after a comma or slash when there is one
        while (ui_text_width(cur, size, face) > w) {
            size_t fit = 0;
            for (size_t k = 0; k < cur.size();) {
                size_t n = k;
                next_cp(cur, n);
                if (ui_text_width(cur.substr(0, n), size, face) > w) break;
                fit = k = n;
            }
            if (!fit) break;
            size_t at = cur.find_last_of(",/_", fit - 1);
            if (at != std::string::npos && at + 1 > fit / 2) fit = at + 1;
            lines.push_back(cur.substr(0, fit));
            cur.erase(0, fit);
        }
        if (nl) flush();
        i = j + 1;
    }
    if (!cur.empty()) flush();
    return lines;
}

int ui_paragraph(int x, int y, int w, const std::string& s, int size, uint32_t color, int face, int line_h, int max_lines)
{
    if (line_h <= 0) line_h = (int)(size * 1.3f);
    std::vector<std::string> lines = ui_wrap(s, w, size, face);
    bool cut = max_lines > 0 && (int)lines.size() > max_lines;
    if (cut) lines.resize((size_t)max_lines);
    for (size_t k = 0; k < lines.size(); k++) {
        std::string l = lines[k];
        if (cut && k + 1 == lines.size()) l = ui_fit(l + " \xE2\x80\xA6", size, face, w);
        ui_text(x, y + (int)k * line_h, l, size, color, face);
    }
    return (int)lines.size() * line_h;
}

// ---------------------------------------------------------------- tilted text

namespace {
struct TiltSprite { int w = 0, h = 0; std::vector<uint8_t> a; };
std::map<std::string, TiltSprite> g_tilt;
}

void ui_text_tilted(float cx, float cy, const std::string& s, int size, int face, uint32_t color, float angle_deg, int tracking)
{
    std::string key = strf("%d|%d|%d|%.2f|", size, face, tracking, angle_deg) + s;
    auto it = g_tilt.find(key);
    if (it == g_tilt.end()) {
        int tw = ui_text_width(s, size, face, tracking) + 8, th = ui_text_height(size, face) + 8;
        Mask m(0, 0, tw, th);
        ui_glyph_run(s, 4, 4, size, face, tracking, [&](int px, int py, unsigned v) { m.max_at(px, py, v); });
        float ang = angle_deg * 3.14159265f / 180.0f, ca = cosf(ang), sa = sinf(ang);
        float hw = tw * 0.5f, hh = th * 0.5f;
        float ex = fabsf(ca) * hw + fabsf(sa) * hh, ey = fabsf(sa) * hw + fabsf(ca) * hh;
        TiltSprite sp;
        sp.w = (int)ceilf(ex * 2) + 2;
        sp.h = (int)ceilf(ey * 2) + 2;
        sp.a.assign((size_t)sp.w * sp.h, 0);
        for (int y = 0; y < sp.h; y++)
            for (int x = 0; x < sp.w; x++) {
                float dx = x + 0.5f - sp.w * 0.5f, dy = y + 0.5f - sp.h * 0.5f;
                float u = dx * ca + dy * sa + hw - 0.5f, v = -dx * sa + dy * ca + hh - 0.5f;
                int iu = (int)floorf(u), iv = (int)floorf(v);
                if (iu < -1 || iv < -1 || iu >= m.w || iv >= m.h) continue;
                float fu = u - iu, fv = v - iv;
                auto at = [&](int xx, int yy) -> float { return xx < 0 || yy < 0 || xx >= m.w || yy >= m.h ? 0.0f : m.a[(size_t)yy * m.w + xx]; };
                float v4 = at(iu, iv) * (1 - fu) * (1 - fv) + at(iu + 1, iv) * fu * (1 - fv) + at(iu, iv + 1) * (1 - fu) * fv + at(iu + 1, iv + 1) * fu * fv;
                sp.a[(size_t)y * sp.w + x] = (uint8_t)v4;
            }
        if (g_tilt.size() > 400) g_tilt.clear();
        it = g_tilt.emplace(key, std::move(sp)).first;
    }
    const TiltSprite& sp = it->second;
    Rgb c(color);
    int x0 = (int)floorf(cx - sp.w * 0.5f + 0.5f), y0 = (int)floorf(cy - sp.h * 0.5f + 0.5f);
    for (int y = 0; y < sp.h; y++) {
        int sy = y0 + y;
        if (sy < 0 || sy >= SCREEN_H) continue;
        for (int x = 0; x < sp.w; x++) {
            int sx = x0 + x;
            unsigned v = sp.a[(size_t)y * sp.w + x];
            if (!v || sx < 0 || sx >= SCREEN_W) continue;
            blend_px(sx, sy, c, div255(v * c.a));
        }
    }
}

// ---------------------------------------------------------------- button icons

void ui_button_icon(int x, int y, int size, uint32_t btn, uint32_t color)
{
    float cx = x + size / 2.0f, cy = y + size / 2.0f, r = size / 2.0f - 1.5f, t = std::max(2.0f, size / 12.0f);
    ui_ring(cx, cy, r, t, color);
    float k = r * 0.5f;
    if (btn == BTN_CIRCLE || btn == BTN_BACK) ui_ring(cx, cy, k, t, color);
    else if (btn == BTN_CROSS || btn == BTN_ACCEPT) { ui_line(cx - k, cy - k, cx + k, cy + k, t, color); ui_line(cx + k, cy - k, cx - k, cy + k, t, color); }
    else if (btn == BTN_SQUARE) ui_rrect_outline((int)(cx - k), (int)(cy - k), (int)(2 * k), (int)(2 * k), 1, t, color);
    else if (btn == BTN_TRIANGLE) {
        float p[8] = {cx, cy - k * 1.1f, cx + k * 1.1f, cy + k * 0.8f, cx - k * 1.1f, cy + k * 0.8f, cx, cy - k * 1.1f};
        ui_polyline(p, 4, t, color);
    }
}

// ---------------------------------------------------------------- input

static std::deque<uint32_t> g_injected;

void ui_inject_buttons(uint32_t b) { g_injected.push_back(b); }

static uint32_t read_raw()
{
#ifdef __PS4__
    if (g_pad < 0) return 0;
    OrbisPadData d;
    memset(&d, 0, sizeof(d));
    if (scePadReadState(g_pad, &d) < 0 || !d.connected) return 0;
    uint32_t b = 0, s = d.buttons;
    if (s & ORBIS_PAD_BUTTON_UP) b |= BTN_UP;
    if (s & ORBIS_PAD_BUTTON_DOWN) b |= BTN_DOWN;
    if (s & ORBIS_PAD_BUTTON_LEFT) b |= BTN_LEFT;
    if (s & ORBIS_PAD_BUTTON_RIGHT) b |= BTN_RIGHT;
    if (s & ORBIS_PAD_BUTTON_CROSS) b |= BTN_CROSS;
    if (s & ORBIS_PAD_BUTTON_CIRCLE) b |= BTN_CIRCLE;
    if (s & ORBIS_PAD_BUTTON_SQUARE) b |= BTN_SQUARE;
    if (s & ORBIS_PAD_BUTTON_TRIANGLE) b |= BTN_TRIANGLE;
    if (s & ORBIS_PAD_BUTTON_L1) b |= BTN_L1;
    if (s & ORBIS_PAD_BUTTON_R1) b |= BTN_R1;
    if (s & ORBIS_PAD_BUTTON_L2) b |= BTN_L2;
    if (s & ORBIS_PAD_BUTTON_R2) b |= BTN_R2;
    if (s & ORBIS_PAD_BUTTON_OPTIONS) b |= BTN_OPTIONS;
    // Left stick works like the d-pad
    if (d.leftStick.y < 40) b |= BTN_UP;
    if (d.leftStick.y > 215) b |= BTN_DOWN;
    if (d.leftStick.x < 40) b |= BTN_LEFT;
    if (d.leftStick.x > 215) b |= BTN_RIGHT;
    return b;
#else
    return 0;
#endif
}

#ifndef __PS4__
// Host test build: TROPHYBOOK_SCRIPT drives the UI. Tokens separated by spaces:
//   U D L R X O S T (buttons: up down left right cross circle square triangle), 1 (L1), 2 (R1), 3 (L2), 4 (R2), P (options)
//   W (wait one frame)  Wn (wait n frames)  @name (save screenshot name.png)
// When the script runs out, the program exits.
static bool g_script_loaded = false;
static std::deque<std::string> g_script;
static int g_wait = 0;

static uint32_t script_next()
{
    if (!g_script_loaded) {
        g_script_loaded = true;
        const char* sc = getenv("TROPHYBOOK_SCRIPT");
        if (!sc) return 0;
        std::string s = sc, tok;
        size_t i = 0;
        while (i <= s.size()) {
            if (i == s.size() || s[i] == ' ') { if (!tok.empty()) g_script.push_back(tok); tok.clear(); }
            else tok += s[i];
            i++;
        }
    }
    if (g_wait > 0) { g_wait--; return 0; }
    while (!g_script.empty()) {
        std::string t = g_script.front();
        g_script.pop_front();
        if (t[0] == '@') { ui_save_png(t.substr(1) + ".png"); continue; }
        if (t[0] == 'W') { g_wait = t.size() > 1 ? atoi(t.c_str() + 1) - 1 : 0; return 0; }
        switch (t[0]) {
        case 'U': return BTN_UP; case 'D': return BTN_DOWN; case 'L': return BTN_LEFT; case 'R': return BTN_RIGHT;
        case 'X': return BTN_CROSS; case 'O': return BTN_CIRCLE; case 'S': return BTN_SQUARE; case 'T': return BTN_TRIANGLE;
        case '1': return BTN_L1; case '2': return BTN_R1; case 'P': return BTN_OPTIONS; case '3': return BTN_L2; case '4': return BTN_R2;
        }
    }
    if (getenv("TROPHYBOOK_SCRIPT")) { logf("script finished"); exit(0); }
    return 0;
}
#endif

static uint32_t with_confirm(uint32_t b)
{
    if (g_cross_confirms) {
        if (b & BTN_CROSS) b |= BTN_ACCEPT;
        if (b & BTN_CIRCLE) b |= BTN_BACK;
    } else {
        if (b & BTN_CIRCLE) b |= BTN_ACCEPT;
        if (b & BTN_CROSS) b |= BTN_BACK;
    }
    return b;
}

#ifdef __PS4__
// The pad is read by its own thread, 250 times a second, and every press is queued. A page takes a tenth of a second or more
// to paint on the console and a tap lasts about as long: reading the pad once per frame lost many of them.
namespace {
const uint32_t kRepeatKeys = BTN_UP | BTN_DOWN | BTN_LEFT | BTN_RIGHT;
pthread_mutex_t g_in_lock;
pthread_t g_in_th;
std::deque<uint32_t> g_in_queue;
bool g_in_thread = false;
std::atomic<bool> g_in_stop{false}, g_in_reprime{false};
uint32_t g_prev = 0;          // polling fallback
int g_hold = 0;

void* input_main(void*)
{
    PadEvents pe;
    pe.repeat_keys = kRepeatKeys;
    while (!g_in_stop) {
        if (g_in_reprime.exchange(false)) pe.primed = false;
        struct timeval tv;
        gettimeofday(&tv, nullptr);
        bool repeated = false;
        uint32_t ev = pe.feed(read_raw(), tv.tv_sec + tv.tv_usec / 1e6, repeated);
        if (ev) {
            pthread_mutex_lock(&g_in_lock);
            // a held direction must not pile up behind a slow frame: the cursor would run on after the finger has left
            if (g_in_queue.size() < 64 && !(repeated && g_in_queue.size() >= 2)) g_in_queue.push_back(ev);
            pthread_mutex_unlock(&g_in_lock);
        }
        usleep(4000);
    }
    return nullptr;
}

void input_start()
{
    pthread_mutex_init(&g_in_lock, nullptr);
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 256 * 1024);
    g_in_thread = pthread_create(&g_in_th, &at, input_main, nullptr) == 0;
    pthread_attr_destroy(&at);
    if (!g_in_thread) logf("input thread did not start: the pad is read once per frame");
}
}
#endif

uint32_t ui_buttons()
{
    if (!g_injected.empty()) {
        uint32_t b = g_injected.front();
        g_injected.pop_front();
        return with_confirm(b);
    }
#ifndef __PS4__
    return with_confirm(script_next());
#else
    if (g_in_thread) {
        uint32_t b = 0;
        pthread_mutex_lock(&g_in_lock);
        if (!g_in_queue.empty()) { b = g_in_queue.front(); g_in_queue.pop_front(); }
        pthread_mutex_unlock(&g_in_lock);
        return with_confirm(b);
    }
    // no thread: read the pad here, once per call
    uint32_t cur = read_raw();
    uint32_t pressed = cur & ~g_prev;
    if (cur & kRepeatKeys & g_prev) {
        if (++g_hold > 12 && (g_hold % 2) == 0) pressed |= cur & kRepeatKeys;
    } else g_hold = 0;
    g_prev = cur;
    return with_confirm(pressed);
#endif
}

bool ui_input_pending()
{
    bool more = !g_injected.empty();
#ifdef __PS4__
    if (g_in_thread) {
        pthread_mutex_lock(&g_in_lock);
        more = more || !g_in_queue.empty();
        pthread_mutex_unlock(&g_in_lock);
    }
#endif
    return more;
}

void ui_flush_input()
{
    g_injected.clear();
#ifdef __PS4__
    if (g_in_thread) {
        pthread_mutex_lock(&g_in_lock);
        g_in_queue.clear();
        pthread_mutex_unlock(&g_in_lock);
        g_in_reprime = true;      // what is still held down is not a new press
    }
    g_prev = 0xFFFFFFFFu;
#endif
}

// ---------------------------------------------------------------- frame

static double g_frame_t0 = 0;

void ui_begin_frame()
{
    g_frame_t0 = ui_time();
    g_blend = BL_NORMAL;
    g_grain = false;
    const uint32_t* src = g_bgp ? g_bgp->data() : g_bg.data();
    for (int y = 0; y < SCREEN_H; y++) memcpy(g_px + (size_t)y * g_pitch, src + (size_t)y * SCREEN_W, SCREEN_W * 4);
}

void ui_set_backdrop(const std::vector<uint32_t>* px)
{
    if (px && px->size() == (size_t)SCREEN_W * SCREEN_H) g_bgp = px;
}

void ui_idle()
{
#ifdef __PS4__
    usleep(8000);      // short, so a press that arrived while nothing was drawn is answered at once
#else
    usleep(33000);
#endif
}

void ui_end_frame()
{
#ifdef __PS4__
    SDL_UpdateWindowSurface(g_win);
    // the time the frame took counts towards the pause: a slow frame must not be followed by another 33 ms of nothing
    double spent = ui_time() - g_frame_t0;
    if (spent < 0.016) usleep((unsigned)((0.016 - spent) * 1e6));
#else
    if (getenv("TROPHYBOOK_PROFILE")) {
        static double sum = 0, worst = 0;
        static int n = 0;
        double dt = (ui_time() - g_frame_t0) * 1000.0;
        sum += dt; if (dt > worst) worst = dt;
        if (++n == 60) { logf("frame draw: avg %.2f ms, worst %.2f ms", sum / n, worst); sum = worst = 0; n = 0; }
    }
    usleep(33000);
#endif
}

bool ui_load_fonts(const std::string& font_dir, std::string& err)
{
    if (g_font[F_TITLE].ok) return true;
    static const char* files[F_FACES] = {"IMFeENsc28P.ttf", "OldStandard-Regular.ttf", "OldStandard-Italic.ttf", "OldStandard-Bold.ttf",
                                         "CourierPrime-Regular.ttf", "CourierPrime-Bold.ttf", "ReenieBeanie.ttf"};
    for (int i = 0; i < F_FACES; i++) {
        if (!load_font(g_font[i], path_join(font_dir, files[i])) && (i == F_BODY || i == F_TITLE)) {
            err = "Font missing: " + path_join(font_dir, files[i]);
            return false;
        }
    }
    load_font(g_alt, path_join(font_dir, "GFSDidot-Regular.ttf"));   // without it Greek is left out, as before
    return true;
}

bool ui_init(const std::string& font_dir, std::string& err)
{
    if (!ui_load_fonts(font_dir, err)) return false;
#ifdef __PS4__
    if (SDL_Init(SDL_INIT_VIDEO) != 0) { err = std::string("SDL_Init: ") + SDL_GetError(); return false; }
    g_win = SDL_CreateWindow("trophybook", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, SCREEN_W, SCREEN_H, 0);
    if (!g_win) { err = std::string("SDL_CreateWindow: ") + SDL_GetError(); return false; }
    g_surf = SDL_GetWindowSurface(g_win);
    if (!g_surf) { err = std::string("SDL_GetWindowSurface: ") + SDL_GetError(); return false; }
    g_px = (uint32_t*)g_surf->pixels;
    g_pitch = g_surf->pitch / 4;
    scePadInit();
    g_pad = scePadOpen(platform_initial_user(), 0, 0, NULL);
    if (g_pad < 0) logf("scePadOpen failed: 0x%08x", g_pad);
    ui_time();   // set the clock's zero before there is a second thread
    if (g_pad >= 0) input_start();
#else
    g_host_fb.assign((size_t)SCREEN_W * SCREEN_H, 0xFF22282Eu);
    g_px = g_host_fb.data();
    g_pitch = SCREEN_W;
#endif
    // the desk colour first: the screen shows it while the book is made
    g_bg.assign((size_t)SCREEN_W * SCREEN_H, 0xFF22282Eu);
    return true;
}

void ui_shutdown()
{
#ifdef __PS4__
    if (g_in_thread) {
        g_in_stop = true;
        pthread_join(g_in_th, nullptr);
        g_in_thread = false;
    }
    if (g_pad >= 0) scePadClose(g_pad);
    if (g_win) SDL_DestroyWindow(g_win);
    SDL_Quit();
#endif
}

bool ui_screenshot(const std::string& path)
{
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) return false;
    fprintf(f, "P6\n%d %d\n255\n", SCREEN_W, SCREEN_H);
    std::vector<unsigned char> row((size_t)SCREEN_W * 3);
    for (int y = 0; y < SCREEN_H; y++) {
        for (int x = 0; x < SCREEN_W; x++) {
            uint32_t p = g_px[(size_t)y * g_pitch + x];
            row[x * 3] = (p >> 16) & 255; row[x * 3 + 1] = (p >> 8) & 255; row[x * 3 + 2] = p & 255;
        }
        fwrite(row.data(), 1, row.size(), f);
    }
    fclose(f);
    return true;
}

bool ui_save_jpg(const std::string& path, int quality)
{
    local_mkdirs(path_dirname(path));
    std::vector<unsigned char> rgb((size_t)SCREEN_W * SCREEN_H * 3);
    for (int y = 0; y < SCREEN_H; y++)
        for (int x = 0; x < SCREEN_W; x++) {
            uint32_t p = g_px[(size_t)y * g_pitch + x];
            unsigned char* o = &rgb[((size_t)y * SCREEN_W + x) * 3];
            o[0] = (p >> 16) & 255; o[1] = (p >> 8) & 255; o[2] = p & 255;
        }
    return stbi_write_jpg(path.c_str(), SCREEN_W, SCREEN_H, 3, rgb.data(), quality) != 0;
}

bool ui_save_png(const std::string& path)
{
    local_mkdirs(path_dirname(path));
    std::vector<unsigned char> rgb((size_t)SCREEN_W * SCREEN_H * 3);
    for (int y = 0; y < SCREEN_H; y++)
        for (int x = 0; x < SCREEN_W; x++) {
            uint32_t p = g_px[(size_t)y * g_pitch + x];
            unsigned char* o = &rgb[((size_t)y * SCREEN_W + x) * 3];
            o[0] = (p >> 16) & 255; o[1] = (p >> 8) & 255; o[2] = p & 255;
        }
    return stbi_write_png(path.c_str(), SCREEN_W, SCREEN_H, 3, rgb.data(), SCREEN_W * 3) != 0;
}
