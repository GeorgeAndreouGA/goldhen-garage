#include "art.h"
#include "layout.h"

#include <math.h>
#include <string.h>
#include <algorithm>

namespace {

const float PI = 3.14159265f;

inline float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
inline float smooth(float a, float b, float v) { float t = clamp01((v - a) / (b - a)); return t * t * (3 - 2 * t); }

struct Col { float r, g, b; };
inline Col col(uint32_t c) { return {(float)((c >> 16) & 255), (float)((c >> 8) & 255), (float)(c & 255)}; }
inline Col mixc(Col a, Col b, float t) { return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t}; }
inline uint32_t pack(Col c, float k = 1.0f)
{
    auto cl = [](float v) { return (uint32_t)(v < 0 ? 0 : v > 255 ? 255 : v + 0.5f); };
    return 0xFF000000u | (cl(c.r * k) << 16) | (cl(c.g * k) << 8) | cl(c.b * k);
}

// Signed distance to a rounded box (negative inside).
inline float sdbox(float px, float py, float x, float y, float w, float h, float r)
{
    float qx = fabsf(px - (x + w * 0.5f)) - (w * 0.5f - r);
    float qy = fabsf(py - (y + h * 0.5f)) - (h * 0.5f - r);
    float ox = qx > 0 ? qx : 0, oy = qy > 0 ? qy : 0;
    return sqrtf(ox * ox + oy * oy) + fminf(fmaxf(qx, qy), 0.0f) - r;
}

// ---------------------------------------------------------------- materials

// Walnut veneer: horizontal grain that wanders, with fine pores and a few darker growth lines. Lit from the top left.
void wood(int x0, int y0, int w, int h, uint32_t seed, float tone, Layer& L)
{
    Col dark = col(C_WOOD_D), mid = col(C_WOOD_M), lite = col(C_WOOD_L);
    for (int y = y0; y < y0 + h; y++) {
        for (int x = x0; x < x0 + w; x++) {
            float warp = (ui_vnoise(x / 620.f, y / 210.f, seed) - 0.5f) * 150.f + (ui_vnoise(x / 170.f, y / 70.f, seed + 1) - 0.5f) * 36.f;
            float yy = y + warp;
            float broad = ui_vnoise(x / 1100.f, yy / 46.f, seed + 2);
            float rings = ui_vnoise(x / 360.f, yy / 11.f, seed + 3);
            float streak = ui_vnoise(x / 7.f, yy / 1.25f, seed + 4);
            float fine = ui_vnoise(x / 60.f, yy / 3.1f, seed + 5);
            float t = 0.46f * broad + 0.26f * rings + 0.14f * streak + 0.14f * fine;
            t = clamp01((t - 0.2f) * 1.45f) * tone;
            Col c = t < 0.5f ? mixc(dark, mid, t * 2) : mixc(mid, lite, (t - 0.5f) * 2);
            // a darker growth line now and then
            float line = ui_vnoise(x / 900.f, yy / 5.3f, seed + 6);
            if (line > 0.82f) { float k = (line - 0.82f) / 0.18f; c = mixc(c, dark, 0.45f * k); }
            // pores: tiny dark flecks following the grain
            if (((ui_hash(x / 3, (int)(yy / 1.0f)) & 255) < 5) && streak > 0.5f) c = mixc(c, dark, 0.35f);
            float lx = (float)(x - 0) / SCREEN_W, ly = (float)(y - 0) / SCREEN_H;
            float light = 1.14f - 0.34f * (lx * 0.55f + ly * 0.75f);
            L[(size_t)y * SCREEN_W + x] = pack(c, light);
        }
    }
}

// Woven speaker cloth: two sets of threads, slubs, the odd bright thread.
void cloth(int x0, int y0, int w, int h, uint32_t seed, Layer& L)
{
    Col base = col(RGB(0x41, 0x35, 0x22)), hi = col(RGB(0x7C, 0x66, 0x3C)), lo = col(RGB(0x1E, 0x17, 0x0D));
    for (int y = y0; y < y0 + h; y++) {
        for (int x = x0; x < x0 + w; x++) {
            int ix = x / 3, iy = y / 3;
            float fx = (x % 3) / 3.0f, fy = (y % 3) / 3.0f;
            bool warp_over = ((ix + iy) & 1) != 0;
            float round = warp_over ? sinf(PI * (fx * 0.9f + 0.05f)) : sinf(PI * (fy * 0.9f + 0.05f));
            float slub = ui_vnoise(x / 2.2f, y / 38.f, seed) * 0.5f + ui_vnoise(x / 40.f, y / 2.0f, seed + 1) * 0.5f;
            Col c = mixc(lo, base, 0.25f + 0.75f * round);
            c = mixc(c, hi, (warp_over ? 0.30f : 0.12f) * round * slub * 1.4f);
            // every so often a bright metallic thread runs across
            if ((ui_hash(iy, (int)seed) % 11) == 0 && !warp_over) c = mixc(c, hi, 0.45f * round);
            float lx = (float)(x - x0) / w, ly = (float)(y - y0) / h;
            float light = 1.08f - 0.25f * (lx * 0.35f + ly * 0.65f);
            L[(size_t)y * SCREEN_W + x] = pack(c, light);
        }
    }
}

// Brushed brass in a rounded box. Highlight band near the top, bevel all round.
void brass(int x, int y, int w, int h, int r, uint32_t seed, Layer& L, float bevel = 2.5f)
{
    Col base = col(C_BRASS), hi = col(C_BRASS_H), lo = col(C_BRASS_D);
    for (int yy = std::max(0, y - 1); yy < std::min(SCREEN_H, y + h + 1); yy++) {
        for (int xx = std::max(0, x - 1); xx < std::min(SCREEN_W, x + w + 1); xx++) {
            float d = sdbox(xx + 0.5f, yy + 0.5f, (float)x, (float)y, (float)w, (float)h, (float)r);
            if (d > 0.5f) continue;
            float cov = clamp01(0.5f - d);
            float v = (float)(yy - y) / h;
            float band = smooth(0.0f, 0.22f, v) * (1 - smooth(0.22f, 0.7f, v));
            Col c = mixc(base, hi, band * 0.65f);
            c = mixc(c, lo, smooth(0.55f, 1.0f, v) * 0.55f);
            float brush = (ui_vnoise(xx / 90.f, yy / 0.9f, seed) - 0.5f) * 0.16f + (ui_vnoise(xx / 14.f, yy / 0.7f, seed + 1) - 0.5f) * 0.07f;
            float k = 1.0f + brush;
            // bevel: light on the top-left edges, dark on the bottom-right
            if (-d < bevel) {
                float nx = (sdbox(xx + 1.5f, yy + 0.5f, (float)x, (float)y, (float)w, (float)h, (float)r) - sdbox(xx - 0.5f, yy + 0.5f, (float)x, (float)y, (float)w, (float)h, (float)r));
                float ny = (sdbox(xx + 0.5f, yy + 1.5f, (float)x, (float)y, (float)w, (float)h, (float)r) - sdbox(xx + 0.5f, yy - 0.5f, (float)x, (float)y, (float)w, (float)h, (float)r));
                float facing = -(nx * 0.55f + ny * 0.83f);   // + = faces the light (top-left)
                float e = 1 - (-d) / bevel;
                k += facing * 0.75f * e;
            }
            uint32_t src = pack(c, k);
            uint32_t& dst = L[(size_t)yy * SCREEN_W + xx];
            dst = cov >= 1 ? src : ui_mix(dst, src, cov);
        }
    }
}

// A slotted screw head at some angle.
void screw(float cx, float cy, float r, float angle, Layer& L)
{
    ui_target(&L);
    ui_circle(cx + 0.8f, cy + 1.2f, r + 0.6f, ARGB(110, 20, 10, 0));
    ui_circle_grad(cx, cy, r, RGB(0xE4, 0xCB, 0x86), RGB(0x7C, 0x5C, 0x24), -0.5f, -0.6f);
    float a = angle * PI / 180.0f;
    float dx = cosf(a) * r * 0.78f, dy = sinf(a) * r * 0.78f;
    ui_line(cx - dx, cy - dy, cx + dx, cy + dy, r * 0.30f, ARGB(235, 40, 26, 8));
    ui_line(cx - dx + 0.5f, cy - dy + 0.8f, cx + dx + 0.5f, cy + dy + 0.8f, r * 0.12f, ARGB(90, 255, 235, 170));
}

// Brass stringing inlaid in the wood: a thin bright line with a dark groove beside it.
void stringing(int x, int y, int w, int h, int r, Layer& L)
{
    ui_target(&L);
    ui_rrect_outline(x - 1, y - 1, w + 2, h + 2, r, 3.4f, ARGB(190, 12, 6, 0));
    ui_rrect_outline(x, y, w, h, r, 2.0f, C_BRASS);
    ui_rrect_outline(x + 1, y + 1, w - 2, h - 2, std::max(1, r - 1), 0.8f, ARGB(150, 255, 236, 170));
}

// A window in the cabinet: brass frame with an inner shadow. Returns nothing; the caller fills the glass.
void frame(int x, int y, int w, int h, int pad, int r, uint32_t seed, Layer& L)
{
    ui_target(&L);
    ui_shadow(x - pad, y - pad, w + 2 * pad, h + 2 * pad, r + 4, 26, 12, 150);
    brass(x - pad, y - pad, w + 2 * pad, h + 2 * pad, r + 4, seed, L, 3.0f);
}

// Engraved lettering: cut into the metal, light catching the lower edge.
void engrave(Layer& L, int x, int y, const std::string& s, int size, int face, int tracking, bool centered)
{
    ui_target(&L);
    int w = ui_text_width(s, size, face, tracking);
    if (centered) x -= w / 2;
    ui_text(x, y + 1, s, size, ARGB(150, 255, 238, 180), face, 0, tracking);
    ui_text(x, y, s, size, ARGB(235, 44, 28, 8), face, 0, tracking);
}

// The glass: lit from behind, brightest along the scale, dim at the edges, with grain, dust and a hairline scratch or two.
void glass(int x, int y, int w, int h, float centre_row, uint32_t seed, Layer& L)
{
    Col ce = col(C_GLASS_C), ed = col(C_GLASS_E);
    for (int yy = y; yy < y + h; yy++) {
        float vy = (yy - y) / (float)h;
        float row = 1.0f - smooth(0.0f, 0.62f, fabsf(vy - centre_row));
        for (int xx = x; xx < x + w; xx++) {
            float vx = ((xx - x) / (float)w - 0.5f) * 2;
            float side = 1.0f - powf(fabsf(vx), 2.6f) * 0.78f;
            float t = clamp01(row * 0.78f + 0.22f) * side;
            float ripple = (ui_vnoise(xx / 230.f, yy / 60.f, seed) - 0.5f) * 0.07f;
            Col c = mixc(ed, ce, clamp01(t + ripple));
            L[(size_t)yy * SCREEN_W + xx] = pack(c);
        }
    }
    ui_target(&L);
    ui_grain(x, y, w, h, 5, seed);
    // dust and tiny pits
    for (int i = 0; i < 70; i++) {
        uint32_t hsh = ui_hash(i, (int)seed);
        float px = x + 20 + (hsh % (uint32_t)(w - 40)), py = y + 20 + ((hsh >> 11) % (uint32_t)(h - 40));
        float rr = 0.5f + ((hsh >> 22) & 3) * 0.35f;
        ui_circle(px, py, rr, ARGB(70 + (hsh & 31), 70, 45, 15));
    }
    // two hairline scratches, long and faint
    ui_line(x + w * 0.18f, y + h * 0.82f, x + w * 0.34f, y + h * 0.77f, 0.6f, ARGB(60, 255, 250, 225));
    ui_line(x + w * 0.71f, y + h * 0.12f, x + w * 0.80f, y + h * 0.16f, 0.6f, ARGB(55, 255, 250, 225));
}

// Inner shadow just inside a window, so the glass sits behind its frame.
void inner_shadow(int x, int y, int w, int h, int blur, int alpha, Layer& L)
{
    ui_target(&L);
    ui_clip(x, y, w, h);
    // draw a big shadow ring from outside inwards
    for (int i = 0; i < blur; i++) {
        float a = alpha * powf(1.0f - (float)i / blur, 2.2f);
        ui_rrect_outline(x + i, y + i, w - 2 * i, h - 2 * i, 2, 1.2f, ARGB((int)a, 30, 14, 2));
    }
    ui_unclip();
}

void paint_cabinet_base(Layer& L)
{
    wood(0, 0, SCREEN_W, SCREEN_H, 11, 1.0f, L);
    ui_target(&L);
    ui_vignette(0, 0, SCREEN_W, SCREEN_H, 0.30f, 2.2f);
    ui_grain(0, 0, SCREEN_W, SCREEN_H, 3, 5);
    stringing(26, 24, SCREEN_W - 52, SCREEN_H - 48, 18, L);
}

// Fine print and rules on the glass that never change.
void glass_print(int gx, int gy, int gw, int gh, Layer& L)
{
    ui_target(&L);
    uint32_t ink = ARGB(190, 43, 27, 14);
    ui_rrect_outline(gx + 14, gy + 14, gw - 28, gh - 28, 3, 1.4f, ink);
    ui_rrect_outline(gx + 19, gy + 19, gw - 38, gh - 38, 2, 0.7f, ARGB(120, 43, 27, 14));
    // corner ticks
    for (int i = 0; i < 4; i++) {
        float cx = (i & 1) ? gx + gw - 14 : gx + 14, cy = (i & 2) ? gy + gh - 14 : gy + 14;
        ui_circle(cx, cy, 3.4f, ink);
    }
}

} // namespace

// ---------------------------------------------------------------- the two fronts

void art_paint_tuner(Layer& L)
{
    paint_cabinet_base(L);
    ui_target(&L);

    // --- the brand plate
    ui_shadow(BRAND_X, BRAND_Y, BRAND_W, BRAND_H, 8, 18, 8, 140);
    brass(BRAND_X, BRAND_Y, BRAND_W, BRAND_H, 8, 21, L);
    engrave(L, BRAND_X + BRAND_W / 2, BRAND_Y + 8, "LONGWAVE", 54, F_BRAND, 7, true);
    engrave(L, BRAND_X + BRAND_W / 2, BRAND_Y + 66, "WIRELESS RECEIVER  \xC2\xB7  FOR THE PLAYSTATION", 12, F_LABEL, 3, true);
    screw(BRAND_X + 14, BRAND_Y + 14, 5.5f, 20, L);
    screw(BRAND_X + BRAND_W - 14, BRAND_Y + 14, 5.5f, 75, L);
    screw(BRAND_X + 14, BRAND_Y + BRAND_H - 14, 5.5f, 140, L);
    screw(BRAND_X + BRAND_W - 14, BRAND_Y + BRAND_H - 14, 5.5f, 100, L);

    // --- the eye's housing
    ui_target(&L);
    ui_shadow(EYE_X - EYE_R - 18, EYE_Y - EYE_R - 18, 2 * EYE_R + 36, 2 * EYE_R + 36, EYE_R + 18, 22, 10, 150);
    ui_circle_grad(EYE_X, EYE_Y, EYE_R + 18, RGB(0xE8, 0xCE, 0x86), RGB(0x6A, 0x4B, 0x1A), -0.6f, -0.7f);
    ui_ring(EYE_X, EYE_Y, EYE_R + 9, 2.2f, ARGB(180, 40, 26, 8));
    ui_circle(EYE_X, EYE_Y, EYE_R + 4, ARGB(255, 8, 12, 8));
    for (int i = 0; i < 4; i++) {
        float a = (45 + 90 * i) * PI / 180;
        screw(EYE_X + cosf(a) * (EYE_R + 12.5f), EYE_Y + sinf(a) * (EYE_R + 12.5f), 3.4f, 30 + 40.f * i, L);
    }
    // lettering on the wood: gilt, with a little shadow under it
    ui_text_right(EYE_X - EYE_R - 30 + 1, EYE_Y - 21, "TUNING", 15, ARGB(200, 0, 0, 0), F_LABEL, 5);
    ui_text_right(EYE_X - EYE_R - 30, EYE_Y - 22, "TUNING", 15, ARGB(235, 222, 186, 108), F_LABEL, 5);
    ui_text_right(EYE_X - EYE_R - 30 + 1, EYE_Y + 1, "INDICATOR", 15, ARGB(200, 0, 0, 0), F_LABEL, 5);
    ui_text_right(EYE_X - EYE_R - 30, EYE_Y, "INDICATOR", 15, ARGB(235, 222, 186, 108), F_LABEL, 5);

    // --- the dial: brass frame, glass, printing
    frame(GL_X, GL_Y, GL_W, GL_H, GB_PAD, 8, 31, L);
    glass(GL_X, GL_Y, GL_W, GL_H, 0.44f, 41, L);
    glass_print(GL_X, GL_Y, GL_W, GL_H, L);
    ui_target(&L);
    // the dial lamp behind the glass: a warm pool of light around the needle, which never leaves the middle
    ui_clip(GL_X, GL_Y, GL_W, GL_H);
    ui_light((float)(GL_X + GL_W / 2), (float)(GL_Y + 160), 520, 120, C_LAMP, 0.16f);
    ui_unclip();
    // rule between the scale and the name plate
    int ry = GL_Y + 296;
    ui_fill(GL_X + 60, ry, GL_W - 120, 2, ARGB(170, 43, 27, 14));
    ui_fill(GL_X + 60, ry + 6, GL_W - 120, 1, ARGB(110, 43, 27, 14));
    // the fine print along the bottom
    ui_text(GL_X + 60, GL_Y + GL_H - 44, "STATION LISTINGS: RADIO-BROWSER.INFO", 13, ARGB(150, 43, 27, 14), F_LABEL, 0, 3);
    ui_text_right(GL_X + GL_W - 60, GL_Y + GL_H - 44, "48 KC/S  \xC2\xB7  STEREO  \xC2\xB7  16 BIT", 13, ARGB(150, 43, 27, 14), F_LABEL, 3);
    inner_shadow(GL_X, GL_Y, GL_W, GL_H, 22, 120, L);
    ui_target(&L);
    // rails the needle slides on
    int rail1 = GL_Y + 58, rail2 = GL_Y + 270;
    ui_fill(GL_X + 36, rail1, GL_W - 72, 3, ARGB(200, 60, 40, 14));
    ui_fill(GL_X + 36, rail1 + 3, GL_W - 72, 1, ARGB(120, 255, 240, 190));
    ui_fill(GL_X + 36, rail2, GL_W - 72, 3, ARGB(200, 60, 40, 14));
    ui_fill(GL_X + 36, rail2 + 3, GL_W - 72, 1, ARGB(120, 255, 240, 190));

    // --- the speaker cloth with its brass beading
    ui_shadow(CL_X - 6, CL_Y - 6, CL_W + 12, CL_H + 12, 6, 24, 12, 160);
    cloth(CL_X, CL_Y, CL_W, CL_H, 51, L);
    ui_target(&L);
    inner_shadow(CL_X, CL_Y, CL_W, CL_H, 26, 170, L);
    ui_target(&L);
    ui_rrect_outline(CL_X - 7, CL_Y - 7, CL_W + 14, CL_H + 14, 5, 7.0f, C_BRASS);
    ui_rrect_outline(CL_X - 7, CL_Y - 7, CL_W + 14, CL_H + 14, 5, 2.0f, ARGB(210, 255, 236, 170));
    ui_rrect_outline(CL_X - 1, CL_Y - 1, CL_W + 2, CL_H + 2, 2, 1.6f, ARGB(200, 38, 24, 6));
    screw(CL_X - 3, CL_Y - 3, 5, 60, L); screw(CL_X + CL_W + 3, CL_Y - 3, 5, 10, L);
    screw(CL_X - 3, CL_Y + CL_H + 3, 5, 120, L); screw(CL_X + CL_W + 3, CL_Y + CL_H + 3, 5, 170, L);

    // --- the key bed
    int bed_x = KEY_X0 - 30, bed_w = KEY_N * KEY_W + (KEY_N - 1) * KEY_GAP + 60;
    int bed_y = KEY_Y - 22, bed_h = STRIP_Y + STRIP_H + 20 - bed_y;
    ui_target(&L);
    ui_shadow(bed_x, bed_y, bed_w, bed_h, 6, 22, 10, 170);
    brass(bed_x, bed_y, bed_w, bed_h, 6, 61, L);
    // inside the brass rim the bed is black bakelite
    ui_target(&L);
    ui_rrect_vgrad(bed_x + 9, bed_y + 9, bed_w - 18, bed_h - 18, 3, RGB(0x2C, 0x1E, 0x14), RGB(0x12, 0x0B, 0x06));
    ui_rrect_outline(bed_x + 9, bed_y + 9, bed_w - 18, bed_h - 18, 3, 1.4f, ARGB(190, 0, 0, 0));
    ui_fill(bed_x + 12, bed_y + 11, bed_w - 24, 1, ARGB(70, 255, 230, 180));
    for (int i = 0; i < KEY_N; i++) {
        int kx = KEY_X0 + i * (KEY_W + KEY_GAP);
        ui_target(&L);
        ui_rrect(kx - 6, KEY_Y - 8, KEY_W + 12, KEY_H + 16, 6, ARGB(255, 16, 10, 4));
        ui_rrect_outline(kx - 6, KEY_Y - 8, KEY_W + 12, KEY_H + 16, 6, 1.4f, ARGB(160, 255, 236, 170));
        ui_rrect(kx - 3, KEY_Y - 4, KEY_W + 6, KEY_H + 8, 4, ARGB(255, 6, 4, 2));
        // the label strip: a bit of paper in a brass frame
        ui_rrect(kx - 3, STRIP_Y - 3, KEY_W + 6, STRIP_H + 6, 3, ARGB(255, 60, 40, 14));
        ui_rrect(kx, STRIP_Y, KEY_W, STRIP_H, 2, RGB(0xE4, 0xD6, 0xAE));
        ui_fill(kx, STRIP_Y, KEY_W, 2, ARGB(60, 90, 60, 20));
    }
    screw(bed_x + 12, bed_y + bed_h / 2, 5.5f, 35, L);
    screw(bed_x + bed_w - 12, bed_y + bed_h / 2, 5.5f, 125, L);

    // --- knob plates: a brass disc with a printed scale
    for (int k = 0; k < 2; k++) {
        float cx = k == 0 ? KNOB_L_X : KNOB_R_X, cy = KNOB_Y;
        ui_target(&L);
        ui_shadow((int)(cx - KNOB_R - 34), (int)(cy - KNOB_R - 34), 2 * (KNOB_R + 34), 2 * (KNOB_R + 34), KNOB_R + 34, 24, 10, 170);
        ui_circle_grad(cx, cy, KNOB_R + 36, RGB(0xE9, 0xD0, 0x88), RGB(0x78, 0x58, 0x20), -0.6f, -0.7f);
        ui_circle(cx, cy, KNOB_R + 24, ARGB(255, 34, 24, 8));
        ui_circle_grad(cx, cy, KNOB_R + 22, RGB(0xC4, 0x9C, 0x4A), RGB(0x82, 0x60, 0x26), -0.4f, -0.5f);
        // scale: 11 marks over 270 degrees for the volume, 60 fine ones all round for the tuning knob
        if (k == 0) {
            for (int i = 0; i <= 10; i++) {
                float a = (135 + 27.0f * i) * PI / 180;
                float c0 = cosf(a), s0 = sinf(a);
                bool major = (i % 5) == 0;
                ui_line(cx + c0 * (KNOB_R + 8), cy + s0 * (KNOB_R + 8), cx + c0 * (KNOB_R + (major ? 20 : 15)), cy + s0 * (KNOB_R + (major ? 20 : 15)), major ? 2.2f : 1.4f, ARGB(235, 36, 22, 6));
            }
            ui_text_center((int)(cx - 62), (int)(cy + KNOB_R + 2), "0", 20, ARGB(235, 36, 22, 6), F_COND_BOLD);
            ui_text_center((int)(cx + 62), (int)(cy + KNOB_R + 2), "10", 20, ARGB(235, 36, 22, 6), F_COND_BOLD);
        } else {
            for (int i = 0; i < 60; i++) {
                float a = (6.0f * i) * PI / 180;
                float c0 = cosf(a), s0 = sinf(a);
                bool major = (i % 5) == 0;
                ui_line(cx + c0 * (KNOB_R + 10), cy + s0 * (KNOB_R + 10), cx + c0 * (KNOB_R + (major ? 21 : 16)), cy + s0 * (KNOB_R + (major ? 21 : 16)), major ? 2.0f : 1.1f, ARGB(225, 36, 22, 6));
            }
        }
        ui_ring(cx, cy, KNOB_R + 36, 1.4f, ARGB(150, 255, 238, 170));
    }
    // brass tabs under the knobs
    for (int k = 0; k < 2; k++) {
        int cx = k == 0 ? KNOB_L_X : KNOB_R_X;
        int tx = cx - 78, ty = CL_Y + CL_H - 44;
        brass(tx, ty, 156, 30, 4, 71 + k, L);
        engrave(L, cx, ty + 5, k == 0 ? "VOLUME" : "TUNING", 17, F_LABEL, 6, true);
    }

    // --- the legend plate
    ui_target(&L);
    ui_shadow(LEG_X, LEG_Y, LEG_W, LEG_H, 6, 16, 8, 150);
    brass(LEG_X, LEG_Y, LEG_W, LEG_H, 6, 81, L);
    screw(LEG_X + 11, LEG_Y + LEG_H / 2, 4.6f, 50, L);
    screw(LEG_X + LEG_W - 11, LEG_Y + LEG_H / 2, 4.6f, 155, L);
    ui_target(&L);
    ui_grain(0, 0, SCREEN_W, SCREEN_H, 2, 99);
}

void art_paint_book(Layer& L)
{
    paint_cabinet_base(L);
    ui_target(&L);
    frame(BK_GL_X, BK_GL_Y, BK_GL_W, BK_GL_H, GB_PAD, 8, 33, L);
    glass(BK_GL_X, BK_GL_Y, BK_GL_W, BK_GL_H, 0.5f, 43, L);
    glass_print(BK_GL_X, BK_GL_Y, BK_GL_W, BK_GL_H, L);
    inner_shadow(BK_GL_X, BK_GL_Y, BK_GL_W, BK_GL_H, 22, 120, L);
    ui_target(&L);
    ui_shadow(BK_LEG_X, BK_LEG_Y, BK_LEG_W, BK_LEG_H, 6, 16, 8, 150);
    brass(BK_LEG_X, BK_LEG_Y, BK_LEG_W, BK_LEG_H, 6, 82, L);
    screw(BK_LEG_X + 11, BK_LEG_Y + BK_LEG_H / 2, 4.6f, 70, L);
    screw(BK_LEG_X + BK_LEG_W - 11, BK_LEG_Y + BK_LEG_H / 2, 4.6f, 15, L);
    ui_target(&L);
    ui_grain(0, 0, SCREEN_W, SCREEN_H, 2, 99);
}

// The package icon: the set's front, small. Painted into the top-left 512 x 512 pixels of the layer.
void art_paint_icon(Layer& L)
{
    wood(0, 0, 512, 512, 17, 1.0f, L);
    ui_target(&L);
    ui_clip(0, 0, 512, 512);
    ui_vignette(0, 0, 512, 512, 0.34f, 2.0f);
    stringing(14, 14, 484, 484, 22, L);
    // the dial
    int gx = 46, gy = 56, gw = 420, gh = 206;
    frame(gx, gy, gw, gh, 12, 8, 31, L);
    glass(gx, gy, gw, gh, 0.5f, 41, L);
    ui_target(&L);
    ui_clip(0, 0, 512, 512);
    int sy = gy + 92;
    ui_fill(gx + 28, sy, gw - 56, 3, ARGB(210, 43, 27, 14));
    for (int i = 0; i <= 30; i++) {
        float x = gx + 40 + i * ((gw - 80) / 30.0f);
        bool major = (i % 5) == 0;
        ui_line(x, (float)sy + 3, x, (float)sy + (major ? 30 : 16), major ? 3.0f : 1.6f, ARGB(220, 43, 27, 14));
        if (major) ui_text_center((int)x, sy + 38, strf("%d", 80 + i * 2), 22, ARGB(220, 43, 27, 14), F_COND_BOLD);
    }
    ui_text(gx + 22, gy + 22, "LONGWAVE", 30, ARGB(225, 43, 27, 14), F_BRAND, 0, 6);
    inner_shadow(gx, gy, gw, gh, 16, 120, L);
    ui_target(&L);
    ui_clip(0, 0, 512, 512);
    ui_light(300.f, (float)sy + 40, 200.f, 80.f, C_LAMP, 0.2f);
    float nx = 314.f;
    ui_line(nx + 6, (float)gy + 12, nx + 6, (float)gy + gh - 10, 5.0f, ARGB(50, 60, 25, 0));
    ui_line(nx, (float)gy + 8, nx, (float)gy + gh - 8, 4.0f, C_NEEDLE);
    ui_line(nx - 1.0f, (float)gy + 12, nx - 1.0f, (float)gy + gh - 12, 1.2f, ARGB(150, 255, 210, 190));
    // the cloth with two knobs and three keys
    int cx = 46, cy = 296, cw = 420, ch = 166;
    ui_shadow(cx - 4, cy - 4, cw + 8, ch + 8, 6, 20, 10, 160);
    cloth(cx, cy, cw, ch, 51, L);
    ui_target(&L);
    ui_clip(0, 0, 512, 512);
    inner_shadow(cx, cy, cw, ch, 22, 170, L);
    ui_target(&L);
    ui_clip(0, 0, 512, 512);
    ui_rrect_outline(cx - 6, cy - 6, cw + 12, ch + 12, 5, 6.0f, C_BRASS);
    ui_rrect_outline(cx - 6, cy - 6, cw + 12, ch + 12, 5, 1.6f, ARGB(210, 255, 236, 170));
    for (int k = 0; k < 2; k++) {
        float kx = k == 0 ? 116.f : 396.f, ky = cy + ch / 2.0f;
        ui_shadow((int)kx - 60, (int)ky - 60, 120, 120, 60, 16, 8, 160);
        ui_circle_grad(kx, ky, 60, RGB(0xE9, 0xD0, 0x88), RGB(0x78, 0x58, 0x20), -0.6f, -0.7f);
        ui_circle(kx, ky, 53, ARGB(255, 34, 24, 8));
        ui_circle_grad(kx, ky, 51, RGB(0xC4, 0x9C, 0x4A), RGB(0x82, 0x60, 0x26), -0.4f, -0.5f);
        art_knob(kx, ky, 43.f, k == 0 ? -30.f : 70.f);
    }
    for (int i = 0; i < 3; i++) {
        int kx = 190 + i * 46;
        ui_rrect(kx - 3, cy + 34, 42, 96, 4, ARGB(255, 10, 6, 2));
        art_key(kx, cy + 40, 36, 84, i == 1 ? 1.0f : 0.0f, i == 1);
    }
    ui_unclip();
}

// ---------------------------------------------------------------- live parts

void art_eye(float cx, float cy, float r, float signal, float glow)
{
    // a dark dish, a glowing green cone seen from above, and a shadow wedge that closes as the signal grows
    ui_circle(cx, cy, r, RGB(0x04, 0x0A, 0x06));
    float lit = 0.35f + 0.65f * glow;
    ui_circle_grad(cx, cy, r - 3, ui_mix(RGB(0x10, 0x30, 0x1A), C_EYE, lit), ui_mix(RGB(0x04, 0x14, 0x0A), RGB(0x2E, 0xB0, 0x50), lit), 0.0f, 0.0f);
    // shadow wedge pointing down; width in degrees shrinks with the signal
    float wedge = 70.0f * (1.0f - clamp01(signal)) + 4.0f;
    ui_arc(cx, cy, (r - 3) * 0.5f, r - 3, 90 - wedge, 90 + wedge, RGB(0x03, 0x0B, 0x06));
    // the cathode cap in the middle
    ui_circle(cx, cy, r * 0.26f, RGB(0x0A, 0x12, 0x0C));
    ui_circle(cx - r * 0.06f, cy - r * 0.07f, r * 0.10f, ARGB(110, 190, 255, 200));
    // glass dome highlight
    ui_light(cx, cy, r * 1.5f, r * 1.5f, RGB(0x20, 0xA0, 0x44), 0.35f * lit);
    ui_arc(cx, cy, r - 6, 3.0f, 200, 290, ARGB(120, 255, 255, 255));
}

void art_knob(float cx, float cy, float r, float angle_deg)
{
    ui_circle(cx + 3.0f, cy + 7.0f, r + 2.0f, ARGB(95, 0, 0, 0));   // a cheap shadow (this is drawn every frame)
    // skirt, knurled edge
    ui_circle_grad(cx, cy, r, RGB(0x4A, 0x3A, 0x2C), RGB(0x10, 0x0A, 0x06), -0.6f, -0.7f);
    int n = 36;
    for (int i = 0; i < n; i++) {
        float a = (360.0f / n * i + angle_deg) * PI / 180;
        float c0 = cosf(a), s0 = sinf(a);
        float lit = 0.5f + 0.5f * (-(c0 * 0.55f + s0 * 0.83f));   // ridges facing the light are brighter
        ui_line(cx + c0 * (r - 9), cy + s0 * (r - 9), cx + c0 * (r - 1.5f), cy + s0 * (r - 1.5f), 2.4f, ARGB(70 + (int)(lit * 120), 90 + (int)(lit * 120), 70 + (int)(lit * 100), 50 + (int)(lit * 80)));
    }
    ui_ring(cx, cy, r - 0.8f, 1.6f, ARGB(140, 255, 235, 190));
    // the ivory cap
    float cr = r * 0.66f;
    ui_circle(cx + 1.5f, cy + 2.5f, cr + 1, ARGB(150, 0, 0, 0));
    ui_circle_grad(cx, cy, cr, RGB(0xFA, 0xF3, 0xDC), RGB(0xB4, 0xA5, 0x80), -0.55f, -0.65f);
    ui_ring(cx, cy, cr - 1.0f, 1.3f, ARGB(110, 255, 255, 255));
    // pointer
    float a = (angle_deg - 90) * PI / 180;
    ui_line(cx + cosf(a) * cr * 0.28f, cy + sinf(a) * cr * 0.28f, cx + cosf(a) * (cr - 5), cy + sinf(a) * (cr - 5), 4.0f, ARGB(240, 36, 22, 10));
    ui_circle(cx + cosf(a) * (cr - 5), cy + sinf(a) * (cr - 5), 2.6f, ARGB(240, 36, 22, 10));
    // a small concave dimple for the thumb on the other side of the cap
    ui_circle_grad(cx - cosf(a) * cr * 0.42f, cy - sinf(a) * cr * 0.42f, cr * 0.2f, RGB(0xCC, 0xBE, 0x98), RGB(0xF4, 0xEC, 0xD2), 0.4f, 0.5f);
}

void art_key(int x, int y, int w, int h, float pressed, bool lit)
{
    int dy = (int)(pressed * 12);
    // the key sinks into its well when pressed: its front edge (the lip) gets shorter
    int lip = 14 - (int)(pressed * 8);
    ui_rrect_vgrad(x, y + dy, w, h - dy, 5, lit ? RGB(0xFF, 0xF4, 0xCC) : RGB(0xF2, 0xEA, 0xD0), lit ? RGB(0xD8, 0xC2, 0x84) : RGB(0xC2, 0xB4, 0x8E));
    ui_rrect_vgrad(x + 2, y + dy + h - dy - lip, w - 4, lip - 2, 3, RGB(0xD6, 0xC8, 0xA2), RGB(0x8C, 0x7C, 0x58));
    ui_fill(x + 6, y + dy + 3, w - 12, 2, ARGB(150, 255, 255, 255));
    if (pressed < 0.5f) ui_fill(x + 5, y + dy + h - dy - lip - 2, w - 10, 1, ARGB(90, 80, 60, 30));
    if (lit) ui_light(x + w / 2.0f, y + dy + (h - dy) * 0.45f, w * 0.9f, (h - dy) * 0.7f, RGB(0xFF, 0xB0, 0x40), 0.35f);
}

void art_lamp(float cx, float cy, float r, float on)
{
    ui_circle(cx + 0.5f, cy + 1.0f, r + 2.2f, ARGB(200, 40, 24, 6));
    ui_circle(cx, cy, r + 1.4f, RGB(0x8A, 0x66, 0x28));
    ui_circle_grad(cx, cy, r, ui_mix(RGB(0x6A, 0x2C, 0x10), RGB(0xFF, 0xE0, 0x90), on), ui_mix(RGB(0x34, 0x14, 0x08), RGB(0xE0, 0x7A, 0x1C), on), -0.2f, -0.3f);
    if (on > 0.05f) ui_light(cx, cy, r * 3.4f, r * 3.4f, RGB(0xFF, 0xA8, 0x40), 0.55f * on);
    ui_arc(cx, cy, r * 0.62f, 2.0f, 200, 280, ARGB(150, 255, 255, 255));
}

void art_note(float cx, float cy, float s, uint32_t color)
{
    // a quaver: oval head, stem, flag
    ui_ellipse(cx - s * 0.22f, cy + s * 0.36f, s * 0.26f, s * 0.19f, color);
    ui_line(cx - s * 0.0f, cy + s * 0.32f, cx - s * 0.0f, cy - s * 0.55f, s * 0.085f, color);
    float flag[] = {cx, cy - s * 0.55f, cx + s * 0.18f, cy - s * 0.38f, cx + s * 0.30f, cy - s * 0.18f, cx + s * 0.20f, cy - s * 0.02f};
    ui_polyline(flag, 4, s * 0.085f, color);
}

void art_engrave(int x, int y, const std::string& s, int size, int face, int tracking, bool centered)
{
    int w = ui_text_width(s, size, face, tracking);
    if (centered) x -= w / 2;
    ui_text(x, y + 1, s, size, ARGB(150, 255, 238, 180), face, 0, tracking);
    ui_text(x, y, s, size, ARGB(235, 44, 28, 8), face, 0, tracking);
}
