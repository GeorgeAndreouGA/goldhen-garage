#include "tv.h"
#include "tele.h"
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
    scePadInit();
    g_pad = scePadOpen(platform_initial_user(), 0, 0, NULL);
    if (g_pad < 0) logf("scePadOpen failed: 0x%08x", g_pad);
#else
    (void)err;
    g_host_fb.assign((size_t)SCREEN_W * SCREEN_H, 0xFF000000u);
    g_px = g_host_fb.data();
    g_pitch = SCREEN_W;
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

static std::vector<std::string> wrap(const std::string& text, int width, int max_lines)
{
    std::string f = tele_fold(text);
    std::vector<std::string> lines;
    std::string cur;
    int cw = 0;
    auto push = [&]() { lines.push_back(cur); cur.clear(); cw = 0; };
    size_t i = 0;
    while (i < f.size()) {
        if (f[i] == '\n') { push(); i++; continue; }
        size_t j = i;
        while (j < f.size() && f[j] != ' ' && f[j] != '\n') j++;
        std::string word = f.substr(i, j - i);
        int ww = tele_width(word);
        if (cw > 0 && cw + 1 + ww > width) push();
        while (ww > width) {   // a word longer than the line: break it
            std::string head = tele_ellipsis(word, width + 1);   // not used for the cut itself
            (void)head;
            std::string part;
            int n = 0;
            for (size_t k = 0; k < word.size() && n < width;) {
                size_t st = k;
                unsigned char c = (unsigned char)word[k++];
                while (k < word.size() && ((unsigned char)word[k] & 0xC0) == 0x80) k++;
                (void)c;
                part.append(word, st, k - st);
                n++;
            }
            if (cw > 0) push();
            cur = part; cw = n; push();
            word = word.substr(part.size());
            ww = tele_width(word);
        }
        if (cw > 0) { cur += ' '; cw++; }
        cur += word; cw += ww;
        i = j;
        while (i < f.size() && f[i] == ' ') i++;
    }
    if (!cur.empty() || lines.empty()) push();
    if ((int)lines.size() > max_lines) {
        lines.resize((size_t)max_lines);
        lines.back() = tele_ellipsis(lines.back() + " ...", width);
    }
    return lines;
}

static std::string hhmm(int64_t ts)
{
    time_t t = (time_t)ts + (time_t)g.tz_min * 60;
    struct tm tmv;
    gmtime_r(&t, &tmv);
    return strf("%02d:%02d", tmv.tm_hour, tmv.tm_min);
}

static const char* DAYS[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
static const char* MONTHS[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};

static std::string fmt_speed(double bps) { return human_size((uint64_t)bps) + "/s"; }

// ---------------------------------------------------------------- state

enum { P_HOME = 100, P_GAMES = 200, P_FILES = 300, P_NOTES = 400 };
static const int PAGES[4] = {P_HOME, P_GAMES, P_FILES, P_NOTES};

static int g_page = P_HOME;
static int g_from_page = P_HOME;
static double g_flip_t = -10;       // when the page last changed (for the page-search animation in the header)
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

static void go_page(int p)
{
    if (p == g_page) return;
    g_from_page = g_page;
    g_page = p;
    g_flip_t = now_s();
}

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

// ---------------------------------------------------------------- page furniture

static const int HEAD_COLOURS[7] = {R, G, Y, C, M, G, W};   // H A N D S E T, one colour each like a teletext logo

static void header(Tele& t, int page)
{
    int shown = page;
    double age = now_s() - g_flip_t;
    if (age < 0.5) {
        // like a real set hunting for the page: the number runs through its neighbours before it settles
        int steps = (int)(age / 0.05);
        int span = std::abs(page - g_from_page) / 100 * 1;
        (void)span;
        shown = g_from_page + (page - g_from_page) * steps / 10;
        if (steps >= 10) shown = page;
    }
    t.text(0, 1, strf("P%03d", shown), W, K);
    const char* name = "HANDSET";
    for (int i = 0; i < 7; i++) t.text(0, 6 + i, std::string(1, name[i]), HEAD_COLOURS[i], K);
    t.text(0, 14, strf("%d", page), W, K);
    time_t now = time(nullptr) + (time_t)g.tz_min * 60;
    struct tm tmv;
    gmtime_r(&now, &tmv);
    std::string d = strf("%s %02d %s ", DAYS[tmv.tm_wday], tmv.tm_mday, MONTHS[tmv.tm_mon]);
    std::string tm = strf("%02d:%02d/%02d", tmv.tm_hour, tmv.tm_min, tmv.tm_sec);
    int total = (int)d.size() + (int)tm.size();
    t.text(0, TCOLS - 1 - total, d, W, K);
    t.text(0, TCOLS - 1 - (int)tm.size(), tm, Y, K);
}

static void fastext(Tele& t, int page)
{
    static const char* names[4] = {"HOME", "GAMES", "FILES", "NOTES"};
    static const int cols[4] = {R, G, Y, C};
    for (int i = 0; i < 4; i++) {
        int c0 = 1 + i * 13, c1 = c0 + 11;
        bool cur = PAGES[i] == page;
        int bg = cur ? cols[i] : K, fg = cur ? K : cols[i];
        t.fill(26, c0, 26, c1, bg);
        t.text(26, c0 + 1, names[i], fg, bg);
        t.text_right(26, c1 - 1, strf("%d", PAGES[i]), fg, bg);
    }
}

static void band(Tele& t, int row, int bg, int fg, const std::string& left, const std::string& right = "", bool dbl = false)
{
    t.fill(row, 1, row + (dbl ? 1 : 0), TCOLS - 2, bg);
    t.text(row, 2, left, fg, bg, dbl);
    if (!right.empty()) t.text_right(row, TCOLS - 3, right, fg, bg, dbl);
}

static void hint(Tele& t, const std::string& s) { t.text(25, 1, s, C, K, false, TCOLS - 2); }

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

// ---------------------------------------------------------------- pages

static std::string g_qr_text;
static bool g_qr_on = false;

static void page_error(Tele& t)
{
    band(t, 2, R, W, "", "", true);
    t.text_center(2, 1, TCOLS - 2, "Handset can't start", W, R, true);
    auto lines = wrap(g_error, 46, 8);
    for (size_t i = 0; i < lines.size(); i++) t.text(6 + (int)i * 2, 3, lines[i], W, -1, false);
    t.text(22, 3, "Close this with the PS button and try again.", Y);
}

static void page_home(Tele& t)
{
    static const int logo_cols[7] = {R, G, Y, C, M, G, W};
    t.logo(1, 2, "HANDSET", logo_cols);
    t.text(1, 33, "Your phone", Y, -1, true);
    t.text(3, 33, "is the remote", W, -1, true);

    auto step = [&](int row, const char* n) { t.text(row, 16, n, K, Y); };
    step(6, "1");
    t.text(6, 19, "Put your phone on this Wi-Fi.", W);
    step(8, "2");
    t.text(8, 19, "Scan the picture, or open", W);
    std::string url = S.ip + ":" + strf("%d", S.port);
    t.fill(9, 19, 10, 19 + (int)url.size(), B);
    t.text(9, 19, url, Y, B, true);
    step(12, "3");
    t.text(12, 19, "or type this code:", W);
    std::string code;
    for (size_t i = 0; i < S.key.size(); i++) { code += S.key[i]; if (i + 1 < S.key.size()) code += ' '; }
    t.fill(13, 19, 14, 19 + (int)code.size() + 1, R);
    t.text(13, 20, code, W, R, true);
    t.text(16, 16, "Then pick GAMES, FILES or NOTES.", C, -1, false, 35);

    g_qr_text = strf("http://%s:%d/#%s", S.ip.c_str(), S.port, S.key.c_str());
    g_qr_on = true;

    band(t, 18, B, W, "LATEST");
    if (S.phones > 0) t.text_right(18, TCOLS - 3, strf("%d phone%s here", S.phones, S.phones == 1 ? "" : "s"), G, B);
    else t.text_right(18, TCOLS - 3, "no phone yet", Y, B);
    int row = 19, shown = 0;
    for (auto& e : S.events) {
        if (shown >= 5) break;
        t.text(row, 2, hhmm(e.ts), C);
        t.text(row, 8, e.text, e.colour, -1, false, TCOLS - 16);
        if (shown == 0 && now_s() - e.born < 6.0) t.text_right(row, TCOLS - 3, "NEW", K, R, false);
        if (shown == 0 && now_s() - e.born < 6.0) t.c[row][TCOLS - 5].flags |= TF_FLASH, t.c[row][TCOLS - 4].flags |= TF_FLASH, t.c[row][TCOLS - 3].flags |= TF_FLASH;
        row++; shown++;
    }
    if (S.events.empty()) t.text(19, 2, "Nothing yet. Open the page on your phone.", W);
    t.text(24, 1, "Keep Handset open: the PS4 pauses apps you leave.", Y, -1, false, TCOLS - 2);
    hint(t, "L1 R1 change page    O back here");
}

static void page_games(Tele& t)
{
    band(t, 2, B, W, "GAMES", strf("%d on this console", (int)S.games.size()));
    (void)0;
    if (S.games.empty()) {
        t.text(5, 3, "No games found.", W);
        t.text(7, 3, "Handset looks in the system's app list.", C);
        t.text(8, 3, "Is GoldHEN on, and is anything installed?", C);
        hint(t, "L1 R1 change page");
        return;
    }
    g_sel_game = std::max(0, std::min(g_sel_game, (int)S.games.size() - 1));
    int per = 6, first = (g_sel_game / per) * per;
    for (int k = 0; k < per; k++) {
        int i = first + k;
        if (i >= (int)S.games.size()) break;
        const Game& gm = S.games[(size_t)i];
        int cr = 3 + (k / 2) * 7, cc = (k % 2) ? 29 : 3;
        bool sel = i == g_sel_game;
        if (gm.cells_ready && !gm.cells.empty()) t.sixcells(cr, cc, 10, gm.cells.data(), 60);
        else t.text(cr + 2, cc + 3, "...", C, -1, false, 0, true);
        int tc = cc + 11;
        auto lines = wrap(gm.name, 12, 4);
        for (size_t li = 0; li < lines.size(); li++) {
            if (sel) { t.fill(cr + (int)li, tc - 1, cr + (int)li, tc + 12, Y); t.text(cr + (int)li, tc, lines[li], K, Y); }
            else t.text(cr + (int)li, tc, lines[li], W);
        }
        t.text(cr + 5, tc, gm.id, sel ? Y : C);
        if (sel) for (int rr = 0; rr < 6; rr++) t.mosaic(cr + rr, cc - 1, 0x3F, Y, K);
    }
    int pages = ((int)S.games.size() + per - 1) / per;
    t.fill(2, 30, 2, TCOLS - 2, B);
    t.text_right(2, TCOLS - 3, strf("%d games   page %d/%d", (int)S.games.size(), first / per + 1, pages), W, B);
    hint(t, "D-pad choose   X start   L1 R1 page");
}

static void progress_bar(Tele& t, int row, int c0, int width, double frac, int fg, int bg_track)
{
    // each cell holds two columns of blocks, so the bar moves in half-cell steps
    int halves = (int)(frac * width * 2 + 0.5);
    for (int i = 0; i < width; i++) {
        int n = std::min(2, std::max(0, halves - i * 2));
        int pat = n == 2 ? 0x3F : n == 1 ? 0x15 : 0;
        t.mosaic(row, c0 + i, 0x3F, bg_track, K);
        t.mosaic(row, c0 + i, pat, fg, bg_track);
        if (pat == 0) t.c[row][c0 + i].ch = 0;
    }
}

static void page_files(Tele& t)
{
    uint64_t f = 0, tot = 0;
    platform_disk_space(platform_path("/data"), f, tot);
    band(t, 2, B, W, "FILES", f ? human_size(f) + " free" : "");
    int row = 4;
    int active = 0;
    for (auto it = S.transfers.rbegin(); it != S.transfers.rend() && row < 12; ++it) {
        if (it->finished && now_s() - it->t_last > 20) continue;
        if (it->failed && now_s() - it->t_last > 40) continue;
        double frac = it->total ? (double)it->done / (double)it->total : 0;
        t.text(row, 2, it->name, it->failed ? R : W, -1, false, 36);
        t.text_right(row, TCOLS - 3, it->failed ? "FAILED" : it->finished ? "RECEIVED" : strf("%d%%", (int)(frac * 100)), it->failed ? R : it->finished ? G : Y);
        progress_bar(t, row + 1, 2, 38, frac, it->failed ? R : G, B);
        double dt = it->t_last - it->t0;
        std::string right = it->failed ? it->err : (it->finished ? human_size(it->total) : human_size(it->done));
        t.text_right(row + 1, TCOLS - 3, tele_ellipsis(right, 10), C);
        std::string sub = "from " + it->who + " to " + it->where;
        if (!it->finished && !it->failed && dt > 0.5) sub += "  " + fmt_speed((double)it->done / dt);
        t.text(row + 2, 2, sub, C, -1, false, TCOLS - 4);
        row += 4;
        active++;
    }
    if (!active) { t.text(4, 2, "Nothing is arriving. Send files from the phone.", W, -1, false, TCOLS - 4); row = 6; }

    if (now_s() - g_files_t > 2.0) { scan_files(); g_files_t = now_s(); }
    band(t, row, B, W, "ON THE CONSOLE", "inbox and pkg folders");
    row += 1;
    if (g_files.empty()) {
        t.text(row + 1, 2, "Nothing here yet.", W);
    } else {
        g_sel_file = std::max(0, std::min(g_sel_file, (int)g_files.size() - 1));
        int space = 24 - row;
        int first = (g_sel_file / space) * space;
        for (int k = 0; k < space; k++) {
            int i = first + k;
            if (i >= (int)g_files.size()) break;
            const FileRow& fr = g_files[(size_t)i];
            bool sel = i == g_sel_file;
            int r = row + k;
            if (sel) t.fill(r, 1, r, TCOLS - 2, Y);
            int fg = sel ? K : (fr.pkg ? G : W);
            t.text(r, 2, fr.name, fg, sel ? Y : -1, false, 34);
            t.text_right(r, TCOLS - 3, human_size(fr.size), sel ? K : C, sel ? Y : -1);
            if (fr.pkg) t.text(r, 37, "PKG", sel ? K : G, sel ? Y : -1);
        }
    }
    hint(t, "D-pad choose  X install a PKG  triangle delete");
}

static void page_notes(Tele& t)
{
    band(t, 2, B, W, "NOTES", strf("%d", (int)S.notes.size()));
    if (S.notes.empty()) {
        t.text(5, 3, "No notes yet.", W);
        t.text(7, 3, "Type on your phone and it shows up here,", C);
        t.text(8, 3, "or press square to write one for the phone.", C);
        hint(t, "square write a note for the phone");
        return;
    }
    g_sel_note = std::max(0, std::min(g_sel_note, (int)S.notes.size() - 1));
    // height of each note: one label row, then one or two double-height lines or up to five normal ones
    auto layout = [&](const Note& n, bool& dbl, std::vector<std::string>& lines) {
        auto l2 = wrap(n.text, 50, 20);
        dbl = l2.size() <= 2 && tele_width(n.text) <= 90;
        lines = dbl ? l2 : wrap(n.text, 50, 5);
    };
    auto height = [&](const Note& n) { bool d; std::vector<std::string> l; layout(n, d, l); return 1 + (int)l.size() * (d ? 2 : 1) + 1; };
    if (g_sel_note < g_note_top) g_note_top = g_sel_note;
    for (;;) {   // scroll down until the chosen note fits
        int used = 0;
        bool fits = false;
        for (int i = g_note_top; i < (int)S.notes.size(); i++) {
            used += height(S.notes[(size_t)i]);
            if (i == g_sel_note) { fits = used <= 21; break; }
        }
        if (fits || g_note_top >= g_sel_note) break;
        g_note_top++;
    }
    int row = 3;
    for (int i = g_note_top; i < (int)S.notes.size(); i++) {
        const Note& n = S.notes[(size_t)i];
        bool dbl;
        std::vector<std::string> lines;
        layout(n, dbl, lines);
        int h = height(n);
        if (row + h - 1 > 24) break;
        bool sel = i == g_sel_note;
        t.text(row, 3, n.from_phone ? "FROM " + n.who : "FROM THE PS4", n.from_phone ? G : C);
        t.text_right(row, TCOLS - 3, hhmm(n.ts), Y);
        for (size_t li = 0; li < lines.size(); li++) t.text(row + 1 + (int)li * (dbl ? 2 : 1), 3, lines[li], W, -1, dbl);
        if (sel) for (int rr = 0; rr < h - 1; rr++) t.mosaic(row + rr, 1, 0x3F, Y, K);
        row += h;
    }
    hint(t, "D-pad choose  square write a note  triangle delete");
}

// A dialog is a page of its own, like a teletext subpage: everything behind it is cleared.
static void blank_content(Tele& t)
{
    for (int r = 1; r <= 25; r++)
        for (int c = 0; c < TCOLS; c++) { TCell& x = t.c[r][c]; x.ch = ' '; x.fg = W; x.bg = K; x.flags = 0; }
}

static void draw_modal(Tele& t)
{
    if (!g_modal.on) return;
    blank_content(t);
    int r0 = 8, r1 = 17, c0 = 6, c1 = 45;
    t.fill(r0, c0, r1, c1, B);
    for (int r = r0; r <= r1; r++)
        for (int c = c0; c <= c1; c++) { t.c[r][c].ch = ' '; t.c[r][c].flags = 0; }
    t.fill(r0, c0, r0 + 1, c1, R);
    t.text_center(r0, c0, c1, g_modal.head, W, R, true);
    auto lines = wrap(g_modal.line1, c1 - c0 - 3, 3);
    for (size_t i = 0; i < lines.size(); i++) t.text_center(r0 + 3 + (int)i * 2, c0, c1, lines[i], W, B, true);
    if (!g_modal.line2.empty()) t.text_center(r0 + 9 - 1, c0, c1, g_modal.line2, C, B);
    t.fill(r1, c0, r1, c1, K);
    t.text(r1, c0 + 2, "X  yes", G, K);
    t.text_right(r1, c1 - 2, "O  no", R, K);
}

static void draw_launching(Tele& t)
{
    blank_content(t);
    t.fill(9, 3, 16, TCOLS - 4, R);
    for (int r = 9; r <= 16; r++)
        for (int c = 3; c <= TCOLS - 4; c++) { t.c[r][c].ch = ' '; t.c[r][c].flags = 0; }
    t.text_center(10, 3, TCOLS - 4, "STARTING", W, R, true);
    auto lines = wrap(S.launching, TCOLS - 10, 2);
    for (size_t i = 0; i < lines.size(); i++) t.text_center(12 + (int)i, 3, TCOLS - 4, lines[i], Y, R);
    t.text_center(14, 3, TCOLS - 4, "Handset closes while it runs.", W, R, false);
    t.text_center(15, 3, TCOLS - 4, "Reopen it from the PS4 home screen.", W, R, false);
}

// ---------------------------------------------------------------- the loop

static Tele g_cur, g_last;
static bool g_have_last = false;
static bool g_last_flash = true, g_last_qr = false;
static std::string g_last_qr_text;
static double g_last_draw = 0;

static void build(Tele& t)
{
    t.clear(K);
    bool launching = !S.launching.empty() && now_s() - S.launch_t < 12;
    g_qr_on = false;
    if (!g_error.empty()) { page_error(t); header(t, 0); return; }
    switch (g_page) {
    case P_HOME: page_home(t); break;
    case P_GAMES: page_games(t); break;
    case P_FILES: page_files(t); break;
    case P_NOTES: page_notes(t); break;
    }
    header(t, g_page);
    fastext(t, g_page);
    if (g_modal.on) { g_qr_on = false; draw_modal(t); }
    if (launching) { g_qr_on = false; draw_launching(t); }
}

static void draw_if_needed(bool force)
{
    build(g_cur);
    bool flash_on = ((int)(now_s() * 2.0) & 1) == 0;
    bool has_flash = false;
    for (int r = 0; r < TROWS && !has_flash; r++)
        for (int c = 0; c < TCOLS; c++) if (g_cur.c[r][c].flags & TF_FLASH) { has_flash = true; break; }
    bool same = g_have_last && g_cur == g_last && (!has_flash || flash_on == g_last_flash) && g_qr_on == g_last_qr && g_qr_text == g_last_qr_text;
    if (same && !force) return;
    tele_render(g_cur, g_px, g_pitch, flash_on);
    if (g_qr_on) tele_draw_qr(g_px, g_pitch, (SCREEN_W - TCOLS * CELL_W) / 2 + 2 * CELL_W, 5 * CELL_H + 8, 12 * CELL_W - 0, g_qr_text);
    g_last = g_cur;
    g_have_last = true;
    g_last_flash = flash_on;
    g_last_qr = g_qr_on;
    g_last_qr_text = g_qr_text;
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
    if (!platform_text_input("Note for your phone", text, []() { tv_present(); })) return;
    text = trim(text);
    if (text.empty()) return;
    note_add(false, "PS4", text);
    ev_add("Note sent to the phone: " + tele_ellipsis(text, 28), C);
    g_prev = read_raw();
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
        g_sel_game = std::max(0, std::min((int)S.games.size() - 1, g_sel_game + dx + dy * 2));
        if (b & BTN_CROSS) {
            const Game& gm = S.games[(size_t)g_sel_game];
            g_modal = Modal();
            g_modal.on = true; g_modal.kind = 1; g_modal.head = "START IT?"; g_modal.line1 = gm.name; g_modal.line2 = gm.id; g_modal.arg = gm.id;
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
