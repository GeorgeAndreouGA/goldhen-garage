// Tally - SHELF: every game, sorted the way you ask; and a page for each game.
#include "app.h"
#include "platform.h"
#include "timeutil.h"

#include <algorithm>
#include <ctype.h>

namespace {

enum { SORT_HOURS, SORT_RECENT, SORT_IDLE, SORT_NAME, SORT_SIZE, SORT_COUNT };
const char* SORT_TEXT[SORT_COUNT] = {"most hours first", "played most recently", "longest untouched first", "A to Z", "biggest first"};

const int ROWS = 9, ROW_H = 80, LIST_Y = 214;

std::vector<int> sort_modes()
{
    std::vector<int> m;
    if (g_app.hours_known()) m.push_back(SORT_HOURS);
    m.push_back(SORT_RECENT);
    m.push_back(SORT_IDLE);
    m.push_back(SORT_NAME);
    m.push_back(SORT_SIZE);
    return m;
}

std::string lower(const std::string& s)
{
    std::string o;
    for (char c : s) o += (char)tolower((unsigned char)c);
    return o;
}

std::vector<int> make_order(int sort_index)
{
    auto modes = sort_modes();
    int mode = modes[std::min<int>(sort_index, (int)modes.size() - 1)];
    const auto& v = g_app.views;
    std::vector<int> idx(v.size());
    for (size_t i = 0; i < v.size(); i++) idx[i] = (int)i;
    auto name_less = [&](int a, int b) { return lower(v[a].g->name) < lower(v[b].g->name); };
    std::stable_sort(idx.begin(), idx.end(), name_less);   // the tie-break for everything
    switch (mode) {
    case SORT_HOURS: std::stable_sort(idx.begin(), idx.end(), [&](int a, int b) { return v[a].secs != v[b].secs ? v[a].secs > v[b].secs : v[a].last_day > v[b].last_day; }); break;
    case SORT_RECENT: std::stable_sort(idx.begin(), idx.end(), [&](int a, int b) { return v[a].last_day > v[b].last_day; }); break;
    case SORT_IDLE: std::stable_sort(idx.begin(), idx.end(), [&](int a, int b) {
            if (v[a].g->present != v[b].g->present) return v[a].g->present;   // uninstalled ones are not a cleaning job
            return v[a].last_day < v[b].last_day; }); break;
    case SORT_SIZE: std::stable_sort(idx.begin(), idx.end(), [&](int a, int b) { return v[a].g->bytes > v[b].g->bytes; }); break;
    default: break;
    }
    return idx;
}

int mode_of(int sort_index)
{
    auto modes = sort_modes();
    return modes[std::min<int>(sort_index, (int)modes.size() - 1)];
}

std::string game_sub(const GameView& v)
{
    std::string s;
    if (!v.g->present) return "no longer installed";
    if (v.g->bytes) s = size_text(v.g->bytes);
    if (v.gs && v.gs->sessions > 0) s += strf("%s%d %s", s.empty() ? "" : "  ·  ", v.gs->sessions, v.gs->sessions == 1 ? "session" : "sessions");
    return s;
}

}  // namespace

// ---------------------------------------------------------------- the list

static void draw_list(ShelfState& s, const std::vector<int>& order)
{
    App& A = g_app;
    const bool hours = A.hours_known();
    int n = (int)order.size();
    if (s.sel >= n) s.sel = std::max(0, n - 1);
    if (s.sel < s.top) s.top = s.sel;
    if (s.sel >= s.top + ROWS) s.top = s.sel - ROWS + 1;
    if (s.top < 0) s.top = 0;

    std::string sortline = std::string("sorted: ") + SORT_TEXT[mode_of(s.sort)];
    ink_label(88, 176, "THE SHELF", INK_BLACK, 22);
    ui_text(88 + ui_text_width("THE SHELF", 22, F_TYPE_BOLD, 3) + 24, 176, sortline, 24, INK_GREY, F_HEAD_IT);
    if (n > 0) ui_text_right(SCREEN_W - 88, 177, strf("%d-%d of %d", s.top + 1, std::min(n, s.top + ROWS), n), 20, INK_GREY, F_TYPE);
    if (hours) { ui_text_right(1470, 182, "HOURS", 15, INK_GREY, F_TYPE_BOLD, 2); }
    ui_text_right(SCREEN_W - 88, 182 + 0, "", 15, INK_GREY, F_TYPE_BOLD);

    if (n == 0) {
        draw_note(560, 360, 800, "nothing on the shelf", "No games were found. Homebrew is hidden unless you switch it on in Notes.", -0.7f, 8);
        return;
    }
    int64_t mx = 1;
    for (const GameView& v : A.views) mx = std::max(mx, v.secs);
    int64_t td = A.today;

    for (int r = 0; r < ROWS && s.top + r < n; r++) {
        int i = s.top + r;
        const GameView& v = A.views[order[i]];
        int y = LIST_Y + r * ROW_H;
        bool sel = (i == s.sel);
        if (sel) ui_highlighter(80, (float)y - 2, SCREEN_W - 160, ROW_H - 6, INK_PINK, 120, 900 + (uint32_t)i);
        else if (r > 0) ui_dashed(88, (float)y - 4, SCREEN_W - 88, (float)y - 4, 1.2f, 3, 6, ink_a(INK_GREY, 150));
        ui_text_right(132, y + 16, strf("%d", i + 1), 30, sel ? INK_BLACK : INK_GREY, F_HEAD_IT);
        draw_thumb(v.g->id, 150, y + 3, 64, 0);
        ui_text(240, y + 4, ui_fit(game_title(*v.g), 34, F_HEAD, 620), 34, INK_BLACK, F_HEAD);
        std::string sub = game_sub(v);
        if (!sub.empty()) ui_text(240, y + 46, sub, 19, INK_GREY, F_TYPE);
        if (hours) {
            if (v.secs > 0) {
                draw_marker_bar(900, y + 36, 380, (double)v.secs / mx, INK_PINK, 300 + i, 13);
                ui_text_right(1470, y + 22, A.hours(v.secs), 28, INK_BLACK, F_TYPE_BOLD);
            } else {
                ui_text_right(1470, y + 22, "-", 28, INK_GREY, F_TYPE);
            }
        } else if (v.last_day > 0) {
            double fresh = 1.0 - std::min<int64_t>(td - v.last_day, 365) / 365.0;
            draw_marker_bar(900, y + 36, 380, fresh, INK_BLUE, 300 + i, 13);
        }
        std::string last = !v.g->present ? "" : v.last_day > 0 ? fmt_ago(v.last_day, td) : "never opened";
        ui_text_right(SCREEN_W - 88, y + 26, last, 22, sel ? INK_BLACK : INK_GREY, F_TYPE);
    }
    // a pencil scroll mark down the margin
    if (n > ROWS) {
        int ty = LIST_Y, th = ROWS * ROW_H - 10;
        ui_line(SCREEN_W - 64, (float)ty, SCREEN_W - 64, (float)(ty + th), 2, ink_a(INK_GREY, 120));
        float f0 = (float)s.top / n, f1 = (float)(s.top + ROWS) / n;
        ui_marker_line(SCREEN_W - 64, ty + th * f0, SCREEN_W - 64, ty + th * f1, 8, INK_BLUE, 71);
    }
}

// ---------------------------------------------------------------- one game

static void draw_page(ShelfState& s, const std::vector<int>& order)
{
    App& A = g_app;
    const GameView& v = A.views[order[s.sel]];
    const Game& g = *v.g;
    int64_t td = A.today;

    // left: the picture, taped on
    draw_art_card(g.id, 96, 198, 380, -1.6f, 7000 + s.sel, true, 18);
    int ty = 198 + 380 + 36 + 18;
    // the share of all play is printed lower down: with it there, the name gets two lines, not three
    const GameStats* gs = v.gs;
    int64_t total = 0;
    for (const GameView& o : A.views) total += o.gs ? o.gs->secs : 0;
    const bool share = gs && gs->secs > 0 && total > gs->secs;
    int th = ui_paragraph(96, ty, 440, game_title(g), 42, INK_BLACK, F_HEAD, 48, share ? 2 : 3);
    int y2 = ty + th + 6;
    ui_text(96, y2, g.id + (g.bytes ? "  ·  " + size_text(g.bytes) : ""), 22, INK_GREY, F_TYPE);
    if (!g.present) ui_text(96, y2 + 28, "no longer installed", 22, INK_PINK, F_HAND);
    else if (g.installed_at > 0) ui_text(96, y2 + 28, "installed " + fmt_date_short(day_of(g.installed_at)) + strf(" %d", civil_from_days(day_of(g.installed_at)).y), 22, INK_GREY, F_TYPE);

    // what share of everything this game is
    if (share) {
        int pct = (int)(100.0 * gs->secs / total + 0.5);
        int bt = 0;
        ink_label(96, 806, "OF ALL YOUR PLAY", INK_BLACK, 18);
        numeral(94, 840, strf("%d%%", std::max(1, pct)), 300, 190, bt, INK_YELLOW, INK_PINK);
    }

    // right: the figure
    const int rx = 640;
    if (v.secs <= 0) {
        // nothing counted for this game: what the console does know, and why that is all
        ink_label(rx, 178, "LAST PLAYED", INK_BLACK, 22);
        ui_marker_underline((float)rx, 214, 190, 5, INK_YELLOW, 14);
        int bottom = 0;
        if (v.last_day > 0 && td - v.last_day >= 2) {
            std::string days = strf("%lld", (long long)(td - v.last_day));
            int w = numeral(rx - 4, 246, days, 420, 300, bottom);
            int t, b;
            ui_text_ink_box("days ago", 52, F_HEAD_IT, t, b);
            ui_text(rx + w + 22, bottom - b, "days ago", 52, INK_BLACK, F_HEAD_IT);
        } else {
            ui_text(rx, 250, v.last_day > 0 ? fmt_ago(v.last_day, td) : "never opened", 110, INK_BLACK, F_HEAD_IT);
            bottom = 250 + 120;
        }
        std::vector<std::pair<std::string, std::string>> st;
        st.push_back({"SIZE", g.bytes ? size_text(g.bytes) : "-"});
        st.push_back({"INSTALLED", g.installed_at > 0 ? fmt_date_short(day_of(g.installed_at)) + strf(" %d", civil_from_days(day_of(g.installed_at)).y) : "-"});
        for (size_t i = 0; i < st.size(); i++) {
            int cx = 1130 + (int)i * 360;
            ui_text(cx, 200, st[i].first, 16, INK_GREY, F_TYPE_BOLD, 0, 2);
            ui_text(cx, 226, ui_fit(st[i].second, 40, F_HEAD, 330), 40, INK_BLACK, F_HEAD);
        }
        bool counting = A.hours_known();
        draw_note(rx + 40, 560, 1000, counting ? "no time counted yet" : "no hours on this console",
                  counting ? "The hour counter is on, but this game has not been played since it was switched on. Start it, play a few minutes, and the figures appear here."
                           : "The PS4 only remembers when a game was last opened, so this page can say that and little else. Switch the hour counter on from the Notes page and every game you start from then on is timed.",
                  0.4f, 7100);
        return;
    }
    ink_label(rx, 178, "TOTAL TIME", INK_BLACK, 22);
    ui_marker_underline((float)rx, 214, 190, 5, INK_YELLOW, 14);
    int bottom = 0;
    std::string fig = v.secs < 3600 ? fmt_hours(v.secs, true) : fmt_hours(v.secs, A.hm);
    int w = numeral(rx - 4, 246, fig, 420, 300, bottom);
    if (v.secs >= 3600 && !A.hm) {
        int t, b;
        ui_text_ink_box("hours", 52, F_HEAD_IT, t, b);
        ui_text(rx + w + 22, bottom - b, "hours", 52, INK_BLACK, F_HEAD_IT);
    }

    // stats
    struct Stat { const char* cap; std::string val; };
    std::vector<Stat> st;
    st.push_back({"LAST PLAYED", v.last_day > 0 ? fmt_ago(v.last_day, td) : "never opened"});
    st.push_back({"SESSIONS", gs && gs->sessions ? strf("%d", gs->sessions) : "-"});
    st.push_back({"LONGEST SESSION", gs && gs->longest ? fmt_hours(gs->longest, true) : "-"});
    st.push_back({"DAYS PLAYED", gs && gs->days ? strf("%d", gs->days) : "-"});
    st.push_back({"AVERAGE SESSION", gs && gs->sessions ? fmt_hours(gs->secs / gs->sessions, true) : "-"});
    st.push_back({"BEST RUN", gs && gs->streak_best > 1 ? strf("%d days", gs->streak_best) : "-"});
    for (size_t i = 0; i < st.size(); i++) {
        int cx = 1130 + (int)(i % 2) * 360, cy = 200 + (int)(i / 2) * 106;
        ui_text(cx, cy, st[i].cap, 16, INK_GREY, F_TYPE_BOLD, 0, 2);
        ui_text(cx, cy + 26, ui_fit(st[i].val, 40, F_HEAD, 330), 40, INK_BLACK, F_HEAD);
    }
    ui_fill(rx, 540 - 22, SCREEN_W - 88 - rx, 1, INK_BLACK);

    // month by month (last eight months)
    ink_label(rx, 540, "MONTH BY MONTH", INK_BLACK, 22);
    Civil c = civil_from_days(td);
    int64_t msecs[8];
    int mm[8], my[8];
    int64_t mmax = 1;
    for (int k = 0; k < 8; k++) {
        int m = c.m - (7 - k), y = c.y;
        while (m < 1) { m += 12; y--; }
        mm[k] = m; my[k] = y;
        int64_t d0 = days_from_civil(y, m, 1), t = 0;
        for (int d = 0; d < days_in_month(y, m); d++) {
            const DayInfo* di = A.ledger.day(d0 + d);
            if (!di) continue;
            auto it = di->by_game.find(g.id);
            if (it != di->by_game.end()) t += it->second;
        }
        msecs[k] = t;
        mmax = std::max(mmax, t);
    }
    int base = 900, maxh = 270, pitch = 74;
    for (int k = 0; k < 8; k++) {
        int cx = rx + 36 + k * pitch;
        if (msecs[k] > 0) {
            int h = std::max(10, (int)(maxh * (double)msecs[k] / mmax));
            draw_column(cx, base, h, 40, k == 7 ? INK_BLUE : INK_PINK, 800 + k);
            ui_text_center(cx, base - h - 26, fmt_hours(msecs[k], false), 17, INK_BLACK, F_TYPE_BOLD);
        } else {
            ui_fill(cx - 10, base - 3, 20, 2, INK_GREY);
        }
        ui_text_center(cx, base + 12, month_short(mm[k]), 18, k == 7 ? INK_BLACK : INK_GREY, k == 7 ? F_TYPE_BOLD : F_TYPE);
    }
    ui_fill(rx - 4, base + 2, 8 * pitch - 6, 2, INK_BLACK);

    // the last twelve weeks, a square for each day
    const int gx = 1290, gy = 610;
    ink_label(gx, 540, "THE LAST TWELVE WEEKS", INK_BLACK, 22);
    int64_t first_monday = td - weekday_of_day(td) - 11 * 7;
    int64_t dmax = 1;
    for (int64_t d = first_monday; d <= td; d++) {
        const DayInfo* di = A.ledger.day(d);
        if (!di) continue;
        auto it = di->by_game.find(g.id);
        if (it != di->by_game.end()) dmax = std::max(dmax, it->second);
    }
    for (int wk = 0; wk < 12; wk++)
        for (int dy = 0; dy < 7; dy++) {
            int64_t d = first_monday + wk * 7 + dy;
            if (d > td) continue;
            int x = gx + wk * 42, y = gy + dy * 42;
            const DayInfo* di = A.ledger.day(d);
            int64_t sec = 0;
            bool seen = false;
            if (di) {
                auto it = di->by_game.find(g.id);
                if (it != di->by_game.end()) sec = it->second;
                seen = di->seen_games.count(g.id) > 0;
            }
            if (sec > 0) {
                int a = 70 + (int)(185.0 * sec / dmax);
                ui_fill(x, y, 34, 34, ink_a(INK_PINK, std::min(255, a)));
            } else if (seen) {
                ui_rrect_outline(x + 2, y + 2, 30, 30, 4, 3, INK_PINK);
            } else {
                ui_frame_rect(x, y, 34, 34, ink_a(INK_GREY, 110), 1);
            }
            if (d == td) ui_frame_rect(x - 3, y - 3, 40, 40, INK_BLACK, 3);
        }
    for (int dy = 0; dy < 7; dy++) ui_text_right(gx - 12, gy + dy * 42 + 8, std::string(1, "MTWTFSS"[dy]), 16, INK_GREY, F_TYPE);
    ui_text(gx, gy + 7 * 42 + 4, "each square is a day, darker is longer", 18, INK_GREY, F_TYPE);

    // a hand-written remark about when this game gets played
    if (gs && gs->secs > 3600) {
        int64_t wd[7] = {0};
        for (auto& kv : A.ledger.days()) {
            auto it = kv.second.by_game.find(g.id);
            if (it != kv.second.by_game.end()) wd[weekday_of_day(kv.first)] += it->second;
        }
        int best = 0;
        for (int i = 1; i < 7; i++) if (wd[i] > wd[best]) best = i;
        static const char* DAYS[7] = {"Mondays", "Tuesdays", "Wednesdays", "Thursdays", "Fridays", "Saturdays", "Sundays"};
        ui_text_tilted(rx + 200, 476, strf("mostly %s", DAYS[best]), 34, F_HAND, INK_BLUE, -2.5f);
    }
}

void draw_shelf(ShelfState& s)
{
    draw_chrome(TAB_SHELF);
    begin_print();
    std::vector<int> order = make_order(s.sort);
    if (order.empty()) s.open = false;
    if (s.open && s.sel >= (int)order.size()) s.sel = (int)order.size() - 1;
    if (s.open) {
        draw_page(s, order);
        draw_hints({{BTN_BACK, "back to the shelf"}, {BTN_UP | BTN_DOWN, "other games"}, {BTN_OPTIONS, "quit"}});
    } else {
        draw_list(s, order);
        draw_hints({{BTN_ACCEPT, "open"}, {BTN_TRIANGLE, "change the order"}, {BTN_L1, "previous page"}, {BTN_R1, "next page"}, {BTN_OPTIONS, "quit"}});
    }
}

bool shelf_input(ShelfState& s, uint32_t b)
{
    int n = (int)g_app.views.size();
    if (s.open) {
        if (b & BTN_BACK) { s.open = false; return true; }
        if (b & (BTN_UP | BTN_LEFT)) { if (s.sel > 0) s.sel--; return true; }
        if (b & (BTN_DOWN | BTN_RIGHT)) { if (s.sel < n - 1) s.sel++; return true; }
        return false;
    }
    if (b & BTN_UP) { if (s.sel > 0) s.sel--; return true; }
    if (b & BTN_DOWN) { if (s.sel < n - 1) s.sel++; return true; }
    if (b & BTN_LEFT) { s.sel = std::max(0, s.sel - ROWS); return true; }
    if (b & BTN_RIGHT) { s.sel = std::min(std::max(0, n - 1), s.sel + ROWS); return true; }
    if (b & BTN_TRIANGLE) {
        s.sort = (s.sort + 1) % (int)sort_modes().size();
        s.sel = 0;
        s.top = 0;
        return true;
    }
    if ((b & BTN_ACCEPT) && n > 0) { s.open = true; return true; }
    return false;
}
