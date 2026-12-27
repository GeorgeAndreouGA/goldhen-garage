#include "ui.h"
#include "ui_internal.h"
#include "padevents.h"

#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
#include <sys/time.h>
#include <map>
#include <deque>
#include <pthread.h>

#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "../third_party/stb_truetype.h"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "../third_party/stb_image_write.h"

#ifdef __PS4__
#include <SDL2/SDL.h>
#include <orbis/Pad.h>
#include <orbis/UserService.h>
#include "platform.h"
#endif

// ---------------------------------------------------------------- framebuffer

uint32_t* g_px = nullptr;
int g_pitch = SCREEN_W;
int g_blend = BL_NORMAL;
bool g_grain = false;
uint8_t g_grain_tile[512 * 512];
static std::vector<uint32_t> g_bg;   // the paper, printed once
static bool g_cross_confirms = true;

#ifdef __PS4__
static SDL_Window* g_win = nullptr;
static SDL_Surface* g_surf = nullptr;
static int g_pad = -1;
// Everything is drawn into ordinary memory and copied to the window's pixels once per frame: the many soft shadows and inks
// read the pixels they cover, which is slow on memory the video hardware shares.
static std::vector<uint32_t> g_back;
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
static Font g_more;   // letters the faces above do not have (Greek, Cyrillic): game titles and file names come in them too

struct Glyph {
    int w = 0, h = 0, xoff = 0, yoff = 0, adv = 0, idx = 0;
    bool more = false;   // drawn from g_more, so its index means nothing to the face's kerning
    std::vector<unsigned char> bmp;
};
static std::map<uint64_t, Glyph> g_glyphs;

int ui_face_ok(int face) { return face >= 0 && face < F_FACES && g_font[face].ok ? face : (int)F_BODY; }
static int face_of(int face) { return ui_face_ok(face); }

static const Glyph& glyph(uint32_t cp, int size, int face)
{
    face = face_of(face);
    uint64_t key = ((uint64_t)face << 40) | ((uint64_t)size << 24) | cp;
    auto it = g_glyphs.find(key);
    if (it != g_glyphs.end()) return it->second;
    Font& f = g_font[face];
    Glyph g;
    float sc = stbtt_ScaleForPixelHeight(&f.info, (float)size);
    int asc, desc, gap;
    stbtt_GetFontVMetrics(&f.info, &asc, &desc, &gap);
    const int baseline = (int)(asc * sc);   // of the face, whichever font the letter comes from
    const stbtt_fontinfo* from = &f.info;
    int idx = stbtt_FindGlyphIndex(from, (int)cp);
    if (idx == 0 && cp > 127) {
        int other = g_more.ok ? stbtt_FindGlyphIndex(&g_more.info, (int)cp) : 0;
        if (other) {
            // sized so that its capitals stand as tall as the face's
            int x0, y0, x1, mine = 0, theirs = 0;
            stbtt_GetCodepointBox(&f.info, 'H', &x0, &y0, &x1, &mine);
            stbtt_GetCodepointBox(&g_more.info, 'H', &x0, &y0, &x1, &theirs);
            if (mine > 0 && theirs > 0) sc = sc * mine / theirs;
            from = &g_more.info;
            idx = other;
            g.more = true;
        } else idx = stbtt_FindGlyphIndex(from, '?');
    }
    g.idx = idx;
    int adv, lsb;
    stbtt_GetGlyphHMetrics(from, idx, &adv, &lsb);
    g.adv = (int)(adv * sc + 0.5f);
    int x0, y0, x1, y1;
    stbtt_GetGlyphBitmapBox(from, idx, sc, sc, &x0, &y0, &x1, &y1);
    g.w = x1 - x0;
    g.h = y1 - y0;
    g.xoff = x0;
    g.yoff = baseline + y0;
    if (g.w > 0 && g.h > 0) {
        g.bmp.resize((size_t)g.w * g.h);
        stbtt_MakeGlyphBitmap(from, g.bmp.data(), g.w, g.h, g.w, sc, sc, idx);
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
        if (prev && !g.more) pen += (int)floorf(stbtt_GetGlyphKernAdvance(&g_font[face].info, prev, g.idx) * sc + 0.5f);
        for (int gy = 0; gy < g.h; gy++)
            for (int gx = 0; gx < g.w; gx++) {
                unsigned a = g.bmp[(size_t)gy * g.w + gx];
                if (a) sink(pen + g.xoff + gx, y + g.yoff + gy, a);
            }
        pen += g.adv + tracking;
        prev = g.more ? 0 : g.idx;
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
        if (prev && !g.more) w += (int)floorf(stbtt_GetGlyphKernAdvance(&g_font[face].info, prev, g.idx) * sc + 0.5f);
        w += g.adv + tracking;
        prev = g.more ? 0 : g.idx;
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
        if (cp < 0x80 || stbtt_FindGlyphIndex(&g_font[face].info, (int)cp) || (g_more.ok && stbtt_FindGlyphIndex(&g_more.info, (int)cp))) o.append(s, j, i - j);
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

// A rectangle with straight sides (paper cards, mostly): coverage is worked out per row and column instead of per pixel and edge.
static bool poly_is_box(const float* xy, int n, float& x0, float& y0, float& x1, float& y1)
{
    if (n != 4) return false;
    const float e = 1e-3f;
    if (fabsf(xy[1] - xy[3]) > e || fabsf(xy[2] - xy[4]) > e || fabsf(xy[5] - xy[7]) > e || fabsf(xy[6] - xy[0]) > e) return false;
    x0 = fminf(xy[0], xy[2]); x1 = fmaxf(xy[0], xy[2]);
    y0 = fminf(xy[1], xy[5]); y1 = fmaxf(xy[1], xy[5]);
    return x1 > x0 && y1 > y0;
}

static void fill_box(float fx0, float fy0, float fx1, float fy1, uint32_t color)
{
    Rgb c(color);
    int xa = std::max(0, (int)floorf(fx0)), xb = std::min(SCREEN_W, (int)ceilf(fx1));
    int ya = std::max(0, (int)floorf(fy0)), yb = std::min(SCREEN_H, (int)ceilf(fy1));
    if (xb <= xa || yb <= ya) return;
    std::vector<float> cx((size_t)(xb - xa));
    for (int x = xa; x < xb; x++) cx[(size_t)(x - xa)] = fminf(fx1, (float)x + 1) - fmaxf(fx0, (float)x);
    bool solid = c.a == 255 && g_blend == BL_NORMAL;
    uint32_t px = 0xFF000000u | (c.r << 16) | (c.g << 8) | c.b;
    for (int y = ya; y < yb; y++) {
        float cy = fminf(fy1, (float)y + 1) - fmaxf(fy0, (float)y);
        if (cy <= 0) continue;
        uint32_t* row = g_px + (size_t)y * g_pitch;
        for (int x = xa; x < xb; x++) {
            float cov = cx[(size_t)(x - xa)] * cy;
            if (cov >= 0.999f && solid) { row[x] = px; continue; }
            if (cov <= 0) continue;
            uint32_t a = (uint32_t)(cov * c.a + 0.5f);
            if (a) blend_px(x, y, c, a);
        }
    }
}

void ui_poly(const float* xy, int n, uint32_t color)
{
    if (n < 3) return;
    float bx0, by0, bx1, by1;
    if (poly_is_box(xy, n, bx0, by0, bx1, by1)) { fill_box(bx0, by0, bx1, by1, color); return; }
    float minx = xy[0], maxx = xy[0], miny = xy[1], maxy = xy[1];
    for (int i = 1; i < n; i++) {
        minx = fminf(minx, xy[2 * i]); maxx = fmaxf(maxx, xy[2 * i]);
        miny = fminf(miny, xy[2 * i + 1]); maxy = fmaxf(maxy, xy[2 * i + 1]);
    }
    sdf_fill((int)floorf(minx - 1), (int)floorf(miny - 1), (int)ceilf(maxx + 1), (int)ceilf(maxy + 1), color, [&](float px, float py) {
        float best = 1e9f;
        bool inside = false;
        for (int i = 0, j = n - 1; i < n; j = i++) {
            float ax = xy[2 * i], ay = xy[2 * i + 1], bx = xy[2 * j], by = xy[2 * j + 1];
            best = fminf(best, seg_dist(px, py, ax, ay, bx, by));
            if ((ay > py) != (by > py) && px < (bx - ax) * (py - ay) / (by - ay) + ax) inside = !inside;
        }
        return inside ? -best : best;
    });
}

// ---------------------------------------------------------------- text drawing

std::string ui_fit(const std::string& s0, int size, int face, int max_w, int tracking)
{
    std::string s = s0;
    if (max_w <= 0 || ui_text_width(s, size, face, tracking) <= max_w) return s;
    const char* dots = g_font[face_of(face)].has_ellipsis ? "\xE2\x80\xA6" : "...";
    int ell = ui_text_width(dots, size, face, tracking);
    while (!s.empty() && ui_text_width(s, size, face, tracking) + ell > max_w) {
        // one whole letter: its following bytes first, then the byte that starts it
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

int ui_paragraph(int x, int y, int w, const std::string& s, int size, uint32_t color, int face, int line_h, int max_lines)
{
    if (line_h <= 0) line_h = (int)(size * 1.3f);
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
        if (nl) flush();
        i = j + 1;
    }
    if (!cur.empty()) flush();
    bool cut = max_lines > 0 && (int)lines.size() > max_lines;
    if (cut) lines.resize((size_t)max_lines);
    for (size_t k = 0; k < lines.size(); k++) {
        std::string l = lines[k];
        if (cut && k + 1 == lines.size()) l = ui_fit(l + " \xE2\x80\xA6", size, face, w);
        ui_text(x, y + (int)k * line_h, l, size, color, face);
    }
    return (int)lines.size() * line_h;
}

// ---------------------------------------------------------------- the room

static std::vector<uint32_t> g_bg_safe;   // the same room under the safelight
static int g_room_mode = 0;

// Signed distance to the rounded rectangle of the light table's glass (negative inside).
static float table_dist(float px, float py)
{
    float cx = TABLE_X + TABLE_W / 2.0f, cy = TABLE_Y + TABLE_H / 2.0f, hw = TABLE_W / 2.0f, hh = TABLE_H / 2.0f, r = 30;
    float qx = fabsf(px - cx) - (hw - r), qy = fabsf(py - cy) - (hh - r);
    return hypotf(fmaxf(qx, 0.0f), fmaxf(qy, 0.0f)) + fminf(fmaxf(qx, qy), 0.0f) - r;
}

static inline uint32_t pack(float r, float g, float b)
{
    auto c = [](float v) { return (uint32_t)(v < 0 ? 0 : v > 255 ? 255 : v); };
    return 0xFF000000u | (c(r) << 16) | (c(g) << 8) | c(b);
}

static void build_room_one(std::vector<uint32_t>& out, bool safelight)
{
    out.assign((size_t)SCREEN_W * SCREEN_H, C_ROOM);
    Rgb room(C_ROOM), hi(C_TABLE_HI), lo(C_TABLE_LO);
    // under the safelight the glass is a dim red-orange and the room almost black
    float tint_r = safelight ? 1.0f : 1.0f, tint_g = safelight ? 0.17f : 1.0f, tint_b = safelight ? 0.08f : 1.0f, lum = safelight ? 0.40f : 1.0f;
    for (int y = 0; y < SCREEN_H; y++)
        for (int x = 0; x < SCREEN_W; x++) {
            float d = table_dist(x + 0.5f, y + 0.5f);
            float grain = (hash01(x, y, 3) - 0.5f);
            float r, g, b;
            if (d < 0) {
                // the glass: brightest in the middle, darker towards the rim, fluorescent tubes make faint bands
                float nx = (x - (TABLE_X + TABLE_W / 2.0f)) / (TABLE_W / 2.0f), ny = (y - (TABLE_Y + TABLE_H / 2.0f)) / (TABLE_H / 2.0f);
                float rad = sqrtf(nx * nx * 0.9f + ny * ny * 1.1f);
                float k = powf(fminf(rad, 1.2f) / 1.2f, 1.7f);
                float tubes = 0.5f + 0.5f * sinf((y - TABLE_Y) / 62.0f * 3.14159f);
                float cloud = ui_noise(x / 240.0f, y / 240.0f, 5) * 0.02f + ui_noise(x / 50.0f, y / 50.0f, 6) * 0.01f;
                float rim = d > -34 ? 0.70f + 0.30f * (-d / 34.0f) : 1.0f;   // the glass is thick at its edge: darker where it meets the frame
                float f = (1.0f - 0.10f * tubes * (1.0f - k)) * rim + cloud + grain * 0.022f;
                r = ((float)hi.r + ((float)lo.r - (float)hi.r) * k) * f; g = ((float)hi.g + ((float)lo.g - (float)hi.g) * k) * f; b = ((float)hi.b + ((float)lo.b - (float)hi.b) * k) * f;
                r *= tint_r * lum; g *= tint_g * lum; b *= tint_b * lum;
            } else {
                // the room: black, lit a little by what spills out of the table
                float spill = d < 90 ? expf(-d / 28.0f) * 0.30f : 0.0f;
                float vx = (x - SCREEN_W / 2.0f) / (SCREEN_W / 2.0f), vy = (y - SCREEN_H / 2.0f) / (SCREEN_H / 2.0f);
                float v = 1.0f - 0.35f * (vx * vx * 0.5f + vy * vy);
                float base = (1.0f + grain * 0.12f) * v;
                r = room.r * base + 150 * spill * tint_r * lum; g = room.g * base + 185 * spill * tint_g * lum; b = room.b * base + 195 * spill * tint_b * lum;
                // the bench frame: a brushed dark metal lip with a bright edge line
                if (d < 12) {
                    float brushed = 0.5f + 0.5f * hash01(0, y / 2, 9);
                    float m = 30 + 14 * brushed + (d < 2 ? 60 * (1.0f - d / 2.0f) : 0) + grain * 3;
                    r = m * (safelight ? 0.55f : 0.9f) + (safelight ? 14 : 0); g = m * (safelight ? 0.35f : 0.95f); b = m * (safelight ? 0.30f : 1.0f);
                }
            }
            out[(size_t)y * SCREEN_W + x] = pack(r, g, b);
        }
    // screws in the four corners of the frame
    const float sx[4] = {TABLE_X - 14.0f, TABLE_X + TABLE_W + 14.0f, TABLE_X - 14.0f, TABLE_X + TABLE_W + 14.0f};
    const float sy[4] = {TABLE_Y - 14.0f, TABLE_Y - 14.0f, TABLE_Y + TABLE_H + 14.0f, TABLE_Y + TABLE_H + 14.0f};
    for (int i = 0; i < 4; i++)
        for (int y = (int)sy[i] - 9; y <= (int)sy[i] + 9; y++)
            for (int x = (int)sx[i] - 9; x <= (int)sx[i] + 9; x++) {
                if (x < 0 || y < 0 || x >= SCREEN_W || y >= SCREEN_H) continue;
                float dd = hypotf(x + 0.5f - sx[i], y + 0.5f - sy[i]);
                if (dd > 7.5f) continue;
                float shade = 70 + 60 * (1.0f - dd / 7.5f) - (x - sx[i]) * 2.0f;
                float slot = fabsf((x - sx[i]) * 0.7f + (y - sy[i]) * 0.7f) < 1.1f ? 0.4f : 1.0f;
                float m = shade * slot * (safelight ? 0.6f : 1.0f);
                out[(size_t)y * SCREEN_W + x] = pack(m, m * (safelight ? 0.55f : 1.0f), m * (safelight ? 0.5f : 1.04f));
            }
}

void ui_prepare_room()
{
    static bool done = false;
    if (done) return;
    done = true;
    memset(g_grain_tile, 255, sizeof(g_grain_tile));
    build_room_one(g_bg, false);
}

void ui_set_room(int mode)
{
    if (mode == 1 && g_bg_safe.empty()) build_room_one(g_bg_safe, true);
    g_room_mode = mode;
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
    if (s & ORBIS_PAD_BUTTON_OPTIONS) b |= BTN_OPTIONS;
    if (s & ORBIS_PAD_BUTTON_L2) b |= BTN_L2;
    if (s & ORBIS_PAD_BUTTON_R2) b |= BTN_R2;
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
// Host test build: LOUPE_SCRIPT drives the UI. Tokens separated by spaces:
//   U D L R X O S T (buttons: up down left right cross circle square triangle), 1 (L1), 2 (R1), P (options)
//   W (wait one frame)  Wn (wait n frames)  @name (save screenshot name.png)
// When the script runs out, the program exits.
static bool g_script_loaded = false;
static std::deque<std::string> g_script;
static int g_wait = 0;

static uint32_t script_next()
{
    if (!g_script_loaded) {
        g_script_loaded = true;
        const char* sc = getenv("LOUPE_SCRIPT");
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
    if (getenv("LOUPE_SCRIPT")) { logf("script finished"); exit(0); }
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
// The pad is read by its own thread, 250 times a second, and every press is queued. A frame of the app takes a tenth of a
// second or more to paint on the console, and a tap lasts about as long: reading the pad once per frame lost most of them,
// which felt like buttons that needed pressing two or three times.
namespace {
struct InLock {    // made with pthread_mutex_init, the way jobs.cpp does: the console's pthread does not take the static initialiser the C headers give
    pthread_mutex_t m;
    InLock() { pthread_mutex_init(&m, nullptr); }
};
InLock g_in_lock;
std::deque<uint32_t> g_in_queue;
bool g_in_thread = false;
volatile bool g_in_stop = false;
uint32_t g_prev = 0;          // polling fallback
int g_hold = 0;

const uint32_t kRepeatKeys = BTN_UP | BTN_DOWN | BTN_LEFT | BTN_RIGHT;

void* input_main(void*)
{
    PadEvents pe;
    pe.repeat_keys = kRepeatKeys;
    while (!g_in_stop) {
        bool repeated = false;
        uint32_t ev = pe.feed(read_raw(), now_s(), repeated);
        if (ev) {
            pthread_mutex_lock(&g_in_lock.m);
            // a held direction must not pile up behind a slow frame: the cursor would run on after the finger has left
            if (g_in_queue.size() < 64 && !(repeated && g_in_queue.size() >= 2)) g_in_queue.push_back(ev);
            pthread_mutex_unlock(&g_in_lock.m);
        }
        sleep_ms(4);
    }
    return nullptr;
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
        pthread_mutex_lock(&g_in_lock.m);
        if (!g_in_queue.empty()) { b = g_in_queue.front(); g_in_queue.pop_front(); }
        pthread_mutex_unlock(&g_in_lock.m);
        return with_confirm(b);
    }
    // no thread (it could not be started): read the pad here, once per call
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
#ifdef __PS4__
    bool more = false;
    if (g_in_thread) {
        pthread_mutex_lock(&g_in_lock.m);
        more = !g_in_queue.empty();
        pthread_mutex_unlock(&g_in_lock.m);
    }
    return more || !g_injected.empty();
#else
    return !g_injected.empty();
#endif
}

void ui_flush_input()
{
    g_injected.clear();
#ifdef __PS4__
    pthread_mutex_lock(&g_in_lock.m);
    g_in_queue.clear();
    pthread_mutex_unlock(&g_in_lock.m);
#endif
}

// ---------------------------------------------------------------- frame

static double g_frame_t0 = 0;

void ui_begin_frame()
{
    g_frame_t0 = ui_time();
    g_blend = BL_NORMAL;
    g_grain = false;
    const std::vector<uint32_t>& bg = (g_room_mode == 1 && !g_bg_safe.empty()) ? g_bg_safe : g_bg;
    for (int y = 0; y < SCREEN_H; y++) memcpy(g_px + (size_t)y * g_pitch, bg.data() + (size_t)y * SCREEN_W, SCREEN_W * 4);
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
    {
        const uint32_t* src = g_back.data();
        uint8_t* dst = (uint8_t*)g_surf->pixels;
        for (int y = 0; y < SCREEN_H; y++) memcpy(dst + (size_t)y * g_surf->pitch, src + (size_t)y * SCREEN_W, (size_t)SCREEN_W * 4);
    }
    SDL_UpdateWindowSurface(g_win);
#else
    if (getenv("LOUPE_PROFILE")) {
        static double sum = 0, worst = 0;
        static int n = 0;
        double dt = (ui_time() - g_frame_t0) * 1000.0;
        sum += dt; if (dt > worst) worst = dt;
        if (++n == 60) { logf("frame draw: avg %.2f ms, worst %.2f ms", sum / n, worst); sum = worst = 0; n = 0; }
    }
#endif
#ifdef __PS4__
    // the time the frame took counts towards the pause: a slow frame must not be followed by another 33 ms of nothing
    double spent = ui_time() - g_frame_t0;
    if (spent < 0.016) usleep((unsigned)((0.016 - spent) * 1e6));
#else
    usleep(33000);
#endif
}

// ---------------------------------------------------------------- snapshots

static std::vector<uint32_t> g_snap[SNAP_SLOTS];
static uint64_t g_snap_key[SNAP_SLOTS] = {0, 0};

static bool snapshots_off()
{
    static int off = -1;
    if (off < 0) off = getenv("LOUPE_NOCACHE") ? 1 : 0;      // host tests compare cached and uncached pictures
    return off == 1;
}

bool ui_snapshot_restore(int slot, uint64_t key)
{
    if (snapshots_off() || slot < 0 || slot >= SNAP_SLOTS || !key || g_snap_key[slot] != key) return false;
    for (int y = 0; y < SCREEN_H; y++) memcpy(g_px + (size_t)y * g_pitch, g_snap[slot].data() + (size_t)y * SCREEN_W, (size_t)SCREEN_W * 4);
    return true;
}

void ui_snapshot_save(int slot, uint64_t key)
{
    if (snapshots_off() || slot < 0 || slot >= SNAP_SLOTS) return;
    if (g_snap[slot].empty()) g_snap[slot].resize((size_t)SCREEN_W * SCREEN_H);
    for (int y = 0; y < SCREEN_H; y++) memcpy(g_snap[slot].data() + (size_t)y * SCREEN_W, g_px + (size_t)y * g_pitch, (size_t)SCREEN_W * 4);
    g_snap_key[slot] = key;
}

void ui_snapshot_patch(int slot, int x, int y, int w, int h)
{
    if (snapshots_off() || slot < 0 || slot >= SNAP_SLOTS || !g_snap_key[slot]) return;
    int x0 = std::max(0, x), y0 = std::max(0, y), x1 = std::min(SCREEN_W, x + w), y1 = std::min(SCREEN_H, y + h);
    if (x1 <= x0) return;
    for (int yy = y0; yy < y1; yy++) memcpy(g_px + (size_t)yy * g_pitch + x0, g_snap[slot].data() + (size_t)yy * SCREEN_W + x0, (size_t)(x1 - x0) * 4);
}

bool ui_load_fonts(const std::string& font_dir, std::string& err)
{
    if (g_font[F_EDGE].ok) return true;
    static const char* files[F_FACES] = {"BarlowCondensed-SemiBold.ttf", "BarlowCondensed-Medium.ttf", "BarlowCondensed-Bold.ttf", "Barlow-Medium.ttf",
                                         "Barlow-SemiBold.ttf", "CoveredByYourGrace.ttf", "IBMPlexMono-Regular.ttf", "IBMPlexMono-SemiBold.ttf"};
    for (int i = 0; i < F_FACES; i++) {
        if (!load_font(g_font[i], path_join(font_dir, files[i])) && (i == F_EDGE || i == F_BODY)) {
            err = "Font missing: " + path_join(font_dir, files[i]);
            return false;
        }
    }
    load_font(g_more, path_join(font_dir, "FiraSansExtraCondensed-Medium.ttf"));   // without it those letters show as "?"
    return true;
}

bool ui_init(const std::string& font_dir, std::string& err)
{
    if (!ui_load_fonts(font_dir, err)) return false;
#ifdef __PS4__
    if (SDL_Init(SDL_INIT_VIDEO) != 0) { err = std::string("SDL_Init: ") + SDL_GetError(); return false; }
    g_win = SDL_CreateWindow("loupe", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, SCREEN_W, SCREEN_H, 0);
    if (!g_win) { err = std::string("SDL_CreateWindow: ") + SDL_GetError(); return false; }
    g_surf = SDL_GetWindowSurface(g_win);
    if (!g_surf) { err = std::string("SDL_GetWindowSurface: ") + SDL_GetError(); return false; }
    g_back.assign((size_t)SCREEN_W * SCREEN_H, C_ROOM);
    g_px = g_back.data();
    g_pitch = SCREEN_W;
    scePadInit();
    g_pad = scePadOpen(platform_initial_user(), 0, 0, NULL);
    if (g_pad < 0) logf("scePadOpen failed: 0x%08x", g_pad);
    g_in_thread = g_pad >= 0 && thread_start(input_main, nullptr, 256 * 1024, "loupe-pad");
    if (g_pad >= 0 && !g_in_thread) logf("input thread did not start: the pad is read once per frame");
#else
    g_host_fb.assign((size_t)SCREEN_W * SCREEN_H, C_ROOM);
    g_px = g_host_fb.data();
    g_pitch = SCREEN_W;
#endif
    // dark first: the screen shows the bare room while the rest loads
    g_bg.assign((size_t)SCREEN_W * SCREEN_H, C_ROOM);
    return true;
}

void ui_shutdown()
{
#ifdef __PS4__
    g_in_stop = true;
    sleep_ms(30);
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
