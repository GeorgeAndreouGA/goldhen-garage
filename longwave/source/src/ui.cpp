#include "ui.h"
#include "platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <unistd.h>
#include <map>
#include <deque>
#include <algorithm>

#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "../third_party/stb_truetype.h"
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#include "../third_party/stb_image.h"

#ifdef __PS4__
#include <orbis/Pad.h>
#include <orbis/ImeDialog.h>
#include <orbis/UserService.h>
#include <orbis/VideoOut.h>
#include <orbis/libkernel.h>
#endif

// ---------------------------------------------------------------- framebuffer

static uint32_t* g_px = nullptr;          // where drawing goes
static const int g_pitch = SCREEN_W;      // in pixels
static Layer g_screen;                    // the frame being drawn (ordinary cached memory; copied to the display at the end)
static int g_cx0 = 0, g_cy0 = 0, g_cx1 = SCREEN_W, g_cy1 = SCREEN_H;

Layer ui_new_layer() { return Layer((size_t)SCREEN_W * SCREEN_H, 0xFF000000u); }
void ui_target(Layer* l) { g_px = l ? l->data() : g_screen.data(); }
void ui_clip(int x, int y, int w, int h)
{
    g_cx0 = std::max(0, x); g_cy0 = std::max(0, y);
    g_cx1 = std::min(SCREEN_W, x + w); g_cy1 = std::min(SCREEN_H, y + h);
}
void ui_unclip() { g_cx0 = 0; g_cy0 = 0; g_cx1 = SCREEN_W; g_cy1 = SCREEN_H; }

#ifdef __PS4__
static int g_pad = -1;
static int g_video = -1;
static OrbisKernelEqueue g_flip_queue;
static uint32_t* g_fb[2];
static int g_cur = 0, g_frame = 1;
#endif

// ---------------------------------------------------------------- fonts

struct Font {
    std::string data;
    stbtt_fontinfo info;
    bool ok = false;
    bool has_ellipsis = false;
};
static Font g_font[F_FACES];
static Font g_fallback;      // Latin, Cyrillic and Greek for the characters the set's own faces lack

struct Glyph {
    bool fb = false;      // taken from the fallback font (other scripts)
    int w = 0, h = 0, xoff = 0, yoff = 0, adv = 0, idx = 0;
    std::vector<unsigned char> bmp;
};
static std::map<uint64_t, Glyph> g_glyphs;

static int face_of(int face) { return face >= 0 && face < F_FACES && g_font[face].ok ? face : (int)F_COND; }

static const Glyph& glyph(uint32_t cp, int size, int face)
{
    face = face_of(face);
    uint64_t key = ((uint64_t)face << 40) | ((uint64_t)size << 24) | cp;
    auto it = g_glyphs.find(key);
    if (it != g_glyphs.end()) return it->second;
    Font* fp = &g_font[face];
    Glyph g;
    int idx = stbtt_FindGlyphIndex(&fp->info, (int)cp);
    // The set's faces carry a few Greek letters as signs (Delta, Omega, mu, pi), so a Greek word would be set in two typefaces:
    // all of Greek comes from the fallback.
    const bool greek = cp >= 0x370 && cp < 0x400;
    if ((idx == 0 || greek) && cp > 127 && g_fallback.ok) {
        int fi = stbtt_FindGlyphIndex(&g_fallback.info, (int)cp);
        if (fi) { fp = &g_fallback; idx = fi; g.fb = true; }
    }
    if (idx == 0 && cp > 127) idx = stbtt_FindGlyphIndex(&fp->info, '?');
    Font& f = *fp;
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
    stbtt_GetFontVMetrics(&f.info, &asc, &desc, &gap);
    g.yoff = (int)(asc * sc) + y0;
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

// Walks the glyphs of a string, calling sink(x, y, coverage) for every lit pixel. Returns the advance.
template <class Sink>
static int text_run(const std::string& s, int x, int y, int size, int face, int tracking, Sink sink)
{
    face = face_of(face);
    float sc = stbtt_ScaleForPixelHeight(&g_font[face].info, (float)size);
    int pen = x, prev = 0;
    for (size_t i = 0; i < s.size();) {
        const Glyph& g = glyph(next_cp(s, i), size, face);
        if (prev && !g.fb) pen += (int)floorf(stbtt_GetGlyphKernAdvance(&g_font[face].info, prev, g.idx) * sc + 0.5f);
        for (int gy = 0; gy < g.h; gy++)
            for (int gx = 0; gx < g.w; gx++) {
                unsigned a = g.bmp[(size_t)gy * g.w + gx];
                if (a) sink(pen + g.xoff + gx, y + g.yoff + gy, a);
            }
        pen += g.adv + tracking;
        prev = g.fb ? 0 : g.idx;
    }
    return pen - x - (s.empty() ? 0 : tracking);
}

int ui_text_width(const std::string& s, int size, int face, int tracking)
{
    face = face_of(face);
    float sc = stbtt_ScaleForPixelHeight(&g_font[face].info, (float)size);
    int w = 0, prev = 0;
    for (size_t i = 0; i < s.size();) {
        const Glyph& g = glyph(next_cp(s, i), size, face);
        if (prev && !g.fb) w += (int)floorf(stbtt_GetGlyphKernAdvance(&g_font[face].info, prev, g.idx) * sc + 0.5f);
        w += g.adv + tracking;
        prev = g.fb ? 0 : g.idx;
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
    if (x < g_cx0) { w -= g_cx0 - x; x = g_cx0; }
    if (y < g_cy0) { h -= g_cy0 - y; y = g_cy0; }
    if (x + w > g_cx1) w = g_cx1 - x;
    if (y + h > g_cy1) h = g_cy1 - y;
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
    if (x0 < g_cx0) x0 = g_cx0;
    if (y0 < g_cy0) y0 = g_cy0;
    if (x1 > g_cx1) x1 = g_cx1;
    if (y1 > g_cy1) y1 = g_cy1;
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
    Rgb c(0xFF140C06);   // warm dark brown shadow, never pure black
    int y2 = y + dy;
    int xa = std::max(g_cx0, x - blur), xb = std::min(g_cx1, x + w + blur);
    int ya = std::max(g_cy0, y2 - blur), yb = std::min(g_cy1, y2 + h + blur);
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
    std::string s = max_w > 0 ? ui_fit(s0, size, face, max_w, tracking) : s0;
    Rgb c(color);
    return text_run(s, x, y, size, face, tracking, [&](int px, int py, unsigned a) {
        if (px < g_cx0 || px >= g_cx1 || py < g_cy0 || py >= g_cy1) return;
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


// ---------------------------------------------------------------- gradients, light, texture

uint32_t ui_hash(int x, int y)
{
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

float ui_vnoise(float x, float y, uint32_t seed)
{
    int ix = (int)floorf(x), iy = (int)floorf(y);
    float tx = x - ix, ty = y - iy;
    tx = tx * tx * (3 - 2 * tx);
    ty = ty * ty * (3 - 2 * ty);
    auto h = [&](int a, int b) { return (ui_hash(a + (int)(seed * 7919u), b + (int)(seed * 104729u)) & 0xFFFF) / 65535.0f; };
    float a = h(ix, iy), b = h(ix + 1, iy), c = h(ix, iy + 1), d = h(ix + 1, iy + 1);
    return a * (1 - tx) * (1 - ty) + b * tx * (1 - ty) + c * (1 - tx) * ty + d * tx * ty;
}

uint32_t ui_mix(uint32_t a, uint32_t b, float t)
{
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    auto ch = [&](int sh) { return (uint32_t)(((a >> sh) & 255) * (1 - t) + ((b >> sh) & 255) * t + 0.5f); };
    return (ch(24) << 24) | (ch(16) << 16) | (ch(8) << 8) | ch(0);
}

void ui_fill_vgrad(int x, int y, int w, int h, uint32_t top, uint32_t bottom)
{
    for (int i = 0; i < h; i++) ui_fill(x, y + i, w, 1, ui_mix(top, bottom, h > 1 ? (float)i / (h - 1) : 0));
}

void ui_fill_hgrad(int x, int y, int w, int h, uint32_t left, uint32_t right)
{
    for (int i = 0; i < w; i++) ui_fill(x + i, y, 1, h, ui_mix(left, right, w > 1 ? (float)i / (w - 1) : 0));
}

void ui_rrect_vgrad(int x, int y, int w, int h, int r, uint32_t top, uint32_t bottom)
{
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    int x0 = std::max(x, g_cx0), x1 = std::min(x + w, g_cx1), y0 = std::max(y, g_cy0), y1 = std::min(y + h, g_cy1);
    for (int yy = y0; yy < y1; yy++) {
        Rgb c(ui_mix(top, bottom, h > 1 ? (float)(yy - y) / (h - 1) : 0));
        uint32_t* row = g_px + (size_t)yy * g_pitch;
        bool edge = yy < y + r || yy >= y + h - r;
        for (int xx = x0; xx < x1; xx++) {
            uint32_t a = c.a;
            if (edge || xx < x + r || xx >= x + w - r) {
                float d = sd_rrect(xx + 0.5f, yy + 0.5f, (float)x, (float)y, (float)w, (float)h, (float)r);
                float cov = 0.5f - d;
                if (cov <= 0) continue;
                if (cov < 1) a = (uint32_t)(a * cov + 0.5f);
            }
            put(row[xx], c.r, c.g, c.b, a);
        }
    }
}

void ui_circle_grad(float cx, float cy, float r, uint32_t inner, uint32_t outer, float hx, float hy)
{
    float fx = cx + hx * r * 0.5f, fy = cy + hy * r * 0.5f;
    int x0 = std::max(g_cx0, (int)floorf(cx - r - 1)), x1 = std::min(g_cx1, (int)ceilf(cx + r + 1));
    int y0 = std::max(g_cy0, (int)floorf(cy - r - 1)), y1 = std::min(g_cy1, (int)ceilf(cy + r + 1));
    for (int y = y0; y < y1; y++) {
        uint32_t* row = g_px + (size_t)y * g_pitch;
        for (int x = x0; x < x1; x++) {
            float px = x + 0.5f, py = y + 0.5f;
            float cov = 0.5f - (sqrtf((px - cx) * (px - cx) + (py - cy) * (py - cy)) - r);
            if (cov <= 0) continue;
            if (cov > 1) cov = 1;
            float t = sqrtf((px - fx) * (px - fx) + (py - fy) * (py - fy)) / (r * 1.5f);
            Rgb c(ui_mix(inner, outer, t));
            put(row[x], c.r, c.g, c.b, (uint32_t)(c.a * cov + 0.5f));
        }
    }
}

void ui_light(float cx, float cy, float rx, float ry, uint32_t color, float strength)
{
    int x0 = std::max(g_cx0, (int)floorf(cx - rx)), x1 = std::min(g_cx1, (int)ceilf(cx + rx));
    int y0 = std::max(g_cy0, (int)floorf(cy - ry)), y1 = std::min(g_cy1, (int)ceilf(cy + ry));
    Rgb c(color);
    for (int y = y0; y < y1; y++) {
        uint32_t* row = g_px + (size_t)y * g_pitch;
        float dy = (y + 0.5f - cy) / ry;
        for (int x = x0; x < x1; x++) {
            float dx = (x + 0.5f - cx) / rx;
            float d2 = dx * dx + dy * dy;
            if (d2 >= 1) continue;
            float f = 1 - d2;
            f = f * f * strength;   // smooth fall-off to nothing at the edge
            uint32_t p = row[x];
            uint32_t r = std::min(255u, ((p >> 16) & 255) + (uint32_t)(c.r * f + 0.5f));
            uint32_t g = std::min(255u, ((p >> 8) & 255) + (uint32_t)(c.g * f + 0.5f));
            uint32_t b = std::min(255u, (p & 255) + (uint32_t)(c.b * f + 0.5f));
            row[x] = 0xFF000000u | (r << 16) | (g << 8) | b;
        }
    }
}

void ui_shade(int x, int y, int w, int h, float factor)
{
    int x0 = std::max(g_cx0, x), x1 = std::min(g_cx1, x + w), y0 = std::max(g_cy0, y), y1 = std::min(g_cy1, y + h);
    int f = (int)(factor * 256);
    for (int yy = y0; yy < y1; yy++) {
        uint32_t* row = g_px + (size_t)yy * g_pitch;
        for (int xx = x0; xx < x1; xx++) {
            uint32_t p = row[xx];
            uint32_t r = std::min(255, (int)(((p >> 16) & 255) * f >> 8)), g = std::min(255, (int)(((p >> 8) & 255) * f >> 8)), b = std::min(255, (int)((p & 255) * f >> 8));
            row[xx] = 0xFF000000u | (r << 16) | (g << 8) | b;
        }
    }
}

void ui_vignette(int x, int y, int w, int h, float strength, float power)
{
    int x0 = std::max(g_cx0, x), x1 = std::min(g_cx1, x + w), y0 = std::max(g_cy0, y), y1 = std::min(g_cy1, y + h);
    for (int yy = y0; yy < y1; yy++) {
        uint32_t* row = g_px + (size_t)yy * g_pitch;
        float vy = ((yy + 0.5f - y) / h - 0.5f) * 2;
        for (int xx = x0; xx < x1; xx++) {
            float vx = ((xx + 0.5f - x) / w - 0.5f) * 2;
            float d = powf(fabsf(vx), power) * 0.6f + powf(fabsf(vy), power) * 0.4f;
            int f = (int)((1.0f - strength * d) * 256);
            if (f < 0) f = 0;
            uint32_t p = row[xx];
            row[xx] = 0xFF000000u | ((((p >> 16) & 255) * f >> 8) << 16) | ((((p >> 8) & 255) * f >> 8) << 8) | ((p & 255) * f >> 8);
        }
    }
}

void ui_grain(int x, int y, int w, int h, int amount, uint32_t seed)
{
    int x0 = std::max(g_cx0, x), x1 = std::min(g_cx1, x + w), y0 = std::max(g_cy0, y), y1 = std::min(g_cy1, y + h);
    for (int yy = y0; yy < y1; yy++) {
        uint32_t* row = g_px + (size_t)yy * g_pitch;
        for (int xx = x0; xx < x1; xx++) {
            int n = (int)(ui_hash(xx + (int)seed, yy) & 255) - 128;
            int d = n * amount / 128;
            uint32_t p = row[xx];
            int r = std::max(0, std::min(255, (int)((p >> 16) & 255) + d)), g = std::max(0, std::min(255, (int)((p >> 8) & 255) + d)), b = std::max(0, std::min(255, (int)(p & 255) + d));
            row[xx] = 0xFF000000u | (r << 16) | (g << 8) | b;
        }
    }
}

void ui_blit(const Layer& src, int x, int y, int w, int h)
{
    int x0 = std::max(g_cx0, x), x1 = std::min(g_cx1, x + w), y0 = std::max(g_cy0, y), y1 = std::min(g_cy1, y + h);
    if (x1 <= x0) return;
    for (int yy = y0; yy < y1; yy++) memcpy(g_px + (size_t)yy * g_pitch + x0, src.data() + (size_t)yy * SCREEN_W + x0, (size_t)(x1 - x0) * 4);
}

void ui_ellipse(float cx, float cy, float rx, float ry, uint32_t color)
{
    // distance estimate: good enough for the thin shapes used here
    sdf_fill((int)floorf(cx - rx - 1), (int)floorf(cy - ry - 1), (int)ceilf(cx + rx + 1), (int)ceilf(cy + ry + 1), color, [&](float px, float py) {
        float dx = (px - cx) / rx, dy = (py - cy) / ry;
        float k = sqrtf(dx * dx + dy * dy);
        return (k - 1.0f) * fminf(rx, ry);
    });
}

void ui_arc(float cx, float cy, float r, float t, float a0, float a1, uint32_t color)
{
    float o = r + t * 0.5f + 1;
    const float D2R = 3.14159265f / 180.0f;
    float sx = cx + cosf(a0 * D2R) * r, sy = cy + sinf(a0 * D2R) * r, ex = cx + cosf(a1 * D2R) * r, ey = cy + sinf(a1 * D2R) * r;
    sdf_fill((int)floorf(cx - o), (int)floorf(cy - o), (int)ceilf(cx + o), (int)ceilf(cy + o), color, [&](float px, float py) {
        float dx = px - cx, dy = py - cy;
        float ang = atan2f(dy, dx) / D2R;
        float lo = a0, hi = a1;
        while (ang < lo) ang += 360;
        while (ang > lo + 360) ang -= 360;
        bool inside = ang <= hi;
        float dist = fabsf(sqrtf(dx * dx + dy * dy) - r);
        if (!inside) dist = fminf(hypotf(px - sx, py - sy), hypotf(px - ex, py - ey));
        return dist - t * 0.5f;
    });
}

// ---------------------------------------------------------------- input

#ifdef __PS4__
static uint32_t g_prev = 0;
static double g_repeat_at = 0;
#endif
static uint32_t g_down = 0;
static std::deque<uint32_t> g_injected;
static float g_lx = 0, g_ly = 0, g_rx = 0, g_ry = 0;
void ui_inject_buttons(uint32_t b) { g_injected.push_back(b); }
void ui_sticks(float& lx, float& ly, float& rx, float& ry) { lx = g_lx; ly = g_ly; rx = g_rx; ry = g_ry; }
uint32_t ui_held() { return g_down; }

uint32_t ui_stick_buttons(int x, int y)
{
    int dx = x - 128, dy = y - 128;
    if (abs(dx) <= 77 && abs(dy) <= 77) return 0;
    if (abs(dx) >= abs(dy)) return dx < 0 ? BTN_LEFT : BTN_RIGHT;   // one direction only: a slanted push must not do two things
    return dy < 0 ? BTN_UP : BTN_DOWN;
}

// By the clock, not by frames: the console draws 60 a second, the desktop build 30.
uint32_t ui_auto_repeat(uint32_t cur, uint32_t prev, double now, double& repeat_at)
{
    uint32_t pressed = cur & ~prev;
    const uint32_t rep = BTN_UP | BTN_DOWN | BTN_LEFT | BTN_RIGHT;
    if (pressed & rep) repeat_at = now + 0.4;
    else if ((cur & rep) && now >= repeat_at) {
        pressed |= cur & rep;
        repeat_at = now + 0.06;
    }
    return pressed;
}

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
    if (s & ORBIS_PAD_BUTTON_TOUCH_PAD) b |= BTN_TOUCH;
    g_lx = (d.leftStick.x - 128) / 128.0f; g_ly = (d.leftStick.y - 128) / 128.0f;
    g_rx = (d.rightStick.x - 128) / 128.0f; g_ry = (d.rightStick.y - 128) / 128.0f;
    // the left stick works like the d-pad
    b |= ui_stick_buttons(d.leftStick.x, d.leftStick.y);
    return b;
#else
    return 0;
#endif
}

#ifndef __PS4__
// Host test build: LONGWAVE_SCRIPT drives the UI. Tokens separated by spaces:
//   U D L R X O S T (up down left right cross circle square triangle), 1 2 (L1 R1), 3 4 (L2 R2), P (options), Q (touchpad)
//   W (wait one frame)  Wn (wait n frames)  @name (save screenshot name.ppm)  'text (answer the next keyboard prompt)
//   !word (a command for the app, e.g. !wait-playing)
// When the script runs out, the program exits.
static bool g_script_loaded = false;
static std::deque<std::string> g_script, g_commands, g_injected_text;
static int g_wait = 0;

static uint32_t script_next()
{
    if (!g_script_loaded) {
        g_script_loaded = true;
        const char* sc = getenv("LONGWAVE_SCRIPT");
        if (!sc) return 0;
        std::string s = sc, tok;
        for (size_t i = 0; i <= s.size(); i++) {
            if (i == s.size() || s[i] == ' ') { if (!tok.empty()) g_script.push_back(tok); tok.clear(); }
            else tok += s[i];
        }
    }
    if (g_wait > 0) { g_wait--; return 0; }
    while (!g_script.empty()) {
        std::string t = g_script.front();
        g_script.pop_front();
        if (t[0] == '@') { ui_screenshot(t.substr(1) + ".ppm"); continue; }
        if (t[0] == '\'') { g_injected_text.push_back(t.substr(1)); continue; }
        if (t[0] == '!') { g_commands.push_back(t.substr(1)); continue; }
        if (t[0] == 'W') { g_wait = t.size() > 1 ? atoi(t.c_str() + 1) - 1 : 0; return 0; }
        switch (t[0]) {
        case 'U': return BTN_UP; case 'D': return BTN_DOWN; case 'L': return BTN_LEFT; case 'R': return BTN_RIGHT;
        case 'X': return BTN_CROSS; case 'O': return BTN_CIRCLE; case 'S': return BTN_SQUARE; case 'T': return BTN_TRIANGLE;
        case '1': return BTN_L1; case '2': return BTN_R1; case '3': return BTN_L2; case '4': return BTN_R2;
        case 'P': return BTN_OPTIONS; case 'Q': return BTN_TOUCH;
        }
    }
    if (getenv("LONGWAVE_SCRIPT")) { logf("script finished"); exit(0); }
    return 0;
}
bool ui_script_command(std::string& cmd)
{
    if (g_commands.empty()) return false;
    cmd = g_commands.front();
    g_commands.pop_front();
    return true;
}
#else
bool ui_script_command(std::string&) { return false; }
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
#else
    uint32_t cur = read_raw();
    g_down = cur;
    uint32_t pressed = ui_auto_repeat(cur, g_prev, now_s(), g_repeat_at);
    g_prev = cur;
    return pressed;
#endif
}

// ---------------------------------------------------------------- frame

#ifndef __PS4__
static double g_frame_t0 = 0;
#endif

void ui_begin_frame(const Layer& bg)
{
    g_px = g_screen.data();
    ui_unclip();
#ifndef __PS4__
    g_frame_t0 = now_s();
#endif
    memcpy(g_px, bg.data(), (size_t)SCREEN_W * SCREEN_H * 4);
}

void ui_end_frame()
{
    g_px = g_screen.data();
    ui_unclip();
#ifdef __PS4__
    memcpy(g_fb[g_cur], g_screen.data(), (size_t)SCREEN_W * SCREEN_H * 4);
    sceVideoOutSubmitFlip(g_video, g_cur, ORBIS_VIDEO_OUT_FLIP_VSYNC, g_frame);
    for (;;) {
        OrbisVideoOutFlipStatus st;
        sceVideoOutGetFlipStatus(g_video, &st);
        if (st.flipArg >= g_frame) break;
        OrbisKernelEvent ev;
        int count;
        if (sceKernelWaitEqueue(g_flip_queue, &ev, 1, &count, 0)) break;
    }
    g_cur ^= 1;
    g_frame++;
#else
    if (getenv("LONGWAVE_PROFILE")) {
        static double sum = 0, worst = 0;
        static int n = 0;
        double dt = (now_s() - g_frame_t0) * 1000.0;
        sum += dt; if (dt > worst) worst = dt;
        if (++n == 60) { logf("frame draw: avg %.2f ms, worst %.2f ms", sum / n, worst); sum = worst = 0; n = 0; }
    }
    if (!getenv("LONGWAVE_FAST")) usleep(33000);   // ~30 fps is plenty and keeps the CPU free for the sound
#endif
}

#ifdef __PS4__
static bool video_init(std::string& err)
{
    g_video = sceVideoOutOpen(ORBIS_VIDEO_USER_MAIN, ORBIS_VIDEO_OUT_BUS_MAIN, 0, 0);
    if (g_video < 0) { err = strf("sceVideoOutOpen failed: 0x%08x", g_video); return false; }
    sceKernelCreateEqueue(&g_flip_queue, "lw flip");
    sceVideoOutAddFlipEvent(g_flip_queue, g_video, 0);
    size_t size = (2ull * SCREEN_W * SCREEN_H * 4 + 0x1FFFFF) & ~0x1FFFFFull;
    off_t off;
    void* mem = nullptr;
    if (sceKernelAllocateDirectMemory(0, sceKernelGetDirectMemorySize(), size, 0x200000, 3, &off)) { err = "no video memory"; return false; }
    if (sceKernelMapDirectMemory(&mem, size, 0x33, 0, off, 0x200000)) { err = "cannot map video memory"; return false; }
    g_fb[0] = (uint32_t*)mem;
    g_fb[1] = (uint32_t*)mem + SCREEN_W * SCREEN_H;
    OrbisVideoOutBufferAttribute attr;
    sceVideoOutSetBufferAttribute(&attr, 0x80000000, 1, 0, SCREEN_W, SCREEN_H, SCREEN_W);
    if (sceVideoOutRegisterBuffers(g_video, 0, (void**)g_fb, 2, &attr)) { err = "cannot register the frame buffers"; return false; }
    sceVideoOutSetFlipRate(g_video, 0);
    return true;
}
#endif

bool ui_init(const std::string& font_dir, std::string& err)
{
    static const char* files[F_FACES] = {"BarlowCondensed-Medium.ttf", "BarlowCondensed-SemiBold.ttf", "BarlowCondensed-Regular.ttf",
                                         "Jost-500-Medium.ttf", "Jost-300-Light.ttf", "Limelight-Regular.ttf"};
    for (int i = 0; i < F_FACES; i++) {
        if (!load_font(g_font[i], path_join(font_dir, files[i])) && (i == F_COND)) {
            err = "Font missing: " + path_join(font_dir, files[i]);
            return false;
        }
    }
    load_font(g_fallback, path_join(font_dir, "FiraSansExtraCondensed-Medium.ttf"));
    g_screen.assign((size_t)SCREEN_W * SCREEN_H, 0xFF000000u);
    g_px = g_screen.data();
#ifdef __PS4__
    if (!video_init(err)) return false;
    scePadInit();
    g_pad = scePadOpen(platform_user(), 0, 0, nullptr);
    if (g_pad < 0) logf("scePadOpen failed: 0x%08x", g_pad);
#endif
    return true;
}

void ui_shutdown()
{
#ifdef __PS4__
    if (g_pad >= 0) scePadClose(g_pad);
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
            uint32_t p = g_screen[(size_t)y * SCREEN_W + x];
            row[x * 3] = (p >> 16) & 255; row[x * 3 + 1] = (p >> 8) & 255; row[x * 3 + 2] = p & 255;
        }
        fwrite(row.data(), 1, row.size(), f);
    }
    fclose(f);
    return true;
}

std::string ui_printable(const std::string& s, int face)
{
    face = face_of(face);
    std::string out;
    for (size_t i = 0; i < s.size();) {
        size_t start = i;
        uint32_t cp = next_cp(s, i);
        bool ok = cp < 0x80 || stbtt_FindGlyphIndex(&g_font[face].info, (int)cp) != 0 || (g_fallback.ok && stbtt_FindGlyphIndex(&g_fallback.info, (int)cp) != 0);
        if (cp >= 0x80 && cp < 0xA0) ok = false;   // control characters
        if (ok) out.append(s, start, i - start);
    }
    return out;
}

bool ui_load_picture(const std::string& path, Layer& out)
{
    std::string data;
    if (!read_text_file(path, data) || data.empty()) return false;
    int w = 0, h = 0, n = 0;
    unsigned char* px = stbi_load_from_memory((const unsigned char*)data.data(), (int)data.size(), &w, &h, &n, 3);
    if (!px) return false;
    bool ok = (w == SCREEN_W && h == SCREEN_H);
    if (ok) {
        out.assign((size_t)SCREEN_W * SCREEN_H, 0xFF000000u);
        for (size_t i = 0; i < (size_t)SCREEN_W * SCREEN_H; i++) out[i] = 0xFF000000u | ((uint32_t)px[i * 3] << 16) | ((uint32_t)px[i * 3 + 1] << 8) | px[i * 3 + 2];
    }
    stbi_image_free(px);
    return ok;
}

void ui_snapshot(Layer& out) { out = g_screen; }

void ui_blend_layer(const Layer& src, int alpha256)
{
    if (alpha256 <= 0) return;
    if (alpha256 >= 256) { memcpy(g_px, src.data(), (size_t)SCREEN_W * SCREEN_H * 4); return; }
    uint32_t* d = g_px;
    const uint32_t* s = src.data();
    int ia = 256 - alpha256;
    for (size_t i = 0, n = (size_t)SCREEN_W * SCREEN_H; i < n; i++) {
        uint32_t a = s[i], b = d[i];
        uint32_t rb = (((a & 0x00FF00FFu) * alpha256 + (b & 0x00FF00FFu) * ia) >> 8) & 0x00FF00FFu;
        uint32_t g = (((a & 0x0000FF00u) * alpha256 + (b & 0x0000FF00u) * ia) >> 8) & 0x0000FF00u;
        d[i] = 0xFF000000u | rb | g;
    }
}

std::string ui_fit(const std::string& s0, int size, int face, int max_w, int tracking)
{
    std::string s = s0;
    if (ui_text_width(s, size, face, tracking) <= max_w) return s;
    const char* dots = g_font[face_of(face)].has_ellipsis ? "\xE2\x80\xA6" : "...";
    int ell = ui_text_width(dots, size, face, tracking);
    while (!s.empty() && ui_text_width(s, size, face, tracking) + ell > max_w) {
        // a whole letter at a time: its continuation bytes first, then the byte that starts it
        while (!s.empty() && ((unsigned char)s.back() & 0xC0) == 0x80) s.pop_back();
        if (!s.empty()) s.pop_back();
    }
    while (!s.empty() && s.back() == ' ') s.pop_back();
    return s + dots;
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

bool ui_text_input(const std::string& title, std::string& value)
{
#ifdef __PS4__
    const int MAXLEN = 100;
    // The PS4 IME works in UTF-16; wchar_t in this toolchain is 32-bit, so use uint16_t buffers.
    static uint16_t buf[MAXLEN + 1];
    std::vector<uint16_t> init = to_utf16(value);
    memset(buf, 0, sizeof(buf));
    for (size_t i = 0; i < init.size() && i < (size_t)MAXLEN; i++) buf[i] = init[i];
    std::vector<uint16_t> t16 = to_utf16(title);

    OrbisImeDialogSetting p;
    memset(&p, 0, sizeof(p));
    p.userId = (uint32_t)platform_user();
    p.type = ORBIS_TYPE_DEFAULT;
    p.maxTextLength = MAXLEN;
    p.inputTextBuffer = (wchar_t*)buf;
    p.title = (const wchar_t*)t16.data();
    p.posx = SCREEN_W / 2;
    p.posy = SCREEN_H / 2;
    p.horizontalAlignment = ORBIS_H_CENTER;
    p.verticalAlignment = ORBIS_V_CENTER;
    p.enterLabel = ORBIS_BUTTON_LABEL_DEFAULT;
    p.option = 0x20;   // do not learn what is typed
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
    g_prev = read_raw();  // do not treat the button that closed the keyboard as a new press
    if (ok) value = trim(from_utf16(buf));
    return ok;
#else
    (void)title;
    if (g_injected_text.empty()) {
        if (!g_script.empty() && g_script.front()[0] == '\'') { g_injected_text.push_back(g_script.front().substr(1)); g_script.pop_front(); }
        else return false;
    }
    value = g_injected_text.front();
    g_injected_text.pop_front();
    return true;
#endif
}
