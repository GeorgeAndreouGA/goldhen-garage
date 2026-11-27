#pragma once
#include <stdint.h>

typedef struct { int w, h; uint32_t *px; } Image;   // 0xAARRGGBB
typedef struct Font Font;

Image *image_new(int w, int h);
void   image_free(Image *im);

void   fill_rect(uint32_t *dst, int x, int y, int w, int h, uint32_t argb);   // alpha-blended
void   fill_round_rect(uint32_t *dst, int x, int y, int w, int h, int r, uint32_t argb);
void   fill_circle(uint32_t *dst, float cx, float cy, float r, uint32_t argb);
void   draw_line(uint32_t *dst, float x0, float y0, float x1, float y1, float thick, uint32_t argb);
void   draw_ring(uint32_t *dst, float cx, float cy, float r, float thick, uint32_t argb);
void   fill_hgrad(uint32_t *dst, int x, int y, int w, int h, uint32_t rgb, int a0, int a1);

Font  *font_load(const char *path, float px_height);
int    text_width(Font *f, const char *utf8);
int    font_ascent(Font *f);
int    font_line_height(Font *f);
int    font_cap_height(Font *f);
void   draw_text(uint32_t *dst, Font *f, int x, int y, const char *utf8, uint32_t argb);
void   draw_text_shadow(uint32_t *dst, Font *f, int x, int y, const char *utf8, uint32_t argb);
int    text_width_t(Font *f, const char *utf8, int tracking);
void   draw_text_t(uint32_t *dst, Font *f, int x, int y, const char *utf8, uint32_t argb, int tracking, int shadow);
void   text_ellipsize(Font *f, const char *in, char *out, int out_sz, int max_w);
