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

static Contrib *make_contribs(int dst_n, double src0, double src_len, int src_max) {
    Contrib *c = (Contrib *)calloc(dst_n, sizeof *c);
    double scale = dst_n / src_len;
    double support = scale < 1.0 ? 1.0 / scale : 1.0;
    for (int i = 0; i < dst_n; i++) {
        double center = src0 + (i + 0.5) / scale;
        int lo = (int)floor(center - support), hi = (int)ceil(center + support);
        int n = hi - lo + 1;
        c[i].idx = (int *)malloc(n * sizeof(int));
        c[i].w = (float *)malloc(n * sizeof(float));
        double sum = 0;
        int k = 0;
        for (int j = lo; j <= hi; j++) {
            double d = fabs(j + 0.5 - center) / support;
            if (d >= 1.0) continue;
            double wt = 1.0 - d;
            int jj = j < 0 ? 0 : (j >= src_max ? src_max - 1 : j);
            c[i].idx[k] = jj; c[i].w[k] = (float)wt; sum += wt; k++;
        }
        if (k == 0) {  // degenerate: nearest
            int jj = (int)center; if (jj < 0) jj = 0; if (jj >= src_max) jj = src_max - 1;
            c[i].idx[0] = jj; c[i].w[0] = 1; k = 1; sum = 1;
        }
        for (int m = 0; m < k; m++) c[i].w[m] = (float)(c[i].w[m] / sum);
        c[i].n = k;
    }
    return c;
}

static void free_contribs(Contrib *c, int n) {
    for (int i = 0; i < n; i++) { free(c[i].idx); free(c[i].w); }
    free(c);
}

// Generic source: bytes with pixel stride ps and channel offsets.
typedef struct { const uint8_t *p; int w, h, ps, ro, go, bo; } Src;

// Resample crop (cx,cy,cw,ch) of src into dst rect (dx,dy,dw,dh), clipped to dst.
static void resample(Image *dst, int dx, int dy, int dw, int dh, const Src *s,
                     double cx, double cy, double cw, double ch) {
    if (dw <= 0 || dh <= 0) return;
    Contrib *cy_ = make_contribs(dh, cy, ch, s->h);
    Contrib *cx_ = make_contribs(dw, cx, cw, s->w);
    // horizontal range of source columns we ever touch
    int xmin = s->w, xmax = 0;
    for (int i = 0; i < dw; i++) for (int k = 0; k < cx_[i].n; k++) {
        if (cx_[i].idx[k] < xmin) xmin = cx_[i].idx[k];
        if (cx_[i].idx[k] > xmax) xmax = cx_[i].idx[k];
    }
    int span = xmax - xmin + 1;
    float *row = (float *)malloc((size_t)span * 3 * sizeof(float));
    for (int y = 0; y < dh; y++) {
        int oy = dy + y;
        if (oy < 0 || oy >= dst->h) continue;
        memset(row, 0, (size_t)span * 3 * sizeof(float));
        for (int k = 0; k < cy_[y].n; k++) {
            const uint8_t *sr = s->p + (size_t)cy_[y].idx[k] * s->w * s->ps + (size_t)xmin * s->ps;
            float wt = cy_[y].w[k];
            float *r = row;
            for (int x = 0; x < span; x++, sr += s->ps, r += 3) {
                r[0] += sr[s->ro] * wt; r[1] += sr[s->go] * wt; r[2] += sr[s->bo] * wt;
            }
        }
        uint32_t *out = dst->px + (size_t)oy * dst->w;
        for (int x = 0; x < dw; x++) {
            int ox = dx + x;
            if (ox < 0 || ox >= dst->w) continue;
            float R = 0, G = 0, B = 0;
            for (int k = 0; k < cx_[x].n; k++) {
                const float *r = row + (cx_[x].idx[k] - xmin) * 3;
                float wt = cx_[x].w[k];
                R += r[0] * wt; G += r[1] * wt; B += r[2] * wt;
            }
            int ri = (int)(R + 0.5f), gi = (int)(G + 0.5f), bi = (int)(B + 0.5f);
            if (ri > 255) ri = 255; if (gi > 255) gi = 255; if (bi > 255) bi = 255;
            if (ri < 0) ri = 0; if (gi < 0) gi = 0; if (bi < 0) bi = 0;
            out[ox] = 0xFF000000u | (ri << 16) | (gi << 8) | bi;
        }
    }
    free(row);
    free_contribs(cy_, dh);
    free_contribs(cx_, dw);
}

static void box_blur(Image *im, int r, int passes) {
    int w = im->w, h = im->h;
    uint32_t *tmp = (uint32_t *)malloc((size_t)w * h * 4);
    for (int p = 0; p < passes; p++) {
        for (int dir = 0; dir < 2; dir++) {
            int len = dir ? h : w, lines = dir ? w : h;
            for (int l = 0; l < lines; l++) {
                for (int i = 0; i < len; i++) {
                    int R = 0, G = 0, B = 0, n = 0;
                    for (int k = -r; k <= r; k++) {
                        int j = i + k; if (j < 0) j = 0; if (j >= len) j = len - 1;
                        uint32_t c = dir ? im->px[(size_t)j * w + l] : im->px[(size_t)l * w + j];
                        R += (c >> 16) & 255; G += (c >> 8) & 255; B += c & 255; n++;
                    }
                    uint32_t v = 0xFF000000u | ((R / n) << 16) | ((G / n) << 8) | (B / n);
                    if (dir) tmp[(size_t)i * w + l] = v; else tmp[(size_t)l * w + i] = v;
                }
            }
            memcpy(im->px, tmp, (size_t)w * h * 4);
        }
    }
    free(tmp);
}

static void darken(Image *im, int f /*0..256*/) {
    size_t n = (size_t)im->w * im->h;
    for (size_t i = 0; i < n; i++) {
        uint32_t p = im->px[i];
        uint32_t rb = (((p & 0xFF00FF) * f) >> 8) & 0xFF00FF;
        uint32_t g = (((p & 0x00FF00) * f) >> 8) & 0x00FF00;
        im->px[i] = 0xFF000000u | rb | g;
    }
}

static void cover_crop(int w, int h, int dw, int dh, double *cx, double *cy, double *cw, double *ch) {
    double sa = (double)w / h, da = (double)dw / dh;
    if (sa > da) { *ch = h; *cw = h * da; *cx = (w - *cw) / 2; *cy = 0; }
    else         { *cw = w; *ch = w / da; *cx = 0; *cy = (h - *ch) / 2.0; }
}

void slide_from_rgb(Image *dst, const uint8_t *rgb, int w, int h) {
    Src s = { rgb, w, h, 3, 0, 1, 2 };
    double aspect = (double)w / h;
    double cx, cy, cw, ch;
    if (aspect >= 1.25 && aspect <= 2.4) {
        cover_crop(w, h, dst->w, dst->h, &cx, &cy, &cw, &ch);
        resample(dst, 0, 0, dst->w, dst->h, &s, cx, cy, cw, ch);
        return;
    }
    // Blurred backdrop
    Image *small = image_new(96, 54);
    cover_crop(w, h, 96, 54, &cx, &cy, &cw, &ch);
    resample(small, 0, 0, 96, 54, &s, cx, cy, cw, ch);
    box_blur(small, 3, 3);
    darken(small, 150);
    Src ss = { (const uint8_t *)small->px, 96, 54, 4, 2, 1, 0 };
    resample(dst, 0, 0, dst->w, dst->h, &ss, 0, 0, 96, 54);
    image_free(small);
    // Foreground, fitted
    double sc = fmin((double)dst->w / w, (double)dst->h / h);
    int fw = (int)(w * sc + 0.5), fh = (int)(h * sc + 0.5);
    int fx = (dst->w - fw) / 2, fy = (dst->h - fh) / 2;
    // soft shadow around the foreground
    const int R = 40;
    for (int y = fy - R; y < fy + fh + R; y++) {
        if (y < 0 || y >= dst->h) continue;
        int dyv = y < fy ? fy - y : (y >= fy + fh ? y - (fy + fh - 1) : 0);
        for (int x = fx - R; x < fx + fw + R; x++) {
            if (x < 0 || x >= dst->w) continue;
            int dxv = x < fx ? fx - x : (x >= fx + fw ? x - (fx + fw - 1) : 0);
            if (!dxv && !dyv) continue;
            double d = sqrt((double)dxv * dxv + (double)dyv * dyv) / R;
            if (d >= 1) continue;
            int f = 256 - (int)(110 * (1 - d) * (1 - d));
            uint32_t p = dst->px[(size_t)y * dst->w + x];
            dst->px[(size_t)y * dst->w + x] = 0xFF000000u | ((((p & 0xFF00FF) * f) >> 8) & 0xFF00FF) | ((((p & 0xFF00) * f) >> 8) & 0xFF00);
        }
    }
    resample(dst, fx, fy, fw, fh, &s, 0, 0, w, h);
}

void slide_gradient(Image *dst, int hour) {
    // top/bottom colours for a few times of day
    static const uint32_t pal[][2] = {
        { 0x0b1026, 0x1c2b4a },  // night
        { 0x2b3a67, 0xe39b6b },  // dawn
        { 0x3a7bd5, 0xa8d8f0 },  // day
        { 0x41295a, 0xf08a5d },  // dusk
    };
    int k = (hour >= 21 || hour < 5) ? 0 : hour < 8 ? 1 : hour < 17 ? 2 : 3;
    uint32_t a = pal[k][0], b = pal[k][1];
    for (int y = 0; y < dst->h; y++) {
        int t = y * 256 / dst->h;
        int r = (((a >> 16) & 255) * (256 - t) + ((b >> 16) & 255) * t) >> 8;
        int g = (((a >> 8) & 255) * (256 - t) + ((b >> 8) & 255) * t) >> 8;
        int bl = ((a & 255) * (256 - t) + (b & 255) * t) >> 8;
        uint32_t c = 0xFF000000u | (r << 16) | (g << 8) | bl;
        for (int x = 0; x < dst->w; x++) dst->px[(size_t)y * dst->w + x] = c;
    }
}

void compose(uint32_t *out, const Image *a, const Image *b, int t, const uint16_t *rowshade) {
    int w = a->w, h = a->h;
    for (int y = 0; y < h; y++) {
        uint32_t f = rowshade ? rowshade[y] : 256;
        const uint32_t *pa = a->px + (size_t)y * w;
        uint32_t *po = out + (size_t)y * w;
        if (b && t > 0) {
            const uint32_t *pb = b->px + (size_t)y * w;
            uint32_t ta = 256 - t, tb = t;
            for (int x = 0; x < w; x++) {
                uint32_t A = pa[x], B = pb[x];
                uint32_t rb = (((A & 0xFF00FF) * ta + (B & 0xFF00FF) * tb) >> 8) & 0xFF00FF;
                uint32_t g = (((A & 0x00FF00) * ta + (B & 0x00FF00) * tb) >> 8) & 0x00FF00;
                if (f != 256) { rb = ((rb * f) >> 8) & 0xFF00FF; g = ((g * f) >> 8) & 0x00FF00; }
                po[x] = 0xFF000000u | rb | g;
            }
        } else if (f == 256) {
            memcpy(po, pa, (size_t)w * 4);
        } else {
            for (int x = 0; x < w; x++) {
                uint32_t A = pa[x];
                po[x] = 0xFF000000u | ((((A & 0xFF00FF) * f) >> 8) & 0xFF00FF) | ((((A & 0x00FF00) * f) >> 8) & 0x00FF00);
            }
        }
    }
}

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
