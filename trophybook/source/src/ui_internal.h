// Trophy Book - pieces of the UI engine shared by ui.cpp and album.cpp
#pragma once

#include <math.h>
#include <string.h>
#include <algorithm>

#include "ui.h"

extern uint32_t* g_px;
extern int g_pitch;          // in pixels
extern int g_blend;
extern bool g_grain;
extern uint8_t g_grain_tile[512 * 512];

static inline uint32_t div255(uint32_t x)
{
    x += 128;
    return (x + (x >> 8)) >> 8;
}

struct Rgb {
    uint32_t r, g, b, a;
    explicit Rgb(uint32_t c) : r((c >> 16) & 255), g((c >> 8) & 255), b(c & 255), a(c >> 24) {}
};

// Lay colour c (r,g,b) on pixel (x, y) with coverage a (0..255), in the current blend mode.
static inline void blend_px(int x, int y, const Rgb& c, uint32_t a)
{
    uint32_t& d = g_px[(size_t)y * g_pitch + x];
    if (g_blend == BL_MULTIPLY) {
        if (g_grain && a < 256) a = div255(a * g_grain_tile[(y & 511) * 512 + (x & 511)]);
        if (!a) return;
        uint32_t mr = 255 - a + div255(a * c.r), mg = 255 - a + div255(a * c.g), mb = 255 - a + div255(a * c.b);
        uint32_t r = div255(((d >> 16) & 255) * mr), g = div255(((d >> 8) & 255) * mg), b = div255((d & 255) * mb);
        d = 0xFF000000u | (r << 16) | (g << 8) | b;
        return;
    }
    if (a >= 255) { d = 0xFF000000u | (c.r << 16) | (c.g << 8) | c.b; return; }
    uint32_t ia = 255 - a;
    uint32_t r = div255(c.r * a + ((d >> 16) & 255) * ia);
    uint32_t g = div255(c.g * a + ((d >> 8) & 255) * ia);
    uint32_t b = div255(c.b * a + (d & 255) * ia);
    d = 0xFF000000u | (r << 16) | (g << 8) | b;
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
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) {
            float cov = 0.5f - dist(x + 0.5f, y + 0.5f);
            if (cov <= 0) continue;
            if (cov > 1) cov = 1;
            uint32_t a = (uint32_t)(cov * c.a + 0.5f);
            if (a) blend_px(x, y, c, a);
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

// A coverage mask that strokes are drawn into (max-combined, so overlapping strokes of one ink never darken twice),
// then laid on the page once.
struct Mask {
    int w = 0, h = 0, ox = 0, oy = 0;   // size and where its top-left sits on the screen
    std::vector<uint8_t> a;
    Mask() {}
    Mask(int x, int y, int w_, int h_) : w(w_), h(h_), ox(x), oy(y), a((size_t)w_ * h_, 0) {}
    inline void max_at(int x, int y, unsigned v)
    {
        x -= ox; y -= oy;
        if (x < 0 || y < 0 || x >= w || y >= h) return;
        uint8_t& p = a[(size_t)y * w + x];
        if (v > p) p = (uint8_t)v;
    }
    template <class F>
    void sdf(float x0, float y0, float x1, float y1, F dist)
    {
        int ya = std::max(oy, (int)floorf(y0)), yb = std::min(oy + h, (int)ceilf(y1));
        int xa = std::max(ox, (int)floorf(x0)), xb = std::min(ox + w, (int)ceilf(x1));
        for (int y = ya; y < yb; y++)
            for (int x = xa; x < xb; x++) {
                float cov = 0.5f - dist(x + 0.5f, y + 0.5f);
                if (cov > 0) max_at(x, y, (unsigned)(fminf(cov, 1.0f) * 255));
            }
    }
    void disc(float cx, float cy, float r) { sdf(cx - r - 1, cy - r - 1, cx + r + 1, cy + r + 1, [&](float px, float py) { return hypotf(px - cx, py - cy) - r; }); }
    void line(float x0, float y0, float x1, float y1, float t)
    {
        sdf(fminf(x0, x1) - t, fminf(y0, y1) - t, fmaxf(x0, x1) + t, fmaxf(y0, y1) + t, [&](float px, float py) { return seg_dist(px, py, x0, y0, x1, y1) - t * 0.5f; });
    }
    // Lay the mask on the page in `color` (alpha in the colour), multiplied by an optional per-pixel texture.
    void paint(uint32_t color, const std::function<float(int, int)>* texture = nullptr) const
    {
        Rgb c(color);
        for (int y = 0; y < h; y++) {
            int sy = oy + y;
            if (sy < 0 || sy >= SCREEN_H) continue;
            for (int x = 0; x < w; x++) {
                int sx = ox + x;
                if (sx < 0 || sx >= SCREEN_W) continue;
                unsigned v = a[(size_t)y * w + x];
                if (!v) continue;
                if (texture) { float t = (*texture)(sx, sy); v = (unsigned)(v * (t < 0 ? 0 : t > 1 ? 1 : t)); }
                v = div255(v * c.a);
                if (v) blend_px(sx, sy, c, v);
            }
        }
    }
};

int ui_face_ok(int face);
const std::string& ui_font_data(int face);
// Calls sink(x, y, coverage) for every lit pixel of a string. Returns the advance.
int ui_glyph_run(const std::string& s, int x, int y, int size, int face, int tracking, const std::function<void(int, int, unsigned)>& sink);
