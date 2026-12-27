#include "app.h"
#include "platform.h"
#include "timeutil.h"

#include <algorithm>
#include <ctype.h>

App g_app;
int g_tab = TAB_TODAY;

// ---------------------------------------------------------------- state

std::string App::hours(int64_t secs) const { return fmt_hours(secs, hm) + (hm || secs < 3600 ? "" : " h"); }

const GameView* App::view_of(const std::string& id) const
{
    for (auto& v : views)
        if (v.g->id == id) return &v;
    return nullptr;
}

void App::build_views()
{
    views.clear();
    for (const Game& gm : games) {
        if ((!gm.retail || gm.app) && !homebrew) continue;
        GameView v;
        v.g = &gm;
        v.gs = ledger.game(gm.id);
        v.secs = gm.console_secs >= 0 ? gm.console_secs : (v.gs ? v.gs->secs : 0);
        int64_t d = gm.last_access > 0 ? day_of(gm.last_access) : 0;
        if (v.gs && v.gs->last_day > d) d = v.gs->last_day;
        v.last_day = d;
        views.push_back(v);
    }
}

void App::reload()
{
    now = platform_now();
    time_set_utc_offset(platform_utc_offset());
    today = day_of(now);
    games = library_load(facts);
    ledger.ingest_live();
    ledger.observe(games);
    ledger.show_hidden(homebrew);
    ledger.rebuild();
    // games that were uninstalled but have hours in the ledger still count
    std::set<std::string> have;
    for (auto& gm : games) have.insert(gm.id);
    for (const std::string& id : ledger.known_ids()) {
        const GameStats* gs = ledger.game(id);
        if (have.count(id) || !gs || gs->secs <= 0) continue;
        Game gh;
        gh.id = id;
        gh.name = ledger.name_of(id);
        gh.present = false;
        gh.retail = is_retail_id(id);
        gh.app = ledger.is_app(id);
        games.push_back(gh);
    }
    tracker = tracker_status(prx);
    build_views();
    capsule_load(games, ledger);
}

// ---------------------------------------------------------------- art

const Halftone* art_for(const std::string& id, int size, float tilt, int shape)
{
    std::string icon = library_icon_path(id);
    const Halftone* h = icon.empty() ? nullptr : ui_halftone_load(icon, size, tilt, shape);
    if (h) return h;
    uint32_t seed = 0;
    for (char c : id) seed = seed * 131 + (unsigned char)c;
    return ui_halftone_generate(seed, size, tilt, shape);
}

void draw_art_card(const std::string& id, int x, int y, int art, float tilt, uint32_t seed, bool tape, int pad)
{
    const Halftone* h = art_for(id, art, tilt, 1);
    int cw = art + 2 * pad;
    int saved = ui_blend_mode();
    ui_blend(BL_NORMAL);
    ui_card(x, y, cw, cw, tilt, C_CARD, seed, 80);
    ui_blend(BL_MULTIPLY);
    ui_grain(true);
    if (h) {
        int hw = ui_halftone_size(h);
        ui_halftone_draw(h, x + cw / 2 - hw / 2, y + cw / 2 - hw / 2);
    }
    if (tape) ui_tape((float)(x + cw * 0.5f + (int)(ui_hash(seed, 1) % 40) - 20), (float)y + 2, (float)(art * 0.36f), (float)(art * 0.11f + 10), -5.0f + (int)(ui_hash(seed, 2) % 10), (INK_YELLOW & 0x00FFFFFFu) | (170u << 24), seed);
    ui_blend(saved);
}

// ---------------------------------------------------------------- chrome

void begin_print()
{
    ui_blend(BL_MULTIPLY);
    ui_grain(true);
}

void ink_label(int x, int y, const std::string& s, uint32_t ink, int size)
{
    std::string up;
    for (char c : s) up += (char)toupper((unsigned char)c);
    ui_text(x, y, up, size, ink, F_TYPE_BOLD, 0, 3);
}

static const char* TAB_NAME[TAB_COUNT] = {"TODAY", "SHELF", "CALENDAR", "WRAPPED", "NOTES"};

static std::string status_line()
{
    if (g_app.ledger.has_tracked()) {
        int64_t d = day_of(g_app.ledger.tracked_since());
        std::string since = fmt_date_short(d);
        const int year = civil_from_days(d).y;
        if (year != civil_from_days(g_app.today).y) since += strf(" %d", year);
        if (!g_app.tracker.installed()) return "tracker off, hours kept since " + since;
        return "counting since " + since;
    }
    if (g_app.facts.console_playtime) return "the console counts hours";
    return g_app.tracker.installed() ? "tracker on, waiting for a game" : "tracker off: no hours yet";
}

void draw_chrome(int tab, bool tabs)
{
    ui_blend(BL_NORMAL);
    ui_grain(false);
    ui_registration(46, 46, 9, INK_BLACK);
    ui_registration(SCREEN_W - 46, 46, 9, INK_BLACK);
    ui_registration(46, SCREEN_H - 46, 9, INK_BLACK);
    ui_registration(SCREEN_W - 46, SCREEN_H - 46, 9, INK_BLACK);
    begin_print();
    ui_text_over(88, 30, "TALLY", 88, F_DISPLAY, INK_PINK, INK_BLUE, 4, 3);
    ui_text(312, 70, "a running count of your play", 28, INK_GREY, F_HEAD_IT);
    if (tabs) {
        int x = SCREEN_W - 88;
        int sizes[TAB_COUNT];
        for (int i = 0; i < TAB_COUNT; i++) sizes[i] = ui_text_width(TAB_NAME[i], 24, F_TYPE_BOLD, 3);
        for (int i = TAB_COUNT - 1; i >= 0; i--) {
            int w = sizes[i];
            x -= w;
            if (i == tab) {
                ui_highlighter((float)(x - 14), 64.0f, (float)(w + 28), 36.0f, INK_PINK, 235, 40 + i);
                ui_text(x, 68, TAB_NAME[i], 24, INK_BLACK, F_TYPE_BOLD, 0, 3);
            } else {
                ui_text(x, 68, TAB_NAME[i], 24, INK_GREY, F_TYPE_BOLD, 0, 3);
            }
            x -= 44;
        }
        ui_text(x - 4, 71, "L1", 18, INK_GREY, F_TYPE);
        ui_text(SCREEN_W - 88 + 22, 71, "R1", 18, INK_GREY, F_TYPE);
    }
    // the double rule under the masthead
    ui_fill(88, 122, SCREEN_W - 176, 3, INK_BLACK);
    ui_fill(88, 129, SCREEN_W - 176, 1, INK_BLACK);
    Civil c = civil_from_days(g_app.today);
    (void)c;
    ui_text(88, 138, fmt_date_long(g_app.today), 20, INK_GREY, F_TYPE);
    ui_text_right(SCREEN_W - 88, 138, status_line(), 20, INK_GREY, F_TYPE);
}

int draw_hint_row(int x, int y, const std::vector<Hint>& hints)
{
    for (const Hint& h : hints) {
        if (h.btn == BTN_L1 || h.btn == BTN_R1 || h.btn == BTN_OPTIONS) {
            const char* t = h.btn == BTN_L1 ? "L1" : h.btn == BTN_R1 ? "R1" : "OPT";
            int tw = ui_text_width(t, 16, F_TYPE_BOLD);
            ui_rrect_outline(x, y, tw + 14, 26, 8, 2, INK_BLACK);
            ui_text(x + 7, y + 4, t, 16, INK_BLACK, F_TYPE_BOLD);
            x += tw + 14 + 10;
        } else if (h.btn == (BTN_LEFT | BTN_RIGHT) || h.btn == (BTN_UP | BTN_DOWN)) {
            bool horiz = h.btn == (BTN_LEFT | BTN_RIGHT);
            ui_rrect_outline(x, y, 52, 26, 8, 2, INK_BLACK);
            float cx = x + 26.0f, cy = y + 13.0f;
            if (horiz) {
                float a[6] = {cx - 15, cy, cx - 6, cy - 6, cx - 6, cy + 6}, b2[6] = {cx + 15, cy, cx + 6, cy - 6, cx + 6, cy + 6};
                ui_poly(a, 3, INK_BLACK); ui_poly(b2, 3, INK_BLACK);
            } else {
                float a[6] = {cx - 7, cy - 3, cx + 7, cy - 3, cx, cy - 10}, b2[6] = {cx - 7, cy + 3, cx + 7, cy + 3, cx, cy + 10};
                ui_poly(a, 3, INK_BLACK); ui_poly(b2, 3, INK_BLACK);
            }
            x += 52 + 10;
        } else {
            ui_button_icon(x, y, 26, h.btn, INK_BLACK);
            x += 26 + 10;
        }
        if (!h.text[0]) { x += 14; continue; }
        ui_text(x, y + 2, h.text, 21, INK_BLACK, F_TYPE);
        x += ui_text_width(h.text, 21, F_TYPE) + 38;
    }
    return x;
}

void draw_hints(const std::vector<Hint>& hints)
{
    begin_print();
    ui_fill(88, 982, SCREEN_W - 176, 1, INK_BLACK);
    draw_hint_row(88, 996, hints);
    // the colour bar a print shop leaves in the margin
    int cx = SCREEN_W - 88 - 240;
    const uint32_t bar[4] = {INK_PINK, INK_BLUE, INK_YELLOW, INK_BLACK};
    for (int i = 0; i < 4; i++) ui_fill(cx + i * 16, 1002, 12, 12, bar[i]);
    ui_text_right(SCREEN_W - 88, 996, strf("p. %d", g_tab + 1), 22, INK_GREY, F_TYPE);
}

// ---------------------------------------------------------------- dialogs

static void dim_screen()
{
    ui_blend(BL_NORMAL);
    ui_grain(false);
    ui_fill(0, 0, SCREEN_W, SCREEN_H, 0x99EFE8D6u);
}

static void draw_dialog_card(const std::string& title, const std::string& body, int& by)
{
    int w = 1060, x = (SCREEN_W - w) / 2;
    // measure
    int body_h = ui_paragraph(0, -4000, w - 120, body, 26, 0, F_TYPE, 36);
    int h = 150 + body_h + 150;
    int y = (SCREEN_H - h) / 2 - 20;
    ui_blend(BL_NORMAL);
    ui_card(x, y, w, h, -0.5f, C_CARD, 77, 120);
    begin_print();
    ui_text(x + 60, y + 44, title, 54, INK_BLACK, F_HEAD);
    ui_marker_underline((float)(x + 60), (float)(y + 112), (float)std::min(w - 120, ui_text_width(title, 54, F_HEAD) + 40), 6, INK_PINK, 5);
    ui_paragraph(x + 60, y + 140, w - 120, body, 26, INK_BLACK, F_TYPE, 36);
    ui_tape((float)(x + 120), (float)y + 4, 150, 40, -6, (INK_YELLOW & 0x00FFFFFFu) | (170u << 24), 3);
    ui_tape((float)(x + w - 130), (float)y + 4, 150, 40, 5, (INK_YELLOW & 0x00FFFFFFu) | (170u << 24), 4);
    by = y + h - 84;
}

bool confirm_dialog(const std::string& title, const std::string& body, const std::string& yes, const std::string& no, const std::function<void()>& behind)
{
    for (;;) {
        uint32_t b = ui_buttons();
        if (b & BTN_ACCEPT) return true;
        if (b & BTN_BACK) return false;
        ui_begin_frame();
        behind();
        dim_screen();
        int by = 0;
        draw_dialog_card(title, body, by);
        begin_print();
        int x = (SCREEN_W - 1060) / 2 + 60;
        ui_button_icon(x, by, 30, BTN_ACCEPT, INK_BLACK);
        ui_text(x + 42, by + 2, yes, 26, INK_BLACK, F_TYPE_BOLD);
        int x2 = x + 42 + ui_text_width(yes, 26, F_TYPE_BOLD) + 60;
        ui_button_icon(x2, by, 30, BTN_BACK, INK_BLACK);
        ui_text(x2 + 42, by + 2, no, 26, INK_BLACK, F_TYPE);
        ui_end_frame();
    }
}

void message_dialog(const std::string& title, const std::string& body, const std::function<void()>& behind)
{
    for (;;) {
        uint32_t b = ui_buttons();
        if (b & (BTN_ACCEPT | BTN_BACK)) return;
        ui_begin_frame();
        behind();
        dim_screen();
        int by = 0;
        draw_dialog_card(title, body, by);
        begin_print();
        int x = (SCREEN_W - 1060) / 2 + 60;
        ui_button_icon(x, by, 30, BTN_ACCEPT, INK_BLACK);
        ui_text(x + 42, by + 2, "ok", 26, INK_BLACK, F_TYPE_BOLD);
        ui_end_frame();
    }
}

// ---------------------------------------------------------------- csv

static std::string csv_field(const std::string& s)
{
    if (s.find_first_of(",\"\n") == std::string::npos) return s;
    std::string o = "\"";
    for (char c : s) { if (c == '"') o += '"'; o += c; }
    return o + "\"";
}

std::string export_csv(bool& ok)
{
    // the byte order mark tells a spreadsheet the file is UTF-8; without it Greek and accented names come out as gibberish
    std::string sessions = "\xEF\xBB\xBF" "date,start_time,title_id,title,minutes\n", games = "\xEF\xBB\xBF" "title_id,title,installed,hours,sessions,days_played,last_played,size_gb\n";
    for (const Session& s : g_app.ledger.sessions()) {
        int64_t d = day_of(s.start);
        Civil c = civil_from_days(d);
        int h = hour_of(s.start);
        int64_t sod = s.start + time_utc_offset() - d * 86400;
        sessions += strf("%04d-%02d-%02d,%02d:%02d,%s,%s,%lld\n", c.y, c.m, c.d, h, (int)((sod % 3600) / 60), s.id.c_str(), csv_field(g_app.ledger.name_of(s.id)).c_str(), (long long)((s.secs + 30) / 60));
    }
    for (const GameView& v : g_app.views) {
        std::string last = "";
        if (v.last_day) { Civil c = civil_from_days(v.last_day); last = strf("%04d-%02d-%02d", c.y, c.m, c.d); }
        games += strf("%s,%s,%s,%.2f,%d,%d,%s,%.1f\n", v.g->id.c_str(), csv_field(v.g->name).c_str(), v.g->present ? "yes" : "no", v.secs / 3600.0, v.gs ? v.gs->sessions : 0,
                      v.gs ? v.gs->days : 0, last.c_str(), v.g->bytes / 1073741824.0);
    }
    std::string dir = path_join(platform_data_dir(), "export");
    ok = write_text_file(path_join(dir, "tally-sessions.csv"), sessions) && write_text_file(path_join(dir, "tally-games.csv"), games);
    if (!ok) return "Could not write to " + dir;
    std::string where = dir;
    for (const std::string& usb : platform_usb_roots()) {
        std::string ud = path_join(usb, "Tally");
        if (write_text_file(path_join(ud, "tally-sessions.csv"), sessions) && write_text_file(path_join(ud, "tally-games.csv"), games)) where += "\nand " + ud;
    }
    return "Two files, tally-sessions.csv and tally-games.csv, are in\n" + where;
}

// ---------------------------------------------------------------- helpers

int text_from_top(int x, int top, const std::string& s, int size, uint32_t color, int face, int tracking)
{
    int t, b;
    ui_text_ink_box(s, size, face, t, b);
    ui_text(x, top - t, s, size, color, face, 0, tracking);
    return top - t + b;
}

int numeral(int x, int top, const std::string& s, int max_w, int size, int& bottom, uint32_t ia, uint32_t ib)
{
    while (size > 60 && ui_text_width(s, size, F_DISPLAY) > max_w) size -= 12;
    int t, b;
    ui_text_ink_box(s, size, F_DISPLAY, t, b);
    int y = top - t;
    int off = std::max(3, size / 60);
    ui_text_over(x, y, s, size, F_DISPLAY, ia, ib, off + 1, off, 0, 0);
    bottom = y + b;
    return ui_text_width(s, size, F_DISPLAY);
}

std::string game_title(const Game& g)
{
    std::string n = ui_printable(g.name, F_HEAD);
    return n.empty() ? g.id : n;
}

void draw_thumb(const std::string& id, int x, int y, int size, float tilt)
{
    const Halftone* h = art_for(id, size, tilt, 1);
    if (h) ui_halftone_draw(h, x, y);
}

void draw_column(int cx, int base, int h, int w, uint32_t ink, uint32_t seed)
{
    // the stroke has round ends, so it starts and stops half its width inside the column: nothing spills over the labels
    if (h > w) ui_marker_line((float)cx, base - w * 0.5f, (float)cx + 0.5f, base - h + w * 0.5f, (float)w, ink, seed);
    else ui_marker_line(cx - (w - h) * 0.5f, base - h * 0.5f, cx + (w - h) * 0.5f, base - h * 0.5f + 0.5f, (float)h, ink, seed);
}

void draw_marker_bar(int x, int y, int w, double frac, uint32_t ink, uint32_t seed, float thickness)
{
    if (frac < 0) frac = 0;
    if (frac > 1) frac = 1;
    int len = (int)(w * frac);
    if (len < 6) len = 6;
    ui_marker_line((float)x + thickness * 0.5f, (float)y, (float)(x + len) - thickness * 0.5f, (float)y + 1.0f, thickness, ink, seed);
}

std::string size_text(uint64_t bytes)
{
    if (!bytes) return "";
    double gb = bytes / 1073741824.0;
    if (gb >= 10) return strf("%.0f GB", gb);
    if (gb >= 1) return strf("%.1f GB", gb);
    return strf("%.0f MB", bytes / 1048576.0);
}

void draw_note(int x, int y, int w, const std::string& head, const std::string& body, float tilt, uint32_t seed)
{
    int bh = ui_paragraph(0, -4000, w - 56, body, 24, 0, F_TYPE, 32);
    int h = 30 + 54 + bh + 28;
    int saved = ui_blend_mode();
    ui_blend(BL_NORMAL);
    ui_card(x, y, w, h, tilt, C_CARD, seed, 80);
    begin_print();
    // text is not turned with the card; the tilt is small enough that it reads as a hand-stuck note
    ui_text(x + 28, y + 26, head, 40, INK_PINK, F_HAND, w - 56);
    ui_paragraph(x + 28, y + 84, w - 56, body, 24, INK_BLACK, F_TYPE, 32);
    ui_tape((float)(x + w * 0.5f), (float)y + 4, 150, 38, tilt * 1.6f - 2, ink_a(INK_YELLOW, 170), seed + 9);
    ui_blend(saved);
}
