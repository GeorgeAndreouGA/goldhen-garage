#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <math.h>
#include "gfx.h"
#include "platform.h"

#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "../third_party/stb_truetype.h"

Image *image_new(int w, int h) {
    Image *im = (Image *)malloc(sizeof *im);
    if (!im) return NULL;
    im->w = w; im->h = h;
    im->px = (uint32_t *)malloc((size_t)w * h * 4);
    if (!im->px) { free(im); return NULL; }
    return im;
}

void image_free(Image *im) { if (im) { free(im->px); free(im); } }

/* ---------------------------------------------------------------------- */
/* Separable triangle-filter resampler (works for up- and down-scaling)    */

typedef struct { int n; int *idx; float *w; } Contrib;

static inline void blend_px(uint32_t *d, uint32_t rgb, uint32_t a /*0..255*/) {
    if (!a) return;
    uint32_t D = *d;
    uint32_t ia = 256 - (a + (a >> 7));
    uint32_t aa = a + (a >> 7);
    uint32_t rb = (((D & 0xFF00FF) * ia + (rgb & 0xFF00FF) * aa) >> 8) & 0xFF00FF;
    uint32_t g = (((D & 0x00FF00) * ia + (rgb & 0x00FF00) * aa) >> 8) & 0x00FF00;
    *d = 0xFF000000u | rb | g;
}

void fill_rect(uint32_t *dst, int x, int y, int w, int h, uint32_t argb) {
    uint32_t a = argb >> 24;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > SCREEN_W) w = SCREEN_W - x;
    if (y + h > SCREEN_H) h = SCREEN_H - y;
    if (w <= 0 || h <= 0) return;
    if (a == 255) {
        for (int yy = y; yy < y + h; yy++) {
            uint32_t *row = &dst[(size_t)yy * SCREEN_W + x];
            for (int i = 0; i < w; i++) row[i] = argb;
        }
        return;
    }
    for (int yy = y; yy < y + h; yy++) {
        if (yy < 0 || yy >= SCREEN_H) continue;
        for (int xx = x; xx < x + w; xx++) {
            if (xx < 0 || xx >= SCREEN_W) continue;
            blend_px(&dst[(size_t)yy * SCREEN_W + xx], argb, a);
        }
    }
}

void fill_round_rect(uint32_t *dst, int x, int y, int w, int h, int r, uint32_t argb) {
    uint32_t a = argb >> 24;
    for (int yy = y; yy < y + h; yy++) {
        if (yy < 0 || yy >= SCREEN_H) continue;
        for (int xx = x; xx < x + w; xx++) {
            if (xx < 0 || xx >= SCREEN_W) continue;
            float cx = xx < x + r ? x + r - 0.5f : (xx >= x + w - r ? x + w - r - 0.5f : xx);
            float cy = yy < y + r ? y + r - 0.5f : (yy >= y + h - r ? y + h - r - 0.5f : yy);
            float dx = xx - cx, dy = yy - cy;
            float d = sqrtf(dx * dx + dy * dy);
            float cov = r + 0.5f - d;
            if (cov <= 0) continue;
            if (cov > 1) cov = 1;
            blend_px(&dst[(size_t)yy * SCREEN_W + xx], argb, (uint32_t)(a * cov));
        }
    }
}

/* ---------------------------------------------------------------------- */
/* Text                                                                    */

typedef struct {
    int cp, used;
    int w, h, xoff, yoff, adv;
    uint8_t *bmp;
    int sw, sh, sr; uint8_t *shadow;   // blurred copy, padded by sr
} Glyph;

#define GCACHE 1024
struct Font {
    stbtt_fontinfo info;
    unsigned char *data;
    float scale;
    int ascent, descent, gap;
    Glyph cache[GCACHE];
};

Font *font_load(const char *path, float px) {
    FILE *f = fopen(path, "rb");
    if (!f) { plat_log("font: cannot open %s", path); return NULL; }
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    Font *fn = (Font *)calloc(1, sizeof *fn);
    fn->data = (unsigned char *)malloc(n);
    if (fread(fn->data, 1, n, f) != (size_t)n) { fclose(f); free(fn->data); free(fn); return NULL; }
    fclose(f);
    if (!stbtt_InitFont(&fn->info, fn->data, stbtt_GetFontOffsetForIndex(fn->data, 0))) {
        free(fn->data); free(fn); return NULL;
    }
    fn->scale = stbtt_ScaleForPixelHeight(&fn->info, px);
    stbtt_GetFontVMetrics(&fn->info, &fn->ascent, &fn->descent, &fn->gap);
    return fn;
}

int font_ascent(Font *f) { return (int)(f->ascent * f->scale + 0.5f); }
int font_cap_height(Font *f) {
    int x0, y0, x1, y1;
    if (!f || !stbtt_GetCodepointBox(&f->info, '0', &x0, &y0, &x1, &y1)) return 0;
    return (int)(y1 * f->scale + 0.5f);
}
int font_line_height(Font *f) { return (int)((f->ascent - f->descent + f->gap) * f->scale + 0.5f); }

static int utf8_next(const char **s) {
    const unsigned char *p = (const unsigned char *)*s;
    int c = *p;
    if (!c) return 0;
    int n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 1;
    if (n == 1) { *s += 1; return c < 0x80 ? c : 0xFFFD; }
    int cp = c & (0x7F >> n);
    for (int i = 1; i < n; i++) {
        if ((p[i] & 0xC0) != 0x80) { *s += i; return 0xFFFD; }
        cp = (cp << 6) | (p[i] & 0x3F);
    }
    *s += n;
    return cp;
}

static Glyph *glyph(Font *f, int cp) {
    unsigned h = (unsigned)cp * 2654435761u % GCACHE;
    for (int i = 0; i < GCACHE; i++) {
        Glyph *g = &f->cache[(h + i) % GCACHE];
        if (g->used && g->cp == cp) return g;
        if (!g->used) {
            int adv, lsb;
            g->used = 1; g->cp = cp;
            stbtt_GetCodepointHMetrics(&f->info, cp, &adv, &lsb);
            g->adv = (int)(adv * f->scale + 0.5f);
            g->bmp = stbtt_GetCodepointBitmap(&f->info, f->scale, f->scale, cp, &g->w, &g->h, &g->xoff, &g->yoff);
            return g;
        }
    }
    return NULL;  // cache full; skip glyph
}

static void make_shadow(Font *f, Glyph *g) {
    if (g->shadow || !g->bmp) return;
    int r = (int)(f->scale * f->ascent / 22); if (r < 2) r = 2;
    int w = g->w + 2 * r, h = g->h + 2 * r;
    uint8_t *a = (uint8_t *)calloc((size_t)w * h, 1), *b = (uint8_t *)calloc((size_t)w * h, 1);
    for (int y = 0; y < g->h; y++) memcpy(a + (size_t)(y + r) * w + r, g->bmp + (size_t)y * g->w, g->w);
    for (int pass = 0; pass < 2; pass++) {
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
            int s = 0, n = 0;
            for (int k = -r / 2; k <= r / 2; k++) { int xx = x + k; if (xx >= 0 && xx < w) s += a[y * w + xx]; n++; }
            b[y * w + x] = (uint8_t)(s / n);
        }
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
            int s = 0, n = 0;
            for (int k = -r / 2; k <= r / 2; k++) { int yy = y + k; if (yy >= 0 && yy < h) s += b[yy * w + x]; n++; }
            a[y * w + x] = (uint8_t)(s / n);
        }
    }
    free(b);
    g->shadow = a; g->sw = w; g->sh = h; g->sr = r;
}

int text_width(Font *f, const char *s) { return text_width_t(f, s, 0); }

int text_width_t(Font *f, const char *s, int tracking) {
    if (!f) return 0;
    int w = 0, prev = 0, cp;
    while ((cp = utf8_next(&s))) {
        Glyph *g = glyph(f, cp);
        if (prev) w += (int)(stbtt_GetCodepointKernAdvance(&f->info, prev, cp) * f->scale);
        if (g) w += g->adv + tracking;
        prev = cp;
    }
    if (prev) w -= tracking;
    return w;
}

static void blit_alpha(uint32_t *dst, const uint8_t *bmp, int bw, int bh, int x0, int y0, uint32_t argb) {
    uint32_t a = argb >> 24;
    for (int y = 0; y < bh; y++) {
        int yy = y0 + y;
        if (yy < 0 || yy >= SCREEN_H) continue;
        for (int x = 0; x < bw; x++) {
            int xx = x0 + x;
            if (xx < 0 || xx >= SCREEN_W) continue;
            uint32_t c = bmp[y * bw + x];
            if (c) blend_px(&dst[(size_t)yy * SCREEN_W + xx], argb, (c * a + 127) / 255);
        }
    }
}

static void draw_text_impl(uint32_t *dst, Font *f, int x, int y, const char *s, uint32_t argb, int shadow, int tracking) {
    int base = y + font_ascent(f);
    int pen = x, prev = 0, cp;
    while ((cp = utf8_next(&s))) {
        Glyph *g = glyph(f, cp);
        if (prev) pen += (int)(stbtt_GetCodepointKernAdvance(&f->info, prev, cp) * f->scale);
        if (g && g->bmp) {
            if (shadow) {
                make_shadow(f, g);
                int off = g->sr / 2 + 1;
                blit_alpha(dst, g->shadow, g->sw, g->sh, pen + g->xoff - g->sr + off, base + g->yoff - g->sr + off, argb);
            } else {
                blit_alpha(dst, g->bmp, g->w, g->h, pen + g->xoff, base + g->yoff, argb);
            }
        }
        if (g) pen += g->adv + tracking;
        prev = cp;
    }
}

void draw_text(uint32_t *dst, Font *f, int x, int y, const char *s, uint32_t argb) {
    if (f) draw_text_impl(dst, f, x, y, s, argb, 0, 0);
}

void draw_text_shadow(uint32_t *dst, Font *f, int x, int y, const char *s, uint32_t argb) {
    if (!f) return;
    uint32_t a = argb >> 24;
    draw_text_impl(dst, f, x, y, s, ((a * 150 / 255) << 24) | 0x000000, 1, 0);
    draw_text_impl(dst, f, x, y, s, argb, 0, 0);
}

void draw_text_t(uint32_t *dst, Font *f, int x, int y, const char *s, uint32_t argb, int tracking, int shadow) {
    if (!f) return;
    if (shadow) draw_text_impl(dst, f, x, y, s, (((argb >> 24) * 140 / 255) << 24), 1, tracking);
    draw_text_impl(dst, f, x, y, s, argb, 0, tracking);
}

void fill_circle(uint32_t *dst, float cx, float cy, float r, uint32_t argb) {
    uint32_t a = argb >> 24;
    for (int y = (int)(cy - r - 1); y <= (int)(cy + r + 1); y++) {
        if (y < 0 || y >= SCREEN_H) continue;
        for (int x = (int)(cx - r - 1); x <= (int)(cx + r + 1); x++) {
            if (x < 0 || x >= SCREEN_W) continue;
            float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
            float cov = r + 0.5f - sqrtf(dx * dx + dy * dy);
            if (cov <= 0) continue;
            if (cov > 1) cov = 1;
            blend_px(&dst[(size_t)y * SCREEN_W + x], argb, (uint32_t)(a * cov));
        }
    }
}

void draw_ring(uint32_t *dst, float cx, float cy, float r, float thick, uint32_t argb) {
    uint32_t a = argb >> 24;
    for (int y = (int)(cy - r - thick); y <= (int)(cy + r + thick); y++) {
        if (y < 0 || y >= SCREEN_H) continue;
        for (int x = (int)(cx - r - thick); x <= (int)(cx + r + thick); x++) {
            if (x < 0 || x >= SCREEN_W) continue;
            float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
            float cov = thick * 0.5f + 0.5f - fabsf(sqrtf(dx * dx + dy * dy) - r);
            if (cov <= 0) continue;
            if (cov > 1) cov = 1;
            blend_px(&dst[(size_t)y * SCREEN_W + x], argb, (uint32_t)(a * cov));
        }
    }
}

void draw_line(uint32_t *dst, float x0, float y0, float x1, float y1, float thick, uint32_t argb) {
    uint32_t a = argb >> 24;
    float minx = fminf(x0, x1) - thick, maxx = fmaxf(x0, x1) + thick;
    float miny = fminf(y0, y1) - thick, maxy = fmaxf(y0, y1) + thick;
    float vx = x1 - x0, vy = y1 - y0, len2 = vx * vx + vy * vy;
    for (int y = (int)miny; y <= (int)maxy; y++) {
        if (y < 0 || y >= SCREEN_H) continue;
        for (int x = (int)minx; x <= (int)maxx; x++) {
            if (x < 0 || x >= SCREEN_W) continue;
            float px = x + 0.5f - x0, py = y + 0.5f - y0;
            float t = len2 > 0 ? (px * vx + py * vy) / len2 : 0;
            if (t < 0) t = 0; if (t > 1) t = 1;
            float dx = px - vx * t, dy = py - vy * t;
            float cov = thick * 0.5f + 0.5f - sqrtf(dx * dx + dy * dy);
            if (cov <= 0) continue;
            if (cov > 1) cov = 1;
            blend_px(&dst[(size_t)y * SCREEN_W + x], argb, (uint32_t)(a * cov));
        }
    }
}

void fill_hgrad(uint32_t *dst, int x, int y, int w, int h, uint32_t rgb, int a0, int a1) {
    for (int xx = x; xx < x + w; xx++) {
        if (xx < 0 || xx >= SCREEN_W) continue;
        float t = (float)(xx - x) / w;
        t = t * t * (3 - 2 * t);
        uint32_t a = (uint32_t)(a0 + (a1 - a0) * t);
        if (!a) continue;
        for (int yy = y; yy < y + h; yy++) {
            if (yy < 0 || yy >= SCREEN_H) continue;
            blend_px(&dst[(size_t)yy * SCREEN_W + xx], rgb, a);
        }
    }
}

void text_ellipsize(Font *f, const char *in, char *out, int out_sz, int max_w) {
    snprintf(out, out_sz, "%s", in);
    if (!f || text_width(f, out) <= max_w) return;
    int len = (int)strlen(out);
    while (len > 0) {
        len--;
        while (len > 0 && ((unsigned char)out[len] & 0xC0) == 0x80) len--;  // utf-8 boundary
        if (len + 4 >= out_sz) continue;
        memcpy(out + len, "\xE2\x80\xA6", 4);
        if (text_width(f, out) <= max_w) return;
    }
}
