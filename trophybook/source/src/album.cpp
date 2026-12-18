#include "album.h"
#include "app.h"
#include "timeutil.h"
#include "ui_internal.h"

#include "../third_party/qrcodegen.hpp"

#include <math.h>
#include <string.h>
#include <algorithm>

static const float PI_F = 3.14159265f;

uint32_t alpha_of(uint32_t c, int a) { return (c & 0x00FFFFFFu) | ((uint32_t)std::max(0, std::min(255, a)) << 24); }

uint32_t mix_color(uint32_t a, uint32_t b, float t)
{
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    auto ch = [&](int sh) { float x = ((a >> sh) & 255) * (1 - t) + ((b >> sh) & 255) * t; return (uint32_t)(x + 0.5f); };
    return (ch(24) << 24) | (ch(16) << 16) | (ch(8) << 8) | ch(0);
}

static inline float hash01(int x, int y, uint32_t seed) { return (ui_hash((uint32_t)x, (uint32_t)y, seed) & 0xFFFFFF) / 16777215.0f; }
static inline float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
static inline uint32_t rgb(float r, float g, float b)
{
    auto c = [](float v) { return (uint32_t)(v < 0 ? 0 : v > 255 ? 255 : v + 0.5f); };
    return 0xFF000000u | (c(r) << 16) | (c(g) << 8) | c(b);
}

uint32_t grade_color(int grade)
{
    switch (grade) {
    case G_PLATINUM: return 0xFFBFD3F2u;
    case G_GOLD: return 0xFFE2B547u;
    case G_SILVER: return 0xFFBCC3CCu;
    default: return 0xFFC07A3Fu;
    }
}

uint32_t grade_ink(int grade)
{
    switch (grade) {
    case G_PLATINUM: return 0xFF2E3C8Au;
    case G_GOLD: return 0xFF7C5200u;
    case G_SILVER: return 0xFF3E4852u;
    default: return 0xFF6E2F12u;
    }
}

static uint32_t grade_paper(int grade)
{
    switch (grade) {
    case G_PLATINUM: return 0xFFE9EEF6u;
    case G_GOLD: return 0xFFF6EBC6u;
    case G_SILVER: return 0xFFEBEDEEu;
    default: return 0xFFF2DFC8u;
    }
}

uint32_t rarity_color(int tier)
{
    switch (tier) {
    case 4: return 0xFFF0B84Au;   // ultra rare: gold
    case 3: return 0xFFB58CF0u;   // very rare: violet
    case 2: return 0xFF6FA8F0u;   // rare: blue
    case 1: return 0xFF7FC78Au;   // uncommon: green
    default: return 0xFFB5B1A4u;  // common: grey
    }
}

// ---------------------------------------------------------------- drawing into another buffer

namespace {
struct Target {
    uint32_t* px; int pitch;
    Target(std::vector<uint32_t>& fb) : px(g_px), pitch(g_pitch) { g_px = fb.data(); g_pitch = SCREEN_W; }
    ~Target() { g_px = px; g_pitch = pitch; }
};

uint8_t g_tile[256 * 256];
void build_tile()
{
    static bool done = false;
    if (done) return;
    done = true;
    for (int y = 0; y < 256; y++)
        for (int x = 0; x < 256; x++) g_tile[y * 256 + x] = (uint8_t)(hash01(x, y, 91) * 255);
}
inline float tile_at(int x, int y) { return g_tile[((y & 255) << 8) | (x & 255)] / 255.0f; }

// A low-frequency cloud, computed on a coarse grid and interpolated.
struct Cloud {
    int gw, gh, step;
    std::vector<float> g;
    Cloud(uint32_t seed, int step_ = 24) : gw(SCREEN_W / step_ + 3), gh(SCREEN_H / step_ + 3), step(step_), g((size_t)gw * gh)
    {
        for (int y = 0; y < gh; y++)
            for (int x = 0; x < gw; x++) g[(size_t)y * gw + x] = ui_noise(x * 0.35f, y * 0.35f, seed) * 0.6f + ui_noise(x * 0.9f, y * 0.9f, seed + 1) * 0.4f;
    }
    float at(int x, int y) const
    {
        float fx = x / (float)step, fy = y / (float)step;
        int ix = (int)fx, iy = (int)fy;
        float tx = fx - ix, ty = fy - iy;
        const float* p = &g[(size_t)iy * gw + ix];
        return (p[0] * (1 - tx) + p[1] * tx) * (1 - ty) + (p[gw] * (1 - tx) + p[gw + 1] * tx) * ty;
    }
};
}

// ---------------------------------------------------------------- the desk and the book

static void paint_desk(std::vector<uint32_t>& fb)
{
    build_tile();
    Cloud cl(7, 32);
    for (int y = 0; y < SCREEN_H; y++)
        for (int x = 0; x < SCREEN_W; x++) {
            float nx = (x - SCREEN_W * 0.5f) / (SCREEN_W * 0.5f), ny = (y - SCREEN_H * 0.45f) / (SCREEN_H * 0.55f);
            float light = 1.08f - 0.34f * (nx * nx * 0.55f + ny * ny * 0.8f);
            // felt: short fibres in every direction, a little brighter where they catch the light
            float fibre = (tile_at(x, y) - 0.5f) * 0.16f + (tile_at(x * 3 + 17, y * 2 + 5) - 0.5f) * 0.07f;
            float v = light + fibre + cl.at(x, y) * 0.05f;
            fb[(size_t)y * SCREEN_W + x] = rgb(0x25 * v * 1.06f, 0x2C * v * 1.06f, 0x33 * v * 1.08f);
        }
}

// Woven cloth in colour c on the rectangle (x0,y0)-(x1,y1) of the current target.
static void paint_cloth(int x0, int y0, int x1, int y1, uint32_t c, float shade_x = 0)
{
    Rgb col(c);
    for (int y = std::max(0, y0); y < std::min(SCREEN_H, y1); y++)
        for (int x = std::max(0, x0); x < std::min(SCREEN_W, x1); x++) {
            // bookcloth: a fine over-under weave plus slubs
            float weave = ((x + (y & 1)) & 1) ? 0.045f : -0.03f;
            weave += (((x >> 1) + ((y >> 1) & 1)) & 1) ? 0.025f : -0.02f;
            float slub = (tile_at(x * 5, y) - 0.5f) * 0.05f + (tile_at(x, y * 7 + 3) - 0.5f) * 0.05f;
            float v = 1.0f + weave + slub - shade_x * ((x - x0) / (float)std::max(1, x1 - x0));
            g_px[(size_t)y * g_pitch + x] = rgb(col.r * v, col.g * v, col.b * v);
        }
}

static void paint_cover_trim(std::vector<uint32_t>& fb, int x0, int y0, int x1, int y1)
{
    (void)fb;
    // blind-stamped gilt line near the edge
    ui_rrect_outline(x0 + 14, y0 + 14, x1 - x0 - 28, y1 - y0 - 28, 8, 2.5f, alpha_of(C_GOLD, 175));
    ui_rrect_outline(x0 + 20, y0 + 20, x1 - x0 - 40, y1 - y0 - 40, 5, 1.2f, alpha_of(C_GOLD, 110));
}

std::vector<uint32_t> album_make_spread()
{
    std::vector<uint32_t> fb((size_t)SCREEN_W * SCREEN_H);
    paint_desk(fb);
    Target tg(fb);
    build_tile();
    // the book's shadow on the felt
    ui_shadow(BOOK_X0, BOOK_Y0, BOOK_X1 - BOOK_X0, BOOK_Y1 - BOOK_Y0, 10, 46, 16, 200);
    ui_shadow(BOOK_X0 + 6, BOOK_Y0 + 4, BOOK_X1 - BOOK_X0 - 12, BOOK_Y1 - BOOK_Y0 - 8, 8, 14, 5, 150);
    // the open boards
    paint_cloth(BOOK_X0, BOOK_Y0, BOOK_X1, BOOK_Y1, C_COVER, 0.0f);
    // rounded outer corners: cut them back to the felt
    {
        std::vector<uint32_t> felt((size_t)SCREEN_W * SCREEN_H);
        // (the corners are tiny: repaint the four 10 px squares from a fresh felt)
        paint_desk(felt);
        const int R = 10;
        int cx[4] = {BOOK_X0, BOOK_X1 - 1, BOOK_X0, BOOK_X1 - 1}, cy[4] = {BOOK_Y0, BOOK_Y0, BOOK_Y1 - 1, BOOK_Y1 - 1};
        int ox[4] = {R, -R, R, -R}, oy[4] = {R, R, -R, -R};
        for (int k = 0; k < 4; k++)
            for (int j = 0; j < R; j++)
                for (int i = 0; i < R; i++) {
                    int px = cx[k] + (ox[k] > 0 ? i : -i), py = cy[k] + (oy[k] > 0 ? j : -j);
                    float d = hypotf(px - (cx[k] + ox[k]), py - (cy[k] + oy[k]));
                    if (d > R - 0.5f) {
                        float a = clamp01(d - (R - 0.5f));
                        uint32_t f = felt[(size_t)py * SCREEN_W + px], o = g_px[(size_t)py * g_pitch + px];
                        g_px[(size_t)py * g_pitch + px] = mix_color(o, f, a);
                    }
                }
    }
    // the hinge: a groove down the middle of the boards, under the pages
    ui_fill(958, BOOK_Y0, 4, BOOK_Y1 - BOOK_Y0, alpha_of(0xFF000000u, 70));
    paint_cover_trim(fb, BOOK_X0, BOOK_Y0, BOOK_X1, BOOK_Y1);

    // the page block: slivers of the pages underneath at both outer edges, then the top pages
    for (int k = 0; k < 5; k++) {
        int o = 7 - k * 1;
        uint32_t g = k % 2 ? 0xFF3A3B3Fu : 0xFF2A2B2Eu;
        ui_fill(LPAGE_X0 - o, PAGE_Y0 + 3 + k, o + 2, PAGE_Y1 - PAGE_Y0 - 6 - 2 * k, g);
        ui_fill(RPAGE_X1 - 2, PAGE_Y0 + 3 + k, o + 2, PAGE_Y1 - PAGE_Y0 - 6 - 2 * k, g);
    }
    ui_shadow(LPAGE_X0, PAGE_Y0, RPAGE_X1 - LPAGE_X0, PAGE_Y1 - PAGE_Y0, 2, 10, 3, 140);
    for (int y = PAGE_Y0; y < PAGE_Y1; y++)
        for (int x = LPAGE_X0; x < RPAGE_X1; x++) {
            if (x > LPAGE_X1 && x < RPAGE_X0) continue;   // the gutter is drawn below
            float side = x < 960 ? (960 - x) / 882.0f : (x - 960) / 882.0f;   // 0 at the spine, 1 at the outer edge
            float light = 0.78f + 0.30f * powf(side, 0.7f);
            float fibre = (tile_at(x, y) - 0.5f) * 0.10f + (tile_at(x * 2 + 3, y * 9) - 0.5f) * 0.05f;
            float top = 1.0f - 0.12f * ((y - PAGE_Y0) / (float)(PAGE_Y1 - PAGE_Y0));
            float v = (light + fibre) * top;
            g_px[(size_t)y * g_pitch + x] = rgb(0x1B * v * 1.0f, 0x1C * v * 1.0f, 0x20 * v * 1.02f);
        }
    // the fold: a dark valley with a thin lit slope on each side
    for (int x = 954; x < 966; x++) {
        float t = 1.0f - fabsf((x - 959.5f) / 6.0f);
        for (int y = PAGE_Y0; y < PAGE_Y1; y++) g_px[(size_t)y * g_pitch + x] = rgb(6 + 4 * (1 - t), 6 + 4 * (1 - t), 8 + 4 * (1 - t));
    }
    for (int x = 900; x < 954; x++) {
        float t = (x - 900) / 54.0f;   // 0 .. 1 towards the fold
        int a = (int)(150 * t * t);
        ui_fill(x, PAGE_Y0, 1, PAGE_Y1 - PAGE_Y0, alpha_of(0xFF000000u, a));
    }
    for (int x = 966; x < 1020; x++) {
        float t = 1.0f - (x - 966) / 54.0f;
        int a = (int)(150 * t * t);
        ui_fill(x, PAGE_Y0, 1, PAGE_Y1 - PAGE_Y0, alpha_of(0xFF000000u, a));
    }
    ui_fill(LPAGE_X0, PAGE_Y0, 1, PAGE_Y1 - PAGE_Y0, alpha_of(0xFF5A5C62u, 150));
    ui_fill(RPAGE_X1 - 1, PAGE_Y0, 1, PAGE_Y1 - PAGE_Y0, alpha_of(0xFF5A5C62u, 150));
    ui_fill(LPAGE_X0, PAGE_Y0, 876, 1, alpha_of(0xFF5A5C62u, 100));
    ui_fill(RPAGE_X0, PAGE_Y0, 876, 1, alpha_of(0xFF5A5C62u, 100));
    // a bookmark ribbon comes out of the fold at the foot of the book: gold satin with a swallow-tail, hanging over the cover's edge
    {
        const int ys = PAGE_Y1 - 60, ye = BOOK_Y1 + 16, notch = 15;
        for (int pass = 0; pass < 2; pass++)
            for (int y = ys; y < ye + 2; y++) {
                float w = 20.0f + (y - ys) * 0.01f;
                float x0 = 961 + (y - ys) * 0.015f - w * 0.5f + (pass == 0 ? 3 : 0);
                int yy = y + (pass == 0 ? 3 : 0);
                if (yy >= SCREEN_H) continue;
                for (int x = (int)x0; x < (int)(x0 + w); x++) {
                    float fx = (x - (x0 - (pass == 0 ? 3 : 0))) / w;
                    if (pass == 1 && y >= ye - notch * (1.0f - fabsf(2 * fx - 1)) - 1) continue;   // the notch in the tail
                    if (pass == 0) {
                        uint32_t c = g_px[(size_t)yy * g_pitch + x];
                        Rgb rc(c);
                        g_px[(size_t)yy * g_pitch + x] = rgb(rc.r * 0.55f, rc.g * 0.55f, rc.b * 0.55f);
                        continue;
                    }
                    float v = 0.80f + 0.42f * sinf(fx * PI_F) + (tile_at(x, y) - 0.5f) * 0.10f;
                    if (y < ys + 26) v *= 0.55f + 0.45f * (y - ys) / 26.0f;      // slips under the page edge: darker near the fold
                    g_px[(size_t)y * g_pitch + x] = rgb(0xD0 * v, 0xA2 * v, 0x4A * v);
                }
            }
    }
    return fb;
}

// ---------------------------------------------------------------- the foil

int ui_text_foil(int x, int y, const std::string& s, int size, int face, int tracking, int max_w)
{
    std::string t = max_w > 0 ? ui_fit(s, size, face, max_w, tracking) : s;
    ui_text(x + 1, y + 2, t, size, alpha_of(0xFF000000u, 150), face, 0, tracking);
    float top = (float)y + size * 0.14f, bot = (float)y + size * 0.86f;
    return ui_glyph_run(t, x, y, size, face, tracking, [&](int px, int py, unsigned v) {
        if (px < 0 || py < 0 || px >= SCREEN_W || py >= SCREEN_H) return;
        float f = clamp01((py - top) / (bot - top));
        uint32_t c = f < 0.45f ? mix_color(C_GOLD_HI, C_GOLD, f / 0.45f) : mix_color(C_GOLD, C_GOLD_DK, (f - 0.45f) / 0.55f);
        float sp = hash01(px / 2, py / 2, 5);
        if (sp > 0.985f) c = mix_color(c, 0xFFFFFFFFu, 0.7f);
        else c = mix_color(c, 0xFF000000u, (hash01(px, py, 6) - 0.5f) * 0.12f);
        blend_px(px, py, Rgb(c), v);
    });
}

void ui_text_foil_center(int cx, int y, const std::string& s, int size, int face, int tracking)
{
    int w = ui_text_width(s, size, face, tracking);
    ui_text_foil(cx - (w - tracking) / 2, y, s, size, face, tracking);
}

std::vector<uint32_t> album_make_cover()
{
    std::vector<uint32_t> fb((size_t)SCREEN_W * SCREEN_H);
    paint_desk(fb);
    Target tg(fb);
    const int X0 = 600, X1 = 1320, Y0 = 36, Y1 = 1004;
    ui_shadow(X0, Y0, X1 - X0, Y1 - Y0, 8, 44, 18, 210);
    ui_shadow(X0 + 4, Y0 + 3, X1 - X0 - 8, Y1 - Y0 - 6, 6, 12, 5, 150);
    paint_cloth(X0, Y0, X1, Y1, C_COVER, 0.10f);
    // the hinge groove and the rounded back of the spine
    for (int x = X0; x < X0 + 40; x++) {
        float t = (x - X0) / 40.0f;
        ui_fill(x, Y0, 1, Y1 - Y0, alpha_of(0xFF000000u, (int)(70 * (1 - t) * (1 - t))));
    }
    ui_fill(X0 + 52, Y0, 3, Y1 - Y0, alpha_of(0xFF000000u, 120));
    ui_fill(X0 + 55, Y0, 1, Y1 - Y0, alpha_of(0xFFFFFFFFu, 28));
    // rounded corners back to felt
    {
        std::vector<uint32_t> felt((size_t)SCREEN_W * SCREEN_H);
        paint_desk(felt);
        const int R = 12;
        int cx[4] = {X0, X1 - 1, X0, X1 - 1}, cy[4] = {Y0, Y0, Y1 - 1, Y1 - 1}, ox[4] = {R, -R, R, -R}, oy[4] = {R, R, -R, -R};
        for (int k = 0; k < 4; k++)
            for (int j = 0; j < R; j++)
                for (int i = 0; i < R; i++) {
                    int px = cx[k] + (ox[k] > 0 ? i : -i), py = cy[k] + (oy[k] > 0 ? j : -j);
                    float d = hypotf(px - (cx[k] + ox[k]), py - (cy[k] + oy[k]));
                    if (d > R - 0.5f) g_px[(size_t)py * g_pitch + px] = mix_color(g_px[(size_t)py * g_pitch + px], felt[(size_t)py * SCREEN_W + px], clamp01(d - (R - 0.5f)));
                }
    }
    // leather corners, stitched
    for (int k = 0; k < 4; k++) {
        bool right = k & 1, bottom = k & 2;
        float ox = right ? (float)X1 : (float)X0, oy = bottom ? (float)Y1 : (float)Y0;
        float dx = right ? -1.0f : 1.0f, dy = bottom ? -1.0f : 1.0f;
        const float L = 84;
        float tri[6] = {ox, oy + dy * L, ox, oy, ox + dx * L, oy};
        ui_poly(tri, 3, alpha_of(C_COVER_DK, 245));
        ui_dashed(ox + dx * 3, oy + dy * (L - 9), ox + dx * (L - 9), oy + dy * 3, 1.4f, 5, 4, alpha_of(C_GOLD, 120));
    }
    // gold border
    ui_rrect_outline(X0 + 64, Y0 + 30, X1 - X0 - 94, Y1 - Y0 - 60, 4, 3.0f, alpha_of(C_GOLD, 225));
    ui_rrect_outline(X0 + 74, Y0 + 40, X1 - X0 - 114, Y1 - Y0 - 80, 2, 1.4f, alpha_of(C_GOLD, 190));
    int cx = (X0 + 55 + X1) / 2;
    // the title block
    ui_text_foil_center(cx, 150, "TROPHY", 126, F_TITLE, 10);
    ui_text_foil_center(cx, 282, "BOOK", 126, F_TITLE, 26);
    float yy = 440;
    ui_line(cx - 190.0f, yy, cx - 22.0f, yy, 2.0f, alpha_of(C_GOLD, 220));
    ui_line(cx + 22.0f, yy, cx + 190.0f, yy, 2.0f, alpha_of(C_GOLD, 220));
    float dia[10] = {(float)cx, yy - 11, cx + 11.0f, yy, (float)cx, yy + 11, cx - 11.0f, yy, (float)cx, yy - 11};
    ui_poly(dia, 4, C_GOLD);
    ui_text_foil_center(cx, 476, "A STOCK BOOK", 38, F_TITLE, 9);
    ui_text_foil_center(cx, 524, "for keeping trophies", 30, F_BODY_IT, 1);
    // the foil medallion
    float mx = (float)cx, my = 716;
    for (int k = 0; k < 3; k++) ui_ring(mx, my, 108.0f - k * 9, 2.0f, alpha_of(C_GOLD, 230 - k * 40));
    {
        // a laurel of small leaves, rising on both sides of the cup
        for (int i = 0; i < 26; i++) {
            float t = i / 25.0f;
            for (int side = 0; side < 2; side++) {
                float ang = PI_F * 0.5f + (side ? 1.0f : -1.0f) * t * 2.5f;
                float rx = cosf(ang), ry = sinf(ang);
                float tx = (side ? -1.0f : 1.0f) * ry, ty = (side ? 1.0f : -1.0f) * rx;   // direction of growth (towards the top)
                float dxv = tx * 0.85f + rx * 0.45f, dyv = ty * 0.85f + ry * 0.45f;
                float n = sqrtf(dxv * dxv + dyv * dyv);
                dxv /= n; dyv /= n;
                float px = mx + rx * 97.0f, py = my + ry * 97.0f;
                float qx = -dyv, qy = dxv;
                float len = 26.0f - 6.0f * t;
                float lf[8] = {px, py, px + dxv * len * 0.45f + qx * 6, py + dyv * len * 0.45f + qy * 6, px + dxv * len, py + dyv * len, px + dxv * len * 0.45f - qx * 6, py + dyv * len * 0.45f - qy * 6};
                ui_poly(lf, 4, alpha_of(C_GOLD, 215));
            }
        }
    }
    {
        // the cup
        float cupx = mx, cupy = my - 18;
        float cup[16] = {cupx - 48, cupy - 40, cupx + 48, cupy - 40, cupx + 40, cupy + 2, cupx + 20, cupy + 26, cupx + 8, cupy + 32, cupx - 8, cupy + 32, cupx - 20, cupy + 26, cupx - 40, cupy + 2};
        ui_poly(cup, 8, alpha_of(C_GOLD, 235));
        ui_ring(cupx - 52, cupy - 14, 17, 5, alpha_of(C_GOLD, 235));
        ui_ring(cupx + 52, cupy - 14, 17, 5, alpha_of(C_GOLD, 235));
        ui_fill((int)cupx - 6, (int)cupy + 30, 12, 24, alpha_of(C_GOLD, 235));
        ui_rrect((int)cupx - 34, (int)cupy + 52, 68, 14, 3, alpha_of(C_GOLD, 235));
        ui_rrect((int)cupx - 44, (int)cupy + 64, 88, 12, 3, alpha_of(C_GOLD_DK, 235));
        ui_line(cupx - 30, cupy - 30, cupx - 22, cupy - 4, 3, alpha_of(C_GOLD_HI, 200));
        float st[20];
        for (int i = 0; i < 10; i++) {
            float a = -PI_F / 2 + i * PI_F / 5, r = i % 2 ? 10.0f : 22.0f;
            st[i * 2] = cupx + cosf(a) * r; st[i * 2 + 1] = cupy - 14 + sinf(a) * r;
        }
        ui_poly(st, 10, alpha_of(C_COVER_DK, 235));
    }
    ui_text_foil_center(cx, 900, "No. 1", 30, F_BODY_IT, 2);
    return fb;
}

// ---------------------------------------------------------------- images

void ui_blit(const Img& img, int x, int y, int alpha)
{
    for (int j = 0; j < img.h; j++) {
        int sy = y + j;
        if (sy < 0 || sy >= SCREEN_H) continue;
        for (int i = 0; i < img.w; i++) {
            int sx = x + i;
            if (sx < 0 || sx >= SCREEN_W) continue;
            uint32_t p = img.px[(size_t)j * img.w + i];
            uint32_t a = (p >> 24) * (uint32_t)alpha / 255;
            if (!a) continue;
            blend_px(sx, sy, Rgb(p), a);
        }
    }
}

// A missing stamp: the picture drained of colour and laid very faintly on the page.
void ui_blit_ghost(const Img& img, int x, int y, int alpha, uint32_t tint)
{
    Rgb t(tint);
    for (int j = 0; j < img.h; j++) {
        int sy = y + j;
        if (sy < 0 || sy >= SCREEN_H) continue;
        for (int i = 0; i < img.w; i++) {
            int sx = x + i;
            if (sx < 0 || sx >= SCREEN_W) continue;
            uint32_t p = img.px[(size_t)j * img.w + i];
            uint32_t a = (p >> 24) * (uint32_t)alpha / 255;
            if (!a) continue;
            float lum = (((p >> 16) & 255) * 0.3f + ((p >> 8) & 255) * 0.59f + (p & 255) * 0.11f) / 255.0f;
            float v = 0.35f + 0.65f * lum;
            blend_px(sx, sy, Rgb(rgb(t.r * v, t.g * v, t.b * v)), a);
        }
    }
}

// ---------------------------------------------------------------- stamps

static float perf_sd(float px, float py, float x0, float y0, float w, float h, float pitch_x, float pitch_y, float r)
{
    float qx = fabsf(px - (x0 + w * 0.5f)) - w * 0.5f, qy = fabsf(py - (y0 + h * 0.5f)) - h * 0.5f;
    float d = fmaxf(qx, qy);
    if (d > 0) d = hypotf(fmaxf(qx, 0), fmaxf(qy, 0));
    if (d < -(r + 1) || d > r + 1) return d;
    float dl = px - x0, dr = x0 + w - px, dt = py - y0, db = y0 + h - py;
    float m = fminf(fminf(dl, dr), fminf(dt, db));
    float nd;
    if (m == dl || m == dr) {
        float t = py - y0;
        t -= pitch_y * floorf(t / pitch_y);
        nd = hypotf(t - pitch_y * 0.5f, m) - r;
    } else {
        float t = px - x0;
        t -= pitch_x * floorf(t / pitch_x);
        nd = hypotf(t - pitch_x * 0.5f, m) - r;
    }
    return fmaxf(d, -nd);
}

int stamp_pic_size(int s) { return s - 2 * (int)(s * 0.085f + 3); }

void draw_pocket(int x, int y, int w, int h)
{
    ui_rrect(x, y, w, h, 6, C_STRIP);
    for (int i = 0; i < 7; i++) ui_fill(x + 3, y + i, w - 6, 1, alpha_of(0xFF000000u, 90 - i * 12));
    ui_rrect_outline(x, y, w, h, 6, 1.0f, alpha_of(0xFF000000u, 120));
}

void draw_strip(int x, int y, int w, int h)
{
    ui_rrect(x, y, w, h, 5, 0x0CFFFFFFu);
    // diagonal sheens
    for (int k = 0; k < 3; k++) {
        float cx = x + w * (0.22f + 0.33f * k);
        float wd = 40.0f + 26.0f * k;
        float p[8] = {cx, (float)y + 2, cx + wd, (float)y + 2, cx + wd - h * 0.35f, (float)y + h - 2, cx - h * 0.35f, (float)y + h - 2};
        ui_poly(p, 4, alpha_of(0xFFFFFFFFu, 8 + 3 * (k & 1)));
    }
    ui_fill(x + 5, y, w - 10, 1, alpha_of(0xFFFFFFFFu, 70));
    ui_fill(x + 5, y + h - 1, w - 10, 1, alpha_of(0xFFFFFFFFu, 30));
    ui_fill(x + 5, y + h, w - 10, 2, alpha_of(0xFF000000u, 130));
    ui_rrect_outline(x, y, w, h, 5, 1.0f, alpha_of(0xFFFFFFFFu, 26));
}

// Ink laid down unevenly: coverage mask times a noise texture.
static void ink_paint(Mask& m, uint32_t color, uint32_t seed)
{
    std::function<float(int, int)> tex = [seed](int x, int y) {
        float n = 0.62f + 0.55f * ui_noise(x * 0.42f, y * 0.42f, seed) + 0.25f * ui_noise(x * 0.11f, y * 0.11f, seed + 9);
        if (hash01(x, y, seed + 3) > 0.93f) n *= 0.4f;
        return n;
    };
    m.paint(color, &tex);
}

void draw_postmark(float cx, float cy, float r, int64_t when, uint32_t seed, int alpha)
{
    float ang = ((int)(ui_hash(seed, 77) % 25) - 12) * PI_F / 180.0f;
    float ca = cosf(ang), sa = sinf(ang);
    int pad = (int)(r * 3.4f);
    Mask m((int)cx - pad, (int)cy - pad / 2, pad * 2, pad);
    m.sdf(cx - r - 3, cy - r - 3, cx + r + 3, cy + r + 3, [&](float px, float py) { return fabsf(hypotf(px - cx, py - cy) - r) - 1.5f; });
    m.sdf(cx - r - 3, cy - r - 3, cx + r + 3, cy + r + 3, [&](float px, float py) { return fabsf(hypotf(px - cx, py - cy) - (r - 5.0f)) - 0.6f; });
    // wavy cancel bars running off to the left, turned with the ring
    for (int k = -1; k <= 1; k++) {
        float len = r * 2.6f, off = k * 6.5f;
        for (float t = 0; t < len; t += 0.8f) {
            float lx = -r - 2 - t, ly = off + 2.2f * sinf(t * 0.33f);
            m.disc(cx + lx * ca - ly * sa, cy + lx * sa + ly * ca, 1.15f);
        }
    }
    ink_paint(m, alpha_of(C_BLUE_INK, alpha), seed);
    Civil c = civil_from_days(day_of(when));
    std::string d1 = strf("%d %s", c.d, month_short(c.m)), d2 = strf("%d", c.y);
    for (auto& ch : d1) ch = (char)toupper((unsigned char)ch);
    int s1 = (int)(r * 0.36f), s2 = (int)(r * 0.33f);
    ui_text_tilted(cx, cy - r * 0.18f, d1, s1, F_TYPE_B, alpha_of(C_BLUE_INK, alpha - 20), ang * 180.0f / PI_F, 0);
    ui_text_tilted(cx, cy + r * 0.34f, d2, s2, F_TYPE, alpha_of(C_BLUE_INK, alpha - 20), ang * 180.0f / PI_F, 1);
}

void draw_flag(int x, int y, int w, int h, uint32_t color)
{
    ui_shadow(x, y, w, h, 1, 5, 2, 90);
    float p[10] = {(float)x, (float)y, (float)x + w, (float)y, (float)x + w - h * 0.45f, (float)y + h * 0.5f, (float)x + w, (float)y + h, (float)x, (float)y + h};
    ui_poly(p, 5, color);
    ui_fill(x, y, w, h / 3, alpha_of(0xFFFFFFFFu, 40));
    ui_fill(x, y + h - 3, w - 6, 3, alpha_of(0xFF000000u, 40));
}

void draw_burst(float cx, float cy, float r, const std::string& text, float angle_deg)
{
    const int N = 14;
    float p[N * 4];
    for (int i = 0; i < N * 2; i++) {
        float a = i * PI_F / N + angle_deg * PI_F / 180.0f;
        float rr = i % 2 ? r * 0.8f : r;
        p[i * 2] = cx + cosf(a) * rr;
        p[i * 2 + 1] = cy + sinf(a) * rr;
    }
    ui_shadow((int)(cx - r * 0.8f), (int)(cy - r * 0.8f), (int)(r * 1.6f), (int)(r * 1.6f), (int)(r * 0.8f), 6, 3, 100);
    ui_poly(p, N * 2, C_GOLD);
    ui_circle(cx, cy, r * 0.68f, C_GOLD_HI);
    ui_ring(cx, cy, r * 0.68f, 1.4f, alpha_of(C_GOLD_DK, 200));
    ui_text_tilted(cx, cy, text, (int)(r * 0.5f), F_TITLE, C_COVER_DK, angle_deg, 1);
}

void draw_brackets(int x, int y, int w, int h, int len, uint32_t color)
{
    float t = 3.0f;
    auto L = [&](float ax, float ay, float bx, float by, float cx, float cy) {
        float p[6] = {ax, ay, bx, by, cx, cy};
        ui_polyline(p, 3, t, color);
    };
    L((float)x, (float)y + len, (float)x, (float)y, (float)x + len, (float)y);
    L((float)x + w - len, (float)y, (float)x + w, (float)y, (float)x + w, (float)y + len);
    L((float)x, (float)y + h - len, (float)x, (float)y + h, (float)x + len, (float)y + h);
    L((float)x + w - len, (float)y + h, (float)x + w, (float)y + h, (float)x + w, (float)y + h - len);
}

void draw_stamp(int x, int y, int s, const Img* pic, const StampLook& look)
{
    const float m = s * 0.085f;
    const int p = stamp_pic_size(s);
    const float pitch = s / 15.0f, nr = s * 0.026f;
    if (look.selected) {
        for (int i = 1; i <= 7; i++) ui_rrect_outline(x - i * 2, y - i * 2, s + i * 4, s + i * 4, 4 + i, 2.5f, alpha_of(C_GOLD, 46 - i * 6));
    }
    if (look.state == ST_EARNED) {
        // shadow of the stamp in its pocket
        {
            Mask sh(x - 4, y - 2, s + 12, s + 12);
            sh.sdf((float)x, (float)y + 3, (float)x + s + 6, (float)y + s + 9, [&](float px, float py) { return perf_sd(px, py, (float)x + 2, (float)y + 4, (float)s, (float)s, pitch, pitch, nr); });
            sh.paint(alpha_of(0xFF000000u, 120));
        }
        uint32_t paper = grade_paper(look.grade), ink = grade_ink(look.grade);
        Rgb pc(paper);
        for (int j = -2; j < s + 2; j++)
            for (int i = -2; i < s + 2; i++) {
                int sx = x + i, sy = y + j;
                if (sx < 0 || sy < 0 || sx >= SCREEN_W || sy >= SCREEN_H) continue;
                float sd = perf_sd(sx + 0.5f, sy + 0.5f, (float)x, (float)y, (float)s, (float)s, pitch, pitch, nr);
                float cov = clamp01(0.5f - sd);
                if (cov <= 0) continue;
                float g = 1.0f - 0.07f * ((i + j) / (float)(2 * s)) + (hash01(sx, sy, look.seed) - 0.5f) * 0.035f;
                if (sd > -2.0f) g -= 0.05f;   // the torn rim is a little darker
                blend_px(sx, sy, Rgb(rgb(pc.r * g, pc.g * g, pc.b * g)), (uint32_t)(cov * 255));
            }
        ui_frame_rect((int)(x + m), (int)(y + m), (int)(s - 2 * m), (int)(s - 2 * m), alpha_of(ink, 200), 1);
        if (pic) ui_blit(*pic, (int)(x + m + 3), (int)(y + m + 3), 255);
        else {
            ui_rrect((int)(x + m + 3), (int)(y + m + 3), p, p, 2, mix_color(grade_paper(look.grade), ink, 0.5f));
            ui_circle(x + s * 0.5f, y + s * 0.5f, p * 0.27f, alpha_of(grade_color(look.grade), 230));
        }
        ui_frame_rect((int)(x + m + 2), (int)(y + m + 2), p + 2, p + 2, alpha_of(ink, 230), 1);
        // the value, in a little cartouche over the picture's corner
        std::string val = std::to_string(grade_points(look.grade));
        int fs = std::max(14, (int)(s * 0.105f));
        int tw = ui_text_width(val, fs, F_BODY_B) + fs;
        int ch = (int)(fs * 1.5f);
        int cx = (int)(x + s - m - 3 - tw - 4), cy = (int)(y + m + 3 + 4);
        ui_rrect(cx, cy, tw, ch, 3, alpha_of(paper, 245));
        ui_rrect_outline(cx, cy, tw, ch, 3, 1.0f, alpha_of(ink, 230));
        ui_circle((float)cx + fs * 0.6f, (float)cy + ch * 0.5f, fs * 0.28f, grade_color(look.grade));
        ui_text(cx + (int)(fs * 0.95f), cy + (ch - ui_text_height(fs, F_BODY_B)) / 2 + 1, val, fs, ink, F_BODY_B);
        if (look.when > 0) draw_postmark(x + s * 0.68f, y + s * 0.80f, s * 0.2f, look.when, look.seed);
    } else {
        // an empty space: the outline of a stamp, printed in grey, with the picture ghosted in
        Mask sp(x - 2, y - 2, s + 4, s + 4);
        sp.sdf((float)x - 1, (float)y - 1, (float)x + s + 1, (float)y + s + 1, [&](float px, float py) {
            float sd = perf_sd(px, py, (float)x, (float)y, (float)s, (float)s, pitch, pitch, nr);
            return fabsf(sd + 0.8f) - 0.8f;
        });
        sp.paint(alpha_of(0xFF5A5C62u, look.selected ? 235 : 190));
        ui_frame_rect((int)(x + m), (int)(y + m), (int)(s - 2 * m), (int)(s - 2 * m), alpha_of(0xFF4A4C52u, 110), 1);
        if (look.state == ST_MISSING) {
            if (pic) ui_blit_ghost(*pic, (int)(x + m + 3), (int)(y + m + 3), look.selected ? 92 : 62, 0xFF9AA6C0u);
            else {
                ui_circle(x + s * 0.5f, y + s * 0.5f, p * 0.27f, alpha_of(grade_color(look.grade), 50));
            }
        } else {
            int fs = (int)(s * 0.5f);
            ui_text_center(x + s / 2, y + s / 2 - ui_text_height(fs, F_TITLE) / 2, "?", fs, alpha_of(C_GOLD, look.selected ? 170 : 110), F_TITLE);
        }
        std::string no = strf("No. %d", look.index);
        int nfs = std::max(12, (int)(s * 0.075f));
        ui_text_center(x + s / 2, (int)(y + s - m + 1 - nfs * 0.1f), no, nfs, alpha_of(0xFF8A8C92u, 200), F_TYPE);
        // the metal it is worth: a small disc at the top corner
        ui_circle(x + s - m - 10.0f, y + m + 11.0f, 5.5f, alpha_of(grade_color(look.grade), look.selected ? 255 : 160));
    }
    if (look.wanted) draw_flag(x - 14, (int)(y + s * 0.18f), 34, 17, 0xFFF2B531u);
    if (look.fresh) draw_burst(x + s - 14.0f, y + 16.0f, 27.0f, "NEW", 12.0f);
    if (look.selected) draw_brackets(x - 12, y - 12, s + 24, s + 24, 22);
}

// ---------------------------------------------------------------- seals, meters, paper

void draw_seal(float cx, float cy, float r, int grade, const std::string& text, int text_size)
{
    const int N = 22;
    float p[N * 2];
    for (int i = 0; i < N; i++) {
        float a = i * 2 * PI_F / N;
        float rr = r * (1.0f + 0.045f * ((i & 1) ? 1 : -1));
        p[i * 2] = cx + cosf(a) * rr; p[i * 2 + 1] = cy + sinf(a) * rr;
    }
    for (int k = 3; k >= 1; k--) ui_circle(cx + k * 0.9f, cy + k * 1.3f, r + k * 1.2f, alpha_of(0xFF000000u, 38));
    uint32_t base = grade_color(grade);
    Rgb bc(base);
    int x0 = (int)(cx - r - 2), y0 = (int)(cy - r - 2), x1 = (int)(cx + r + 2), y1 = (int)(cy + r + 2);
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) {
            if (x < 0 || y < 0 || x >= SCREEN_W || y >= SCREEN_H) continue;
            float dx = (x + 0.5f - cx) / r, dy = (y + 0.5f - cy) / r;
            float d = sqrtf(dx * dx + dy * dy);
            float ang = atan2f(dy, dx);
            float edge = 1.0f + 0.045f * cosf(ang * N * 0.5f);
            float cov = clamp01((edge - d) * r + 0.5f);
            if (cov <= 0) continue;
            float lit = 0.80f + 0.34f * clamp01(-(dx * 0.55f + dy * 0.85f)) - 0.18f * clamp01(dx * 0.55f + dy * 0.85f);
            if (d > 0.78f && d < 0.84f) lit *= 0.82f;       // the pressed ring
            if (d > 0.84f) lit *= 1.05f;
            lit += (hash01(x, y, 14) - 0.5f) * 0.05f;
            blend_px(x, y, Rgb(rgb(bc.r * lit, bc.g * lit, bc.b * lit)), (uint32_t)(cov * 255));
        }
    (void)p;
    if (!text.empty()) {
        int h = ui_text_height(text_size, F_BODY_B);
        int tw = ui_text_width(text, text_size, F_BODY_B);
        ui_text((int)(cx - tw / 2.0f), (int)(cy - h / 2.0f) + 1, text, text_size, alpha_of(grade_ink(grade), 255), F_BODY_B);
    }
}

void draw_perf_meter(int x, int y, int w, int h, double frac)
{
    const float pitch = h / 3.4f, nr = h * 0.12f;
    Rgb pc(C_PAPER);
    for (int j = -1; j < h + 1; j++)
        for (int i = -1; i < w + 1; i++) {
            int sx = x + i, sy = y + j;
            if (sx < 0 || sy < 0 || sx >= SCREEN_W || sy >= SCREEN_H) continue;
            float n = std::max(1.0f, roundf(w / pitch));
            float sd = perf_sd(sx + 0.5f, sy + 0.5f, (float)x, (float)y, (float)w, (float)h, w / n, h / std::max(1.0f, roundf(h / pitch)), nr);
            float cov = clamp01(0.5f - sd);
            if (cov <= 0) continue;
            float g = 1.0f - 0.07f * (j / (float)h) + (hash01(sx, sy, 41) - 0.5f) * 0.03f;
            blend_px(sx, sy, Rgb(rgb(pc.r * g, pc.g * g, pc.b * g)), (uint32_t)(cov * 255));
        }
    int ix = x + (int)(h * 0.38f), iy = y + (int)(h * 0.3f), iw = w - 2 * (int)(h * 0.38f), ih = h - 2 * (int)(h * 0.3f);
    ui_fill(ix, iy, iw, ih, alpha_of(C_INK, 28));
    int fw = (int)(iw * std::max(0.0, std::min(1.0, frac)));
    if (fw > 0) {
        ui_fill(ix, iy, fw, ih, C_RED);
        for (int xx = ix; xx < ix + fw; xx += 4) ui_fill(xx, iy, 1, ih, alpha_of(0xFFFFFFFFu, 36));   // engraving lines
        ui_fill(ix, iy, fw, 2, alpha_of(0xFFFFFFFFu, 60));
    }
    ui_frame_rect(ix - 1, iy - 1, iw + 2, ih + 2, alpha_of(C_INK, 150), 1);
}

static void rot_rect(float cx, float cy, float w, float h, float angle_deg, float* out)
{
    float a = angle_deg * PI_F / 180.0f, ca = cosf(a), sa = sinf(a);
    float xs[4] = {-w / 2, w / 2, w / 2, -w / 2}, ys[4] = {-h / 2, -h / 2, h / 2, h / 2};
    for (int i = 0; i < 4; i++) {
        out[i * 2] = cx + xs[i] * ca - ys[i] * sa;
        out[i * 2 + 1] = cy + xs[i] * sa + ys[i] * ca;
    }
}

void draw_slip(int x, int y, int w, int h, float angle_deg, uint32_t color, int shadow)
{
    float pts[8];
    rot_rect(x + w / 2.0f, y + h / 2.0f, (float)w, (float)h, angle_deg, pts);
    if (fabsf(angle_deg) < 0.01f) ui_shadow(x, y, w, h, 2, 16, 6, shadow);
    else {
        float sh[8];
        rot_rect(x + w / 2.0f + 3, y + h / 2.0f + 6, (float)w, (float)h, angle_deg, sh);
        ui_poly(sh, 4, alpha_of(0xFF000000u, shadow / 2));
        rot_rect(x + w / 2.0f + 1.5f, y + h / 2.0f + 3, (float)w, (float)h, angle_deg, sh);
        ui_poly(sh, 4, alpha_of(0xFF000000u, shadow / 2));
    }
    ui_poly(pts, 4, color);
    if (fabsf(angle_deg) < 0.01f) {
        ui_fill(x, y, w, 2, alpha_of(0xFFFFFFFFu, 60));
        ui_fill(x, y + h - 2, w, 2, alpha_of(0xFF000000u, 22));
    }
}

void draw_tape(float cx, float cy, float w, float h, float angle_deg, uint32_t color, uint32_t seed)
{
    std::vector<float> p;
    int teeth = std::max(3, (int)(h / 5));
    float a = angle_deg * PI_F / 180.0f, ca = cosf(a), sa = sinf(a);
    auto put = [&](float lx, float ly) { p.push_back(cx + lx * ca - ly * sa); p.push_back(cy + lx * sa + ly * ca); };
    for (int i = 0; i <= teeth; i++) put(-w / 2 + ((i & 1) ? 3.5f : 0) + ((ui_hash(seed, (uint32_t)i) % 3) * 0.6f), -h / 2 + h * i / teeth);
    for (int i = teeth; i >= 0; i--) put(w / 2 - ((i & 1) ? 3.5f : 0) - ((ui_hash(seed, (uint32_t)i + 50) % 3) * 0.6f), -h / 2 + h * i / teeth);
    ui_poly(p.data(), (int)p.size() / 2, color);
}

void draw_rule(int x0, int x1, int y, uint32_t color)
{
    int cx = (x0 + x1) / 2;
    ui_fill(x0, y, cx - x0 - 14, 1, color);
    ui_fill(cx + 14, y, x1 - cx - 14, 1, color);
    float d[8] = {(float)cx, y - 5.0f, cx + 6.0f, (float)y + 0.5f, (float)cx, y + 6.0f, cx - 6.0f, (float)y + 0.5f};
    ui_poly(d, 4, color);
}

// ---------------------------------------------------------------- QR

bool draw_qr(int x, int y, int box, const std::string& text)
{
    try {
        qrcodegen::QrCode qr = qrcodegen::QrCode::encodeText(text.c_str(), qrcodegen::QrCode::Ecc::MEDIUM);
        int n = qr.getSize();
        int quiet = 2;
        int mod = box / (n + quiet * 2);
        if (mod < 3) return false;
        int side = mod * (n + quiet * 2);
        int ox = x + (box - side) / 2, oy = y + (box - side) / 2;
        ui_fill(ox, oy, side, side, 0xFFFFFFFFu);
        for (int j = 0; j < n; j++)
            for (int i = 0; i < n; i++)
                if (qr.getModule(i, j)) ui_fill(ox + (i + quiet) * mod, oy + (j + quiet) * mod, mod, mod, 0xFF111111u);
        return true;
    } catch (...) {
        return false;
    }
}

// ---------------------------------------------------------------- text on the page

int page_text(int x, int y, const std::string& s, int size, uint32_t color, int face, int max_w, int tracking)
{
    return ui_text(x, y, s, size, color, face, max_w, tracking);
}

void page_caps(int x, int y, const std::string& s, int size, uint32_t color, int tracking)
{
    ui_text(x, y, s, size, color, F_TITLE, 0, tracking);
}

std::string safe_title(const std::string& s, int face)
{
    std::string t = ui_printable(s, face);
    return t.empty() ? "Untitled" : t;
}

std::string fmt_stamp_date(int64_t when)
{
    if (when <= 0) return "";
    Civil c = civil_from_days(day_of(when));
    return strf("%d %s %d", c.d, month_short(c.m), c.y);
}

std::string fmt_stamp_long(int64_t when)
{
    if (when <= 0) return "";
    int64_t day = day_of(when);
    int64_t local = when + time_utc_offset();
    int secs = (int)(((local % 86400) + 86400) % 86400);
    return fmt_date_long(day) + strf(", %02d:%02d", secs / 3600, (secs / 60) % 60);
}

std::string fmt_since(int64_t when, int64_t now)
{
    if (when <= 0) return "";
    return fmt_ago(day_of(when), day_of(now));
}

// ---------------------------------------------------------------- hints and cards

// One button of the controller as a small key: a ring with its symbol, a keycap with its name, or a d-pad.
static int hint_key(int x, int y, uint32_t btn, uint32_t col)
{
    const uint32_t dirs = BTN_UP | BTN_DOWN | BTN_LEFT | BTN_RIGHT;
    if ((btn & dirs) && !(btn & ~dirs)) {
        float cx = x + 15.0f, cy = y + 15.0f;
        for (int d = 0; d < 4; d++) {
            static const uint32_t bit[4] = {BTN_UP, BTN_RIGHT, BTN_DOWN, BTN_LEFT};
            static const float dx[4] = {0, 1, 0, -1}, dy[4] = {-1, 0, 1, 0};
            float px = -dy[d], py = dx[d];   // across the arm
            float p[8] = {cx + dx[d] * 4 + px * 5, cy + dy[d] * 4 + py * 5, cx + dx[d] * 14, cy + dy[d] * 14,
                          cx + dx[d] * 4 - px * 5, cy + dy[d] * 4 - py * 5, cx + dx[d] * 4 + px * 5, cy + dy[d] * 4 + py * 5};
            if (btn & bit[d]) ui_poly(p, 3, col);
            else ui_polyline(p, 4, 1.4f, alpha_of(col, 110));
        }
        return 30;
    }
    const char* label = nullptr;
    if (btn == BTN_L1) label = "L1";
    else if (btn == BTN_R1) label = "R1";
    else if (btn == BTN_L2) label = "L2";
    else if (btn == BTN_R2) label = "R2";
    else if (btn == BTN_OPTIONS) label = "OPTIONS";
    if (label) {
        int w = ui_text_width(label, 17, F_TYPE_B, 1) + 20;
        ui_rrect_outline(x, y + 2, w, 26, 8, 1.8f, col);
        ui_text(x + 10, y + 6, label, 17, col, F_TYPE_B, 0, 1);
        return w;
    }
    ui_button_icon(x, y, 30, btn, col);
    return 30;
}

static int hint_key_w(uint32_t btn)
{
    const uint32_t dirs = BTN_UP | BTN_DOWN | BTN_LEFT | BTN_RIGHT;
    if ((btn & dirs) && !(btn & ~dirs)) return 30;
    const char* label = btn == BTN_L1 ? "L1" : btn == BTN_R1 ? "R1" : btn == BTN_L2 ? "L2" : btn == BTN_R2 ? "R2" : btn == BTN_OPTIONS ? "OPTIONS" : nullptr;
    return label ? ui_text_width(label, 17, F_TYPE_B, 1) + 20 : 30;
}

void draw_hints(const std::vector<Hint>& hints)
{
    if (toast_active()) return;      // the slip with the message lies where the hints are
    int x = 84, y = 1020;
    for (const Hint& h : hints) {
        int w = hint_key_w(h.btn) + 8 + ui_text_width(h.text, 24, F_BODY_IT);
        if (x < 1000 && x + w > 928) x = 1000;      // the bookmark ribbon hangs here
        x += hint_key(x, y, h.btn, alpha_of(C_IVORY, 215)) + 8;
        x += ui_text(x, y + 1, h.text, 24, alpha_of(C_IVORY, 200), F_BODY_IT) + 34;
    }
}

void draw_card(int w, int h, const std::string& title, const std::string& body, int body_size)
{
    ui_fill(0, 0, SCREEN_W, SCREEN_H, alpha_of(0xFF000000u, 150));
    int x = (SCREEN_W - w) / 2, y = (SCREEN_H - h) / 2;
    draw_slip(x, y, w, h, -0.6f, C_PAPER, 170);
    draw_tape(x + w / 2.0f, (float)y + 4, 150, 34, 1.5f);
    ui_text_center(x + w / 2, y + 40, title, 40, C_INK, F_TITLE, 2);
    draw_rule(x + 60, x + w - 60, y + 100, alpha_of(C_INK, 120));
    ui_paragraph(x + 54, y + 124, w - 108, body, body_size, C_INK, F_BODY, body_size + 10);
}
