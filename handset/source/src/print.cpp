#include "print.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <map>
#include <algorithm>

#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "../third_party/stb_truetype.h"
#include "../third_party/stb_image.h"
#include "../third_party/qrcodegen.hpp"

static uint32_t* g_px = nullptr;
static int g_pitch = SCREEN_W;
static std::vector<uint32_t> g_bg;     // the blank page, made once

void pr_target(uint32_t* px, int pitch) { g_px = px; g_pitch = pitch; }

uint32_t pr_ink_of(int code)
{
    switch (code) {
    case R: return pal::red;
    case G: case M: return pal::green;
    case Y: return pal::amber;
    case B: case C: return pal::blue;
    }
    return pal::ink;
}

// ---------------------------------------------------------------- pixels

static inline uint32_t div255(uint32_t x)
{
    x += 128;
    return (x + (x >> 8)) >> 8;
}

// Lays colour c (its alpha times `cov`, 0..255) over one pixel.
static inline void put(uint32_t& d, uint32_t c, uint32_t cov)
{
    uint32_t a = div255(((c >> 24) & 255) * cov);
    if (!a) return;
    uint32_t cr = (c >> 16) & 255, cg = (c >> 8) & 255, cb = c & 255;
    if (a >= 255) { d = 0xFF000000u | (cr << 16) | (cg << 8) | cb; return; }
    uint32_t ia = 255 - a;
    uint32_t r = div255(cr * a + ((d >> 16) & 255) * ia);
    uint32_t g = div255(cg * a + ((d >> 8) & 255) * ia);
    uint32_t b = div255(cb * a + (d & 255) * ia);
    d = 0xFF000000u | (r << 16) | (g << 8) | b;
}

void pr_fill(int x, int y, int w, int h, uint32_t colour)
{
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > SCREEN_W) w = SCREEN_W - x;
    if (y + h > SCREEN_H) h = SCREEN_H - y;
    if (w <= 0 || h <= 0) return;
    bool solid = (colour >> 24) == 255;
    for (int yy = y; yy < y + h; yy++) {
        uint32_t* row = g_px + (size_t)yy * g_pitch + x;
        if (solid) for (int xx = 0; xx < w; xx++) row[xx] = colour;
        else for (int xx = 0; xx < w; xx++) put(row[xx], colour, 255);
    }
}

void pr_frame(int x, int y, int w, int h, int t, uint32_t colour)
{
    pr_fill(x, y, w, t, colour);
    pr_fill(x, y + h - t, w, t, colour);
    pr_fill(x, y + t, t, h - 2 * t, colour);
    pr_fill(x + w - t, y + t, t, h - 2 * t, colour);
}

void pr_rule2(int x0, int x1, int y, uint32_t colour)
{
    pr_fill(x0, y, x1 - x0, 4, colour);
    pr_fill(x0, y + 8, x1 - x0, 1, colour);
}

void pr_dotted(int x0, int x1, int y, uint32_t colour)
{
    for (int x = x0; x + 3 <= x1; x += 9) pr_fill(x, y, 3, 3, colour);
}

void pr_hatch(int x, int y, int w, int h, uint32_t colour)
{
    int x1 = std::min(SCREEN_W, x + w), y1 = std::min(SCREEN_H, y + h);
    for (int yy = std::max(0, y); yy < y1; yy++) {
        uint32_t* row = g_px + (size_t)yy * g_pitch;
        for (int xx = std::max(0, x); xx < x1; xx++)
            if ((xx + yy) % 8 < 4) put(row[xx], colour, 255);
    }
}

// Fills the pixels of the box whose signed distance (negative inside) says they are covered, anti-aliased.
template <class F>
static void sdf_fill(int x0, int y0, int x1, int y1, uint32_t colour, F dist)
{
    x0 = std::max(0, x0); y0 = std::max(0, y0);
    x1 = std::min(SCREEN_W, x1); y1 = std::min(SCREEN_H, y1);
    for (int y = y0; y < y1; y++) {
        uint32_t* row = g_px + (size_t)y * g_pitch;
        for (int x = x0; x < x1; x++) {
            float cov = 0.5f - dist(x + 0.5f, y + 0.5f);
            if (cov <= 0) continue;
            if (cov > 1) cov = 1;
            put(row[x], colour, (uint32_t)(cov * 255.0f + 0.5f));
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

void pr_disc(float cx, float cy, float r, uint32_t colour)
{
    sdf_fill((int)(cx - r - 2), (int)(cy - r - 2), (int)(cx + r + 3), (int)(cy + r + 3), colour,
             [&](float x, float y) { return sqrtf((x - cx) * (x - cx) + (y - cy) * (y - cy)) - r; });
}

void pr_ring(float cx, float cy, float r, float t, uint32_t colour)
{
    sdf_fill((int)(cx - r - t - 2), (int)(cy - r - t - 2), (int)(cx + r + t + 3), (int)(cy + r + t + 3), colour,
             [&](float x, float y) { return fabsf(sqrtf((x - cx) * (x - cx) + (y - cy) * (y - cy)) - r) - t / 2; });
}

void pr_line(float x0, float y0, float x1, float y1, float t, uint32_t colour)
{
    sdf_fill((int)(std::min(x0, x1) - t - 2), (int)(std::min(y0, y1) - t - 2), (int)(std::max(x0, x1) + t + 3), (int)(std::max(y0, y1) + t + 3), colour,
             [&](float x, float y) { return seg_dist(x, y, x0, y0, x1, y1) - t / 2; });
}

void pr_round(int x, int y, int w, int h, float r, uint32_t colour)
{
    float cx = x + w / 2.0f, cy = y + h / 2.0f, hx = w / 2.0f - r, hy = h / 2.0f - r;
    sdf_fill(x - 1, y - 1, x + w + 1, y + h + 1, colour, [&](float px, float py) {
        float qx = fabsf(px - cx) - hx, qy = fabsf(py - cy) - hy;
        float ox = std::max(qx, 0.0f), oy = std::max(qy, 0.0f);
        return sqrtf(ox * ox + oy * oy) + std::min(std::max(qx, qy), 0.0f) - r;
    });
}

// A highlighter stroke: a little off true, like it was done by hand.
void pr_marker(int x, int y, int w, int h)
{
    const uint32_t c = 0xEEF1D648u;
    for (int yy = std::max(0, y); yy < std::min(SCREEN_H, y + h); yy++) {
        float t = (float)(yy - y) / (float)h;
        float xl = x + 7.0f * (1.0f - t) - 1.0f * sinf(yy * 0.31f);
        float xr = x + w - 9.0f * t + 1.0f * sinf(yy * 0.23f + 1.0f);
        uint32_t* row = g_px + (size_t)yy * g_pitch;
        int a = std::max(0, (int)floorf(xl)), b = std::min(SCREEN_W - 1, (int)floorf(xr));
        for (int xx = a; xx <= b; xx++) {
            float cov = 1.0f;
            if (xx == (int)floorf(xl)) cov = 1.0f - (xl - floorf(xl));
            if (xx == (int)floorf(xr)) cov = std::min(cov, xr - floorf(xr));
            if (cov > 0) put(row[xx], c, (uint32_t)(cov * 255.0f));
        }
    }
}

void pr_dim(int alpha)
{
    uint32_t c = ((uint32_t)alpha << 24) | (pal::ink & 0xFFFFFFu);
    for (int y = 0; y < SCREEN_H; y++) {
        uint32_t* row = g_px + (size_t)y * g_pitch;
        for (int x = 0; x < SCREEN_W; x++) put(row[x], c, 255);
    }
}

// The PlayStation face buttons as little keycaps: a disc with the symbol cut into it.
void pr_pad_key(float cx, float cy, float r, int key, uint32_t disc, uint32_t sym)
{
    pr_disc(cx, cy, r, disc);
    float t = r * 0.17f, k = r * 0.44f;
    switch (key) {
    case PAD_CROSS:
        pr_line(cx - k, cy - k, cx + k, cy + k, t, sym);
        pr_line(cx - k, cy + k, cx + k, cy - k, t, sym);
        break;
    case PAD_CIRCLE:
        pr_ring(cx, cy, k * 1.05f, t, sym);
        break;
    case PAD_SQUARE:
        pr_line(cx - k, cy - k, cx + k, cy - k, t, sym); pr_line(cx + k, cy - k, cx + k, cy + k, t, sym);
        pr_line(cx + k, cy + k, cx - k, cy + k, t, sym); pr_line(cx - k, cy + k, cx - k, cy - k, t, sym);
        break;
    case PAD_TRIANGLE: {
        float ty = cy - k * 1.1f, by = cy + k * 0.8f;
        pr_line(cx, ty, cx + k * 1.2f, by, t, sym);
        pr_line(cx + k * 1.2f, by, cx - k * 1.2f, by, t, sym);
        pr_line(cx - k * 1.2f, by, cx, ty, t, sym);
        break;
    }
    }
}

// ---------------------------------------------------------------- fonts and text

struct Font {
    std::string data;
    stbtt_fontinfo info;
    bool ok = false;
};
static Font g_font[F_FACES];

// The programme faces are cut down to Latin. These stand in, letter by letter, for what they can't print (Greek, Cyrillic).
enum { BACK_SERIF, BACK_BOLD, BACKS };
static Font g_back[BACKS];

struct Glyph {
    int w = 0, h = 0, xoff = 0, yoff = 0, idx = 0;
    float adv = 0;
    std::vector<unsigned char> bmp;
};
static std::map<uint64_t, Glyph> g_glyphs;

static int face_ok(int f) { return f >= 0 && f < F_FACES && g_font[f].ok ? f : (g_font[F_SERIF].ok ? (int)F_SERIF : 0); }

static uint32_t next_cp(const std::string& s, size_t& i)
{
    unsigned char c = (unsigned char)s[i++];
    if (c < 0x80) return c;
    int extra = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
    uint32_t cp = c & (0x3F >> extra);
    for (int k = 0; k < extra && i < s.size(); k++) cp = (cp << 6) | ((unsigned char)s[i++] & 0x3F);
    return cp;
}

// The font that draws `cp` for a face: the face itself, else its stand-in, else none. `idx` gets the glyph in it.
static Font* font_of(uint32_t cp, int face, int& idx)
{
    Font* list[2] = {&g_font[face], &g_back[face == F_GOTHIC || face == F_SERIF_B ? BACK_BOLD : BACK_SERIF]};
    for (Font* f : list)
        if (f->ok && (idx = stbtt_FindGlyphIndex(&f->info, (int)cp)) != 0) return f;
    idx = 0;
    return nullptr;
}

static bool has_glyph(uint32_t cp)
{
    int idx;
    for (int f = 0; f < F_FACES; f++)
        if (g_font[f].ok && !font_of(cp, f, idx)) return false;
    return true;
}

std::string pr_clean(const std::string& s, bool keep_nl)
{
    bool plain = true;
    for (unsigned char c : s) if (c >= 0x7F || (c < 0x20 && !(keep_nl && c == '\n'))) { plain = false; break; }
    if (plain) return s;
    std::string o;
    bool lost = false;
    for (size_t i = 0; i < s.size();) {
        uint32_t cp = next_cp(s, i);
        if (cp == 0xFE0F || cp == 0x200B || cp == 0x200D || cp == 0xFEFF || cp == 0x7F) continue;
        if (cp == '\n' && keep_nl) { o += '\n'; lost = false; continue; }
        if (cp < 0x20 || cp == 0xA0) cp = ' ';
        if (cp >= 0x20 && cp < 0x7F) { o += (char)cp; lost = false; continue; }
        if (has_glyph(cp)) {
            if (cp < 0x800) { o += (char)(0xC0 | (cp >> 6)); o += (char)(0x80 | (cp & 0x3F)); }
            else if (cp < 0x10000) { o += (char)(0xE0 | (cp >> 12)); o += (char)(0x80 | ((cp >> 6) & 0x3F)); o += (char)(0x80 | (cp & 0x3F)); }
            else { o += (char)(0xF0 | (cp >> 18)); o += (char)(0x80 | ((cp >> 12) & 0x3F)); o += (char)(0x80 | ((cp >> 6) & 0x3F)); o += (char)(0x80 | (cp & 0x3F)); }
            lost = false;
        } else if (!lost) { o += "\xC2\xB7"; lost = true; }
    }
    return o;
}

static const Glyph& glyph(uint32_t cp, int size, int face)
{
    uint64_t key = ((uint64_t)face << 48) | ((uint64_t)size << 32) | cp;
    auto it = g_glyphs.find(key);
    if (it != g_glyphs.end()) return it->second;
    Glyph g;
    if (cp < 0x20 || cp == 0x7F || cp == 0xFE0F || cp == 0x200B || cp == 0xFEFF) cp = ' ';
    if (cp == 0xA0) cp = ' ';
    int idx = 0;
    Font* use = font_of(cp, face, idx);
    if (!use) {
        use = &g_font[face];
        if (cp > 127 && use->ok) idx = stbtt_FindGlyphIndex(&use->info, '?');
    }
    Font& f = *use;
    float sc = stbtt_ScaleForMappingEmToPixels(&f.info, (float)size);
    g.idx = idx;
    if (f.ok) {
        int adv, lsb;
        stbtt_GetGlyphHMetrics(&f.info, idx, &adv, &lsb);
        g.adv = adv * sc;
        int x0, y0, x1, y1;
        stbtt_GetGlyphBitmapBox(&f.info, idx, sc, sc, &x0, &y0, &x1, &y1);
        g.w = x1 - x0; g.h = y1 - y0; g.xoff = x0; g.yoff = y0;
        if (g.w > 0 && g.h > 0) {
            g.bmp.resize((size_t)g.w * g.h);
            stbtt_MakeGlyphBitmap(&f.info, g.bmp.data(), g.w, g.h, g.w, sc, sc, idx);
        }
    }
    return g_glyphs[key] = g;
}

int pr_text_w(const std::string& raw, int size, int face, int tracking)
{
    face = face_ok(face);
    std::string s = pr_clean(raw);
    float w = 0;
    int n = 0;
    for (size_t i = 0; i < s.size(); n++) w += glyph(next_cp(s, i), size, face).adv + tracking;
    return n ? (int)(w - tracking + 0.5f) : 0;
}

int pr_text(int x, int base, const std::string& raw, int size, int face, uint32_t colour, int tracking)
{
    face = face_ok(face);
    std::string s = pr_clean(raw);
    float pen = (float)x;
    int n = 0;
    for (size_t i = 0; i < s.size(); n++) {
        const Glyph& g = glyph(next_cp(s, i), size, face);
        int gx = (int)floorf(pen + 0.5f) + g.xoff, gy = base + g.yoff;
        for (int yy = 0; yy < g.h; yy++) {
            int py = gy + yy;
            if (py < 0 || py >= SCREEN_H) continue;
            uint32_t* row = g_px + (size_t)py * g_pitch;
            for (int xx = 0; xx < g.w; xx++) {
                unsigned a = g.bmp[(size_t)yy * g.w + xx];
                int px = gx + xx;
                if (a && px >= 0 && px < SCREEN_W) put(row[px], colour, a);
            }
        }
        pen += g.adv + tracking;
    }
    return n ? (int)(pen - x - tracking + 0.5f) : 0;
}

int pr_text_right(int right, int base, const std::string& s, int size, int face, uint32_t colour, int tracking)
{
    int w = pr_text_w(s, size, face, tracking);
    pr_text(right - w, base, s, size, face, colour, tracking);
    return w;
}

int pr_text_center(int cx, int base, const std::string& s, int size, int face, uint32_t colour, int tracking)
{
    int w = pr_text_w(s, size, face, tracking);
    pr_text(cx - w / 2, base, s, size, face, colour, tracking);
    return w;
}

std::string pr_fit(const std::string& raw, int max_w, int size, int face, int tracking)
{
    std::string s = pr_clean(raw);
    if (pr_text_w(s, size, face, tracking) <= max_w) return s;
    std::vector<size_t> cuts;   // byte offsets of each character
    for (size_t i = 0; i < s.size();) { cuts.push_back(i); next_cp(s, i); }
    while (!cuts.empty()) {
        std::string t = s.substr(0, cuts.back());
        while (!t.empty() && t.back() == ' ') t.pop_back();
        t += "\xE2\x80\xA6";
        if (pr_text_w(t, size, face, tracking) <= max_w) return t;
        cuts.pop_back();
    }
    return "\xE2\x80\xA6";
}

std::vector<std::string> pr_wrap(const std::string& raw, int max_w, int size, int face, int max_lines)
{
    std::string text = pr_clean(raw, true);
    std::vector<std::string> lines;
    std::string cur;
    auto push = [&]() { lines.push_back(cur); cur.clear(); };
    size_t i = 0;
    while (i < text.size()) {
        if (text[i] == '\n') { push(); i++; continue; }
        size_t j = i;
        while (j < text.size() && text[j] != ' ' && text[j] != '\n') j++;
        std::string word = text.substr(i, j - i);
        std::string trial = cur.empty() ? word : cur + " " + word;
        if (!cur.empty() && pr_text_w(trial, size, face) > max_w) { push(); trial = word; }
        while (pr_text_w(trial, size, face) > max_w) {   // a word longer than the line: break it
            size_t k = 0, last = 0;
            while (k < trial.size()) {
                size_t st = k;
                next_cp(trial, k);
                if (pr_text_w(trial.substr(0, k), size, face) > max_w) { k = st; break; }
                last = k;
            }
            if (last == 0) last = std::min(trial.size(), (size_t)1);
            cur = trial.substr(0, last); push();
            trial = trial.substr(last);
        }
        cur = trial;
        i = j;
        while (i < text.size() && text[i] == ' ') i++;
    }
    if (!cur.empty() || lines.empty()) push();
    if ((int)lines.size() > max_lines) {
        lines.resize((size_t)max_lines);
        lines.back() = pr_fit(lines.back() + " \xE2\x80\xA6", max_w, size, face);   // there was more: say so once
    }
    return lines;
}

// ---------------------------------------------------------------- loading

static bool load_font(Font& f, const std::string& path)
{
    if (!read_text_file(path, f.data) || f.data.empty()) return false;
    const unsigned char* d = (const unsigned char*)f.data.data();
    f.ok = stbtt_InitFont(&f.info, d, stbtt_GetFontOffsetForIndex(d, 0)) != 0;
    return f.ok;
}

bool pr_load(const std::string& fonts_dir, const std::string& paper_png, std::string& err)
{
    static const char* names[F_FACES] = {"LeagueGothic-Regular.ttf", "Newsreader-Regular.ttf", "Newsreader-Bold.ttf", "Newsreader-Italic.ttf"};
    for (int i = 0; i < F_FACES; i++)
        if (!load_font(g_font[i], path_join(fonts_dir, names[i]))) { err = std::string("font missing from the package: ") + names[i]; return false; }
    static const char* stand_ins[BACKS] = {"SourceSerifPro-Regular.ttf", "SourceSerifPro-Semibold.ttf"};
    for (int i = 0; i < BACKS; i++)
        if (!load_font(g_back[i], path_join(fonts_dir, stand_ins[i]))) { err = std::string("font missing from the package: ") + stand_ins[i]; return false; }

    g_bg.assign((size_t)SCREEN_W * SCREEN_H, pal::paper);
    std::string d;
    if (read_text_file(paper_png, d) && !d.empty()) {
        int w = 0, h = 0, n = 0;
        unsigned char* t = stbi_load_from_memory((const unsigned char*)d.data(), (int)d.size(), &w, &h, &n, 4);
        if (t && w > 0 && h > 0) {
            // two layers of the grain tile, the second shifted and mirrored, so the repeat doesn't show on a big screen
            for (int pass = 0; pass < 2; pass++)
                for (int y = 0; y < SCREEN_H; y++)
                    for (int x = 0; x < SCREEN_W; x++) {
                        int tx = pass ? (w - 1 - (x + 41) % w) : x % w, ty = pass ? (y + 67) % h : y % h;
                        const unsigned char* q = t + ((size_t)ty * w + tx) * 4;
                        uint32_t c = ((uint32_t)(q[3] * (pass ? 3 : 4) / 4) << 24) | ((uint32_t)q[0] << 16) | ((uint32_t)q[1] << 8) | q[2];
                        put(g_bg[(size_t)y * SCREEN_W + x], c, 255);
                    }
        }
        if (t) stbi_image_free(t);
    }
    return true;
}

void pr_page()
{
    for (int y = 0; y < SCREEN_H; y++) memcpy(g_px + (size_t)y * g_pitch, g_bg.data() + (size_t)y * SCREEN_W, SCREEN_W * 4);
}

// ---------------------------------------------------------------- QR

bool pr_qr(int x, int y, int box, const std::string& text)
{
    try {
        qrcodegen::QrCode qr = qrcodegen::QrCode::encodeText(text.c_str(), qrcodegen::QrCode::Ecc::MEDIUM);
        int n = qr.getSize();
        int quiet = 2;
        int mod = box / (n + quiet * 2);
        if (mod < 3) return false;
        int side = mod * (n + quiet * 2);
        int ox = x + (box - side) / 2, oy = y + (box - side) / 2;
        pr_fill(ox, oy, side, side, pal::white);
        for (int j = 0; j < n; j++)
            for (int i = 0; i < n; i++)
                if (qr.getModule(i, j)) pr_fill(ox + (i + quiet) * mod, oy + (j + quiet) * mod, mod, mod, 0xFF111111u);
        return true;
    } catch (...) {
        return false;
    }
}

// ---------------------------------------------------------------- halftone

std::shared_ptr<Sprite> pr_halftone(const std::string& rgb, int size)
{
    auto sp = std::make_shared<Sprite>();
    sp->w = sp->h = size;
    sp->px.assign((size_t)size * size, 0);
    if (rgb.size() < 4) return sp;
    int w = (unsigned char)rgb[0] | ((unsigned char)rgb[1] << 8), h = (unsigned char)rgb[2] | ((unsigned char)rgb[3] << 8);
    if (w <= 0 || h <= 0 || rgb.size() < 4 + (size_t)w * h * 3) return sp;
    const unsigned char* px = (const unsigned char*)rgb.data() + 4;

    std::vector<float> acc((size_t)size * size * 4, 0.0f);   // premultiplied r, g, b (0..255) and alpha (0..1)
    float p = size / 24.0f, sc = std::max((float)size / w, (float)size / h);
    float ox = (size - w * sc) / 2, oy = (size - h * sc) / 2;
    auto at = [&](float x, float y, float* c) {
        int sx = std::max(0, std::min(w - 1, (int)floorf((x - ox) / sc))), sy = std::max(0, std::min(h - 1, (int)floorf((y - oy) / sc)));
        const unsigned char* q = px + ((size_t)sy * w + sx) * 3;
        c[0] = q[0]; c[1] = q[1]; c[2] = q[2];
    };
    auto dot = [&](float cx, float cy, float r, float cr, float cg, float cb) {
        int x0 = std::max(0, (int)floorf(cx - r - 1)), x1 = std::min(size - 1, (int)ceilf(cx + r + 1));
        int y0 = std::max(0, (int)floorf(cy - r - 1)), y1 = std::min(size - 1, (int)ceilf(cy + r + 1));
        for (int y = y0; y <= y1; y++)
            for (int x = x0; x <= x1; x++) {
                float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
                float cov = r + 0.5f - sqrtf(dx * dx + dy * dy);
                if (cov <= 0) continue;
                if (cov > 1) cov = 1;
                float* a = &acc[((size_t)y * size + x) * 4];
                a[0] = cr * cov + a[0] * (1 - cov);
                a[1] = cg * cov + a[1] * (1 - cov);
                a[2] = cb * cov + a[2] * (1 - cov);
                a[3] = cov + a[3] * (1 - cov);
            }
    };
    auto screen = [&](float angle, auto fn) {
        float c = cosf(angle) * p, s = sinf(angle) * p;
        int n = (int)ceilf(size * 1.42f / p) + 2;
        for (int u = -n; u <= n; u++)
            for (int v = -n; v <= n; v++) {
                float x = size / 2.0f + u * c - v * s, y = size / 2.0f + u * s + v * c;
                if (x < -p || y < -p || x > size + p || y > size + p) continue;
                fn(x, y);
            }
    };
    float rmax = p * 0.74f, thr = 0.45f * p / 3.0f;
    screen(0.78539816f, [&](float x, float y) {   // the colour screen, at 45 degrees
        float c[3];
        at(x, y, c);
        float lum = (0.299f * c[0] + 0.587f * c[1] + 0.114f * c[2]) / 255.0f;
        float d = powf(std::max(0.0f, 1 - lum), 0.8f) * 1.05f;
        float r = rmax * sqrtf(std::min(1.0f, d));
        if (r < thr) return;
        dot(x, y, r, c[0] * 0.78f, c[1] * 0.78f, c[2] * 0.78f);
    });
    screen(0.2617994f, [&](float x, float y) {   // the black screen, at 15
        float c[3];
        at(x + 0.7f * p / 3.0f, y + 0.5f * p / 3.0f, c);
        float lum = (0.299f * c[0] + 0.587f * c[1] + 0.114f * c[2]) / 255.0f;
        float d = (0.5f - lum) * 2;
        if (d <= 0) return;
        float r = rmax * 0.82f * sqrtf(std::min(1.0f, d));
        if (r < thr) return;
        dot(x, y, r, 27, 26, 23);
    });
    for (size_t i = 0; i < (size_t)size * size; i++) {
        const float* a = &acc[i * 4];
        uint32_t A = (uint32_t)(a[3] * 255.0f + 0.5f);
        if (!A) continue;
        sp->px[i] = (A << 24) | ((uint32_t)std::min(255.0f, a[0] + 0.5f) << 16) | ((uint32_t)std::min(255.0f, a[1] + 0.5f) << 8) | (uint32_t)std::min(255.0f, a[2] + 0.5f);
    }
    return sp;
}

void pr_blit(const Sprite& s, int x, int y)
{
    for (int yy = 0; yy < s.h; yy++) {
        int py = y + yy;
        if (py < 0 || py >= SCREEN_H) continue;
        uint32_t* row = g_px + (size_t)py * g_pitch;
        for (int xx = 0; xx < s.w; xx++) {
            uint32_t q = s.px[(size_t)yy * s.w + xx];
            int px = x + xx;
            if (!(q >> 24) || px < 0 || px >= SCREEN_W) continue;
            uint32_t ia = 255 - (q >> 24), d = row[px];
            uint32_t r = std::min(255u, ((q >> 16) & 255) + div255(((d >> 16) & 255) * ia));
            uint32_t g = std::min(255u, ((q >> 8) & 255) + div255(((d >> 8) & 255) * ia));
            uint32_t b = std::min(255u, (q & 255) + div255((d & 255) * ia));
            row[px] = 0xFF000000u | (r << 16) | (g << 8) | b;
        }
    }
}
