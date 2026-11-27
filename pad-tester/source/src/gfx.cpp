#include <sys/types.h>
#include "gfx.h"
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#ifndef HOST_PREVIEW
#include <orbis/libkernel.h>
#include <orbis/VideoOut.h>
#endif

static inline float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

uint32_t mix(uint32_t a, uint32_t b, float t) {
    t = clampf(t, 0, 1);
    int r = (int)(((a >> 16) & 255) * (1 - t) + ((b >> 16) & 255) * t);
    int g = (int)(((a >> 8) & 255) * (1 - t) + ((b >> 8) & 255) * t);
    int bl = (int)((a & 255) * (1 - t) + (b & 255) * t);
    return RGB(r, g, bl);
}

void Gfx::clear(uint32_t c) { for (int i = 0; i < SCREEN_W * SCREEN_H; i++) fb[i] = c; }
void Gfx::blit(const uint32_t *src) { memcpy(fb, src, SCREEN_W * SCREEN_H * 4); }

void Gfx::rect(int x, int y, int w, int h, uint32_t c, float a) {
    int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
    int x1 = x + w > SCREEN_W ? SCREEN_W : x + w, y1 = y + h > SCREEN_H ? SCREEN_H : y + h;
    for (int yy = y0; yy < y1; yy++)
        for (int xx = x0; xx < x1; xx++) blend(xx, yy, c, a);
}

// Generic SDF rasteriser over a bounding box. cov = 0.5 - distance.
template <typename F>
static void sdf(Gfx &g, float x0, float y0, float x1, float y1, uint32_t c, float a, F dist) {
    int ix0 = (int)floorf(x0) - 1, iy0 = (int)floorf(y0) - 1, ix1 = (int)ceilf(x1) + 1, iy1 = (int)ceilf(y1) + 1;
    if (ix0 < 0) ix0 = 0; if (iy0 < 0) iy0 = 0;
    if (ix1 > SCREEN_W) ix1 = SCREEN_W; if (iy1 > SCREEN_H) iy1 = SCREEN_H;
    for (int y = iy0; y < iy1; y++)
        for (int x = ix0; x < ix1; x++) {
            float d = dist(x + 0.5f, y + 0.5f);
            float cov = clampf(0.5f - d, 0, 1);
            if (cov > 0) g.blend(x, y, c, cov * a);
        }
}

void Gfx::fillCircle(float cx, float cy, float r, uint32_t c, float a) {
    sdf(*this, cx - r, cy - r, cx + r, cy + r, c, a, [=](float x, float y) { return hypotf(x - cx, y - cy) - r; });
}

void Gfx::strokeCircle(float cx, float cy, float r, float w, uint32_t c, float a) {
    float R = r + w / 2;
    sdf(*this, cx - R, cy - R, cx + R, cy + R, c, a, [=](float x, float y) { return fabsf(hypotf(x - cx, y - cy) - r) - w / 2; });
}

void Gfx::arc(float cx, float cy, float r, float w, float a0, float a1, uint32_t c, float a) {
    float R = r + w / 2;
    sdf(*this, cx - R, cy - R, cx + R, cy + R, c, a, [=](float x, float y) {
        float ang = atan2f(y - cy, x - cx);
        float t = ang; while (t < a0) t += 6.2831853f; while (t > a0 + 6.2831853f) t -= 6.2831853f;
        if (t > a1) return 9.f;
        return fabsf(hypotf(x - cx, y - cy) - r) - w / 2;
    });
}

void Gfx::dashedCircle(float cx, float cy, float r, float w, int dashes, uint32_t c, float a) {
    float step = 6.2831853f / dashes;
    for (int i = 0; i < dashes; i++) arc(cx, cy, r, w, i * step - 3.14159f, i * step - 3.14159f + step * 0.5f, c, a);
}

void Gfx::line(float x0, float y0, float x1, float y1, float w, uint32_t c, float a) {
    float h = w / 2;
    float bx0 = fminf(x0, x1) - h, by0 = fminf(y0, y1) - h, bx1 = fmaxf(x0, x1) + h, by1 = fmaxf(y0, y1) + h;
    float dx = x1 - x0, dy = y1 - y0, l2 = dx * dx + dy * dy;
    sdf(*this, bx0, by0, bx1, by1, c, a, [=](float x, float y) {
        float t = l2 > 0 ? clampf(((x - x0) * dx + (y - y0) * dy) / l2, 0, 1) : 0;
        return hypotf(x - (x0 + t * dx), y - (y0 + t * dy)) - h;
    });
}

static inline float rrectDist(float px, float py, float x, float y, float w, float h, float r) {
    float cx = x + w / 2, cy = y + h / 2;
    float qx = fabsf(px - cx) - (w / 2 - r), qy = fabsf(py - cy) - (h / 2 - r);
    float ox = fmaxf(qx, 0), oy = fmaxf(qy, 0);
    return hypotf(ox, oy) + fminf(fmaxf(qx, qy), 0) - r;
}

void Gfx::fillRRect(float x, float y, float w, float h, float r, uint32_t c, float a) {
    sdf(*this, x, y, x + w, y + h, c, a, [=](float px, float py) { return rrectDist(px, py, x, y, w, h, r); });
}

void Gfx::strokeRRect(float x, float y, float w, float h, float r, float lw, uint32_t c, float a) {
    sdf(*this, x - lw, y - lw, x + w + lw, y + h + lw, c, a, [=](float px, float py) { return fabsf(rrectDist(px, py, x, y, w, h, r)) - lw / 2; });
}

// ---------- text ----------
static int nextCodepoint(const char *&s) {
    unsigned char c = *s++;
    if (c < 0x80) return c;
    int cp, extra;
    if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; extra = 1; }
    else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; extra = 2; }
    else { cp = c & 0x07; extra = 3; }
    while (extra-- && (*s & 0xC0) == 0x80) cp = (cp << 6) | (*s++ & 0x3F);
    return cp;
}

static int glyphIndex(int cp) {
    if (cp >= 32 && cp < 127) return cp - 32;
    for (int i = 0; i < FONT_NCHARS - 95; i++) if (FONT_EXTRA[i] == cp) return 95 + i;
    return '?' - 32;
}

int Gfx::measure(const char *s, FontId f, float tracking) {
    float w = 0; int n = 0;
    while (*s) { int cp = nextCodepoint(s); w += FONTS[f].g[glyphIndex(cp)].adv + tracking; n++; }
    return (int)(w - (n ? tracking : 0));
}

int Gfx::text(float x, float y, const char *s, FontId f, uint32_t c, float tracking, float a) {
    const FontData &fd = FONTS[f];
    float startX = x;
    int iy = (int)y;
    while (*s) {
        int cp = nextCodepoint(s);
        const Glyph &g = fd.g[glyphIndex(cp)];
        int ix = (int)(x + 0.5f);
        const uint8_t *px = fd.px + g.off;
        for (int yy = 0; yy < fd.h; yy++)
            for (int xx = 0; xx < g.w; xx++) {
                int v = px[yy * g.w + xx];
                if (v) blend(ix + xx, iy + yy, c, v / 255.f * a);
            }
        x += g.adv + tracking;
    }
    return (int)(x - startX);
}

int Gfx::textf(float x, float y, FontId f, uint32_t c, const char *fmt, ...) {
    char buf[256];
    va_list ap; va_start(ap, fmt); vsnprintf(buf, sizeof buf, fmt, ap); va_end(ap);
    return text(x, y, buf, f, c);
}

int Gfx::textRight(float xr, float y, const char *s, FontId f, uint32_t c, float tracking) {
    int w = measure(s, f, tracking);
    text(xr - w, y, s, f, c, tracking);
    return w;
}

#ifndef HOST_PREVIEW
// ---------- video out ----------
static int g_video = -1;
static OrbisKernelEqueue g_flipQueue;
static uint32_t *g_buffers[2];
static int g_cur = 0;
static int64_t g_flipArg = 0;

bool videoInit() {
    g_video = sceVideoOutOpen(ORBIS_VIDEO_USER_MAIN, ORBIS_VIDEO_OUT_BUS_MAIN, 0, 0);
    if (g_video < 0) return false;
    if (sceKernelCreateEqueue(&g_flipQueue, "padtester flip") < 0) return false;
    sceVideoOutAddFlipEvent(g_flipQueue, g_video, 0);

    const size_t fbSize = SCREEN_W * SCREEN_H * 4;
    const size_t align = 0x200000;
    size_t total = (fbSize * 2 + align - 1) / align * align;
    off_t phys = 0;
    void *mem = nullptr;
    if (sceKernelAllocateDirectMemory(0, sceKernelGetDirectMemorySize(), total, align, 3, &phys) < 0) return false;
    if (sceKernelMapDirectMemory(&mem, total, 0x33, 0, phys, align) < 0) return false;
    g_buffers[0] = (uint32_t *)mem;
    g_buffers[1] = (uint32_t *)((char *)mem + fbSize);
    memset(mem, 0, fbSize * 2);

    OrbisVideoOutBufferAttribute attr;
    // 0x80000000 = A8R8G8B8 sRGB, tiling mode 1 = linear
    sceVideoOutSetBufferAttribute(&attr, 0x80000000, 1, 0, SCREEN_W, SCREEN_H, SCREEN_W);
    if (sceVideoOutRegisterBuffers(g_video, 0, (void **)g_buffers, 2, &attr) != 0) return false;
    sceVideoOutSetFlipRate(g_video, 0); // 60 Hz
    return true;
}

uint32_t *videoBackBuffer() { return g_buffers[g_cur]; }

void videoFlip() {
    g_flipArg++;
    sceVideoOutSubmitFlip(g_video, g_cur, ORBIS_VIDEO_OUT_FLIP_VSYNC, g_flipArg);
    for (int i = 0; i < 4; i++) {
        OrbisVideoOutFlipStatus st;
        sceVideoOutGetFlipStatus(g_video, &st);
        if (st.flipArg >= g_flipArg) break;
        OrbisKernelEvent ev; int n;
        if (sceKernelWaitEqueue(g_flipQueue, &ev, 1, &n, 0) != 0) break;
    }
    g_cur ^= 1;
}
#endif // HOST_PREVIEW
