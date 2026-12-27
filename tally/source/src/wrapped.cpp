// Tally - WRAPPED: the year as a small zine, five posters. Each is a full 1920x1080 picture that can be saved and shared.
#include "app.h"
#include "platform.h"
#include "timeutil.h"

#include <algorithm>

namespace {

const char* WEEKDAYS[7] = {"Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday", "Sunday"};

const GameView* view_for(const std::string& id) { return g_app.view_of(id); }

std::string name_for(const std::string& id)
{
    if (const GameView* v = view_for(id)) return game_title(*v->g);
    std::string n = ui_printable(g_app.ledger.name_of(id), F_HEAD);
    return n.empty() ? id : n;
}

std::string hm_text(int64_t secs)
{
    int64_t m = (secs + 30) / 60;
    if (m < 60) return strf("%lldm", (long long)m);
    return strf("%lldh %02lldm", (long long)(m / 60), (long long)(m % 60));
}

void frame(const Wrapped& w, int page, int pages)
{
    ui_blend(BL_NORMAL);
    ui_grain(false);
    ui_registration(46, 46, 9, INK_BLACK);
    ui_registration(SCREEN_W - 46, 46, 9, INK_BLACK);
    ui_registration(46, SCREEN_H - 46, 9, INK_BLACK);
    ui_registration(SCREEN_W - 46, SCREEN_H - 46, 9, INK_BLACK);
    begin_print();
    ui_text(88, 46, "TALLY", 30, INK_BLACK, F_DISPLAY, 0, 4);
    ui_text(88 + ui_text_width("TALLY", 30, F_DISPLAY, 4) + 18, 52, strf("wrapped %d", w.year), 22, INK_GREY, F_TYPE);
    if (pages > 1) ui_text_right(SCREEN_W - 88, 50, strf("no. %d of %d", page + 1, pages), 22, INK_GREY, F_TYPE);
}

int pct_of(int64_t part, int64_t whole) { return whole > 0 ? (int)(100.0 * part / whole + 0.5) : 0; }

// ------------------------------------------------------------------ 1: cover

void poster_cover(const Wrapped& w)
{
    int bottom = 0;
    numeral(76, 150, strf("%d", w.year), 1260, 760, bottom);
    ui_text(92, bottom + 44, "the year in play", 70, INK_BLUE, F_HEAD_IT);
    ui_marker_underline(92, (float)bottom + 128, 520, 8, INK_YELLOW, 4);
    std::string line = strf("%s across %s, on %s.", fmt_amount(w.secs).c_str(), plural(w.games, "game", "games").c_str(),
                            plural(w.days_played, "different day", "different days").c_str());
    int lh = ui_paragraph(92, bottom + 176, 1120, line, 54, INK_BLACK, F_HEAD, 66, 3);
    int bm = 0;
    for (int i = 1; i < 12; i++) if (w.month_secs[i] > w.month_secs[bm]) bm = i;
    if (!w.top.empty())
        ui_text(92, bottom + 176 + lh + 24, "Most played: " + ui_fit(name_for(w.top[0].first), 28, F_TYPE, 620) + ".  Busiest month: " + std::string(month_name(bm + 1)) + ".", 28, INK_GREY, F_TYPE, 1180);
    // the three most played, taped to the cover
    static const int PX[3] = {1330, 1520, 1360}, PY[3] = {170, 410, 650};
    static const float TILT[3] = {3.0f, -4.0f, 2.2f};
    for (size_t i = 0; i < w.top.size() && i < 3; i++) draw_art_card(w.top[i].first, PX[i], PY[i], 250, TILT[i], 6100 + (uint32_t)i, i != 1, 16);
    ui_text_tilted(1590, 960, "year-end edition", 40, F_HAND, INK_PINK, -4);
}

// ------------------------------------------------------------------ 2: game of the year

void poster_top(const Wrapped& w)
{
    const std::string id = w.top[0].first;
    int64_t secs = w.top[0].second;
    draw_art_card(id, 110, 170, 540, -2.2f, 6200, true, 22);
    ui_text_tilted(1040, 220, "your game of the year", 54, F_HAND, INK_PINK, -3);
    std::string name = name_for(id);
    int size = utf8_length(name) <= 14 ? 124 : utf8_length(name) <= 26 ? 98 : 78;
    int th = ui_paragraph(760, 290, 1060, name, size, INK_BLACK, F_HEAD, size + 8, 3);
    ui_marker_underline(764, (float)(290 + th + 10), 360, 8, INK_PINK, 6210);
    int bottom = 0;
    std::string fig = secs < 3600 ? hm_text(secs) : fmt_hours(secs, false);
    int w1 = numeral(756, 290 + th + 76, fig, 700, 300, bottom);
    if (secs >= 3600) {
        int t, b;
        ui_text_ink_box("hours", 64, F_HEAD_IT, t, b);
        ui_text(760 + w1 + 24, bottom - b, "hours", 64, INK_BLACK, F_HEAD_IT);
    }
    int y = bottom + 60;
    ui_text(760, y, strf("%d%% of everything you played.", pct_of(secs, w.secs)), 46, INK_BLACK, F_HEAD_IT);
    // days it was played this year
    int days = 0;
    int64_t wd[7] = {0};
    int64_t a = days_from_civil(w.year, 1, 1), z = days_from_civil(w.year, 12, 31);
    for (int64_t d = a; d <= z; d++) {
        const DayInfo* di = g_app.ledger.day(d);
        if (!di) continue;
        auto it = di->by_game.find(id);
        if (it == di->by_game.end() || it->second <= 0) continue;
        days++;
        wd[weekday_of_day(d)] += it->second;
    }
    int best = 0;
    for (int i = 1; i < 7; i++) if (wd[i] > wd[best]) best = i;
    ui_text(760, y + 64, strf("You came back on %d %s, mostly on %ss.", days, days == 1 ? "day" : "days", WEEKDAYS[best]), 30, INK_GREY, F_TYPE, 1040);
    if (w.top.size() > 1) ui_text(760, y + 112, "Next in line: " + ui_fit(name_for(w.top[1].first), 30, F_TYPE, 640) + ", " + hm_text(w.top[1].second), 30, INK_GREY, F_TYPE, 1040);
}

// ------------------------------------------------------------------ 3: top five

void poster_five(const Wrapped& w)
{
    ui_text(100, 120, "the top five", 112, INK_BLACK, F_HEAD);
    ui_text_tilted(980, 190, "by hours played", 40, F_HAND, INK_BLUE, -3);
    int64_t mx = std::max<int64_t>(1, w.top[0].second);
    size_t n = std::min<size_t>(5, w.top.size());
    for (size_t i = 0; i < n; i++) {
        int y = 296 + (int)i * 138;
        if (i > 0) ui_dashed(100, (float)y - 12, SCREEN_W - 100, (float)y - 12, 1.5f, 3, 7, ink_a(INK_GREY, 160));
        int rt = 0;
        std::string r = strf("%d", (int)i + 1);
        ui_text_over(110, y - 12, r, 168, F_DISPLAY, INK_PINK, INK_BLUE, 5, 4);
        (void)rt;
        draw_thumb(w.top[i].first, 270, y + 2, 112, 0);
        ui_text(418, y + 6, ui_fit(name_for(w.top[i].first), 54, F_HEAD, 900), 54, INK_BLACK, F_HEAD);
        draw_marker_bar(418, y + 98, 900, (double)w.top[i].second / mx, i == 0 ? INK_PINK : INK_BLUE, 6300 + (uint32_t)i, 18);
        ui_text_right(SCREEN_W - 100, y + 24, w.top[i].second < 3600 ? hm_text(w.top[i].second) : fmt_hours(w.top[i].second, false) + " h", 46, INK_BLACK, F_TYPE_BOLD);
        ui_text_right(SCREEN_W - 100, y + 82, strf("%d%% of the year", pct_of(w.top[i].second, w.secs)), 22, INK_GREY, F_TYPE);
    }
}

// ------------------------------------------------------------------ 4: shape of the year

void poster_shape(const Wrapped& w)
{
    ui_text(100, 120, "the shape of the year", 112, INK_BLACK, F_HEAD);
    int64_t mmax = 1;
    int bm = 0;
    for (int i = 0; i < 12; i++) if (w.month_secs[i] > w.month_secs[bm]) bm = i;
    mmax = std::max<int64_t>(1, w.month_secs[bm]);
    ink_label(100, 300, "HOURS A MONTH", INK_BLACK, 22);
    int base = 840, maxh = 440, pitch = 86;
    for (int i = 0; i < 12; i++) {
        int cx = 140 + i * pitch;
        int64_t s = w.month_secs[i];
        if (s > 0) {
            int h = std::max(12, (int)(maxh * (double)s / mmax));
            draw_column(cx, base, h, 54, i == bm ? INK_BLUE : INK_PINK, 6400 + (uint32_t)i);
            if (i == bm) ui_text_center(cx, base - h - 34, fmt_hours(s, false), 24, INK_BLACK, F_TYPE_BOLD);
        } else {
            ui_fill(cx - 12, base - 3, 24, 2, INK_GREY);
        }
        ui_text_center(cx, base + 16, month_short(i + 1), 22, i == bm ? INK_BLACK : INK_GREY, i == bm ? F_TYPE_BOLD : F_TYPE);
    }
    ui_fill(100, base + 2, 12 * pitch - 12, 3, INK_BLACK);
    // weekdays
    ink_label(1240, 300, "AND WHICH DAYS", INK_BLACK, 22);
    int64_t wmax = 1;
    int bw = 0;
    for (int i = 0; i < 7; i++) if (w.weekday_secs[i] > w.weekday_secs[bw]) bw = i;
    wmax = std::max<int64_t>(1, w.weekday_secs[bw]);
    for (int i = 0; i < 7; i++) {
        int y = 356 + i * 76;
        ui_text(1240, y + 10, WEEKDAYS[i], 28, i == bw ? INK_BLACK : INK_GREY, i == bw ? F_TYPE_BOLD : F_TYPE);
        if (w.weekday_secs[i] > 0) draw_marker_bar(1430, y + 26, 340, (double)w.weekday_secs[i] / wmax, i == bw ? INK_BLUE : INK_PINK, 6420 + (uint32_t)i, 28);
    }
    ui_text(100, 930, strf("%s carried the year with %s.", month_name(bm + 1), fmt_amount(w.month_secs[bm]).c_str()), 40, INK_BLACK, F_HEAD_IT, 1100);
    ui_text_right(SCREEN_W - 100, 930, strf("a %s person", WEEKDAYS[bw]), 40, INK_BLUE, F_HAND);
}

// ------------------------------------------------------------------ 5: odds and ends

void poster_odds(const Wrapped& w)
{
    ui_text(100, 120, "odds & ends", 112, INK_BLACK, F_HEAD);
    struct Card { std::string head, val, sub; };
    std::vector<Card> cards;
    if (w.best_day) {
        Civil c = civil_from_days(w.best_day);
        cards.push_back({"biggest day", hm_text(w.best_day_secs), strf("%s %d %s", weekday_short(weekday_of_day(w.best_day)), c.d, month_short(c.m))});
    }
    if (w.longest_secs) {
        Civil c = civil_from_days(day_of(w.longest_start));
        cards.push_back({"longest sitting", hm_text(w.longest_secs), strf("%s, %d %s", ui_fit(w.longest_game.empty() ? "" : name_for(w.longest_game), 26, F_TYPE, 300).c_str(), c.d, month_short(c.m))});
    }
    if (w.streak.len > 0) {
        Civil a = civil_from_days(w.streak.start), b = civil_from_days(w.streak.end);
        cards.push_back({"longest run", plural(w.streak.len, "day", "days"), strf("%d %s to %d %s", a.d, month_short(a.m), b.d, month_short(b.m))});
    }
    cards.push_back({"after midnight", strf("%d", w.late_nights), w.late_nights == 1 ? "session started after midnight" : "sessions started after midnight"});
    cards.push_back({"days played", strf("%d", w.days_played), strf("of %d", (int)(days_from_civil(w.year + 1, 1, 1) - days_from_civil(w.year, 1, 1)))});
    if (w.days_played > 0) cards.push_back({"an average day", hm_text(w.secs / w.days_played), "on the days you played"});
    for (size_t i = 0; i < cards.size() && i < 6; i++) {
        int x = 100 + (int)(i % 3) * 590, y = 244 + (int)(i / 3) * 226;
        ui_blend(BL_NORMAL);
        float tilt = (i % 2 ? 0.9f : -0.8f);
        ui_card(x, y, 550, 196, tilt, C_CARD, 6500 + (uint32_t)i, 85);
        begin_print();
        ui_text(x + 34, y + 22, cards[i].head, 36, INK_PINK, F_HAND);
        ui_text(x + 34, y + 70, ui_fit(cards[i].val, 70, F_HEAD, 480), 70, INK_BLACK, F_HEAD);
        ui_text(x + 34, y + 148, ui_fit(cards[i].sub, 24, F_TYPE, 480), 24, INK_GREY, F_TYPE);
        ui_tape((float)x + 275, (float)y + 3, 140, 34, (float)((int)(i % 3) - 1) * 3.0f, ink_a(INK_YELLOW, 165), 6550 + (uint32_t)i);
    }
    // every day of the year, a square each
    ink_label(100, 712, "EVERY DAY OF THE YEAR", INK_BLACK, 20);
    int64_t jan1 = days_from_civil(w.year, 1, 1);
    int ndays = (int)(days_from_civil(w.year + 1, 1, 1) - jan1);
    int off = weekday_of_day(jan1);
    int64_t dmax = 1;
    for (int i = 0; i < ndays; i++) { const DayInfo* di = g_app.ledger.day(jan1 + i); if (di) dmax = std::max(dmax, di->secs); }
    const int P = 29, S = 23, X0 = 100, Y0 = 756;
    for (int i = 0; i < ndays; i++) {
        int col = (i + off) / 7, row = (i + off) % 7;
        int x = X0 + col * P, y = Y0 + row * P;
        const DayInfo* di = g_app.ledger.day(jan1 + i);
        if (di && di->secs > 0) ui_fill(x, y, S, S, ink_a(INK_PINK, 70 + (int)(185.0 * di->secs / dmax)));
        else if (di && di->seen) ui_frame_rect(x + 3, y + 3, S - 6, S - 6, INK_PINK, 2);
        else ui_frame_rect(x, y, S, S, ink_a(INK_GREY, 100), 1);
    }
    for (int m = 1; m <= 12; m++) {
        int i = (int)(days_from_civil(w.year, m, 1) - jan1);
        ui_text(X0 + ((i + off) / 7) * P, Y0 + 7 * P + 4, month_short(m), 16, INK_GREY, F_TYPE);
    }
}

void poster_empty(const Wrapped& w)
{
    int bottom = 0;
    numeral(76, 190, strf("%d", w.year), 1100, 600, bottom);
    std::string body = g_app.hours_known() ? "Nothing was counted in this year."
                                          : "No hours to wrap yet: this console keeps none. Switch the hour counter on in Notes, play for a while, and this page fills up.";
    draw_note(1060, 300, 700, "nothing to wrap", body, 0.8f, 6600);
}

}  // namespace

int wrapped_page_count(const Wrapped& w) { return w.any && !w.top.empty() ? 5 : 1; }

void wrapped_poster(const Wrapped& w, int page)
{
    int pages = wrapped_page_count(w);
    frame(w, page, pages);
    begin_print();
    if (pages == 1) { poster_empty(w); return; }
    switch (page) {
    case 0: poster_cover(w); break;
    case 1: poster_top(w); break;
    case 2: poster_five(w); break;
    case 3: poster_shape(w); break;
    default: poster_odds(w); break;
    }
}

std::string wrapped_export(int year, bool& ok)
{
    Wrapped w = g_app.ledger.wrapped(year);
    int pages = wrapped_page_count(w);
    std::string dir = path_join(platform_data_dir(), "wrapped");
    std::vector<std::string> usb;
    for (const std::string& u : platform_usb_roots()) usb.push_back(path_join(u, "Tally"));
    ok = true;
    std::vector<bool> usb_ok(usb.size(), true);   // a full or locked stick is not named as holding the pictures
    for (int i = 0; i < pages; i++) {
        ui_begin_frame();
        wrapped_poster(w, i);
        std::string name = strf("tally-%d-%d.jpg", year, i + 1);
        if (!ui_save_jpg(path_join(dir, name), 92)) { ok = false; break; }
        for (size_t k = 0; k < usb.size(); k++)
            if (!ui_save_jpg(path_join(usb[k], name), 92)) usb_ok[k] = false;
    }
    if (!ok) return "Could not write the pictures to " + dir;
    std::string where = dir;
    for (size_t k = 0; k < usb.size(); k++)
        if (usb_ok[k]) where += "\nand " + usb[k];
    return strf("%d pictures, tally-%d-1.jpg and onwards, are in\n", pages, year) + where;
}

std::string capsule_export(const MonthStory& m, bool& ok)
{
    int pages = capsule_page_count(m);
    std::string dir = path_join(platform_data_dir(), "wrapped");
    std::vector<std::string> usb;
    for (const std::string& u : platform_usb_roots()) usb.push_back(path_join(u, "Tally"));
    ok = true;
    std::vector<bool> usb_ok(usb.size(), true);   // a full or locked stick is not named as holding the pictures
    for (int i = 0; i < pages; i++) {
        ui_begin_frame();
        capsule_poster(m, i);
        std::string name = strf("tally-capsule-%d-%02d-%d.jpg", m.year, m.month, i + 1);
        if (!ui_save_jpg(path_join(dir, name), 92)) { ok = false; break; }
        for (size_t k = 0; k < usb.size(); k++)
            if (!ui_save_jpg(path_join(usb[k], name), 92)) usb_ok[k] = false;
    }
    if (!ok) return "Could not write the pictures to " + dir;
    std::string where = dir;
    for (size_t k = 0; k < usb.size(); k++)
        if (usb_ok[k]) where += "\nand " + usb[k];
    return strf("%d pictures, tally-capsule-%d-%02d-1.jpg and onwards, are in\n", pages, m.year, m.month) + where;
}

// ------------------------------------------------------------------ the screen

void wrapped_init(WrappedState& w)
{
    std::vector<int> ys = g_app.ledger.years();
    w.year = ys.empty() ? civil_from_days(g_app.today).y : ys.back();
    w.page = 0;
    std::vector<MonthKey> ms = capsule_months(g_app.ledger);
    if (!ms.empty()) w.mk = ms.back();
    else { Civil c = civil_from_days(g_app.today); w.mk = {c.y, c.m}; }
}

// After "forget my history" (or a new year with nothing before it) the chosen year may hold nothing any more.
static void keep_year_valid(WrappedState& ws)
{
    std::vector<int> ys = g_app.ledger.years();
    if (!ys.empty() && std::find(ys.begin(), ys.end(), ws.year) == ys.end()) { ws.year = ys.back(); ws.page = 0; }
}

static MonthStory month_story(const WrappedState& ws) { return capsule_month(g_app.ledger, ws.mk.y, ws.mk.m, g_app.capsule_pics); }

void draw_wrapped(WrappedState& ws)
{
    keep_year_valid(ws);
    bool month = ws.mode == 1;
    Wrapped w;
    MonthStory ms;
    int pages;
    bool any;
    if (month) {
        ms = month_story(ws);
        pages = capsule_page_count(ms);
        any = ms.any;
    } else {
        w = g_app.ledger.wrapped(ws.year);
        pages = wrapped_page_count(w);
        any = w.any;
    }
    if (ws.page >= pages) ws.page = pages - 1;
    if (ws.page < 0) ws.page = 0;
    if (month) capsule_poster(ms, ws.page);
    else wrapped_poster(w, ws.page);
    // a slim strip with the controls, stuck over the bottom edge of the poster
    ui_blend(BL_NORMAL);
    ui_card(180, 1018, 1560, 50, 0, C_CARD, 6700, 100);
    begin_print();
    std::vector<Hint> h;
    if (pages > 1) h.push_back({BTN_LEFT | BTN_RIGHT, "pages"});
    if (month ? capsule_months(g_app.ledger).size() > 1 : g_app.ledger.years().size() > 1) h.push_back({BTN_UP | BTN_DOWN, month ? "month" : "year"});
    h.push_back({BTN_TRIANGLE, month ? "the whole year" : "month by month"});
    if (any) h.push_back({BTN_ACCEPT, "save pictures"});
    h.push_back({BTN_L1, ""});
    h.push_back({BTN_R1, "other tabs"});
    draw_hint_row(210, 1030, h);
    if (ws.toast_t > 0) {
        ws.toast_t -= 0.033f;
        ui_text_center(SCREEN_W / 2, 972, ws.toast, 26, INK_BLUE, F_HAND);
    }
}

void wrapped_input(WrappedState& ws, uint32_t b)
{
    bool month = ws.mode == 1;
    if (b & BTN_TRIANGLE) { ws.mode = month ? 0 : 1; ws.page = 0; return; }
    int pages, any;
    Wrapped w;
    MonthStory ms;
    if (month) {
        ms = month_story(ws);
        pages = capsule_page_count(ms);
        any = ms.any;
        std::vector<MonthKey> keys = capsule_months(g_app.ledger);
        auto it = std::find(keys.begin(), keys.end(), ws.mk);
        if (it == keys.end()) {   // a month with nothing in it: step to the nearest one with something
            it = std::lower_bound(keys.begin(), keys.end(), ws.mk);
            if ((b & BTN_DOWN) && it != keys.begin()) { ws.mk = *(it - 1); ws.page = 0; }
            else if ((b & BTN_UP) && it != keys.end()) { ws.mk = *it; ws.page = 0; }
        } else {
            if ((b & BTN_UP) && it + 1 != keys.end()) { ws.mk = *(it + 1); ws.page = 0; }
            if ((b & BTN_DOWN) && it != keys.begin()) { ws.mk = *(it - 1); ws.page = 0; }
        }
    } else {
        std::vector<int> ys = g_app.ledger.years();
        w = g_app.ledger.wrapped(ws.year);
        pages = wrapped_page_count(w);
        any = w.any;
        auto it = std::find(ys.begin(), ys.end(), ws.year);
        if ((b & BTN_UP) && it != ys.end() && it + 1 != ys.end()) { ws.year = *(it + 1); ws.page = 0; }
        if ((b & BTN_DOWN) && it != ys.end() && it != ys.begin()) { ws.year = *(it - 1); ws.page = 0; }
    }
    if ((b & BTN_RIGHT) && ws.page < pages - 1) ws.page++;
    if ((b & BTN_LEFT) && ws.page > 0) ws.page--;
    if ((b & BTN_ACCEPT) && any) {
        auto behind = [&] { draw_wrapped(ws); };
        // paint a "saving" note first: encoding the pictures takes a few seconds
        ui_begin_frame();
        draw_wrapped(ws);
        ui_blend(BL_NORMAL);
        ui_card(560, 440, 800, 200, 0, C_CARD, 6800, 120);
        begin_print();
        ui_text_center(SCREEN_W / 2, 500, "saving the pictures...", 44, INK_BLACK, F_HEAD_IT);
        ui_end_frame();
        bool ok = false;
        std::string msg = month ? capsule_export(month_story(ws), ok) : wrapped_export(ws.year, ok);
        message_dialog(ok ? "Saved" : "Could not save", msg, behind);
    }
}
