#include "tele.h"
#include "font_data.h"
#include "../third_party/qrcodegen.hpp"

#include <string.h>
#include <math.h>
#include <algorithm>

// ---------------------------------------------------------------- colours

uint32_t tele_rgb(int c)
{
    // Pure teletext primaries, a touch under full strength so a TV doesn't blare.
    static const uint32_t p[8] = {0xFF000000u, 0xFFEE1C24u, 0xFF16D63Du, 0xFFFFE812u, 0xFF1F3CF0u, 0xFFE81CD4u, 0xFF12E4E4u, 0xFFF4F4F4u};
    return p[c & 7];
}

// ---------------------------------------------------------------- text folding

static bool have_glyph(uint32_t cp)
{
    int lo = 0, hi = FONT_COUNT - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (FONT_CP[mid] == cp) return true;
        if (FONT_CP[mid] < cp) lo = mid + 1; else hi = mid - 1;
    }
    return false;
}

static int glyph_index(uint32_t cp)
{
    int lo = 0, hi = FONT_COUNT - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (FONT_CP[mid] == cp) return mid;
        if (FONT_CP[mid] < cp) lo = mid + 1; else hi = mid - 1;
    }
    return -1;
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

static void put_cp(std::string& o, uint32_t cp)
{
    if (cp < 0x80) o += (char)cp;
    else if (cp < 0x800) { o += (char)(0xC0 | (cp >> 6)); o += (char)(0x80 | (cp & 0x3F)); }
    else if (cp < 0x10000) { o += (char)(0xE0 | (cp >> 12)); o += (char)(0x80 | ((cp >> 6) & 0x3F)); o += (char)(0x80 | (cp & 0x3F)); }
    else { o += (char)(0xF0 | (cp >> 18)); o += (char)(0x80 | ((cp >> 12) & 0x3F)); o += (char)(0x80 | ((cp >> 6) & 0x3F)); o += (char)(0x80 | (cp & 0x3F)); }
}

// Base letters for U+00C0..U+00FF and U+0100..U+017F, for code points the font lacks.
static uint32_t fold_cp(uint32_t cp)
{
    static const char l1[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";
    static const char ea[] = "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIiJjJjKkkLlLlLlLlLlNnNnNnnNnOoOoOoOoRrRrRrSsSsSsSsTtTtTtUuUuUuUuUuUuWwYyYZzZzZzs";
    if (cp >= 0xC0 && cp <= 0xFF) return (unsigned char)l1[cp - 0xC0];
    if (cp >= 0x100 && cp <= 0x17F) return (unsigned char)ea[cp - 0x100];
    switch (cp) {
    case 0x2013: case 0x2014: case 0x2212: return '-';
    case 0x2018: case 0x2019: case 0x2032: return '\'';
    case 0x201C: case 0x201D: return '"';
    case 0x2122: case 0xAE: case 0xA9: case 0x200B: case 0xFE0F: case 0xFEFF: return 0;   // trademark signs and zero-width marks: dropped
    case 0x2160: return 'I'; case 0x2161: return 'I'; case 0x2162: return 'I';
    case 0xA0: case 0x3000: return ' ';
    }
    return '?';
}

static uint32_t map_cp(uint32_t cp)
{
    if (cp < 0x20) return ' ';
    if (cp == 0x7F) return 0;
    if (have_glyph(cp)) return cp;
    return fold_cp(cp);
}

std::string tele_fold(const std::string& s)
{
    std::string o;
    uint32_t prev = 0;
    for (size_t i = 0; i < s.size();) {
        uint32_t cp = map_cp(next_cp(s, i));
        if (!cp) continue;
        if (cp == '?' && prev == '?') continue;   // a run of CJK collapses into one mark
        put_cp(o, cp);
        prev = cp;
    }
    return o;
}

int tele_width(const std::string& s)
{
    int n = 0;
    for (size_t i = 0; i < s.size();) if (map_cp(next_cp(s, i))) n++;
    return n;
}

std::string tele_ellipsis(const std::string& s, int cells)
{
    std::string f = tele_fold(s);
    if (tele_width(f) <= cells) return f;
    std::string o;
    int n = 0;
    for (size_t i = 0; i < f.size() && n < cells - 1;) {
        size_t st = i;
        next_cp(f, i);
        o.append(f, st, i - st);
        n++;
    }
    put_cp(o, 0x2026);
    return o;
}

// ---------------------------------------------------------------- the screen buffer

void Tele::clear(int bg)
{
    for (auto& r : c)
        for (auto& x : r) { x = TCell(); x.bg = (uint8_t)bg; }
}

bool Tele::operator==(const Tele& o) const { return memcmp(c, o.c, sizeof(c)) == 0; }

int Tele::text(int row, int col, const std::string& s, int fg, int bg, bool dbl, int max_w, bool flash)
{
    if (row < 0 || row >= TROWS) return 0;
    std::string f = tele_fold(s);
    if (max_w > 0 && tele_width(f) > max_w) f = tele_ellipsis(f, max_w);
    int n = 0;
    for (size_t i = 0; i < f.size();) {
        uint32_t cp = next_cp(f, i);
        int cc = col + n;
        if (cc >= TCOLS) break;
        if (cc >= 0) {
            TCell& t = c[row][cc];
            t.ch = cp; t.fg = (uint8_t)fg; if (bg >= 0) t.bg = (uint8_t)bg;
            t.flags = (uint8_t)(flash ? TF_FLASH : 0);
            if (dbl && row + 1 < TROWS) {
                t.flags |= TF_TOP;
                TCell& u = c[row + 1][cc];
                u.ch = cp; u.fg = (uint8_t)fg; if (bg >= 0) u.bg = (uint8_t)bg;
                u.flags = (uint8_t)(TF_BOTTOM | (flash ? TF_FLASH : 0));
            }
        }
        n++;
    }
    return n;
}

int Tele::text_right(int row, int right_col, const std::string& s, int fg, int bg, bool dbl)
{
    int w = tele_width(s);
    return text(row, right_col - w + 1, s, fg, bg, dbl);
}

int Tele::text_center(int row, int c0, int c1, const std::string& s, int fg, int bg, bool dbl)
{
    int w = tele_width(s);
    return text(row, c0 + (c1 - c0 + 1 - w) / 2, s, fg, bg, dbl);
}

void Tele::fill(int r0, int c0, int r1, int c1, int bg)
{
    for (int r = std::max(0, r0); r <= std::min(TROWS - 1, r1); r++)
        for (int x = std::max(0, c0); x <= std::min(TCOLS - 1, c1); x++) c[r][x].bg = (uint8_t)bg;
}

void Tele::mosaic(int row, int col, int pattern, int fg, int bg, bool sep)
{
    if (row < 0 || row >= TROWS || col < 0 || col >= TCOLS) return;
    TCell& t = c[row][col];
    t.ch = (uint32_t)(pattern & 63); t.fg = (uint8_t)fg;
    if (bg >= 0) t.bg = (uint8_t)bg;
    t.flags = (uint8_t)(TF_MOSAIC | (sep ? TF_SEP : 0));
}

void Tele::sixcells(int row, int col, int cols, const SixCell* cells, int n)
{
    for (int i = 0; i < n; i++) mosaic(row + i / cols, col + i % cols, cells[i].pat, cells[i].fg, cells[i].bg);
}

void Tele::rule(int row, int c0, int c1, int fg, int bg)
{
    for (int x = c0; x <= c1; x++) mosaic(row, x, 0x0C, fg, bg);   // the middle band of each cell
}

void Tele::logo(int row, int col, const char* word, const int* colours)
{
    // 3 x 5 pixel letters, every pixel 2 x 2 mosaic blocks, one blank block row above
    static const char* G[7][5] = {{"101", "101", "111", "101", "101"},   // H
                                  {"010", "101", "111", "101", "101"},   // A
                                  {"101", "111", "111", "111", "101"},   // N
                                  {"110", "101", "101", "101", "110"},   // D
                                  {"011", "100", "010", "001", "110"},   // S
                                  {"111", "100", "110", "100", "111"},   // E
                                  {"111", "010", "010", "010", "010"}};  // T
    int n = (int)strlen(word);
    int gw = n * 8, gh = 12;
    std::vector<uint8_t> grid((size_t)gw * gh, 0);
    for (int i = 0; i < n; i++) {
        int idx = strchr("HANDSET", word[i]) ? (int)(strchr("HANDSET", word[i]) - "HANDSET") : 0;
        for (int py = 0; py < 5; py++)
            for (int px = 0; px < 3; px++)
                if (G[idx][py][px] == '1')
                    for (int dy = 0; dy < 2; dy++)
                        for (int dx = 0; dx < 2; dx++) grid[(size_t)(1 + py * 2 + dy) * gw + i * 8 + px * 2 + dx] = (uint8_t)colours[i];
    }
    for (int cy = 0; cy < 4; cy++)
        for (int cx = 0; cx < n * 4; cx++) {
            int pat = 0, fg = W;
            for (int k = 0; k < 6; k++) {
                uint8_t v = grid[(size_t)(cy * 3 + (k >> 1)) * gw + cx * 2 + (k & 1)];
                if (v) { pat |= 1 << k; fg = v; }
            }
            if (pat) mosaic(row + cy, col + cx, pat, fg, K);
        }
}

// ---------------------------------------------------------------- picture -> mosaic

// Colour k as 0..255 RGB (teletext bit order is R=1 G=2 B=4)
static void col_rgb(int k, float& r, float& g, float& b)
{
    r = (k & 1) ? 255.f : 0.f;
    g = (k & 2) ? 255.f : 0.f;
    b = (k & 4) ? 255.f : 0.f;
}

void tele_quantise(const uint8_t* rgba, int w, int h, int cols, int rows, std::vector<SixCell>& out)
{
    const int GW = cols * 2, GH = rows * 3;
    std::vector<float> g((size_t)GW * GH * 3, 0.f);
    // box-filter the picture down to the block grid (transparent pixels count as black)
    for (int gy = 0; gy < GH; gy++) {
        int y0 = gy * h / GH, y1 = std::max(y0 + 1, (gy + 1) * h / GH);
        for (int gx = 0; gx < GW; gx++) {
            int x0 = gx * w / GW, x1 = std::max(x0 + 1, (gx + 1) * w / GW);
            double sr = 0, sg = 0, sb = 0;
            int n = 0;
            for (int y = y0; y < y1; y++)
                for (int x = x0; x < x1; x++) {
                    const uint8_t* p = rgba + ((size_t)y * w + x) * 4;
                    float a = p[3] / 255.f;
                    sr += p[0] * a; sg += p[1] * a; sb += p[2] * a;
                    n++;
                }
            float* d = &g[((size_t)gy * GW + gx) * 3];
            d[0] = (float)(sr / n); d[1] = (float)(sg / n); d[2] = (float)(sb / n);
        }
    }
    // stretch the levels so a dark icon still reaches the palette's corners
    float lo[3] = {255, 255, 255}, hi[3] = {0, 0, 0};
    for (size_t i = 0; i < (size_t)GW * GH; i++)
        for (int k = 0; k < 3; k++) { lo[k] = std::min(lo[k], g[i * 3 + k]); hi[k] = std::max(hi[k], g[i * 3 + k]); }
    float gmin = std::min(lo[0], std::min(lo[1], lo[2])), gmax = std::max(hi[0], std::max(hi[1], hi[2]));
    if (gmax - gmin > 8) {
        float sc = 255.f / (gmax - gmin);
        for (auto& v : g) v = std::min(255.f, std::max(0.f, (v - gmin) * sc));
    }
    // push colours away from grey a little: eight colours can't show subtle tints
    for (size_t i = 0; i < (size_t)GW * GH; i++) {
        float* d = &g[i * 3];
        float m = (d[0] + d[1] + d[2]) / 3.f;
        for (int k = 0; k < 3; k++) d[k] = std::min(255.f, std::max(0.f, m + (d[k] - m) * 1.5f));
    }
    out.assign((size_t)cols * rows, SixCell{0, W, K});
    static const float wt[3] = {2.f, 4.f, 3.f};
    for (int cy = 0; cy < rows; cy++)
        for (int cx = 0; cx < cols; cx++) {
            float s[6][3];
            for (int k = 0; k < 6; k++) {
                int gx = cx * 2 + (k & 1), gy = cy * 3 + (k >> 1);
                memcpy(s[k], &g[((size_t)gy * GW + gx) * 3], sizeof(float) * 3);
            }
            float best = 1e30f;
            int bp = 0, ba = 0, bb = 0;
            for (int a = 0; a < 8; a++)
                for (int b = a; b < 8; b++) {
                    float ar, ag, ab_, br, bg2, bb2;
                    col_rgb(a, ar, ag, ab_); col_rgb(b, br, bg2, bb2);
                    float err = 0;
                    int pat = 0;
                    for (int k = 0; k < 6; k++) {
                        float da = wt[0] * (s[k][0] - ar) * (s[k][0] - ar) + wt[1] * (s[k][1] - ag) * (s[k][1] - ag) + wt[2] * (s[k][2] - ab_) * (s[k][2] - ab_);
                        float db = wt[0] * (s[k][0] - br) * (s[k][0] - br) + wt[1] * (s[k][1] - bg2) * (s[k][1] - bg2) + wt[2] * (s[k][2] - bb2) * (s[k][2] - bb2);
                        if (da <= db) { err += da; pat |= 1 << k; } else err += db;
                    }
                    if (err < best) { best = err; bp = pat; ba = a; bb = b; }
                }
            // teletext colour numbers: 0 black 1 red 2 green 3 yellow 4 blue 5 magenta 6 cyan 7 white, which is the same as the R=1 G=2 B=4 bit order
            out[(size_t)cy * cols + cx] = SixCell{(uint8_t)bp, (uint8_t)ba, (uint8_t)bb};
        }
}

// ---------------------------------------------------------------- drawing

static inline void fill_px(uint32_t* px, int pitch, int x, int y, int w, int h, uint32_t col)
{
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > SCREEN_W) w = SCREEN_W - x;
    if (y + h > SCREEN_H) h = SCREEN_H - y;
    for (int yy = 0; yy < h; yy++) {
        uint32_t* d = px + (size_t)(y + yy) * pitch + x;
        for (int xx = 0; xx < w; xx++) d[xx] = col;
    }
}

// pattern bit order: 0 top-left, 1 top-right, 2 mid-left, 3 mid-right, 4 bottom-left, 5 bottom-right
static void draw_mosaic(uint32_t* px, int pitch, int x, int y, int pat, uint32_t fg, bool sep)
{
    static const int ys[4] = {0, 13, 27, 40};
    for (int k = 0; k < 6; k++) {
        if (!(pat & (1 << k))) continue;
        int bx = x + (k & 1) * (CELL_W / 2), by = y + ys[k >> 1];
        int bw = CELL_W / 2, bh = ys[(k >> 1) + 1] - ys[k >> 1];
        if (sep) { bw -= 4; bh -= 4; bx += 2; by += 2; }
        fill_px(px, pitch, bx, by, bw, bh, fg);
    }
}

static void draw_glyph(uint32_t* px, int pitch, int x, int y, int idx, uint32_t fg, int half)
{
    const uint16_t* rows = FONT_ROWS[idx];
    // half: 0 normal (20 rows of 2 px), 1 top half of a double-height glyph (rows 0-9, 4 px each), 2 bottom half (rows 10-19)
    int r0 = half == 2 ? 10 : 0, r1 = half == 1 ? 10 : (half == 2 ? 20 : 20);
    int rh = half ? 4 : 2;
    for (int r = r0; r < r1; r++) {
        uint16_t bits = rows[r];
        if (!bits) continue;
        int yy = y + (r - r0) * rh;
        int b = 11;
        while (b >= 0) {
            if (!(bits & (1 << b))) { b--; continue; }
            int s = b;
            while (b >= 0 && (bits & (1 << b))) b--;
            int run = s - b;
            fill_px(px, pitch, x + (11 - s) * 3, yy, run * 3, rh, fg);
        }
    }
}

void tele_render(const Tele& t, uint32_t* px, int pitch, bool flash_on)
{
    fill_px(px, pitch, 0, 0, SCREEN_W, SCREEN_H, tele_rgb(K));
    const int ox = (SCREEN_W - TCOLS * CELL_W) / 2;
    for (int r = 0; r < TROWS; r++)
        for (int c = 0; c < TCOLS; c++) {
            const TCell& cell = t.c[r][c];
            int x = ox + c * CELL_W, y = r * CELL_H;
            if (cell.bg != K) fill_px(px, pitch, x, y, CELL_W, CELL_H, tele_rgb(cell.bg));
            if ((cell.flags & TF_FLASH) && !flash_on) continue;
            uint32_t fg = tele_rgb(cell.fg);
            if (cell.flags & TF_MOSAIC) { draw_mosaic(px, pitch, x, y, (int)cell.ch, fg, cell.flags & TF_SEP); continue; }
            if (cell.ch == ' ') continue;
            int idx = glyph_index(cell.ch);
            if (idx < 0) continue;
            draw_glyph(px, pitch, x, y, idx, fg, (cell.flags & TF_TOP) ? 1 : (cell.flags & TF_BOTTOM) ? 2 : 0);
        }
}

bool tele_draw_qr(uint32_t* px, int pitch, int x, int y, int box, const std::string& text)
{
    try {
        qrcodegen::QrCode qr = qrcodegen::QrCode::encodeText(text.c_str(), qrcodegen::QrCode::Ecc::MEDIUM);
        int n = qr.getSize();
        int quiet = 3;
        int mod = box / (n + quiet * 2);
        if (mod < 3) return false;
        int side = mod * (n + quiet * 2);
        int ox = x + (box - side) / 2, oy = y + (box - side) / 2;
        fill_px(px, pitch, ox, oy, side, side, 0xFFFFFFFFu);
        for (int j = 0; j < n; j++)
            for (int i = 0; i < n; i++)
                if (qr.getModule(i, j)) fill_px(px, pitch, ox + (i + quiet) * mod, oy + (j + quiet) * mod, mod, mod, 0xFF000000u);
        return true;
    } catch (...) {
        return false;
    }
}
