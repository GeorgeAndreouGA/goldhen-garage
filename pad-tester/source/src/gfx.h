#pragma once
#include <stdint.h>
#include "font_data.h"

#define SCREEN_W 1920
#define SCREEN_H 1080

static inline uint32_t RGB(int r, int g, int b) { return 0xFF000000u | (r << 16) | (g << 8) | b; }
uint32_t mix(uint32_t a, uint32_t b, float t);

// Anti-aliased software renderer. Coordinates are floats in pixels.
struct Gfx {
    uint32_t *fb = nullptr;

    void clear(uint32_t c);
    void blit(const uint32_t *src);                 // full-screen copy
    void rect(int x, int y, int w, int h, uint32_t c, float a = 1);
    void fillCircle(float cx, float cy, float r, uint32_t c, float a = 1);
    void strokeCircle(float cx, float cy, float r, float w, uint32_t c, float a = 1);
    void arc(float cx, float cy, float r, float w, float a0, float a1, uint32_t c, float a = 1);
    void dashedCircle(float cx, float cy, float r, float w, int dashes, uint32_t c, float a = 1);
    void line(float x0, float y0, float x1, float y1, float w, uint32_t c, float a = 1);
    void fillRRect(float x, float y, float w, float h, float r, uint32_t c, float a = 1);
    void strokeRRect(float x, float y, float w, float h, float r, float lw, uint32_t c, float a = 1);

    // UTF-8 text; returns advance. tracking adds px between letters.
    int text(float x, float y, const char *s, FontId f, uint32_t c, float tracking = 0, float a = 1);
    int textf(float x, float y, FontId f, uint32_t c, const char *fmt, ...);
    int textRight(float xr, float y, const char *s, FontId f, uint32_t c, float tracking = 0);
    static int measure(const char *s, FontId f, float tracking = 0);
    static int height(FontId f) { return FONTS[f].h; }

    inline void blend(int x, int y, uint32_t c, float a) {
        if ((unsigned)x >= SCREEN_W || (unsigned)y >= SCREEN_H || a <= 0) return;
        uint32_t &d = fb[y * SCREEN_W + x];
        if (a >= 1) { d = c; return; }
        int ia = (int)(a * 256);
        int dr = (d >> 16) & 255, dg = (d >> 8) & 255, db = d & 255;
        int sr = (c >> 16) & 255, sg = (c >> 8) & 255, sb = c & 255;
        d = 0xFF000000u | ((dr + (((sr - dr) * ia) >> 8)) << 16) | ((dg + (((sg - dg) * ia) >> 8)) << 8) | (db + (((sb - db) * ia) >> 8));
    }
};

bool videoInit();
uint32_t *videoBackBuffer();
void videoFlip();
