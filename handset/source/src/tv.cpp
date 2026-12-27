#include "tv.h"
#include "print.h"
#include "app.h"
#include "platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>
#include <algorithm>
#include <deque>
#include <map>

#ifdef __PS4__
#include <SDL2/SDL.h>
#include <orbis/Pad.h>
#endif

// ---------------------------------------------------------------- video and input

static uint32_t* g_px = nullptr;
static int g_pitch = SCREEN_W;
#ifdef __PS4__
static SDL_Window* g_win = nullptr;
static SDL_Surface* g_surf = nullptr;
static int g_pad = -1;
#else
static std::vector<uint32_t> g_host_fb;
#endif
static bool g_quit = false;
static std::string g_error;

enum Button : uint32_t {
    BTN_UP = 1 << 0, BTN_DOWN = 1 << 1, BTN_LEFT = 1 << 2, BTN_RIGHT = 1 << 3,
    BTN_CROSS = 1 << 4, BTN_CIRCLE = 1 << 5, BTN_SQUARE = 1 << 6, BTN_TRIANGLE = 1 << 7,
    BTN_L1 = 1 << 8, BTN_R1 = 1 << 9, BTN_OPTIONS = 1 << 10,
};

static uint32_t g_prev = 0;
static int g_hold = 0;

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
    if (d.leftStick.y < 40) b |= BTN_UP;
    if (d.leftStick.y > 215) b |= BTN_DOWN;
    if (d.leftStick.x < 40) b |= BTN_LEFT;
    if (d.leftStick.x > 215) b |= BTN_RIGHT;
    return b;
#else
    return 0;
#endif
}

#ifndef __PS4__
// Host test build: HANDSET_SCRIPT drives the screen. Tokens separated by spaces:
//   U D L R X O S T (up down left right cross circle square triangle), 1 (L1), 2 (R1)
//   Wn (wait n frames)  @name (save name.ppm)  Q (quit)
static std::deque<std::string> g_script;
static bool g_script_loaded = false;
static int g_wait = 0;

static uint32_t script_next()
{
    if (!g_script_loaded) {
        g_script_loaded = true;
        const char* sc = getenv("HANDSET_SCRIPT");
        if (!sc) return 0;
        std::string s = sc, tok;
        for (size_t i = 0; i <= s.size(); i++) {
            if (i == s.size() || s[i] == ' ') { if (!tok.empty()) g_script.push_back(tok); tok.clear(); }
            else tok += s[i];
        }
    }
    if (g_wait > 0) { g_wait--; return 0; }
    while (!g_script.empty()) {
        std::string t = g_script.front();
        g_script.pop_front();
        if (t[0] == '@') { tv_screenshot(t.substr(1) + ".ppm"); continue; }
        if (t[0] == 'W') { g_wait = t.size() > 1 ? atoi(t.c_str() + 1) - 1 : 0; return 0; }
        if (t[0] == 'Q') { g_quit = true; return 0; }
        switch (t[0]) {
        case 'U': return BTN_UP; case 'D': return BTN_DOWN; case 'L': return BTN_LEFT; case 'R': return BTN_RIGHT;
        case 'X': return BTN_CROSS; case 'O': return BTN_CIRCLE; case 'S': return BTN_SQUARE; case 'T': return BTN_TRIANGLE;
        case '1': return BTN_L1; case '2': return BTN_R1;
        }
    }
    if (g_script_loaded && getenv("HANDSET_SCRIPT")) g_quit = true;
    return 0;
}
#endif

static uint32_t buttons()
{
#ifndef __PS4__
    return script_next();
#else
    uint32_t cur = read_raw();
    uint32_t pressed = cur & ~g_prev;
    const uint32_t rep = BTN_UP | BTN_DOWN | BTN_LEFT | BTN_RIGHT;
    if (cur & rep & g_prev) {
        if (++g_hold > 12 && (g_hold % 3) == 0) pressed |= cur & rep;   // auto-repeat after ~0.4 s
    } else g_hold = 0;
    g_prev = cur;
    return pressed;
#endif
}

bool tv_init(std::string& err)
{
#ifdef __PS4__
    if (SDL_Init(SDL_INIT_VIDEO) != 0) { err = std::string("SDL_Init: ") + SDL_GetError(); return false; }
    g_win = SDL_CreateWindow("handset", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, SCREEN_W, SCREEN_H, 0);
    if (!g_win) { err = std::string("SDL_CreateWindow: ") + SDL_GetError(); return false; }
    g_surf = SDL_GetWindowSurface(g_win);
    if (!g_surf) { err = std::string("SDL_GetWindowSurface: ") + SDL_GetError(); return false; }
    g_px = (uint32_t*)g_surf->pixels;
    g_pitch = g_surf->pitch / 4;
    pr_target(g_px, g_pitch);
    scePadInit();
    g_pad = scePadOpen(platform_initial_user(), 0, 0, NULL);
    if (g_pad < 0) logf("scePadOpen failed: 0x%08x", g_pad);
#else
    (void)err;
    g_host_fb.assign((size_t)SCREEN_W * SCREEN_H, 0xFF000000u);
    g_px = g_host_fb.data();
    g_pitch = SCREEN_W;
    pr_target(g_px, g_pitch);
#endif
    return true;
}

void tv_shutdown()
{
#ifdef __PS4__
    if (g_pad >= 0) scePadClose(g_pad);
    if (g_win) SDL_DestroyWindow(g_win);
    SDL_Quit();
#endif
}

bool tv_wants_quit() { return g_quit; }
void tv_set_error(const std::string& msg) { g_error = msg; }

bool tv_screenshot(const std::string& path)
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

// ---------------------------------------------------------------- helpers

static std::string hhmm(int64_t ts)
{
    time_t t = (time_t)ts + (time_t)g.tz_min * 60;
    struct tm tmv;
    gmtime_r(&t, &tmv);
    return strf("%02d:%02d", tmv.tm_hour, tmv.tm_min);
}

static const char* DAYS[] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};
static const char* MONTHS[] = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};

static std::string upper(std::string s) { for (auto& c : s) if (c >= 'a' && c <= 'z') c = (char)(c - 32); return s; }

static std::string fmt_speed(double bps) { return human_size((uint64_t)bps) + "/s"; }

// ---------------------------------------------------------------- state

enum { P_HOME = 100, P_GAMES = 200, P_FILES = 300, P_NOTES = 400 };
static const int PAGES[4] = {P_HOME, P_GAMES, P_FILES, P_NOTES};

static int g_page = P_HOME;
static int g_sel_game = 0, g_sel_file = 0, g_sel_note = 0, g_note_top = 0;

struct Modal {
    bool on = false;
    int kind = 0;                    // 1 start a title, 2 install a package, 3 delete a file, 4 delete a note
    std::string head, line1, line2, arg;
    int id = 0;
};
static Modal g_modal;

struct FileRow { std::string path, name; uint64_t size = 0; int64_t mtime = 0; bool pkg = false; bool in_pkg_dir = false; };
static std::vector<FileRow> g_files;
static double g_files_t = -100;

static void go_page(int p) { g_page = p; }

static void scan_files()
{
    g_files.clear();
    const char* dirs[] = {"/data/handset/inbox", "/data/pkg"};
    for (const char* d : dirs) {
        std::vector<LocalEntry> ents;
        if (!local_list(platform_path(d), ents)) continue;
        for (auto& e : ents) {
            if (e.dir) continue;
            if (e.name.size() > 5 && e.name.compare(e.name.size() - 5, 5, ".part") == 0) continue;
            FileRow f;
            f.path = path_join(d, e.name);
            f.name = e.name;
            f.size = e.size;
            struct stat st;
            if (stat(platform_path(f.path).c_str(), &st) == 0) f.mtime = (int64_t)st.st_mtime;
            f.pkg = e.name.size() > 4 && strcasecmp(e.name.c_str() + e.name.size() - 4, ".pkg") == 0;
            f.in_pkg_dir = strcmp(d, "/data/pkg") == 0;
            g_files.push_back(f);
        }
    }
    std::sort(g_files.begin(), g_files.end(), [](const FileRow& a, const FileRow& b) { return a.mtime > b.mtime; });
    if (g_files.size() > 60) g_files.resize(60);
}

// ---------------------------------------------------------------- snapshot of shared state

struct Snap {
    uint32_t rev = 0;
    std::vector<Game> games;
    std::vector<Note> notes;       // newest first
    std::vector<Transfer> transfers;
    std::vector<Event> events;     // newest first
    std::string key, ip, fw, launching;
    int port = 0;
    int phones = 0;
    double launch_t = 0;
};
static Snap S;

static void take_snapshot()
{
    Lock l(g.m);
    if (g.rev != S.rev) {   // the big lists are only copied when something changed
        S.rev = g.rev;
        S.games = g.games;
        S.notes.assign(g.notes.rbegin(), g.notes.rend());
        S.transfers = g.transfers;
        S.events.assign(g.events.rbegin(), g.events.rend());
        S.key = g.key; S.ip = g.ip; S.fw = g.fw; S.port = g.port;
    }
    S.launching = g.launching; S.launch_t = g.launch_t;
    double t = now_s();
    int n = 0;
    for (auto& c : g.clients) if (!c.gone && t - c.last_seen < 8) n++;
    S.phones = n;
}

// ---------------------------------------------------------------- page furniture

static const int MX = 96, MR = 1824;       // left and right edge of the printed area (inside the TV's overscan)
static const int BAR_Y = 944;              // the tab bar starts here

static uint32_t section_ink(int page)
{
    switch (page) {
    case P_GAMES: return pal::red;
    case P_FILES: return pal::blue;
    case P_NOTES: return pal::green;
    }
    return pal::ink;
}

static void masthead()
{
    time_t now = time(nullptr) + (time_t)g.tz_min * 60;
    struct tm tmv;
    gmtime_r(&now, &tmv);
    pr_text(MX - 4, 134, "HANDSET", 108, F_GOTHIC, pal::ink, 2);
    int w = pr_text_right(MR, 128, strf("%02d:%02d", tmv.tm_hour, tmv.tm_min), 66, F_GOTHIC, pal::ink, 2);
    pr_text_right(MR - w - 30, 126, strf("%s %d %s", DAYS[tmv.tm_wday], tmv.tm_mday, MONTHS[tmv.tm_mon]), 36, F_GOTHIC, pal::grey, 3);
    pr_rule2(MX, MR, 150, pal::ink);
}

// The title of a section: a small label above, the name in the section's ink, a line of italic, and a rule.
static void section_head(int page, const char* label, const char* title, const char* deck, const std::string& count)
{
    uint32_t c = section_ink(page);
    pr_text(MX, 190, label, 26, F_GOTHIC, pal::grey, 4);
    if (!count.empty()) pr_text_right(MR, 190, count, 26, F_GOTHIC, pal::grey, 4);
    int w = pr_text(MX - 2, 276, title, 96, F_GOTHIC, c, 2);
    pr_text(MX + w + 34, 272, deck, 34, F_SERIF_I, pal::grey);
    pr_fill(MX, 288, MR - MX, 4, c);
    pr_fill(MX, 297, MR - MX, 1, c);
}

struct Hint { int key; const char* label; };   // key: a PAD_ value, or -1 for the L1 R1 pair

static int hint_w(const Hint& h) { return (h.key >= 0 ? 44 : 120) + 14 + pr_text_w(h.label, 34, F_GOTHIC, 3); }

static void draw_hints(const std::vector<Hint>& hs)
{
    int total = 0;
    for (auto& h : hs) total += hint_w(h) + 40;
    total -= 40;
    int x = MR - total;
    for (auto& h : hs) {
        if (h.key >= 0) {
            pr_pad_key((float)(x + 22), 985.0f, 22.0f, h.key, pal::ink, pal::paper);
            x += 44;
        } else {
            for (int i = 0; i < 2; i++) {
                int bx = x + i * 66;
                pr_round(bx, 968, 54, 36, 10, pal::ink);
                pr_text_center(bx + 27, 995, i ? "R1" : "L1", 27, F_GOTHIC, pal::paper, 1);
            }
            x += 120;
        }
        x += 14;
        x += pr_text(x, 996, h.label, 34, F_GOTHIC, pal::grey, 3) + 40;
    }
}

// The bottom bar: the four sections as tabs (the current one filled in its ink) and what the buttons do here.
static void tab_bar(int page)
{
    static const char* names[4] = {"FRONT", "GAMES", "FILES", "NOTES"};
    pr_fill(MX, BAR_Y, MR - MX, 2, pal::ink);
    int active = 0;
    for (auto& t : S.transfers) if (!t.finished && !t.failed) active++;
    for (int i = 0; i < 4; i++) {
        int x = MX + i * 200;
        bool cur = PAGES[i] == page;
        if (cur) pr_fill(x, BAR_Y + 2, 200, 80, section_ink(PAGES[i]));
        else if (i) pr_fill(x, BAR_Y + 14, 1, 56, pal::faint);
        pr_text_center(x + 100, BAR_Y + 58, names[i], 42, F_GOTHIC, cur ? pal::paper : pal::grey, 4);
        if (PAGES[i] == P_FILES && active) {
            pr_disc((float)(x + 178), (float)(BAR_Y + 24), 15.0f, pal::red);
            pr_text_center(x + 178, BAR_Y + 33, strf("%d", active), 24, F_GOTHIC, pal::white, 0);
        }
    }
}

// ---------------------------------------------------------------- pages

static std::string g_qr_text;

static void page_error()
{
    pr_text(MX, 230, "SOMETHING IS WRONG", 28, F_GOTHIC, pal::grey, 5);
    pr_text(MX - 2, 360, "HANDSET CAN'T START", 150, F_GOTHIC, pal::red, 2);
    pr_fill(MX, 392, MR - MX, 4, pal::red);
    auto lines = pr_wrap(g_error, MR - MX - 60, 42, F_SERIF, 8);
    for (size_t i = 0; i < lines.size(); i++) pr_text(MX, 480 + (int)i * 58, lines[i], 42, F_SERIF, pal::ink);
    pr_text(MX, 940, "Close this with the PS button and try again.", 36, F_SERIF_I, pal::grey);
}

static void page_home()
{
    // the lead
    pr_text(MX, 206, "HOW IT WORKS", 26, F_GOTHIC, pal::red, 5);
    pr_text(MX - 2, 296, "YOUR PHONE", 104, F_GOTHIC, pal::ink, 2);
    pr_text(MX - 2, 384, "IS THE REMOTE", 104, F_GOTHIC, pal::red, 2);

    const int tx = MX + 76;
    auto step = [&](int base, const char* n) { pr_text(MX, base + 6, n, 80, F_GOTHIC, pal::red); };
    step(456, "1");
    pr_text(tx, 456, "Put your phone on this Wi-Fi.", 38, F_SERIF, pal::ink);
    step(536, "2");
    pr_text(tx, 536, "Scan the picture, or open", 38, F_SERIF, pal::ink);
    std::string url = S.ip.empty() ? std::string("no network yet") : S.ip + ":" + strf("%d", S.port);
    int uw = pr_text_w(url, 56, F_GOTHIC, 2);
    pr_frame(tx, 554, uw + 40, 68, 3, pal::ink);
    pr_text(tx + 20, 608, url, 56, F_GOTHIC, pal::ink, 2);
    step(696, "3");
    pr_text(tx, 696, "or type this code:", 38, F_SERIF, pal::ink);
    for (size_t i = 0; i < S.key.size() && i < 6; i++) {
        int bx = tx + (int)i * 80;
        pr_fill(bx, 714, 70, 88, pal::white);
        pr_frame(bx, 714, 70, 88, 3, pal::ink);
        pr_text_center(bx + 35, 786, std::string(1, S.key[i]), 76, F_GOTHIC, pal::red, 0);
    }
    // the notice, set off with a bar
    pr_fill(MX, 838, 6, 70, pal::red);
    pr_text(MX + 24, 868, "Keep Handset open: the PS4 pauses apps you leave.", 30, F_SERIF_I, pal::ink);
    pr_text(MX + 24, 902, "Then pick Games, Files or Notes on your phone.", 30, F_SERIF_I, pal::grey);

    // the picture to scan
    const int qx = 1090, qy = 190, qs = 372;
    g_qr_text = strf("http://%s:%d/#%s", S.ip.c_str(), S.port, S.key.c_str());
    if (!S.ip.empty()) {
        pr_frame(qx - 10, qy - 10, qs + 20, qs + 20, 3, pal::ink);
        pr_qr(qx, qy, qs, g_qr_text);
        pr_text(qx + qs + 40, qy + 28, "FIG. 1", 24, F_GOTHIC, pal::grey, 4);
        auto cap = pr_wrap("Point your phone's camera at this.", 300, 32, F_SERIF_I, 4);
        for (size_t i = 0; i < cap.size(); i++) pr_text(qx + qs + 40, qy + 76 + (int)i * 42, cap[i], 32, F_SERIF_I, pal::grey);
    } else {
        auto lines = pr_wrap("There is no network address yet. Join a Wi-Fi network, or plug in a cable.", 600, 34, F_SERIF_I, 4);
        for (size_t i = 0; i < lines.size(); i++) pr_text(qx, qy + 60 + (int)i * 46, lines[i], 34, F_SERIF_I, pal::red);
    }

    // the latest events, as a ledger
    pr_text(qx - 10, 626, "LATEST", 40, F_GOTHIC, pal::ink, 4);
    if (S.phones > 0) pr_text_right(MR, 622, strf("%d phone%s here", S.phones, S.phones == 1 ? "" : "s"), 30, F_SERIF_I, pal::green);
    else pr_text_right(MR, 622, "no phone yet", 30, F_SERIF_I, pal::red);
    pr_fill(qx - 10, 640, MR - qx + 10, 2, pal::ink);
    int shown = 0;
    for (auto& e : S.events) {
        if (shown >= 5) break;
        int base = 686 + shown * 50;
        pr_text(qx - 10, base, hhmm(e.ts), 30, F_GOTHIC, pal::grey, 2);
        bool fresh = shown == 0 && now_s() - e.born < 6.0;
        pr_text(qx + 80, base, pr_fit(e.text, MR - qx - 80 - (fresh ? 90 : 0), 30, F_SERIF), 30, F_SERIF, pr_ink_of(e.colour));
        if (fresh) {
            pr_round(MR - 76, base - 30, 76, 38, 6, pal::red);
            pr_text_center(MR - 38, base - 2, "NEW", 28, F_GOTHIC, pal::white, 3);
        }
        pr_fill(qx - 10, base + 14, MR - qx + 10, 1, pal::faint);
        shown++;
    }
    if (S.events.empty()) pr_text(qx - 10, 690, "Nothing yet. Open the guide on your phone.", 30, F_SERIF_I, pal::grey);
}

// What to call a game on the TV: its name, unless the fonts can't print any of it (a title in Japanese, say).
static std::string title_of(const Game& gm)
{
    std::string t = pr_clean(gm.name);
    std::string letters;
    for (size_t i = 0; i < t.size(); i++) {
        unsigned char c = (unsigned char)t[i];
        if (c == ' ' || (c == 0xC2 && i + 1 < t.size() && (unsigned char)t[i + 1] == 0xB7)) { if (c == 0xC2) i++; continue; }
        letters += (char)c;
    }
    return letters.empty() ? std::string("Untitled") : t;
}

static std::map<std::string, std::shared_ptr<Sprite>> g_sprites;

static const Sprite* game_sprite(const Game& gm, int size)
{
    if (!gm.icon) return nullptr;
    std::string key = gm.id + strf("/%d", size);
    auto it = g_sprites.find(key);
    if (it == g_sprites.end()) {
        if (g_sprites.size() > 60) g_sprites.clear();
        it = g_sprites.emplace(key, pr_halftone(*gm.icon, size)).first;
    }
    return it->second.get();
}

static void page_games()
{
    int n = (int)S.games.size();
    const int cols = 3, rows = 3, per = cols * rows;
    int first = (std::max(0, std::min(g_sel_game, n - 1)) / per) * per;
    int pages = std::max(1, (n + per - 1) / per);
    section_head(P_GAMES, "SECTION B", "GAMES", "Press the cross to start one.", n ? strf("%d TITLES   PAGE %d OF %d", n, first / per + 1, pages) : "");
    if (!n) {
        pr_text(MX, 420, "No games found.", 52, F_SERIF_B, pal::ink);
        pr_text(MX, 490, "Handset looks in the system's list of installed titles.", 36, F_SERIF_I, pal::grey);
        pr_text(MX, 540, "Is GoldHEN on, and is anything installed?", 36, F_SERIF_I, pal::grey);
        draw_hints({{-1, "PAGE"}});
        return;
    }
    g_sel_game = std::max(0, std::min(g_sel_game, n - 1));
    const int cw = 560, ch = 190, gx = 24, py = 204, y0 = 322, isz = 150;
    for (int k = 0; k < per; k++) {
        int i = first + k;
        if (i >= n) break;
        const Game& gm = S.games[(size_t)i];
        int cx = MX + (k % cols) * (cw + gx), cy = y0 + (k / cols) * py;
        bool sel = i == g_sel_game;
        if (sel) pr_marker(cx - 14, cy - 8, cw + 22, ch + 12);
        int ix = cx + 6, iy = cy + 6;
        if (const Sprite* sp = game_sprite(gm, isz)) pr_blit(*sp, ix, iy);
        else pr_text_center(ix + isz / 2, iy + isz / 2 + 20, "?", 72, F_GOTHIC, pal::faint);
        pr_frame(ix, iy, isz, isz, 2, pal::ink);
        int tx = ix + isz + 26;
        auto lines = pr_wrap(title_of(gm), cw - (tx - cx) - 8, 34, F_SERIF_B, 3);
        for (size_t li = 0; li < lines.size(); li++) pr_text(tx, iy + 36 + (int)li * 40, lines[li], 34, F_SERIF_B, pal::ink);
        pr_text(tx, iy + isz - 2, gm.id, 28, F_GOTHIC, sel ? pal::red : pal::grey, 3);
        if (sel) pr_pad_key((float)(cx + cw - 46), (float)(cy + ch - 46), 24.0f, PAD_CROSS, pal::ink, pal::paper);
    }
    draw_hints({{PAD_CROSS, "START"}, {-1, "PAGE"}});
}

static void meter(int x, int y, int w, int h, double frac, uint32_t c)
{
    pr_fill(x, y, w, h, pal::white);
    int fw = (int)((w - 8) * std::max(0.0, std::min(1.0, frac)));
    if (fw > 0) pr_hatch(x + 4, y + 4, fw, h - 8, c);
    pr_frame(x, y, w, h, 3, c);
}

static void page_files()
{
    uint64_t f = 0, tot = 0;
    platform_disk_space(platform_path("/data"), f, tot);
    section_head(P_FILES, "SECTION C", "FILES", "The cross installs a PKG.", f ? human_size(f) + " FREE" : "");
    // left: what is arriving
    const int lw = 660;
    pr_text(MX, 350, "COMING IN", 36, F_GOTHIC, pal::ink, 4);
    pr_fill(MX, 362, lw, 2, pal::ink);
    int y = 388, active = 0;
    for (auto it = S.transfers.rbegin(); it != S.transfers.rend() && y < 740; ++it) {
        if (it->finished && now_s() - it->t_last > 20) continue;
        if (it->failed && now_s() - it->t_last > 40) continue;
        double frac = it->total ? (double)it->done / (double)it->total : 0;
        uint32_t c = it->failed ? pal::red : pal::blue;
        std::string status = it->failed ? "FAILED" : it->finished ? "RECEIVED" : strf("%d%%", (int)(frac * 100));
        int sw = pr_text_right(MX + lw, y + 34, status, 34, F_GOTHIC, it->failed ? pal::red : it->finished ? pal::green : pal::ink, 3);
        pr_text(MX, y + 32, pr_fit(it->name, lw - sw - 24, 30, F_SERIF_B), 30, F_SERIF_B, pal::ink);
        meter(MX, y + 48, lw, 26, it->failed ? 1.0 : frac, c);
        double dt = it->t_last - it->t0;
        std::string sub = it->failed ? it->err : "from " + it->who + " to " + it->where;
        if (!it->finished && !it->failed && dt > 0.5) sub += "   " + fmt_speed((double)it->done / dt);
        else if (it->finished) sub += "   " + human_size(it->total);
        pr_text(MX, y + 108, pr_fit(sub, lw, 25, F_SERIF_I), 25, F_SERIF_I, pal::grey);
        y += 132;
        active++;
    }
    if (!active) { pr_text(MX, 408, "Nothing is arriving.", 34, F_SERIF_I, pal::grey); pr_text(MX, 452, "Send files from the phone.", 34, F_SERIF_I, pal::grey); y = 470; }
    // space on /data
    if (tot) {
        int sy = std::max(y + 24, 770);
        pr_text(MX, sy + 30, "SPACE ON /DATA", 36, F_GOTHIC, pal::ink, 4);
        pr_fill(MX, sy + 42, lw, 2, pal::ink);
        meter(MX, sy + 62, lw, 26, (double)(tot - f) / (double)tot, pal::ink);
        pr_text(MX, sy + 124, human_size(f) + " free of " + human_size(tot), 28, F_SERIF_I, pal::grey);
    }

    // right: what is on the console
    const int rx = 860, rw = MR - rx;
    pr_text(rx, 350, "ON THE CONSOLE", 36, F_GOTHIC, pal::ink, 4);
    pr_text_right(MR, 348, "inbox and pkg folders", 26, F_SERIF_I, pal::grey);
    pr_fill(rx, 362, rw, 2, pal::ink);
    if (now_s() - g_files_t > 2.0) { scan_files(); g_files_t = now_s(); }
    if (g_files.empty()) {
        pr_text(rx, 420, "Nothing here yet.", 34, F_SERIF_I, pal::grey);
    } else {
        g_sel_file = std::max(0, std::min(g_sel_file, (int)g_files.size() - 1));
        const int rh = 54, space = 10;
        int first = (g_sel_file / space) * space;
        for (int k = 0; k < space; k++) {
            int i = first + k;
            if (i >= (int)g_files.size()) break;
            const FileRow& fr = g_files[(size_t)i];
            bool sel = i == g_sel_file;
            int top = 376 + k * rh, base = top + 38;
            if (sel) pr_marker(rx - 14, top - 2, rw + 26, rh - 2);
            std::string size = human_size(fr.size);
            int sw = pr_text_right(MR - 4, base, size, 30, F_GOTHIC, pal::grey, 2);
            int right = MR - 4 - sw - 16;
            if (fr.pkg) {
                pr_frame(right - 64, base - 28, 64, 34, 2, pal::blue);
                pr_text_center(right - 32, base - 4, "PKG", 25, F_GOTHIC, pal::blue, 3);
                right -= 64 + 16;
            }
            std::string nm = pr_fit(fr.name, right - rx - 40, 31, fr.pkg ? F_SERIF_B : F_SERIF);
            int nw = pr_text(rx, base, nm, 31, fr.pkg ? F_SERIF_B : F_SERIF, pal::ink);
            if (!sel && rx + nw + 24 < right) pr_dotted(rx + nw + 14, right, base - 5, pal::faint);
        }
        int pages = ((int)g_files.size() + space - 1) / space;
        if (pages > 1) pr_text_right(MR, 928, strf("page %d of %d", first / space + 1, pages), 26, F_SERIF_I, pal::grey);
    }
    draw_hints({{PAD_CROSS, "INSTALL"}, {PAD_TRIANGLE, "DELETE"}, {-1, "PAGE"}});
}

static void page_notes()
{
    section_head(P_NOTES, "SECTION D", "NOTES", "Typed on the phone, or on this screen.", S.notes.empty() ? "" : strf("%d NOTE%s", (int)S.notes.size(), S.notes.size() == 1 ? "" : "S"));
    // the sidebar
    const int sx = 1272, sw = MR - sx;
    pr_fill(sx, 330, sw, 4, pal::green);
    pr_text(sx, 384, "HOW IT WORKS", 34, F_GOTHIC, pal::green, 4);
    auto side = pr_wrap("Write on your phone and the note lands here. Press the square to write one back, with the console's own keyboard.", sw - 4, 29, F_SERIF_I, 8);
    for (size_t i = 0; i < side.size(); i++) pr_text(sx, 432 + (int)i * 40, side[i], 29, F_SERIF_I, pal::grey);
    int ky = 432 + (int)side.size() * 40 + 40;
    pr_pad_key((float)(sx + 24), (float)ky, 24.0f, PAD_SQUARE, pal::ink, pal::paper);
    pr_text(sx + 60, ky + 12, "WRITE A NOTE", 34, F_GOTHIC, pal::ink, 3);

    if (S.notes.empty()) {
        pr_text(MX, 404, "No notes yet.", 52, F_SERIF_B, pal::ink);
        pr_text(MX, 464, "Nothing has been written down.", 34, F_SERIF_I, pal::grey);
        draw_hints({{PAD_SQUARE, "WRITE"}, {-1, "PAGE"}});
        return;
    }
    g_sel_note = std::max(0, std::min(g_sel_note, (int)S.notes.size() - 1));
    const int cw = sx - MX - 70, line_h = 46;
    auto lines_of = [&](const Note& n) { return pr_wrap(n.text, cw, 35, F_SERIF, 5); };
    auto height = [&](const Note& n) { return 46 + (int)lines_of(n).size() * line_h + 22; };
    if (g_sel_note < g_note_top) g_note_top = g_sel_note;
    for (;;) {   // scroll down until the chosen note fits
        int used = 0;
        bool fits = false;
        for (int i = g_note_top; i < (int)S.notes.size(); i++) {
            used += height(S.notes[(size_t)i]);
            if (i == g_sel_note) { fits = used <= 600; break; }
        }
        if (fits || g_note_top >= g_sel_note) break;
        g_note_top++;
    }
    int y = 322;
    for (int i = g_note_top; i < (int)S.notes.size(); i++) {
        const Note& n = S.notes[(size_t)i];
        auto lines = lines_of(n);
        int h = height(n);
        if (y + h > 922) break;
        bool sel = i == g_sel_note;
        if (sel) pr_marker(MX - 16, y - 2, cw + 40, h - 14);
        pr_text(MX, y + 30, n.from_phone ? "FROM " + upper(n.who) : "FROM THE PS4", 27, F_GOTHIC, pal::green, 4);
        pr_text_right(MX + cw, y + 30, hhmm(n.ts), 27, F_GOTHIC, pal::grey, 3);
        for (size_t li = 0; li < lines.size(); li++) pr_text(MX, y + 46 + 36 + (int)li * line_h - 10, lines[li], 35, F_SERIF, pal::ink);
        if (!sel) pr_dotted(MX, MX + cw, y + h - 12, pal::faint);
        y += h;
    }
    draw_hints({{PAD_SQUARE, "WRITE"}, {PAD_TRIANGLE, "DELETE"}, {-1, "PAGE"}});
}

// A question is a card laid on the page, with the page dimmed behind it.
static void draw_modal()
{
    if (!g_modal.on) return;
    pr_dim(150);
    const int w = 1020, h = 500, x = (SCREEN_W - w) / 2, y = (SCREEN_H - h) / 2 - 10;
    pr_fill(x + 16, y + 16, w, h, pal::ink);
    pr_fill(x, y, w, h, pal::paper);
    pr_frame(x, y, w, h, 4, pal::ink);
    pr_fill(x + 24, y + 24, w - 48, 4, pal::red);
    pr_text_center(x + w / 2, y + 138, g_modal.head, 100, F_GOTHIC, pal::red, 3);
    pr_fill(x + 24, y + 164, w - 48, 1, pal::ink);
    auto lines = pr_wrap(g_modal.line1, w - 120, 46, F_SERIF_B, 2);
    for (size_t i = 0; i < lines.size(); i++) pr_text_center(x + w / 2, y + 240 + (int)i * 56, lines[i], 46, F_SERIF_B, pal::ink);
    if (!g_modal.line2.empty()) pr_text_center(x + w / 2, y + 240 + (int)lines.size() * 56 + 8, pr_fit(g_modal.line2, w - 120, 30, F_SERIF_I), 30, F_SERIF_I, pal::grey);
    const int by = y + h - 130, bw = 340, bh = 88;
    int bx1 = x + w / 2 - bw - 24, bx2 = x + w / 2 + 24;
    pr_fill(bx1, by, bw, bh, pal::red);
    pr_pad_key((float)(bx1 + 54), (float)(by + bh / 2), 26.0f, PAD_CROSS, pal::paper, pal::red);
    pr_text(bx1 + 104, by + 62, "YES", 58, F_GOTHIC, pal::white, 5);
    pr_frame(bx2, by, bw, bh, 4, pal::ink);
    pr_pad_key((float)(bx2 + 54), (float)(by + bh / 2), 26.0f, PAD_CIRCLE, pal::ink, pal::paper);
    pr_text(bx2 + 104, by + 62, "NOT NOW", 58, F_GOTHIC, pal::ink, 5);
}

static void draw_launching()
{
    pr_fill(0, 250, SCREEN_W, 520, pal::red);
    pr_fill(0, 268, SCREEN_W, 3, pal::white);
    pr_fill(0, 277, SCREEN_W, 1, pal::white);
    pr_text_center(SCREEN_W / 2, 450, "STARTING", 190, F_GOTHIC, pal::white, 6);
    auto lines = pr_wrap(S.launching, 1500, 58, F_SERIF_B, 2);
    for (size_t i = 0; i < lines.size(); i++) pr_text_center(SCREEN_W / 2, 540 + (int)i * 68, lines[i], 58, F_SERIF_B, pal::white);
    pr_text_center(SCREEN_W / 2, 650 + ((int)lines.size() - 1) * 40, "Handset closes while it runs. Reopen it from the PS4 home screen.", 36, F_SERIF_I, pal::white);
    pr_fill(0, 742, SCREEN_W, 1, pal::white);
    pr_fill(0, 750, SCREEN_W, 3, pal::white);
}

// ---------------------------------------------------------------- the loop

static uint64_t g_last_sig = 0;
static bool g_have_last = false;

static void build()
{
    pr_page();
    bool launching = !S.launching.empty() && now_s() - S.launch_t < 12;
    masthead();
    if (launching && g_error.empty()) { draw_launching(); return; }
    if (!g_error.empty()) { page_error(); return; }
    switch (g_page) {
    case P_HOME: page_home(); break;
    case P_GAMES: page_games(); break;
    case P_FILES: page_files(); break;
    case P_NOTES: page_notes(); break;
    }
    if (g_page == P_HOME) draw_hints({{-1, "PAGE"}});
    tab_bar(g_page);
    if (g_modal.on) draw_modal();
}

// What the screen shows, boiled down: a new frame is only drawn when this changes (and once a second, for the clock).
static uint64_t signature()
{
    uint64_t h = 1469598103934665603ULL;
    auto mix = [&](uint64_t v) { h ^= v + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2); };
    mix(S.rev); mix((uint64_t)g_page); mix((uint64_t)g_sel_game); mix((uint64_t)g_sel_file); mix((uint64_t)g_sel_note);
    mix(g_modal.on ? 1u + (uint64_t)g_modal.kind : 0); mix((uint64_t)S.phones); mix((uint64_t)now_s());
    mix(S.launching.empty() ? 0 : 1); mix(g_error.size());
    return h;
}

static void draw_if_needed(bool force)
{
    uint64_t sig = signature();
    if (!force && g_have_last && sig == g_last_sig) return;
    build();
    g_last_sig = sig;
    g_have_last = true;
#ifdef __PS4__
    SDL_UpdateWindowSurface(g_win);
#endif
}

void tv_present()
{
    take_snapshot();
    draw_if_needed(true);
    usleep(33000);
}

static void compose_note()
{
    std::string text;
    bool typed = platform_text_input("Note for your phone", text, []() { tv_present(); });
    g_prev = read_raw();   // the press that closed the keyboard, sent or not, is not also a press on this page
    if (!typed) return;
    text = trim(text);
    if (text.empty()) return;
    note_add(false, "PS4", text);
    ev_add("Note sent to the phone: " + ellipsize(text, 28), C);
}

static void act(uint32_t b)
{
    if (g_modal.on) {
        if (b & BTN_CROSS) {
            Modal m = g_modal;
            g_modal.on = false;
            std::string err;
            if (m.kind == 1) {
                app_launch(m.arg, "the controller", err);
            } else if (m.kind == 2) {
                if (platform_install_pkg(platform_path(m.arg), path_basename(m.arg), err)) ev_add("Installing " + path_basename(m.arg) + " (see the PS4 notification)", C);
                else ev_add("Install of " + path_basename(m.arg) + " failed: " + err, R);
            } else if (m.kind == 3) {
                if (unlink(platform_path(m.arg).c_str()) == 0) { ev_add("Deleted " + path_basename(m.arg), Y); g_files_t = -100; }
            } else if (m.kind == 4) {
                note_delete(m.id);
            }
        } else if (b & (BTN_CIRCLE | BTN_TRIANGLE)) g_modal.on = false;
        return;
    }
    if (b & BTN_L1) { int i = 0; for (; i < 4; i++) if (PAGES[i] == g_page) break; go_page(PAGES[(i + 3) % 4]); return; }
    if (b & BTN_R1) { int i = 0; for (; i < 4; i++) if (PAGES[i] == g_page) break; go_page(PAGES[(i + 1) % 4]); return; }
    if (b & BTN_CIRCLE) { go_page(P_HOME); return; }
    int dy = (b & BTN_DOWN ? 1 : 0) - (b & BTN_UP ? 1 : 0);
    int dx = (b & BTN_RIGHT ? 1 : 0) - (b & BTN_LEFT ? 1 : 0);
    if (g_page == P_GAMES && !S.games.empty()) {
        g_sel_game = std::max(0, std::min((int)S.games.size() - 1, g_sel_game + dx + dy * 3));
        if (b & BTN_CROSS) {
            const Game& gm = S.games[(size_t)g_sel_game];
            g_modal = Modal();
            g_modal.on = true; g_modal.kind = 1; g_modal.head = "START IT?"; g_modal.line1 = title_of(gm); g_modal.line2 = gm.id; g_modal.arg = gm.id;
        }
    } else if (g_page == P_FILES && !g_files.empty()) {
        g_sel_file = std::max(0, std::min((int)g_files.size() - 1, g_sel_file + dy));
        const FileRow& f = g_files[(size_t)g_sel_file];
        if ((b & BTN_CROSS) && f.pkg) {
            g_modal = Modal();
            g_modal.on = true; g_modal.kind = 2; g_modal.head = "INSTALL IT?"; g_modal.line1 = f.name; g_modal.line2 = human_size(f.size); g_modal.arg = f.path;
        }
        if (b & BTN_TRIANGLE) {
            g_modal = Modal();
            g_modal.on = true; g_modal.kind = 3; g_modal.head = "DELETE IT?"; g_modal.line1 = f.name; g_modal.line2 = f.path; g_modal.arg = f.path;
        }
    } else if (g_page == P_NOTES) {
        if (!S.notes.empty()) g_sel_note = std::max(0, std::min((int)S.notes.size() - 1, g_sel_note + dy));
        if ((b & BTN_TRIANGLE) && !S.notes.empty()) {
            const Note& n = S.notes[(size_t)g_sel_note];
            g_modal = Modal();
            g_modal.on = true; g_modal.kind = 4; g_modal.head = "DELETE NOTE?"; g_modal.line1 = n.text; g_modal.id = n.id;
        }
        if (b & BTN_SQUARE) compose_note();
    }
}

void tv_frame()
{
    take_snapshot();
    uint32_t b = buttons();
    if (b) act(b);
    draw_if_needed(false);
    usleep(33000);
}
