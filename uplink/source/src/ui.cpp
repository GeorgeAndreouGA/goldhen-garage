#include "ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <unistd.h>
#include <sys/time.h>
#include <map>
#include <deque>
#include <algorithm>

#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "../third_party/stb_truetype.h"

#ifdef __PS4__
#include <SDL2/SDL.h>
#include <orbis/Pad.h>
#include <orbis/ImeDialog.h>
#include <orbis/UserService.h>
#include "platform.h"
#endif

// ---------------------------------------------------------------- framebuffer

static uint32_t* g_px = nullptr;
static int g_pitch = SCREEN_W;   // in pixels
static std::vector<uint32_t> g_bg;   // the paper, painted once

#ifdef __PS4__
static SDL_Window* g_win = nullptr;
static SDL_Surface* g_surf = nullptr;
static int g_pad = -1;
#else
static std::vector<uint32_t> g_host_fb;
#endif

float ui_time()
{
    struct timeval tv;
    gettimeofday(&tv, nullptr);
    static double t0 = 0;
    double t = tv.tv_sec + tv.tv_usec / 1e6;
    if (t0 == 0) t0 = t;
    return (float)(t - t0);
}

// ---------------------------------------------------------------- fonts

struct Font {
    std::string data;
    stbtt_fontinfo info;
    bool ok = false;
    bool has_ellipsis = false;
};
static Font g_font[F_FACES];

struct Glyph {
    int w = 0, h = 0, xoff = 0, yoff = 0, adv = 0, idx = 0;
    int from = 0;   // the face the shape was taken from (not the one asked for, when that one lacks the letter)
    std::vector<unsigned char> bmp;
};
static std::map<uint64_t, Glyph> g_glyphs;

static int face_of(int face) { return face >= 0 && face < F_FACES && g_font[face].ok ? face : (int)F_SERIF; }

static const Glyph& glyph(uint32_t cp, int size, int face)
{
    face = face_of(face);
    uint64_t key = ((uint64_t)face << 40) | ((uint64_t)size << 24) | cp;
    auto it = g_glyphs.find(key);
    if (it != g_glyphs.end()) return it->second;
    Glyph g;
    g.from = face;
    int idx = stbtt_FindGlyphIndex(&g_font[face].info, (int)cp);
    if (idx == 0 && cp > 127) {
        // Letters a face does not have (Greek in the typewriter face, say) are borrowed from the upright serif, which has
        // Latin, Greek and Cyrillic. File and account names must not turn into rows of "?".
        int other = face_of(face == F_SERIF_BOLD || face == F_MONO_BOLD ? F_SERIF_BOLD : F_SERIF);
        int borrowed = stbtt_FindGlyphIndex(&g_font[other].info, (int)cp);
        if (borrowed) { g.from = other; idx = borrowed; }
        else idx = stbtt_FindGlyphIndex(&g_font[face].info, '?');
    }
    Font& f = g_font[g.from];
    float sc = stbtt_ScaleForPixelHeight(&f.info, (float)size);
    g.idx = idx;
    int adv, lsb;
    stbtt_GetGlyphHMetrics(&f.info, idx, &adv, &lsb);
    g.adv = (int)(adv * sc + 0.5f);
    int x0, y0, x1, y1;
    stbtt_GetGlyphBitmapBox(&f.info, idx, sc, sc, &x0, &y0, &x1, &y1);
    g.w = x1 - x0;
    g.h = y1 - y0;
    g.xoff = x0;
    int asc, desc, gap;
    stbtt_GetFontVMetrics(&g_font[face].info, &asc, &desc, &gap);   // the baseline of the face asked for
    g.yoff = (int)(asc * stbtt_ScaleForPixelHeight(&g_font[face].info, (float)size)) + y0;
    if (g.w > 0 && g.h > 0) {
        g.bmp.resize((size_t)g.w * g.h);
        stbtt_MakeGlyphBitmap(&f.info, g.bmp.data(), g.w, g.h, g.w, sc, sc, idx);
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
    if (!read_text_file(path, f.data)) return false;
    const unsigned char* d = (const unsigned char*)f.data.data();
    f.ok = stbtt_InitFont(&f.info, d, stbtt_GetFontOffsetForIndex(d, 0)) != 0;
    if (f.ok) f.has_ellipsis = stbtt_FindGlyphIndex(&f.info, 0x2026) != 0;
    return f.ok;
}

// Space adjustment between two letters; only letters of the same font have one.
static int kerning(const Glyph* prev, const Glyph& g, int size)
{
    if (!prev || prev->from != g.from || !prev->idx) return 0;
    float sc = stbtt_ScaleForPixelHeight(&g_font[g.from].info, (float)size);
    return (int)floorf(stbtt_GetGlyphKernAdvance(&g_font[g.from].info, prev->idx, g.idx) * sc + 0.5f);
}

// Walks the glyphs of a string, calling sink(x, y, coverage) for every lit pixel. Returns the advance.
template <class Sink>
static int text_run(const std::string& s, int x, int y, int size, int face, int tracking, Sink sink)
{
    face = face_of(face);
    int pen = x;
    const Glyph* prev = nullptr;   // entries of the glyph cache stay where they are
    for (size_t i = 0; i < s.size();) {
        const Glyph& g = glyph(next_cp(s, i), size, face);
        pen += kerning(prev, g, size);
        for (int gy = 0; gy < g.h; gy++)
            for (int gx = 0; gx < g.w; gx++) {
                unsigned a = g.bmp[(size_t)gy * g.w + gx];
                if (a) sink(pen + g.xoff + gx, y + g.yoff + gy, a);
            }
        pen += g.adv + tracking;
        prev = &g;
    }
    return pen - x - (s.empty() ? 0 : tracking);
}

int ui_text_width(const std::string& s, int size, int face, int tracking)
{
    face = face_of(face);
    int w = 0;
    const Glyph* prev = nullptr;
    for (size_t i = 0; i < s.size();) {
        const Glyph& g = glyph(next_cp(s, i), size, face);
        w += kerning(prev, g, size) + g.adv + tracking;
        prev = &g;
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

// ---------------------------------------------------------------- pixels

static inline uint32_t div255(uint32_t x)
{
    x += 128;
    return (x + (x >> 8)) >> 8;
}

// Blend colour (r,g,b) over a destination pixel with coverage a (0..255).
static inline void put(uint32_t& d, uint32_t cr, uint32_t cg, uint32_t cb, uint32_t a)
{
    if (a >= 255) { d = 0xFF000000u | (cr << 16) | (cg << 8) | cb; return; }
    uint32_t ia = 255 - a;
    uint32_t r = div255(cr * a + ((d >> 16) & 255) * ia);
    uint32_t g = div255(cg * a + ((d >> 8) & 255) * ia);
    uint32_t b = div255(cb * a + (d & 255) * ia);
    d = 0xFF000000u | (r << 16) | (g << 8) | b;
}

struct Rgb {
    uint32_t r, g, b, a;
    explicit Rgb(uint32_t c) : r((c >> 16) & 255), g((c >> 8) & 255), b(c & 255), a(c >> 24) {}
};

void ui_fill(int x, int y, int w, int h, uint32_t color)
{
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > SCREEN_W) w = SCREEN_W - x;
    if (y + h > SCREEN_H) h = SCREEN_H - y;
    if (w <= 0 || h <= 0) return;
    Rgb c(color);
    for (int yy = y; yy < y + h; yy++) {
        uint32_t* row = g_px + (size_t)yy * g_pitch + x;
        if (c.a == 255) {
            for (int xx = 0; xx < w; xx++) row[xx] = color;
        } else {
            for (int xx = 0; xx < w; xx++) put(row[xx], c.r, c.g, c.b, c.a);
        }
    }
}

void ui_frame_rect(int x, int y, int w, int h, uint32_t color, int t)
{
    ui_fill(x, y, w, t, color);
    ui_fill(x, y + h - t, w, t, color);
    ui_fill(x, y, t, h, color);
    ui_fill(x + w - t, y, t, h, color);
}

// Fills the pixels of [x0,x1) x [y0,y1) whose signed distance (negative inside) says they are covered, anti-aliased.
template <class F>
static void sdf_fill(int x0, int y0, int x1, int y1, uint32_t color, F dist)
{
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > SCREEN_W) x1 = SCREEN_W;
    if (y1 > SCREEN_H) y1 = SCREEN_H;
    Rgb c(color);
    for (int y = y0; y < y1; y++) {
        uint32_t* row = g_px + (size_t)y * g_pitch;
        for (int x = x0; x < x1; x++) {
            float cov = 0.5f - dist(x + 0.5f, y + 0.5f);
            if (cov <= 0) continue;
            if (cov > 1) cov = 1;
            uint32_t a = (uint32_t)(cov * c.a + 0.5f);
            if (a) put(row[x], c.r, c.g, c.b, a);
        }
    }
}

static inline float seg_dist(float px, float py, float ax, float ay, float bx, float by)
{
    float dx = bx - ax, dy = by - ay;
    float l2 = dx * dx + dy * dy;
    float t = l2 > 0 ? ((px - ax) * dx + (py - ay) * dy) / l2 : 0;
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    float qx = ax + t * dx - px, qy = ay + t * dy - py;
    return sqrtf(qx * qx + qy * qy);
}

// Signed distance to a rounded box (negative inside).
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
    // top and bottom bands, then the side strips between them
    sdf_fill(x, y, x + w, y + band, color, d);
    sdf_fill(x, y + h - band, x + w, y + h, color, d);
    sdf_fill(x, y + band, x + ti, y + h - band, color, d);
    sdf_fill(x + w - ti, y + band, x + w, y + h - band, color, d);
}

// A blurred rectangle is the product of two one-dimensional fades, so the shadow needs no square roots per pixel.
void ui_shadow(int x, int y, int w, int h, int r, int blur, int dy, int alpha)
{
    Rgb c(0xFF2A2214);   // warm brown shadow, never pure black
    int y2 = y + dy;
    int xa = std::max(0, x - blur), xb = std::min(SCREEN_W, x + w + blur);
    int ya = std::max(0, y2 - blur), yb = std::min(SCREEN_H, y2 + h + blur);
    if (xa >= xb || ya >= yb) return;
    auto fade = [&](float d) {   // d: distance outside the box (negative inside)
        float u = (d + blur * 0.5f) / (blur * 1.5f);
        u = u < 0 ? 0 : u > 1 ? 1 : u;
        return 1.0f - u * u * (3 - 2 * u);
    };
    std::vector<float> fx(xb - xa), fy(yb - ya);
    for (int xx = xa; xx < xb; xx++) fx[xx - xa] = fade((float)std::max(x - xx - 0.5f, xx + 0.5f - (x + w)));
    for (int yy = ya; yy < yb; yy++) fy[yy - ya] = fade((float)std::max(y2 - yy - 0.5f, yy + 0.5f - (y2 + h)));
    for (int yy = ya; yy < yb; yy++) {
        bool in_rows = yy >= y && yy < y + h;
        bool corner_rows = in_rows && (yy < y + r || yy >= y + h - r);
        uint32_t* row = g_px + (size_t)yy * g_pitch;
        float ky = fy[yy - ya] * alpha;
        for (int xx = xa; xx < xb; xx++) {
            if (in_rows && xx >= x && xx < x + w) {
                // under the card: only the bit outside a rounded corner still needs shadow
                if (!corner_rows) { xx = x + w - 1; continue; }
                if (xx >= x + r && xx < x + w - r) { xx = x + w - r - 1; continue; }
                if (sd_rrect(xx + 0.5f, yy + 0.5f, (float)x, (float)y, (float)w, (float)h, (float)r) <= 0) continue;
            }
            uint32_t a = (uint32_t)(ky * fx[xx - xa]);
            if (a) put(row[xx], c.r, c.g, c.b, a);
        }
    }
}

void ui_slip(int x, int y, int w, int h, int r, int notch_r, int side_notch_y, int mid_notch_x, uint32_t color)
{
    // Paint the rounded card the quick way, then take the bites out by putting back what was underneath.
    struct Bite { int cx, cy; std::vector<uint32_t> keep; };
    std::vector<Bite> bites;
    auto add = [&](int cx, int cy) {
        Bite b;
        b.cx = cx; b.cy = cy;
        int n = 2 * notch_r + 4;
        b.keep.assign((size_t)n * n, 0);
        for (int yy = 0; yy < n; yy++)
            for (int xx = 0; xx < n; xx++) {
                int sx = cx - notch_r - 2 + xx, sy = cy - notch_r - 2 + yy;
                if (sx >= 0 && sy >= 0 && sx < SCREEN_W && sy < SCREEN_H) b.keep[(size_t)yy * n + xx] = g_px[(size_t)sy * g_pitch + sx];
            }
        bites.push_back(std::move(b));
    };
    if (notch_r > 0) {
        if (side_notch_y >= 0) { add(x, side_notch_y); add(x + w, side_notch_y); }
        if (mid_notch_x >= 0) { add(mid_notch_x, y); add(mid_notch_x, y + h); }
    }
    ui_rrect(x, y, w, h, r, color);
    int n = 2 * notch_r + 4;
    for (auto& b : bites)
        for (int yy = 0; yy < n; yy++)
            for (int xx = 0; xx < n; xx++) {
                int sx = b.cx - notch_r - 2 + xx, sy = b.cy - notch_r - 2 + yy;
                if (sx < 0 || sy < 0 || sx >= SCREEN_W || sy >= SCREEN_H) continue;
                float cov = 0.5f - (hypotf(sx + 0.5f - b.cx, sy + 0.5f - b.cy) - notch_r);   // 1 inside the bite
                if (cov <= 0) continue;
                if (cov > 1) cov = 1;
                uint32_t keep = b.keep[(size_t)yy * n + xx];
                Rgb k(keep);
                put(g_px[(size_t)sy * g_pitch + sx], k.r, k.g, k.b, (uint32_t)(cov * 255 + 0.5f));
            }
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

void ui_dotted(float x0, float y0, float x1, float y1, float dot_r, float gap, uint32_t color)
{
    float dx = x1 - x0, dy = y1 - y0, len = sqrtf(dx * dx + dy * dy);
    int n = (int)(len / gap);
    for (int i = 0; i <= n; i++) {
        float f = n ? (float)i / n : 0;
        ui_circle(x0 + dx * f, y0 + dy * f, dot_r, color);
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

int ui_text(int x, int y, const std::string& s0, int size, uint32_t color, int face, int max_w, int tracking)
{
    std::string s = s0;
    if (max_w > 0 && ui_text_width(s, size, face, tracking) > max_w) {
        const char* dots = g_font[face_of(face)].has_ellipsis ? "\xE2\x80\xA6" : "...";
        int ell = ui_text_width(dots, size, face, tracking);
        while (!s.empty() && ui_text_width(s, size, face, tracking) + ell > max_w) {
            // one whole character: its continuation bytes first, then the byte that started it
            while (!s.empty() && ((unsigned char)s.back() & 0xC0) == 0x80) s.pop_back();
            if (!s.empty()) s.pop_back();
        }
        while (!s.empty() && s.back() == ' ') s.pop_back();
        s += dots;
    }
    Rgb c(color);
    return text_run(s, x, y, size, face, tracking, [&](int px, int py, unsigned a) {
        if (px < 0 || px >= SCREEN_W || py < 0 || py >= SCREEN_H) return;
        if (c.a != 255) a = div255(a * c.a);
        put(g_px[(size_t)py * g_pitch + px], c.r, c.g, c.b, a);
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

// ---------------------------------------------------------------- rubber stamps

// A coverage mask the stamp is drawn into before it is rotated onto the page.
struct Mask {
    int w = 0, h = 0;
    std::vector<uint8_t> a;
    Mask(int w_, int h_) : w(w_), h(h_), a((size_t)w_ * h_, 0) {}
    void max_at(int x, int y, unsigned v)
    {
        if (x < 0 || y < 0 || x >= w || y >= h) return;
        uint8_t& p = a[(size_t)y * w + x];
        if (v > p) p = (uint8_t)v;
    }
    template <class F>
    void sdf(float x0, float y0, float x1, float y1, F dist)
    {
        for (int y = std::max(0, (int)floorf(y0)); y < std::min(h, (int)ceilf(y1)); y++)
            for (int x = std::max(0, (int)floorf(x0)); x < std::min(w, (int)ceilf(x1)); x++) {
                float cov = 0.5f - dist(x + 0.5f, y + 0.5f);
                if (cov > 0) max_at(x, y, (unsigned)(fminf(cov, 1.0f) * 255));
            }
    }
    void ring(float cx, float cy, float r, float t) { sdf(cx - r - t, cy - r - t, cx + r + t, cy + r + t, [&](float px, float py) { return fabsf(hypotf(px - cx, py - cy) - r) - t * 0.5f; }); }
    void line(float x0, float y0, float x1, float y1, float t)
    {
        sdf(fminf(x0, x1) - t, fminf(y0, y1) - t, fmaxf(x0, x1) + t, fmaxf(y0, y1) + t, [&](float px, float py) { return seg_dist(px, py, x0, y0, x1, y1) - t * 0.5f; });
    }
    void box(float x, float y, float bw, float bh, float r, float t)
    {
        sdf(x - 1, y - 1, x + bw + 1, y + bh + 1, [&](float px, float py) { return fabsf(sd_rrect(px, py, x, y, bw, bh, r) + t * 0.5f) - t * 0.5f; });
    }
    void text(int x, int y, const std::string& s, int size, int face, int tracking)
    {
        text_run(s, x, y, size, face, tracking, [&](int px, int py, unsigned v) { max_at(px, py, v); });
    }
};

static inline uint32_t hash2(int x, int y)
{
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

// A rotated, speckled stamp ready to lay on the page. Rasterising one costs a few milliseconds, so each is made once.
struct Sprite {
    int w = 0, h = 0;
    std::vector<uint8_t> a;
};
static std::map<std::string, Sprite> g_sprites;

// Turns the mask by angle_deg about its middle, with ink speckle so it does not look printed.
static Sprite make_sprite(const Mask& m, float angle_deg)
{
    float ang = angle_deg * 3.14159265f / 180.0f, ca = cosf(ang), sa = sinf(ang);
    float hw = m.w * 0.5f, hh = m.h * 0.5f;
    float ex = fabsf(ca) * hw + fabsf(sa) * hh, ey = fabsf(sa) * hw + fabsf(ca) * hh;
    Sprite sp;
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
            float s = at(iu, iv) * (1 - fu) * (1 - fv) + at(iu + 1, iv) * fu * (1 - fv) + at(iu, iv + 1) * (1 - fu) * fv + at(iu + 1, iv + 1) * fu * fv;
            if (s < 1) continue;
            uint32_t h = hash2(iu, iv);
            if ((h & 255) < 22) s *= 0.30f;          // ink starved
            else if ((h & 255) < 60) s *= 0.80f;
            sp.a[(size_t)y * sp.w + x] = (uint8_t)s;
        }
    return sp;
}

static void draw_sprite(const Sprite& sp, float cx, float cy, uint32_t color)
{
    Rgb c(color);
    int x0 = (int)floorf(cx + 0.5f) - sp.w / 2, y0 = (int)floorf(cy + 0.5f) - sp.h / 2;
    for (int y = std::max(0, y0); y < std::min(SCREEN_H, y0 + sp.h); y++) {
        const uint8_t* src = &sp.a[(size_t)(y - y0) * sp.w];
        uint32_t* row = g_px + (size_t)y * g_pitch;
        for (int x = std::max(0, x0); x < std::min(SCREEN_W, x0 + sp.w); x++) {
            uint32_t a = src[x - x0];
            if (!a) continue;
            if (c.a != 255) a = div255(a * c.a);
            if (a) put(row[x], c.r, c.g, c.b, a);
        }
    }
}

// Stamps whose text changes (the "N TICKED" counter) would otherwise pile up one sprite per value for ever.
static void trim_sprite_cache()
{
    if (g_sprites.size() > 160) g_sprites.clear();   // everything is rebuilt on demand
}

void ui_stamp_text(float cx, float cy, const std::string& s, int size, int face, uint32_t color, float angle_deg, bool box, int tracking)
{
    trim_sprite_cache();
    std::string key = strf("T|%s|%d|%d|%.2f|%d|%d", s.c_str(), size, face, angle_deg, box ? 1 : 0, tracking);
    auto it = g_sprites.find(key);
    if (it == g_sprites.end()) {
        int tw = ui_text_width(s, size, face, tracking), th = ui_text_height(size, face);
        int padx = box ? size * 6 / 10 : 6, pady = box ? size * 3 / 10 : 6;
        Mask m(tw + 2 * padx + 6, th + 2 * pady + 6);
        m.text(padx + 3, pady + 3, s, size, face, tracking);
        if (box) {
            float t = fmaxf(3.0f, size / 9.0f);
            m.box(2, 2, (float)m.w - 4, (float)m.h - 4, size * 0.22f, t);
        }
        it = g_sprites.emplace(key, make_sprite(m, angle_deg)).first;
    }
    draw_sprite(it->second, cx, cy, color);
}

void ui_postmark(float cx, float cy, float r, const std::string& top, const std::string& mid, const std::string& bot,
                 uint32_t color, float angle_deg, int wave_len)
{
    std::string key = strf("P|%s|%s|%s|%.1f|%.2f|%d", top.c_str(), mid.c_str(), bot.c_str(), r, angle_deg, wave_len);
    int pad = 6, side = (int)(2 * r) + 2 * pad;
    float mcx = wave_len + pad + r, mcy = pad + r;
    int total_w = side + wave_len;
    float ang = angle_deg * 3.14159265f / 180.0f;
    // the mask turns about its own middle, so work out where that must sit for the ring to land on (cx, cy)
    float ox = mcx - total_w * 0.5f, oy = mcy - side * 0.5f;
    float px = cx - (ox * cosf(ang) - oy * sinf(ang)), py = cy - (ox * sinf(ang) + oy * cosf(ang));
    auto it = g_sprites.find(key);
    if (it == g_sprites.end()) {
        Mask m(total_w, side);
        m.ring(mcx, mcy, r, 3.4f);
        m.ring(mcx, mcy, r - 9, 1.6f);
        // wavy cancellation bars running off to the left
        for (int k = 0; k < 4 && wave_len > 0; k++) {
            float yy = mcy - 21 + k * 14;
            float qx = 0, qy = yy;
            for (float x = 4; x <= wave_len - 6; x += 3) {
                float y = yy + 4.5f * sinf(x * 0.085f + k * 0.8f);
                if (x > 4) m.line(qx, qy, x, y, 2.6f);
                qx = x; qy = y;
            }
        }
        int sz_top = (int)(r * 0.26f), sz_mid = (int)(r * 0.46f), sz_bot = (int)(r * 0.24f);
        int ht = ui_text_height(sz_top, F_LABEL), hm = ui_text_height(sz_mid, F_SERIF_BOLD), hb = ui_text_height(sz_bot, F_LABEL);
        float y0 = mcy - (ht + hm + hb) * 0.5f - r * 0.02f;
        auto line = [&](const std::string& s, int sz, int face, int trk, float y) {
            if (s.empty()) return;
            int w = ui_text_width(s, sz, face, trk);
            m.text((int)(mcx - w * 0.5f), (int)y, s, sz, face, trk);
        };
        line(top, sz_top, F_LABEL, 2, y0);
        line(mid, sz_mid, F_SERIF_BOLD, 0, y0 + ht - sz_mid * 0.12f);
        line(bot, sz_bot, F_LABEL, 2, y0 + ht + hm - sz_mid * 0.14f);
        it = g_sprites.emplace(key, make_sprite(m, angle_deg)).first;
    }
    draw_sprite(it->second, px, py, color);
}

void ui_stamp_glyph(float cx, float cy, float r, int g, uint32_t color, float angle_deg)
{
    std::string key = strf("G|%d|%.1f|%.2f", g, r, angle_deg);
    auto it = g_sprites.find(key);
    if (it == g_sprites.end()) {
        int side = (int)(2 * r) + 16;
        Mask m(side, side);
        float c = side * 0.5f, t = r * 0.11f;
        m.ring(c, c, r, t * 1.2f);
        m.ring(c, c, r - t * 2.6f, t * 0.6f);
        switch (g) {
        case SG_TICK:
            m.line(c - r * 0.42f, c + r * 0.02f, c - r * 0.1f, c + r * 0.34f, t * 1.7f);
            m.line(c - r * 0.1f, c + r * 0.34f, c + r * 0.46f, c - r * 0.34f, t * 1.7f);
            break;
        case SG_CROSS:
            m.line(c - r * 0.34f, c - r * 0.34f, c + r * 0.34f, c + r * 0.34f, t * 1.7f);
            m.line(c - r * 0.34f, c + r * 0.34f, c + r * 0.34f, c - r * 0.34f, t * 1.7f);
            break;
        case SG_BANG:
            m.line(c, c - r * 0.46f, c, c + r * 0.12f, t * 2.0f);
            m.sdf(c - t * 2, c + r * 0.3f - t * 2, c + t * 2, c + r * 0.3f + t * 2, [&](float px, float py) { return hypotf(px - c, py - (c + r * 0.3f)) - t * 1.15f; });
            break;
        case SG_QUESTION: {
            // a hook drawn with a few segments, then the dot
            float pts[][2] = {{-0.30f, -0.28f}, {-0.18f, -0.46f}, {0.08f, -0.50f}, {0.30f, -0.34f}, {0.30f, -0.12f}, {0.08f, 0.04f}, {0.0f, 0.18f}};
            for (int i = 0; i + 1 < 7; i++) m.line(c + pts[i][0] * r, c + pts[i][1] * r, c + pts[i + 1][0] * r, c + pts[i + 1][1] * r, t * 1.7f);
            m.sdf(c - t * 2, c + r * 0.4f - t * 2, c + t * 2, c + r * 0.4f + t * 2, [&](float px, float py) { return hypotf(px - c, py - (c + r * 0.4f)) - t * 1.15f; });
            break;
        }
        }
        it = g_sprites.emplace(key, make_sprite(m, angle_deg)).first;
    }
    draw_sprite(it->second, cx, cy, color);
}

// ---------------------------------------------------------------- controller button icons

void ui_button_icon(int x, int y, int size, uint32_t btn, uint32_t color)
{
    float c = size / 2.0f, r = size * 0.36f, th = size * 0.085f;
    float pts[4][2];
    int n = 0;
    if (btn == BTN_SQUARE) {
        float h = size * 0.30f;
        float q[4][2] = {{c - h, c - h}, {c + h, c - h}, {c + h, c + h}, {c - h, c + h}};
        memcpy(pts, q, sizeof(q)); n = 4;
    } else if (btn == BTN_TRIANGLE) {
        float q[3][2] = {{c, c - r}, {c + r * 0.95f, c + r * 0.62f}, {c - r * 0.95f, c + r * 0.62f}};
        memcpy(pts, q, sizeof(q)); n = 3;
    }
    sdf_fill(x, y, x + size, y + size, color, [&](float px, float py) {
        float fx = px - x, fy = py - y, d = 1e9f;
        if (btn == BTN_CIRCLE) d = fabsf(hypotf(fx - c, fy - c) - r * 0.85f);
        else if (btn == BTN_CROSS) {
            float k = r * 0.78f;
            d = fminf(seg_dist(fx, fy, c - k, c - k, c + k, c + k), seg_dist(fx, fy, c - k, c + k, c + k, c - k));
        } else if (n) {
            for (int i = 0; i < n; i++) d = fminf(d, seg_dist(fx, fy, pts[i][0], pts[i][1], pts[(i + 1) % n][0], pts[(i + 1) % n][1]));
        }
        return d - th;
    });
}

// ---------------------------------------------------------------- the paper

// Warm paper with a little grain and mottling, an airmail border of red and blue slashes, and a slightly darker rim.
static void build_background()
{
    g_bg.assign((size_t)SCREEN_W * SCREEN_H, 0);
    const int G = 110;
    const int gw = SCREEN_W / G + 3, gh = SCREEN_H / G + 3;
    std::vector<float> grid((size_t)gw * gh);
    for (int j = 0; j < gh; j++)
        for (int i = 0; i < gw; i++) grid[(size_t)j * gw + i] = (hash2(i * 31 + 7, j * 17 + 3) & 1023) / 1023.0f;
    const float pr = (C_PAPER >> 16) & 255, pg = (C_PAPER >> 8) & 255, pb = C_PAPER & 255;
    for (int y = 0; y < SCREEN_H; y++) {
        for (int x = 0; x < SCREEN_W; x++) {
            float fx = (float)x / G, fy = (float)y / G;
            int ix = (int)fx, iy = (int)fy;
            float tx = fx - ix, ty = fy - iy;
            tx = tx * tx * (3 - 2 * tx);
            ty = ty * ty * (3 - 2 * ty);
            float n = grid[(size_t)iy * gw + ix] * (1 - tx) * (1 - ty) + grid[(size_t)iy * gw + ix + 1] * tx * (1 - ty) +
                      grid[(size_t)(iy + 1) * gw + ix] * (1 - tx) * ty + grid[(size_t)(iy + 1) * gw + ix + 1] * tx * ty;
            float grain = (hash2(x, y) & 255) / 255.0f - 0.5f;
            float vx = (x - SCREEN_W * 0.5f) / (SCREEN_W * 0.5f), vy = (y - SCREEN_H * 0.5f) / (SCREEN_H * 0.5f);
            float k = 1.0f + (n - 0.5f) * 0.04f + grain * 0.024f - 0.05f * (vx * vx * 0.55f + vy * vy * 0.9f);
            auto cl = [](float v) { return (uint32_t)(v < 0 ? 0 : v > 255 ? 255 : v + 0.5f); };
            g_bg[(size_t)y * SCREEN_W + x] = 0xFF000000u | (cl(pr * k) << 16) | (cl(pg * (k - 0.004f)) << 8) | cl(pb * (k - 0.012f));
        }
    }
    // airmail border: diagonal red and blue slashes with paper-coloured gaps, in a band inset from the edge
    const int OUT = 28, THICK = 14, PERIOD = 60;
    const float red_a = 0, red_b = 20, blue_a = 30, blue_b = 50;   // position inside one period, in pixels along x+y
    const uint32_t cols[2] = {C_RED, C_BLUE};
    auto stripe_px = [&](int x, int y) {
        // 4x4 supersampling of the stripe pattern
        float cov[2] = {0, 0};
        for (int sy = 0; sy < 4; sy++)
            for (int sx = 0; sx < 4; sx++) {
                float t = fmodf(x + (sx + 0.5f) / 4 + y + (sy + 0.5f) / 4, (float)PERIOD);
                if (t >= red_a && t < red_b) cov[0] += 1.0f / 16;
                else if (t >= blue_a && t < blue_b) cov[1] += 1.0f / 16;
            }
        uint32_t base = g_bg[(size_t)y * SCREEN_W + x];
        float br = (base >> 16) & 255, bg2 = (base >> 8) & 255, bb = base & 255;
        for (int k = 0; k < 2; k++) {
            float a = cov[k] * 0.92f;
            br = br * (1 - a) + ((cols[k] >> 16) & 255) * a;
            bg2 = bg2 * (1 - a) + ((cols[k] >> 8) & 255) * a;
            bb = bb * (1 - a) + (cols[k] & 255) * a;
        }
        g_bg[(size_t)y * SCREEN_W + x] = 0xFF000000u | ((uint32_t)(br + 0.5f) << 16) | ((uint32_t)(bg2 + 0.5f) << 8) | (uint32_t)(bb + 0.5f);
    };
    for (int y = OUT; y < OUT + THICK; y++)
        for (int x = OUT; x < SCREEN_W - OUT; x++) { stripe_px(x, y); stripe_px(x, SCREEN_H - 1 - y); }
    for (int y = OUT + THICK; y < SCREEN_H - OUT - THICK; y++)
        for (int x = OUT; x < OUT + THICK; x++) { stripe_px(x, y); stripe_px(SCREEN_W - 1 - x, y); }
}

// ---------------------------------------------------------------- input

static uint32_t g_prev = 0;
static int g_hold = 0;
static std::deque<uint32_t> g_injected;
static std::deque<std::string> g_injected_text;

void ui_inject_buttons(uint32_t b) { g_injected.push_back(b); }
void ui_inject_text(const std::string& s) { g_injected_text.push_back(s); }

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
    // Left stick works like the d-pad
    if (d.leftStick.y < 40) b |= BTN_UP;
    if (d.leftStick.y > 215) b |= BTN_DOWN;
    return b;
#else
    return 0;
#endif
}

#ifndef __PS4__
// Host test build: UPLINK_SCRIPT drives the UI. Tokens separated by spaces:
//   U D L R X O S T (buttons: up down left right cross circle square triangle), 1 (L1), 2 (R1), P (OPTIONS)
//   W (wait one frame)  Wn (wait n frames)  @name (save screenshot name.ppm)  'text (answer next keyboard prompt)
// When the script runs out, the program exits.
static bool g_script_loaded = false;
static std::deque<std::string> g_script;
static int g_wait = 0;

static uint32_t script_next()
{
    if (!g_script_loaded) {
        g_script_loaded = true;
        const char* sc = getenv("UPLINK_SCRIPT");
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
        if (t[0] == '@') { ui_screenshot(t.substr(1) + ".ppm"); continue; }
        if (t[0] == '\'') { g_injected_text.push_back(t.substr(1)); continue; }
        if (t[0] == 'W') { g_wait = t.size() > 1 ? atoi(t.c_str() + 1) - 1 : 0; return 0; }
        switch (t[0]) {
        case 'U': return BTN_UP; case 'D': return BTN_DOWN; case 'L': return BTN_LEFT; case 'R': return BTN_RIGHT;
        case 'X': return BTN_CROSS; case 'O': return BTN_CIRCLE; case 'S': return BTN_SQUARE; case 'T': return BTN_TRIANGLE;
        case '1': return BTN_L1; case '2': return BTN_R1; case 'P': return BTN_OPTIONS;
        }
    }
    if (getenv("UPLINK_SCRIPT")) { logf("script finished"); exit(0); }
    return 0;
}

// A keyboard prompt opened: take the next 'text token from the script, if it is next in line.
static void script_next_text()
{
    if (g_injected_text.empty() && !g_script.empty() && g_script.front()[0] == '\'') {
        g_injected_text.push_back(g_script.front().substr(1));
        g_script.pop_front();
    }
}
#endif

uint32_t ui_buttons()
{
    if (!g_injected.empty()) {
        uint32_t b = g_injected.front();
        g_injected.pop_front();
        return b;
    }
#ifndef __PS4__
    return script_next();
#endif
    uint32_t cur = read_raw();
    uint32_t pressed = cur & ~g_prev;
    const uint32_t rep = BTN_UP | BTN_DOWN | BTN_LEFT | BTN_RIGHT;
    if (cur & rep & g_prev) {
        // Auto-repeat after ~0.4 s, then every 2 frames
        if (++g_hold > 12 && (g_hold % 2) == 0) pressed |= cur & rep;
    } else g_hold = 0;
    g_prev = cur;
    return pressed;
}

// ---------------------------------------------------------------- frame

#ifndef __PS4__
static double g_frame_t0 = 0;   // UPLINK_PROFILE=1 prints how long drawing a frame takes (without the 33 ms nap)
#endif

void ui_begin_frame()
{
#ifndef __PS4__
    g_frame_t0 = ui_time();
#endif
    for (int y = 0; y < SCREEN_H; y++) memcpy(g_px + (size_t)y * g_pitch, g_bg.data() + (size_t)y * SCREEN_W, SCREEN_W * 4);
}

void ui_end_frame()
{
#ifdef __PS4__
    SDL_UpdateWindowSurface(g_win);
#else
    if (getenv("UPLINK_PROFILE")) {
        static double sum = 0, worst = 0;
        static int n = 0;
        double dt = (ui_time() - g_frame_t0) * 1000.0;
        sum += dt; if (dt > worst) worst = dt;
        if (++n == 60) { logf("frame draw: avg %.2f ms, worst %.2f ms", sum / n, worst); sum = worst = 0; n = 0; }
    }
#endif
    // ~30 fps is plenty for menus and keeps the CPU free for transfers and the music
    usleep(33000);
}

bool ui_load_fonts(const std::string& font_dir, std::string& err)
{
    if (g_font[F_SERIF].ok) return true;
    static const char* files[F_FACES] = {"SourceSerifPro-Regular.ttf", "SourceSerifPro-Semibold.ttf", "SourceSerifPro-It.ttf",
                                         "Jost-Medium.ttf", "IBMPlexMono-Regular.ttf", "IBMPlexMono-SemiBold.ttf"};
    for (int i = 0; i < F_FACES; i++) {
        if (!load_font(g_font[i], path_join(font_dir, files[i])) && (i == F_SERIF || i == F_MONO)) {
            err = "Font missing: " + path_join(font_dir, files[i]);
            return false;
        }
    }
    return true;
}

bool ui_init(const std::string& font_dir, std::string& err)
{
    if (!ui_load_fonts(font_dir, err)) return false;
#ifdef __PS4__
    if (SDL_Init(SDL_INIT_VIDEO) != 0) { err = std::string("SDL_Init: ") + SDL_GetError(); return false; }
    g_win = SDL_CreateWindow("uplink", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, SCREEN_W, SCREEN_H, 0);
    if (!g_win) { err = std::string("SDL_CreateWindow: ") + SDL_GetError(); return false; }
    g_surf = SDL_GetWindowSurface(g_win);
    if (!g_surf) { err = std::string("SDL_GetWindowSurface: ") + SDL_GetError(); return false; }
    g_px = (uint32_t*)g_surf->pixels;
    g_pitch = g_surf->pitch / 4;
    scePadInit();
    g_pad = scePadOpen(platform_initial_user(), 0, 0, NULL);
    if (g_pad < 0) logf("scePadOpen failed: 0x%08x", g_pad);
#else
    g_host_fb.assign((size_t)SCREEN_W * SCREEN_H, C_PAPER);
    g_px = g_host_fb.data();
    g_pitch = SCREEN_W;
#endif
    build_background();
    return true;
}

void ui_shutdown()
{
#ifdef __PS4__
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

// ---------------------------------------------------------------- on-screen keyboard

#ifdef __PS4__
static std::vector<uint16_t> to_utf16(const std::string& s)
{
    std::vector<uint16_t> o;
    for (size_t i = 0; i < s.size();) {
        uint32_t cp = next_cp(s, i);
        if (cp >= 0x10000) { cp -= 0x10000; o.push_back((uint16_t)(0xD800 + (cp >> 10))); o.push_back((uint16_t)(0xDC00 + (cp & 0x3FF))); }
        else o.push_back((uint16_t)cp);
    }
    o.push_back(0);
    return o;
}

static std::string from_utf16(const uint16_t* s)
{
    std::string o;
    for (; *s; s++) {
        uint32_t cp = *s;
        if (cp >= 0xD800 && cp < 0xDC00 && s[1] >= 0xDC00 && s[1] < 0xE000) { cp = 0x10000 + ((cp - 0xD800) << 10) + (s[1] - 0xDC00); s++; }
        if (cp < 0x80) o += (char)cp;
        else if (cp < 0x800) { o += (char)(0xC0 | (cp >> 6)); o += (char)(0x80 | (cp & 0x3F)); }
        else if (cp < 0x10000) { o += (char)(0xE0 | (cp >> 12)); o += (char)(0x80 | ((cp >> 6) & 0x3F)); o += (char)(0x80 | (cp & 0x3F)); }
        else { o += (char)(0xF0 | (cp >> 18)); o += (char)(0x80 | ((cp >> 12) & 0x3F)); o += (char)(0x80 | ((cp >> 6) & 0x3F)); o += (char)(0x80 | (cp & 0x3F)); }
    }
    return o;
}
#endif

bool ui_text_input(const std::string& title, std::string& value, bool password, bool numeric, bool any_language)
{
#ifdef __PS4__
    const int MAXLEN = 255;
    // The PS4 IME works in UTF-16; wchar_t in this toolchain is 32-bit, so use uint16_t buffers.
    static uint16_t buf[MAXLEN + 1];
    std::vector<uint16_t> init = to_utf16(value);
    memset(buf, 0, sizeof(buf));
    for (size_t i = 0; i < init.size() && i < (size_t)MAXLEN; i++) buf[i] = init[i];
    std::vector<uint16_t> t16 = to_utf16(title);

    OrbisImeDialogSetting p;
    memset(&p, 0, sizeof(p));
    p.userId = (uint32_t)platform_initial_user();
    p.type = numeric ? ORBIS_TYPE_NUMBER : any_language ? ORBIS_TYPE_DEFAULT : ORBIS_TYPE_BASIC_LATIN;
    p.maxTextLength = MAXLEN;
    p.inputTextBuffer = (wchar_t*)buf;
    p.title = (const wchar_t*)t16.data();
    p.posx = SCREEN_W / 2;
    p.posy = SCREEN_H / 2;
    p.horizontalAlignment = ORBIS_H_CENTER;
    p.verticalAlignment = ORBIS_V_CENTER;
    p.enterLabel = ORBIS_BUTTON_LABEL_DEFAULT;
    // Option bits (the OpenOrbis headers only expose the raw field): 0x02 no auto-capitalisation,
    // 0x04 password, 0x20 don't learn the text. Password needs the BASIC_LATIN type.
    p.option = 0x02 | 0x20 | (password && !numeric ? 0x04 : 0);
    int rc = sceImeDialogInit(&p, NULL);
    if (rc < 0) {
        logf("sceImeDialogInit failed: 0x%08x", rc);
        return false;
    }
    bool ok = false;
    for (;;) {
        OrbisDialogStatus st = sceImeDialogGetStatus();
        if (st == ORBIS_DIALOG_STATUS_STOPPED) {
            OrbisDialogResult res;
            memset(&res, 0, sizeof(res));
            sceImeDialogGetResult(&res);
            ok = res.endstatus == ORBIS_DIALOG_OK;
            break;
        }
        if (st == ORBIS_DIALOG_STATUS_NONE) break;
        ui_end_frame();   // keep presenting so the system keyboard is drawn over our screen
    }
    sceImeDialogTerm();
    g_prev = read_raw();  // don't treat the button that closed the keyboard as a new press
    if (ok) value = password ? from_utf16(buf) : trim(from_utf16(buf));
    memset(buf, 0, sizeof(buf));   // a typed password must not stay in this static buffer
    return ok;
#else
    (void)title; (void)numeric; (void)password; (void)any_language;
    script_next_text();
    if (g_injected_text.empty()) return false;
    value = g_injected_text.front();
    g_injected_text.pop_front();
    return true;
#endif
}
