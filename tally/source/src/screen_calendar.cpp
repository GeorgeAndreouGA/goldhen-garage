// Tally - CALENDAR: a wall calendar with the days you played marked in felt pen.
#include "app.h"
#include "platform.h"
#include "timeutil.h"

#include <algorithm>

namespace {

const int GX = 96, GY = 306, CW = 148, CH = 100;

int col_of(int64_t day) { return (weekday_of_day(day) + (g_app.week_sun ? 1 : 0)) % 7; }

struct MonthTotals { int played = 0; int64_t secs = 0; int64_t best_day = 0, best_secs = 0; };

MonthTotals totals_for(int y, int m)
{
    MonthTotals t;
    int64_t d0 = days_from_civil(y, m, 1);
    for (int d = 0; d < days_in_month(y, m); d++) {
        const DayInfo* di = g_app.ledger.day(d0 + d);
        if (!di || !di->played()) continue;
        t.played++;
        t.secs += di->secs;
        if (di->secs > t.best_secs) { t.best_secs = di->secs; t.best_day = d0 + d; }
    }
    return t;
}

void shift_month(CalState& c, int delta)
{
    int y = c.y, m = c.m + delta;
    while (m < 1) { m += 12; y--; }
    while (m > 12) { m -= 12; y++; }
    Civil now = civil_from_days(g_app.today);
    if (y > now.y || (y == now.y && m > now.m)) return;
    Civil s = civil_from_days(c.sel);
    int d = std::min(s.d, days_in_month(y, m));
    c.y = y; c.m = m;
    c.sel = days_from_civil(y, m, d);
    if (c.sel > g_app.today) c.sel = g_app.today;
}

}  // namespace

void calendar_init(CalState& c)
{
    Civil n = civil_from_days(g_app.today);
    c.y = n.y; c.m = n.m; c.sel = g_app.today;
}

static void draw_day_panel(const CalState& c)
{
    App& A = g_app;
    const int px = 1196, py = 196, pw = SCREEN_W - 88 - px, ph = 770;
    ui_blend(BL_NORMAL);
    ui_card(px, py, pw, ph, 0.35f, C_CARD, 2201, 90);
    begin_print();
    ui_tape((float)px + pw * 0.5f, (float)py + 3, 170, 38, -2, ink_a(INK_YELLOW, 170), 2202);

    Civil cv = civil_from_days(c.sel);
    ui_text(px + 40, py + 36, weekday_short(weekday_of_day(c.sel)), 26, INK_GREY, F_HEAD_IT);
    std::string head = strf("%d %s", cv.d, month_name(cv.m));
    ui_text(px + 40, py + 62, head, 64, INK_BLACK, F_HEAD);
    if (c.sel == A.today) ui_text(px + 40 + ui_text_width(head, 64, F_HEAD) + 24, py + 86, "today", 34, INK_PINK, F_HAND);

    const DayInfo* di = A.ledger.day(c.sel);
    int y = py + 160;
    if (di && di->secs > 0) {
        int bottom = 0;
        std::string fig = di->secs < 3600 ? fmt_hours(di->secs, true) : fmt_hours(di->secs, A.hm);
        int w = numeral(px + 36, y, fig, 360, 190, bottom);
        if (di->secs >= 3600 && !A.hm) {
            int t, b;
            ui_text_ink_box("hours", 40, F_HEAD_IT, t, b);
            ui_text(px + 36 + w + 18, bottom - b, "hours", 40, INK_BLACK, F_HEAD_IT);
        }
        y = bottom + 40;
        ui_fill(px + 40, y - 14, pw - 80, 1, INK_GREY);
        std::vector<std::pair<std::string, int64_t>> games(di->by_game.begin(), di->by_game.end());
        std::sort(games.begin(), games.end(), [](auto& a, auto& b) { return a.second > b.second; });
        // as many rows as fit above the line with the count of sessions
        const int foot = py + ph - 214;
        const size_t shown = std::min<size_t>(games.size(), (size_t)std::max(1, (foot - y) / 60));
        for (size_t i = 0; i < shown; i++) {
            const GameView* v = A.view_of(games[i].first);
            draw_thumb(games[i].first, px + 40, y, 56, 0);
            std::string nm = v ? game_title(*v->g) : A.ledger.name_of(games[i].first);
            ui_text(px + 116, y + 10, ui_fit(nm, 30, F_HEAD, pw - 116 - 200), 30, INK_BLACK, F_HEAD);
            ui_text_right(px + pw - 40, y + 14, fmt_hours(games[i].second, true), 26, INK_BLACK, F_TYPE_BOLD);
            y += 60;
        }
        std::string tail = di->sessions > 0 ? plural(di->sessions, "session", "sessions") : "";
        if (games.size() > shown) tail = strf("and %d more %s", (int)(games.size() - shown), games.size() - shown == 1 ? "game" : "games") + (tail.empty() ? "" : "  ·  " + tail);
        if (!tail.empty()) ui_text(px + 40, foot, tail, 22, INK_GREY, F_TYPE);
    } else if (di && di->seen) {
        ui_text(px + 40, y - 10, "You opened", 40, INK_BLACK, F_HEAD_IT);
        y += 50;
        int i = 0;
        for (auto& id : di->seen_games) {
            if (i++ >= 4) break;
            const GameView* v = A.view_of(id);
            draw_thumb(id, px + 40, y, 56, 0);
            ui_text(px + 116, y + 10, ui_fit(v ? game_title(*v->g) : A.ledger.name_of(id), 30, F_HEAD, pw - 116 - 60), 30, INK_BLACK, F_HEAD);
            y += 68;
        }
        std::string note = "The console showed a launch that day, but no time was counted.";
        if (di->seen_games.size() > 4) note = strf("And %d more. ", (int)di->seen_games.size() - 4) + note;
        ui_paragraph(px + 40, y + 8, pw - 80, note, 22, INK_GREY, F_TYPE, 30, 3);
    } else {
        ui_text(px + 40, y + 10, c.sel > A.today ? "not yet" : "nothing played", 54, INK_GREY, F_HEAD_IT);
        ui_marker_cross((float)px + pw * 0.5f, (float)y + 190, 80, 8, INK_PINK, 2210);
    }

    // the month in a few numbers, at the foot of the card
    MonthTotals mt = totals_for(c.y, c.m);
    int fy = py + ph - 160;
    ui_fill(px + 40, fy - 16, pw - 80, 2, INK_BLACK);
    ink_label(px + 40, fy, std::string(month_name(c.m)), INK_BLACK, 20);
    ui_text(px + 40, fy + 38, strf("%d of %d days played", mt.played, days_in_month(c.y, c.m)), 26, INK_BLACK, F_TYPE);
    if (mt.secs > 0) ui_text(px + 40, fy + 76, strf("%s counted%s", A.hours(mt.secs).c_str(), mt.best_secs ? (", best day the " + ordinal(civil_from_days(mt.best_day).d)).c_str() : ""), 26, INK_BLACK, F_TYPE);
}

void draw_calendar(CalState& c)
{
    App& A = g_app;
    draw_chrome(TAB_CALENDAR);
    begin_print();
    // title
    std::string mname = month_name(c.m);
    ui_text(GX - 4, 166, mname, 68, INK_BLACK, F_HEAD);
    ui_text(GX - 4 + ui_text_width(mname, 68, F_HEAD) + 20, 202, strf("%d", c.y), 34, INK_GREY, F_HEAD_IT);

    // weekday heads
    static const char* NAMES[7] = {"MON", "TUE", "WED", "THU", "FRI", "SAT", "SUN"};
    for (int i = 0; i < 7; i++) {
        int wd = (i + (A.week_sun ? 6 : 0)) % 7;
        ui_text_center(GX + i * CW + CW / 2, 272, NAMES[wd], 18, wd >= 5 ? INK_PINK : INK_GREY, F_TYPE_BOLD, 3);
    }
    int64_t d0 = days_from_civil(c.y, c.m, 1);
    int dim = days_in_month(c.y, c.m);
    int first_col = col_of(d0);
    int rows = (first_col + dim + 6) / 7;

    // lines of the grid
    ui_fill(GX, GY - 4, 7 * CW, 2, INK_BLACK);
    for (int r = 0; r <= rows; r++) ui_fill(GX, GY + r * CH - 1, 7 * CW, 1, ink_a(INK_GREY, 150));
    for (int k = 0; k <= 7; k++) ui_fill(GX + k * CW, GY, 1, rows * CH, ink_a(INK_GREY, 110));

    auto played = [&](int64_t d) { const DayInfo* di = A.ledger.day(d); return di && di->played(); };

    // streak runs of three days or more, in highlighter
    for (int r = 0; r < rows; r++) {
        int start = -1;
        for (int k = 0; k <= 7; k++) {
            int idx = r * 7 + k - first_col;
            bool on = k < 7 && idx >= 0 && idx < dim && played(d0 + idx);
            if (on && start < 0) start = k;
            if (!on && start >= 0) {
                // join to the previous/next row's run through the week break is left out on purpose: each row reads on its own
                int len = k - start;
                int64_t a = d0 + r * 7 + start - first_col;
                // a run counts when it is three days long somewhere (look past the edges of the row)
                int64_t lo = a, hi = a + len - 1;
                while (played(lo - 1)) lo--;
                while (played(hi + 1)) hi++;
                if (hi - lo + 1 >= 3)
                    ui_highlighter((float)(GX + start * CW + 6), (float)(GY + r * CH + CH * 0.30f), (float)(len * CW - 12), (float)(CH * 0.50f), INK_YELLOW, 175, 3000 + r * 10 + start);
                start = -1;
            }
        }
    }

    // the days
    for (int i = 0; i < dim; i++) {
        int64_t d = d0 + i;
        int col = (first_col + i) % 7, row = (first_col + i) / 7;
        int x = GX + col * CW, y = GY + row * CH;
        const DayInfo* di = A.ledger.day(d);
        bool future = d > A.today;
        ui_text(x + 10, y + 7, strf("%d", i + 1), 22, future ? ink_a(INK_GREY, 150) : INK_BLACK, d == A.today ? F_TYPE_BOLD : F_TYPE);
        if (d == A.today) ui_marker_circle((float)x + 24, (float)y + 21, 17, 15, 3.5f, INK_BLACK, 3100 + i);
        if (di && di->secs > 0) {
            ui_marker_circle((float)x + CW * 0.5f, (float)y + CH * 0.56f, CW * 0.34f, CH * 0.34f, 5.0f, INK_PINK, 3200 + (uint32_t)i);
            ui_text_center(x + CW / 2, y + (int)(CH * 0.56f) - 14, fmt_hours(di->secs, di->secs < 3600 || A.hm), 24, INK_BLACK, F_TYPE_BOLD);
        } else if (di && di->seen) {
            ui_marker_cross((float)x + CW * 0.5f, (float)y + CH * 0.58f, 22, 4.5f, INK_PINK, 3300 + (uint32_t)i);
        }
        if (d == c.sel) {
            ui_rrect_outline(x + 4, y + 4, CW - 8, CH - 8, 8, 4, INK_BLUE);
        }
    }
    // days of the neighbouring months, in pencil
    for (int k = 0; k < first_col; k++) {
        Civil pv = civil_from_days(d0 - (first_col - k));
        ui_text(GX + k * CW + 10, GY + 7, strf("%d", pv.d), 20, ink_a(INK_GREY, 120), F_TYPE);
    }
    int last_cell = first_col + dim;
    for (int k = last_cell; k < rows * 7; k++) ui_text(GX + (k % 7) * CW + 10, GY + (k / 7) * CH + 7, strf("%d", k - last_cell + 1), 20, ink_a(INK_GREY, 120), F_TYPE);

    draw_day_panel(c);
    draw_hints({{BTN_LEFT | BTN_RIGHT, "day"}, {BTN_UP | BTN_DOWN, "week"}, {BTN_SQUARE, "earlier month"}, {BTN_TRIANGLE, "later month"}, {BTN_ACCEPT, "today"}, {BTN_OPTIONS, "quit"}});
}

void calendar_input(CalState& c, uint32_t b)
{
    auto move = [&](int64_t delta) {
        int64_t d = c.sel + delta;
        if (d > g_app.today) d = g_app.today;
        c.sel = d;
        Civil cv = civil_from_days(d);
        c.y = cv.y; c.m = cv.m;
    };
    if (b & BTN_LEFT) move(-1);
    if (b & BTN_RIGHT) move(1);
    if (b & BTN_UP) move(-7);
    if (b & BTN_DOWN) move(7);
    if (b & BTN_SQUARE) shift_month(c, -1);
    if (b & BTN_TRIANGLE) shift_month(c, 1);
    if (b & BTN_ACCEPT) calendar_init(c);
}
