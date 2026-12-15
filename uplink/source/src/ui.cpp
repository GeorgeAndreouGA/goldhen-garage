#include "ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <unistd.h>
#include <map>
#include <deque>

#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "../third_party/stb_truetype.h"

#ifdef __PS4__
#include <SDL2/SDL.h>
#include <orbis/Pad.h>
#include <orbis/ImeDialog.h>
#include <orbis/UserService.h>
#include "platform.h"
#endif

// ---------------------------------------------------------------- framebuffer

static uint32_t* g_px = nullptr;
static int g_pitch = SCREEN_W;   // in pixels

#ifdef __PS4__
static SDL_Window* g_win = nullptr;
static SDL_Surface* g_surf = nullptr;
static int g_pad = -1;
#else
static std::vector<uint32_t> g_host_fb;
#endif

// ---------------------------------------------------------------- fonts

struct Font {
    std::string data;
    stbtt_fontinfo info;
    bool ok = false;
};
static Font g_font[3];   // mono, mono bold, display

struct Glyph {
    int w = 0, h = 0, xoff = 0, yoff = 0, adv = 0;
    std::vector<unsigned char> bmp;
};
static std::map<uint64_t, Glyph> g_glyphs;

static const Glyph& glyph(uint32_t cp, int size, int face)
{
    uint64_t key = ((uint64_t)face << 40) | ((uint64_t)size << 24) | cp;
    auto it = g_glyphs.find(key);
    if (it != g_glyphs.end()) return it->second;
    Font& f = g_font[face >= 0 && face < 3 && g_font[face].ok ? face : 0];
    Glyph g;
    float sc = stbtt_ScaleForPixelHeight(&f.info, (float)size);
    int idx = stbtt_FindGlyphIndex(&f.info, (int)cp);
    if (idx == 0 && cp > 127) idx = stbtt_FindGlyphIndex(&f.info, '?');
    int adv, lsb;
    stbtt_GetGlyphHMetrics(&f.info, idx, &adv, &lsb);
    g.adv = (int)(adv * sc + 0.5f);
    int x0, y0, x1, y1;
    stbtt_GetGlyphBitmapBox(&f.info, idx, sc, sc, &x0, &y0, &x1, &y1);
    g.w = x1 - x0;
    g.h = y1 - y0;
    g.xoff = x0;
    int asc, desc, gap;
    stbtt_GetFontVMetrics(&f.info, &asc, &desc, &gap);
    g.yoff = (int)(asc * sc) + y0;
    if (g.w > 0 && g.h > 0) {
        g.bmp.resize((size_t)g.w * g.h);
        stbtt_MakeGlyphBitmap(&f.info, g.bmp.data(), g.w, g.h, g.w, sc, sc, idx);
    }
    return g_glyphs[key] = g;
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

static bool load_font(Font& f, const std::string& path)
{
    if (!read_text_file(path, f.data)) return false;
    const unsigned char* d = (const unsigned char*)f.data.data();
    f.ok = stbtt_InitFont(&f.info, d, stbtt_GetFontOffsetForIndex(d, 0)) != 0;
    return f.ok;
}

// ---------------------------------------------------------------- drawing

void ui_fill(int x, int y, int w, int h, uint32_t color)
{
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > SCREEN_W) w = SCREEN_W - x;
    if (y + h > SCREEN_H) h = SCREEN_H - y;
    if (w <= 0 || h <= 0) return;
    uint32_t a = color >> 24;
    for (int yy = y; yy < y + h; yy++) {
        uint32_t* row = g_px + (size_t)yy * g_pitch + x;
        if (a == 255) {
            for (int xx = 0; xx < w; xx++) row[xx] = color;
        } else {
            for (int xx = 0; xx < w; xx++) {
                uint32_t d = row[xx];
                uint32_t r = (((color >> 16) & 255) * a + ((d >> 16) & 255) * (255 - a)) / 255;
                uint32_t g = (((color >> 8) & 255) * a + ((d >> 8) & 255) * (255 - a)) / 255;
                uint32_t b = ((color & 255) * a + (d & 255) * (255 - a)) / 255;
                row[xx] = 0xFF000000u | (r << 16) | (g << 8) | b;
            }
        }
    }
}

void ui_frame_rect(int x, int y, int w, int h, uint32_t color, int t)
{
    ui_fill(x, y, w, t, color);
    ui_fill(x, y + h - t, w, t, color);
    ui_fill(x, y, t, h, color);
    ui_fill(x + w - t, y, t, h, color);
}

int ui_text_width(const std::string& s, int size, int bold)
{
    int w = 0;
    for (size_t i = 0; i < s.size();) w += glyph(next_cp(s, i), size, bold).adv;
    return w;
}

int ui_text(int x, int y, const std::string& s0, int size, uint32_t color, int bold, int max_w)
{
    std::string s = s0;
    if (max_w > 0 && ui_text_width(s, size, bold) > max_w) {
        // Trim with an ellipsis
        int ell = ui_text_width("...", size, bold);
        while (!s.empty() && ui_text_width(s, size, bold) + ell > max_w) {
            s.pop_back();
            while (!s.empty() && ((unsigned char)s.back() & 0xC0) == 0x80) s.pop_back();
        }
        s += "...";
    }
    int pen = x;
    uint32_t cr = (color >> 16) & 255, cg = (color >> 8) & 255, cb = color & 255;
    for (size_t i = 0; i < s.size();) {
        const Glyph& g = glyph(next_cp(s, i), size, bold);
        for (int gy = 0; gy < g.h; gy++) {
            int py = y + g.yoff + gy;
            if (py < 0 || py >= SCREEN_H) continue;
            for (int gx = 0; gx < g.w; gx++) {
                int px = pen + g.xoff + gx;
                if (px < 0 || px >= SCREEN_W) continue;
                uint32_t a = g.bmp[(size_t)gy * g.w + gx];
                if (!a) continue;
                uint32_t& d = g_px[(size_t)py * g_pitch + px];
                uint32_t r = (cr * a + ((d >> 16) & 255) * (255 - a)) / 255;
                uint32_t gg = (cg * a + ((d >> 8) & 255) * (255 - a)) / 255;
                uint32_t b = (cb * a + (d & 255) * (255 - a)) / 255;
                d = 0xFF000000u | (r << 16) | (gg << 8) | b;
            }
        }
        pen += g.adv;
    }
    return pen - x;
}

void ui_text_center(int cx, int y, const std::string& s, int size, uint32_t color, int bold)
{
    ui_text(cx - ui_text_width(s, size, bold) / 2, y, s, size, color, bold);
}

// Distance from point to segment, for the anti-aliased button outlines.
static float seg_dist(float px, float py, float ax, float ay, float bx, float by)
{
    float dx = bx - ax, dy = by - ay;
    float t = ((px - ax) * dx + (py - ay) * dy) / (dx * dx + dy * dy);
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    float qx = ax + t * dx - px, qy = ay + t * dy - py;
    return sqrtf(qx * qx + qy * qy);
}

void ui_button_icon(int x, int y, int size, uint32_t btn, uint32_t color)
{
    float c = size / 2.0f, r = size * 0.36f, th = size * 0.085f;
    float pts[4][2];
    int n = 0;
    if (btn == BTN_SQUARE) {
        float h = size * 0.30f;
        float q[4][2] = {{c - h, c - h}, {c + h, c - h}, {c + h, c + h}, {c - h, c + h}};
        memcpy(pts, q, sizeof(q)); n = 4;
    } else if (btn == BTN_TRIANGLE) {
        float q[3][2] = {{c, c - r}, {c + r * 0.95f, c + r * 0.62f}, {c - r * 0.95f, c + r * 0.62f}};
        memcpy(pts, q, sizeof(q)); n = 3;
    }
    uint32_t cr = (color >> 16) & 255, cg = (color >> 8) & 255, cb = color & 255;
    for (int py = 0; py < size; py++) {
        int sy = y + py;
        if (sy < 0 || sy >= SCREEN_H) continue;
        for (int px = 0; px < size; px++) {
            int sx = x + px;
            if (sx < 0 || sx >= SCREEN_W) continue;
            float fx = px + 0.5f, fy = py + 0.5f, d = 1e9f;
            if (btn == BTN_CIRCLE) d = fabsf(sqrtf((fx - c) * (fx - c) + (fy - c) * (fy - c)) - r * 0.85f);
            else if (btn == BTN_CROSS) {
                float k = r * 0.78f;
                d = fminf(seg_dist(fx, fy, c - k, c - k, c + k, c + k), seg_dist(fx, fy, c - k, c + k, c + k, c - k));
            } else if (n) {
                for (int i = 0; i < n; i++)
                    d = fminf(d, seg_dist(fx, fy, pts[i][0], pts[i][1], pts[(i + 1) % n][0], pts[(i + 1) % n][1]));
            } else continue;
            float a = th + 0.5f - d;
            if (a <= 0) continue;
            if (a > 1) a = 1;
            uint32_t ai = (uint32_t)(a * 255);
            uint32_t& dp = g_px[(size_t)sy * g_pitch + sx];
            uint32_t rr = (cr * ai + ((dp >> 16) & 255) * (255 - ai)) / 255;
            uint32_t gg = (cg * ai + ((dp >> 8) & 255) * (255 - ai)) / 255;
            uint32_t bb = (cb * ai + (dp & 255) * (255 - ai)) / 255;
            dp = 0xFF000000u | (rr << 16) | (gg << 8) | bb;
        }
    }
}

// ---------------------------------------------------------------- input

static uint32_t g_prev = 0;
static int g_hold = 0;
static std::deque<uint32_t> g_injected;
static std::deque<std::string> g_injected_text;

void ui_inject_buttons(uint32_t b) { g_injected.push_back(b); }
void ui_inject_text(const std::string& s) { g_injected_text.push_back(s); }

static uint32_t read_raw()
{
#ifdef __PS4__
    if (g_pad < 0) return 0;
    OrbisPadData d;
    memset(&d, 0, sizeof(d));
    if (scePadReadState(g_pad, &d) < 0 || !d.connected) return 0;
    uint32_t b = 0, s = d.buttons;
    if (s & ORBIS_PAD_BUTTON_UP) b |= BTN_UP;
    if (s & ORBIS_PAD_BUTTON_DOWN) b |= BTN_DOWN;
    if (s & ORBIS_PAD_BUTTON_LEFT) b |= BTN_LEFT;
    if (s & ORBIS_PAD_BUTTON_RIGHT) b |= BTN_RIGHT;
    if (s & ORBIS_PAD_BUTTON_CROSS) b |= BTN_CROSS;
    if (s & ORBIS_PAD_BUTTON_CIRCLE) b |= BTN_CIRCLE;
    if (s & ORBIS_PAD_BUTTON_SQUARE) b |= BTN_SQUARE;
    if (s & ORBIS_PAD_BUTTON_TRIANGLE) b |= BTN_TRIANGLE;
    if (s & ORBIS_PAD_BUTTON_L1) b |= BTN_L1;
    if (s & ORBIS_PAD_BUTTON_R1) b |= BTN_R1;
    if (s & ORBIS_PAD_BUTTON_OPTIONS) b |= BTN_OPTIONS;
    // Left stick works like the d-pad
    if (d.leftStick.y < 40) b |= BTN_UP;
    if (d.leftStick.y > 215) b |= BTN_DOWN;
    return b;
#else
    return 0;
#endif
}

#ifndef __PS4__
// Host test build: NETSAVE_SCRIPT drives the UI. Tokens separated by spaces:
//   U D L R X O S T (buttons: up down left right cross circle square triangle), 1 (L1), 2 (R1)
//   W (wait one frame)  Wn (wait n frames)  @name (save screenshot name.ppm)  'text (answer next keyboard prompt)
// When the script runs out, the program exits.
static bool g_script_loaded = false;
static std::deque<std::string> g_script;
static int g_wait = 0;

static uint32_t script_next()
{
    if (!g_script_loaded) {
        g_script_loaded = true;
        const char* sc = getenv("NETSAVE_SCRIPT");
        if (!sc) return 0;
        std::string s = sc, tok;
        size_t i = 0;
        while (i <= s.size()) {
            if (i == s.size() || s[i] == ' ') { if (!tok.empty()) g_script.push_back(tok); tok.clear(); }
            else tok += s[i];
            i++;
        }
    }
    if (g_wait > 0) { g_wait--; return 0; }
    while (!g_script.empty()) {
        std::string t = g_script.front();
        g_script.pop_front();
        if (t[0] == '@') { ui_screenshot(t.substr(1) + ".ppm"); continue; }
        if (t[0] == '\'') { g_injected_text.push_back(t.substr(1)); continue; }
        if (t[0] == 'W') { g_wait = t.size() > 1 ? atoi(t.c_str() + 1) - 1 : 0; return 0; }
        switch (t[0]) {
        case 'U': return BTN_UP; case 'D': return BTN_DOWN; case 'L': return BTN_LEFT; case 'R': return BTN_RIGHT;
        case 'X': return BTN_CROSS; case 'O': return BTN_CIRCLE; case 'S': return BTN_SQUARE; case 'T': return BTN_TRIANGLE;
        case '1': return BTN_L1; case '2': return BTN_R1;
        }
    }
    if (getenv("NETSAVE_SCRIPT")) { logf("script finished"); exit(0); }
    return 0;
}

// A keyboard prompt opened: take the next 'text token from the script, if it is next in line.
static void script_next_text()
{
    if (g_injected_text.empty() && !g_script.empty() && g_script.front()[0] == '\'') {
        g_injected_text.push_back(g_script.front().substr(1));
        g_script.pop_front();
    }
}
#endif

uint32_t ui_buttons()
{
    if (!g_injected.empty()) {
        uint32_t b = g_injected.front();
        g_injected.pop_front();
        return b;
    }
#ifndef __PS4__
    return script_next();
#endif
    uint32_t cur = read_raw();
    uint32_t pressed = cur & ~g_prev;
    const uint32_t rep = BTN_UP | BTN_DOWN | BTN_LEFT | BTN_RIGHT;
    if (cur & rep & g_prev) {
        // Auto-repeat after ~0.4 s, then every 2 frames
        if (++g_hold > 12 && (g_hold % 2) == 0) pressed |= cur & rep;
    } else g_hold = 0;
    g_prev = cur;
    return pressed;
}

// ---------------------------------------------------------------- frame

void ui_begin_frame() { ui_fill(0, 0, SCREEN_W, SCREEN_H, C_BG); }

void ui_end_frame()
{
#ifdef __PS4__
    SDL_UpdateWindowSurface(g_win);
#endif
    // ~30 fps is plenty for menus and keeps the CPU free for transfers
    usleep(33000);
}

bool ui_load_fonts(const std::string& font_dir, std::string& err)
{
    if (g_font[F_MONO].ok) return true;
    if (!load_font(g_font[F_MONO], path_join(font_dir, "IBMPlexMono-Regular.ttf"))) {
        err = "Font missing: " + path_join(font_dir, "IBMPlexMono-Regular.ttf");
        return false;
    }
    load_font(g_font[F_MONO_BOLD], path_join(font_dir, "IBMPlexMono-SemiBold.ttf"));
    load_font(g_font[F_DISPLAY], path_join(font_dir, "ArchivoBlack-Regular.ttf"));
    return true;
}

bool ui_init(const std::string& font_dir, std::string& err)
{
    if (!ui_load_fonts(font_dir, err)) return false;
#ifdef __PS4__
    if (SDL_Init(SDL_INIT_VIDEO) != 0) { err = std::string("SDL_Init: ") + SDL_GetError(); return false; }
    g_win = SDL_CreateWindow("netsave", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, SCREEN_W, SCREEN_H, 0);
    if (!g_win) { err = std::string("SDL_CreateWindow: ") + SDL_GetError(); return false; }
    g_surf = SDL_GetWindowSurface(g_win);
    if (!g_surf) { err = std::string("SDL_GetWindowSurface: ") + SDL_GetError(); return false; }
    g_px = (uint32_t*)g_surf->pixels;
    g_pitch = g_surf->pitch / 4;
    scePadInit();
    g_pad = scePadOpen(platform_initial_user(), 0, 0, NULL);
    if (g_pad < 0) logf("scePadOpen failed: 0x%08x", g_pad);
#else
    g_host_fb.assign((size_t)SCREEN_W * SCREEN_H, C_BG);
    g_px = g_host_fb.data();
    g_pitch = SCREEN_W;
#endif
    return true;
}

void ui_shutdown()
{
#ifdef __PS4__
    if (g_pad >= 0) scePadClose(g_pad);
    if (g_win) SDL_DestroyWindow(g_win);
    SDL_Quit();
#endif
}

bool ui_screenshot(const std::string& path)
{
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) return false;
    fprintf(f, "P6\n%d %d\n255\n", SCREEN_W, SCREEN_H);
    std::vector<unsigned char> row((size_t)SCREEN_W * 3);
    for (int y = 0; y < SCREEN_H; y++) {
        for (int x = 0; x < SCREEN_W; x++) {
            uint32_t p = g_px[(size_t)y * g_pitch + x];
            row[x * 3] = (p >> 16) & 255; row[x * 3 + 1] = (p >> 8) & 255; row[x * 3 + 2] = p & 255;
        }
        fwrite(row.data(), 1, row.size(), f);
    }
    fclose(f);
    return true;
}

// ---------------------------------------------------------------- on-screen keyboard

#ifdef __PS4__
static std::vector<uint16_t> to_utf16(const std::string& s)
{
    std::vector<uint16_t> o;
    for (size_t i = 0; i < s.size();) {
        uint32_t cp = next_cp(s, i);
        if (cp >= 0x10000) { cp -= 0x10000; o.push_back((uint16_t)(0xD800 + (cp >> 10))); o.push_back((uint16_t)(0xDC00 + (cp & 0x3FF))); }
        else o.push_back((uint16_t)cp);
    }
    o.push_back(0);
    return o;
}

static std::string from_utf16(const uint16_t* s)
{
    std::string o;
    for (; *s; s++) {
        uint32_t cp = *s;
        if (cp >= 0xD800 && cp < 0xDC00 && s[1] >= 0xDC00 && s[1] < 0xE000) { cp = 0x10000 + ((cp - 0xD800) << 10) + (s[1] - 0xDC00); s++; }
        if (cp < 0x80) o += (char)cp;
        else if (cp < 0x800) { o += (char)(0xC0 | (cp >> 6)); o += (char)(0x80 | (cp & 0x3F)); }
        else if (cp < 0x10000) { o += (char)(0xE0 | (cp >> 12)); o += (char)(0x80 | ((cp >> 6) & 0x3F)); o += (char)(0x80 | (cp & 0x3F)); }
        else { o += (char)(0xF0 | (cp >> 18)); o += (char)(0x80 | ((cp >> 12) & 0x3F)); o += (char)(0x80 | ((cp >> 6) & 0x3F)); o += (char)(0x80 | (cp & 0x3F)); }
    }
    return o;
}
#endif

bool ui_text_input(const std::string& title, std::string& value, bool password, bool numeric)
{
#ifdef __PS4__
    const int MAXLEN = 255;
    // The PS4 IME works in UTF-16; wchar_t in this toolchain is 32-bit, so use uint16_t buffers.
    static uint16_t buf[MAXLEN + 1];
    std::vector<uint16_t> init = to_utf16(value);
    memset(buf, 0, sizeof(buf));
    for (size_t i = 0; i < init.size() && i < (size_t)MAXLEN; i++) buf[i] = init[i];
    std::vector<uint16_t> t16 = to_utf16(title);

    OrbisImeDialogSetting p;
    memset(&p, 0, sizeof(p));
    p.userId = (uint32_t)platform_initial_user();
    p.type = numeric ? ORBIS_TYPE_NUMBER : ORBIS_TYPE_BASIC_LATIN;
    p.maxTextLength = MAXLEN;
    p.inputTextBuffer = (wchar_t*)buf;
    p.title = (const wchar_t*)t16.data();
    p.posx = SCREEN_W / 2;
    p.posy = SCREEN_H / 2;
    p.horizontalAlignment = ORBIS_H_CENTER;
    p.verticalAlignment = ORBIS_V_CENTER;
    p.enterLabel = ORBIS_BUTTON_LABEL_DEFAULT;
    // Option bits (the OpenOrbis headers only expose the raw field): 0x02 no auto-capitalisation,
    // 0x04 password, 0x20 don't learn the text. Password needs the BASIC_LATIN type.
    p.option = 0x02 | 0x20 | (password && !numeric ? 0x04 : 0);
    int rc = sceImeDialogInit(&p, NULL);
    if (rc < 0) {
        logf("sceImeDialogInit failed: 0x%08x", rc);
        return false;
    }
    bool ok = false;
    for (;;) {
        OrbisDialogStatus st = sceImeDialogGetStatus();
        if (st == ORBIS_DIALOG_STATUS_STOPPED) {
            OrbisDialogResult res;
            memset(&res, 0, sizeof(res));
            sceImeDialogGetResult(&res);
            ok = res.endstatus == ORBIS_DIALOG_OK;
            break;
        }
        if (st == ORBIS_DIALOG_STATUS_NONE) break;
        ui_end_frame();   // keep presenting so the system keyboard is drawn over our screen
    }
    sceImeDialogTerm();
    g_prev = read_raw();  // don't treat the button that closed the keyboard as a new press
    if (ok) value = password ? from_utf16(buf) : trim(from_utf16(buf));
    return ok;
#else
    (void)title; (void)numeric; (void)password;
    script_next_text();
    if (g_injected_text.empty()) return false;
    value = g_injected_text.front();
    g_injected_text.pop_front();
    return true;
#endif
}
