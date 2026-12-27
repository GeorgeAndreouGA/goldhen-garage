// Tally - TODAY: the front page. A big figure for the week, the streak, what is on the table, what is gathering dust.
#include "app.h"
#include "platform.h"
#include "timeutil.h"

#include <algorithm>

namespace {

struct Pick { const GameView* v; int64_t secs; };

// The games to put on the table: most hours over the last 30 days; without hours, whatever was opened most recently.
// `by_hours` comes back false when nothing was counted in those 30 days and the list is the recent launches instead.
std::vector<Pick> picks_for_table(bool hours, bool& by_hours)
{
    App& A = g_app;
    std::vector<Pick> out;
    if (hours) {
        for (auto& kv : A.ledger.top_in_days(A.today - 29, A.today, 3)) {
            const GameView* v = A.view_of(kv.first);
            if (v) out.push_back({v, kv.second});
        }
    }
    by_hours = !out.empty();
    if (out.empty()) {
        std::vector<const GameView*> v;
        for (const GameView& g : A.views)
            if (g.g->present && g.last_day > 0) v.push_back(&g);
        std::stable_sort(v.begin(), v.end(), [](const GameView* a, const GameView* b) { return a->last_day > b->last_day; });
        for (size_t i = 0; i < v.size() && i < 3; i++) out.push_back({v[i], v[i]->secs});
    }
    return out;
}

struct Dust { const GameView* v; int64_t idle; };

}  // namespace

static void draw_empty_note()
{
    App& A = g_app;
    std::string body;
    if (!A.facts.db_ok) body = "The console's game list could not be read (" + (A.facts.db_err.empty() ? std::string("no reason given") : A.facts.db_err) + "). The Notes page shows what was found.";
    else body = "No games were found on this console. The Notes page shows what was found, and /data/tally/log.txt lists the tables in the console's database.";
    draw_note(560, 360, 800, "nothing to count", body, -0.8f, 7);
}

void draw_today()
{
    App& A = g_app;
    draw_chrome(TAB_TODAY);
    begin_print();
    const int64_t td = A.today;
    const bool hours = A.hours_known();
    if (A.views.empty()) { draw_empty_note(); return; }

    // ------------------------------------------------------------ left: the figure of the week
    std::string label, fig, unit, versus;
    bool up = false, show_arrow = false;
    if (hours) {
        int64_t week = A.ledger.secs_in_days(td - 6, td), before = A.ledger.secs_in_days(td - 13, td - 7);
        label = "THE LAST SEVEN DAYS";
        fig = week < 3600 ? fmt_hours(week, true) : fmt_hours(week, A.hm);
        unit = week < 3600 || A.hm ? "" : "hours";
        if (week == 0 && before == 0) versus = "a quiet fortnight";
        else if (before == 0) versus = "nothing the week before";
        else {
            int64_t diff = week - before;
            std::string d = fmt_hours(diff < 0 ? -diff : diff, true);
            if (diff == 0) versus = "same as the week before";
            else { versus = d + (diff > 0 ? " more" : " less") + " than the week before"; up = diff > 0; show_arrow = true; }
        }
    } else {
        int n = 0;
        const GameView* newest = nullptr;
        for (const GameView& v : A.views) {
            if (!v.g->present || v.last_day <= 0) continue;
            if (td - v.last_day < 30) n++;
            if (!newest || v.last_day > newest->last_day) newest = &v;
        }
        label = "OPENED IN THE LAST 30 DAYS";
        fig = strf("%d", n);
        unit = n == 1 ? "game" : "games";
        if (newest) versus = "latest: " + game_title(*newest->g) + ", " + fmt_ago(newest->last_day, td);
    }
    ink_label(88, 178, label, INK_BLACK, 22);
    ui_marker_underline(88, 214, (float)ui_text_width(label, 22, F_TYPE_BOLD, 3) + 6, 5, INK_YELLOW, 11);
    int bottom = 0;
    int w = numeral(84, 246, fig, 600, 420, bottom);   // room to its right for the remark
    if (!unit.empty()) {
        int ub = bottom;
        int t, b;
        ui_text_ink_box("hours", 64, F_HEAD_IT, t, b);
        ui_text(88 + w + 24, ub - b, unit, 64, INK_BLACK, F_HEAD_IT);
    }
    if (hours) {
        int64_t week = A.ledger.secs_in_days(td - 6, td);
        double h = week / 3600.0;
        std::string a1, a2;
        if (h >= 48) { a1 = "that's about"; a2 = strf("%.0f days awake", h / 16); }
        else if (h >= 4) { a1 = "that's about"; a2 = strf("%.0f films", h / 2); }
        if (!a1.empty()) {
            // (the text is centred on nx, which moves right when the figure is wide)
            const int half = std::max(ui_text_width(a1, 30, F_HAND), ui_text_width(a2, 38, F_HAND)) / 2;
            const float nx = (float)std::max(770, 84 + w + 26 + half);
            ui_text_tilted(nx, 300, a1, 30, F_HAND, INK_BLUE, -5);
            ui_text_tilted(nx, 342, a2, 38, F_HAND, INK_BLUE, -5);
            // the arrow points at the figure from its right edge, and is left out when the figure is too wide for one
            const int tip = std::max(630, 84 + w + 14);
            if (tip <= 700) ui_marker_arrow((float)tip + 60, 360, (float)tip, 400, 5, INK_BLUE, 23);
        }
    }
    int vy = bottom + 30;
    if (!versus.empty()) {
        int vx = 88;
        if (show_arrow) {
            if (up) ui_marker_arrow(104, vy + 44, 104, vy - 2, 6, INK_BLUE, 21);
            else ui_marker_arrow(104, vy - 2, 104, vy + 44, 6, INK_PINK, 22);
            vx = 132;
        }
        ui_text(vx, vy, ui_fit(versus, 34, F_HEAD_IT, 780 - (vx - 88)), 34, INK_BLACK, F_HEAD_IT);
    }

    // ------------------------------------------------------------ the streak
    int sy = vy + 80;
    Streak st = A.ledger.current_streak(td);
    Streak best = A.ledger.best_streak();
    ink_label(88, sy, "THE STREAK", INK_BLACK, 22);
    if (st.len > 0) {
        int shown = std::min(st.len, 15);
        int tw = ui_marker_tally(92, sy + 40, shown, 62, 6.5f, INK_BLACK, 31);
        std::string days = strf("%d %s in a row", st.len, st.len == 1 ? "day" : "days");
        int tx = 92 + tw + 30;
        ui_text(tx, sy + 40, days, 46, INK_BLACK, F_HEAD);
        if (st.len > 15) ui_text(tx, sy + 98, strf("(only the last 15 are tallied)"), 19, INK_GREY, F_TYPE);
        else if (best.len > st.len) ui_text(tx, sy + 98, strf("best run: %d days", best.len), 22, INK_GREY, F_TYPE);
        else if (st.len >= 2) ui_text(tx, sy + 94, "your longest yet", 22, INK_BLUE, F_HAND);
    } else {
        ui_text(92, sy + 38, "no run going. play something today.", 34, INK_GREY, F_HEAD_IT);
        if (best.len > 1) ui_text(92, sy + 86, strf("best run so far: %d days", best.len), 22, INK_GREY, F_TYPE);
    }

    // ------------------------------------------------------------ gathering dust
    std::vector<Dust> dust;
    uint64_t dust_bytes = 0;
    for (const GameView& v : A.views) {
        if (!v.g->present || !v.g->bytes) continue;
        // never opened: it has been gathering dust since it was installed
        int64_t idle = v.last_day > 0 ? td - v.last_day : v.g->installed_at > 0 ? td - day_of(v.g->installed_at) : 9999;
        if (idle < 60) continue;
        dust.push_back({&v, idle});
        dust_bytes += v.g->bytes;
    }
    std::sort(dust.begin(), dust.end(), [](const Dust& a, const Dust& b) { return a.v->g->bytes > b.v->g->bytes; });
    {
        int cx = 88, cy = 738, cw = 800, ch = 236;
        ui_blend(BL_NORMAL);
        ui_card(cx, cy, cw, ch, -0.5f, C_CARD, 91, 80);
        begin_print();
        ui_text(cx + 30, cy + 18, "gathering dust", 36, INK_PINK, F_HAND);
        if (dust.empty()) {
            ui_text(cx + 30, cy + 84, "Everything installed has been played within two months.", 24, INK_BLACK, F_TYPE, cw - 60);
            ui_text(cx + 30, cy + 124, "A tidy shelf.", 34, INK_BLACK, F_HEAD_IT);
        } else {
            int ry = cy + 68;
            for (size_t i = 0; i < dust.size() && i < 3; i++) {
                const Dust& d = dust[i];
                ui_text(cx + 30, ry, ui_fit(game_title(*d.v->g), 28, F_HEAD, 400), 28, INK_BLACK, F_HEAD);
                ui_text_right(cx + 560, ry + 6, size_text(d.v->g->bytes), 22, INK_BLACK, F_TYPE_BOLD);
                ui_text_right(cx + cw - 30, ry + 6, d.v->last_day <= 0 ? "never opened" : strf("idle %lld days", (long long)d.idle), 22, INK_GREY, F_TYPE);
                ry += 38;
            }
            ui_fill(cx + 30, cy + ch - 52, cw - 60, 1, INK_GREY);
            ui_text(cx + 30, cy + ch - 42, strf("%d %s, %s doing nothing", (int)dust.size(), dust.size() == 1 ? "game" : "games", size_text(dust_bytes).c_str()), 24, INK_BLACK, F_TYPE_BOLD);
        }
        ui_tape((float)cx + 140, (float)cy + 3, 150, 36, -5, ink_a(INK_YELLOW, 170), 61);
    }

    // ------------------------------------------------------------ right: on the table
    const int rx = 960;
    bool by_hours = false;
    std::vector<Pick> table = picks_for_table(hours, by_hours);
    const char* what = by_hours ? "ON THE TABLE" : "JUST PLAYED";
    ink_label(rx, 178, what, INK_BLACK, 22);
    ui_text(rx + ui_text_width(what, 22, F_TYPE_BOLD, 3) + 22, 177, by_hours ? "most hours, last 30 days" : "last opened", 24, INK_GREY, F_HEAD_IT);
    ui_marker_underline((float)rx, 214, 220, 5, INK_YELLOW, 12);
    if (!table.empty()) {
        const GameView* v = table[0].v;
        int art = 340;
        draw_art_card(v->g->id, rx, 246, art, -2.0f, 4101, true, 16);
        int ty = 246 + art + 32 + 22;
        ui_text(rx, ty, ui_fit(game_title(*v->g), 40, F_HEAD, 430), 40, INK_BLACK, F_HEAD);
        std::string sub = by_hours ? A.hours(table[0].secs) + " in thirty days" : (v->last_day > 0 ? "played " + fmt_ago(v->last_day, td) : "");
        ui_text(rx, ty + 52, sub, 24, INK_GREY, F_TYPE);
        // a sticker for first place
        ui_blend(BL_NORMAL);
        ui_circle((float)rx + 20, 246 + 22, 34, INK_PINK);
        ui_circle((float)rx + 20, 246 + 22, 34 - 4, ink_a(INK_PINK, 255));
        ui_ring((float)rx + 20, 246 + 22, 27, 2.5f, C_CARD);
        ui_text_center(rx + 20, 246 + 22 - 25, "1", 46, C_CARD, F_HEAD);
        begin_print();
    }
    for (int i = 1; i < (int)table.size() && i < 3; i++) {
        const GameView* v = table[i].v;
        int by = 246 + (i - 1) * 190;
        int bx = 1432;
        draw_art_card(v->g->id, bx, by, 134, i == 1 ? 1.8f : -1.4f, 4200 + i, i == 1, 14);
        int tx = bx + 134 + 28 + 18;
        ui_text(tx, by + 10, strf("no. %d", i + 1), 30, INK_BLUE, F_HAND);
        int hh = ui_paragraph(tx, by + 56, SCREEN_W - 88 - tx, game_title(*v->g), 28, INK_BLACK, F_HEAD, 32, 2);
        std::string sub = by_hours ? A.hours(table[i].secs) : (v->last_day > 0 ? fmt_ago(v->last_day, td) : "");
        ui_text(tx, by + 56 + hh + 6, sub, 22, INK_GREY, F_TYPE);
    }

    // ------------------------------------------------------------ right bottom: fourteen days
    if (hours) {
        ink_label(rx, 744, "THE LAST FOURTEEN DAYS", INK_BLACK, 22);
        int base = 928, maxh = 128, bw = 36, pitch = 62;
        int64_t mx = 3600;
        for (int i = 0; i < 14; i++) { const DayInfo* d = A.ledger.day(td - 13 + i); if (d) mx = std::max(mx, d->secs); }
        for (int i = 0; i < 14; i++) {
            int64_t day = td - 13 + i;
            const DayInfo* d = A.ledger.day(day);
            int64_t secs = d ? d->secs : 0;
            int cx = rx + 20 + i * pitch;
            bool today = (i == 13);
            if (secs > 0) {
                int h = std::max(10, (int)(maxh * (double)secs / mx));
                draw_column(cx, base, h, bw, today ? INK_BLUE : INK_PINK, 70 + i);
                if (secs == mx || today) ui_text_center(cx, base - h - 28, fmt_hours(secs, false), 17, INK_BLACK, F_TYPE_BOLD);
            } else if (d && d->seen) {
                ui_circle((float)cx, (float)base - 8, 6, INK_GREY);
            } else {
                ui_fill(cx - 8, base - 3, 16, 2, INK_GREY);
            }
            std::string ini(1, "MTWTFSS"[weekday_of_day(day)]);
            ui_text_center(cx, base + 12, ini, 18, today ? INK_BLACK : INK_GREY, today ? F_TYPE_BOLD : F_TYPE);
        }
        ui_fill(rx - 6, base + 2, 14 * pitch - 6, 2, INK_BLACK);
    } else {
        std::string body = A.tracker.installed()
            ? "The tracker is installed. Play a game for a few minutes and come back. Still nothing? Switch on \"Enable Plugin Loader\" in GoldHEN's Plugin Settings."
            : "This console keeps no hours counter. Switch the tracker on from the Notes page and every game you start from then on is timed. Until then you get launch dates only.";
        draw_note(rx, 726, 872, A.tracker.installed() ? "waiting for a game" : "no hours yet", body, 0.5f, 33);
    }
    // a busiest-day footnote under the second and third pick
    if (hours) {
        int64_t bd = 0, bs = 0;
        int sessions = 0;
        for (int64_t d = td - 6; d <= td; d++) {
            const DayInfo* di = A.ledger.day(d);
            if (!di) continue;
            sessions += di->sessions;
            if (di->secs > bs) { bs = di->secs; bd = d; }
        }
        if (bs > 0) {
            ui_text(1432, 640, strf("%d %s this week", sessions, sessions == 1 ? "session" : "sessions"), 22, INK_BLACK, F_TYPE);
            ui_text(1432, 672, strf("busiest: %s, %s", weekday_short(weekday_of_day(bd)), fmt_hours(bs, true).c_str()), 22, INK_BLACK, F_TYPE);
        }
    }

    draw_hints({{BTN_L1, "previous page"}, {BTN_R1, "next page"}, {BTN_OPTIONS, "quit"}});
}
