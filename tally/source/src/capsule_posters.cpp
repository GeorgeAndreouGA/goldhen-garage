// Tally - the time capsule posters: a month as a short zine. Cover, games, trophies, pictures, day by day.
// Like the year-end posters, each one is a full 1920x1080 picture that can be saved and shared.
#include "app.h"
#include "platform.h"
#include "timeutil.h"

#include <algorithm>
#include <math.h>

namespace {

const char* GRADE_NAME[5] = {"", "platinum", "gold", "silver", "bronze"};

std::string name_for(const std::string& id)
{
    if (const GameView* v = g_app.view_of(id)) return game_title(*v->g);
    std::string n = ui_printable(g_app.ledger.name_of(id), F_HEAD);
    return n.empty() ? id : n;
}

std::string hm_text(int64_t secs)
{
    int64_t m = (secs + 30) / 60;
    if (m < 60) return strf("%lldm", (long long)m);
    return strf("%lldh %02lldm", (long long)(m / 60), (long long)(m % 60));
}

std::string upper(const std::string& s) { std::string o; for (char c : s) o += (char)toupper((unsigned char)c); return o; }

std::string plural(int n, const char* one, const char* many) { return strf("%d %s", n, n == 1 ? one : many); }

enum Kind { K_COVER, K_GAMES, K_TROPHIES, K_PICTURES, K_DAYS, K_EMPTY };

std::vector<int> kinds_of(const MonthStory& m)
{
    std::vector<int> k;
    if (!m.any) { k.push_back(K_EMPTY); return k; }
    k.push_back(K_COVER);
    if (!m.top.empty()) k.push_back(K_GAMES);
    if (!m.trophies.empty()) k.push_back(K_TROPHIES);
    if (!m.picks.empty()) k.push_back(K_PICTURES);
    k.push_back(K_DAYS);
    return k;
}

// ---------------------------------------------------------------- little pictograms

// A trophy cup, `s` pixels across, centred on (cx, cy). Platinum is blue, gold yellow, silver pencil grey, bronze pink under yellow.
void draw_cup(float cx, float cy, float s, int grade, uint32_t seed)
{
    auto P = [&](float x, float y, float* o) { o[0] = cx + x * s; o[1] = cy + y * s; };
    float bowl[12];
    P(-0.50f, -0.55f, bowl); P(0.50f, -0.55f, bowl + 2); P(0.42f, 0.02f, bowl + 4); P(0.18f, 0.30f, bowl + 6); P(-0.18f, 0.30f, bowl + 8); P(-0.42f, 0.02f, bowl + 10);
    float stem[8];
    P(-0.07f, 0.28f, stem); P(0.07f, 0.28f, stem + 2); P(0.07f, 0.55f, stem + 4); P(-0.07f, 0.55f, stem + 6);
    float base[8];
    P(-0.30f, 0.55f, base); P(0.30f, 0.55f, base + 2); P(0.34f, 0.72f, base + 4); P(-0.34f, 0.72f, base + 6);
    uint32_t fill = INK_YELLOW;
    if (grade == 1) fill = INK_BLUE;
    else if (grade == 3) fill = ink_a(INK_GREY, 150);
    float lw = std::max(2.0f, s * 0.05f);
    // handles
    ui_ring(cx - 0.55f * s, cy - 0.28f * s, 0.20f * s, lw * 1.4f, INK_BLACK);
    ui_ring(cx + 0.55f * s, cy - 0.28f * s, 0.20f * s, lw * 1.4f, INK_BLACK);
    if (grade == 4) { ui_poly(bowl, 6, ink_a(INK_PINK, 170)); ui_poly(stem, 4, ink_a(INK_PINK, 170)); ui_poly(base, 4, ink_a(INK_PINK, 170)); }
    ui_poly(bowl, 6, fill); ui_poly(stem, 4, fill); ui_poly(base, 4, fill);
    float ob[14], os[10], oa[10];
    for (int i = 0; i < 6; i++) { ob[i * 2] = bowl[i * 2]; ob[i * 2 + 1] = bowl[i * 2 + 1]; }
    ob[12] = bowl[0]; ob[13] = bowl[1];
    for (int i = 0; i < 4; i++) { os[i * 2] = stem[i * 2]; os[i * 2 + 1] = stem[i * 2 + 1]; oa[i * 2] = base[i * 2]; oa[i * 2 + 1] = base[i * 2 + 1]; }
    os[8] = stem[0]; os[9] = stem[1]; oa[8] = base[0]; oa[9] = base[1];
    ui_polyline(ob, 7, lw, INK_BLACK);
    ui_polyline(os, 5, lw, INK_BLACK);
    ui_polyline(oa, 5, lw, INK_BLACK);
    // a shine on the bowl
    ui_line(cx - 0.30f * s, cy - 0.38f * s, cx - 0.24f * s, cy - 0.05f * s, lw * 1.2f, 0xB4FFFFFFu);
    (void)seed;
}

// A camera, `s` wide, centred on (cx, cy).
void draw_camera(float cx, float cy, float s, uint32_t ink)
{
    float lw = std::max(2.0f, s * 0.08f);
    ui_rrect_outline(cx - s * 0.5f, cy - s * 0.3f, s, s * 0.7f, s * 0.1f, lw, ink);
    float bump[8] = {cx - s * 0.22f, cy - s * 0.3f, cx - s * 0.12f, cy - s * 0.46f, cx + s * 0.12f, cy - s * 0.46f, cx + s * 0.22f, cy - s * 0.3f};
    ui_polyline(bump, 4, lw, ink);
    ui_ring(cx, cy + s * 0.05f, s * 0.2f, lw, ink);
}

void capsule_frame(const MonthStory& m, int page, int pages)
{
    ui_blend(BL_NORMAL);
    ui_grain(false);
    ui_registration(46, 46, 9, INK_BLACK);
    ui_registration(SCREEN_W - 46, 46, 9, INK_BLACK);
    ui_registration(46, SCREEN_H - 46, 9, INK_BLACK);
    ui_registration(SCREEN_W - 46, SCREEN_H - 46, 9, INK_BLACK);
    begin_print();
    ui_text(88, 46, "TALLY", 30, INK_BLACK, F_DISPLAY, 0, 4);
    ui_text(88 + ui_text_width("TALLY", 30, F_DISPLAY, 4) + 18, 52, strf("time capsule, %s %d", month_name(m.month), m.year), 22, INK_GREY, F_TYPE);
    if (pages > 1) ui_text_right(SCREEN_W - 88, 50, strf("no. %d of %d", page + 1, pages), 22, INK_GREY, F_TYPE);
}

// Games to hang on the cover: the most played ones, else the ones the trophies and pictures came from.
std::vector<std::string> cover_games(const MonthStory& m)
{
    std::vector<std::string> v;
    auto add = [&](const std::string& id) { if (!id.empty() && std::find(v.begin(), v.end(), id) == v.end() && v.size() < 3) v.push_back(id); };
    for (auto& kv : m.top) add(kv.first);
    for (const Trophy& t : m.trophies) add(t.game);
    for (const Capture& c : m.picks) add(c.game);
    return v;
}

// ---------------------------------------------------------------- 1: cover

void poster_cover(const MonthStory& m)
{
    int bottom = 0;
    numeral(76, 150, upper(month_name(m.month)), 1180, 520, bottom);
    ui_text(92, bottom + 40, strf("%d, the time capsule", m.year), 64, INK_BLUE, F_HEAD_IT);
    ui_marker_underline(92, (float)bottom + 120, 520, 8, INK_YELLOW, 7100);
    std::string line;
    if (m.secs > 0) line = strf("%s %s across %s, on %s.", m.secs < 3600 ? hm_text(m.secs).c_str() : fmt_hours(m.secs, false).c_str(), m.secs < 3600 ? "" : "hours",
                                plural(m.games, "game", "games").c_str(), plural(m.days_played, "different day", "different days").c_str());
    else if (m.days_played > 0) line = strf("The console showed games being opened on %s.", plural(m.days_played, "day", "days").c_str());
    else line = "A quiet month for the hour counter.";
    int lh = ui_paragraph(92, bottom + 168, 1080, line, 48, INK_BLACK, F_HEAD, 60, 3);
    std::string more;
    if (!m.trophies.empty()) more = strf("%s unlocked", plural((int)m.trophies.size(), "trophy", "trophies").c_str());
    if (m.photos > 0) more += std::string(more.empty() ? "" : ", ") + plural(m.photos, "picture", "pictures") + " taken";
    if (m.clips > 0) more += std::string(more.empty() ? "" : ", ") + plural(m.clips, "clip", "clips") + " saved";
    if (!more.empty()) ui_text(92, bottom + 168 + lh + 20, more + ".", 30, INK_GREY, F_TYPE, 1100);

    // three ticket stubs along the bottom: what the month held
    struct Stub { std::string num, label; };
    std::vector<Stub> stubs;
    stubs.push_back({strf("%d", m.days_played), m.days_played == 1 ? "day played" : "days played"});
    if (!m.trophies.empty()) stubs.push_back({strf("%d", (int)m.trophies.size()), m.trophies.size() == 1 ? "trophy" : "trophies"});
    if (m.photos > 0) stubs.push_back({strf("%d", m.photos), m.photos == 1 ? "picture" : "pictures"});
    if (stubs.size() < 3 && m.clips > 0) stubs.push_back({strf("%d", m.clips), m.clips == 1 ? "clip" : "clips"});
    if (stubs.size() < 3 && m.streak.len > 1) stubs.push_back({strf("%d", m.streak.len), "days in a row"});
    for (size_t i = 0; i < stubs.size() && i < 3; i++) {
        int x = 96 + (int)i * 370, y = 800;
        ui_blend(BL_NORMAL);
        float tilt = (i % 2 ? 1.2f : -1.4f);
        ui_card(x, y, 330, 170, tilt, C_CARD, 7110 + (uint32_t)i, 85);
        begin_print();
        ui_text(x + 28, y + 8, stubs[i].num, 118, INK_PINK, F_DISPLAY);
        ui_text(x + 28, y + 128, stubs[i].label, 28, INK_BLACK, F_HAND);
        ui_tape((float)x + 165, (float)y + 4, 120, 32, (float)((int)i - 1) * 4.0f, ink_a(INK_YELLOW, 165), 7120 + (uint32_t)i);
    }

    static const int PX[3] = {1330, 1520, 1360}, PY[3] = {170, 410, 650};
    static const float TILT[3] = {3.0f, -4.0f, 2.2f};
    std::vector<std::string> cg = cover_games(m);
    for (size_t i = 0; i < cg.size(); i++) draw_art_card(cg[i], PX[i], PY[i], 250, TILT[i], 7130 + (uint32_t)i, i != 1, 16);
    ui_text_tilted(1590, 960, "a month in review", 40, F_HAND, INK_PINK, -4);
}

// ---------------------------------------------------------------- 2: the games

void poster_games(const MonthStory& m)
{
    ui_text(100, 120, "the games of the month", 112, INK_BLACK, F_HEAD);
    ui_text_tilted(480, 262, "by hours played", 40, F_HAND, INK_BLUE, -3);
    int64_t mx = std::max<int64_t>(1, m.top[0].second);
    size_t n = std::min<size_t>(5, m.top.size());
    for (size_t i = 0; i < n; i++) {
        int y = 330 + (int)i * 128;
        if (i > 0) ui_dashed(100, (float)y - 12, SCREEN_W - 100, (float)y - 12, 1.5f, 3, 7, ink_a(INK_GREY, 160));
        ui_text_over(110, y - 14, strf("%d", (int)i + 1), 158, F_DISPLAY, INK_PINK, INK_BLUE, 5, 4);
        draw_thumb(m.top[i].first, 270, y, 104, 0);
        ui_text(418, y + 2, ui_fit(name_for(m.top[i].first), 52, F_HEAD, 900), 52, INK_BLACK, F_HEAD);
        draw_marker_bar(418, y + 90, 900, (double)m.top[i].second / mx, i == 0 ? INK_PINK : INK_BLUE, 7200 + (uint32_t)i, 18);
        ui_text_right(SCREEN_W - 100, y + 20, m.top[i].second < 3600 ? hm_text(m.top[i].second) : fmt_hours(m.top[i].second, false) + " h", 46, INK_BLACK, F_TYPE_BOLD);
        ui_text_right(SCREEN_W - 100, y + 76, strf("%d%% of the month", m.secs > 0 ? (int)(100.0 * m.top[i].second / m.secs + 0.5) : 0), 22, INK_GREY, F_TYPE);
    }
    // a note on how the month compared, and what was new on the shelf
    std::string head, body;
    if (m.prev_secs > 0 && m.secs > 0) {
        int64_t d = m.secs - m.prev_secs;
        head = strf("vs %s", month_name(m.prev.m));
        body = strf("%s%s hours %s than the month before.", d >= 0 ? "+" : "-", fmt_hours(d < 0 ? -d : d, false).c_str(), d >= 0 ? "more" : "fewer");
    } else if (!m.newcomers.empty()) {
        head = "new on the shelf";
    }
    if (!m.newcomers.empty()) {
        std::string nw = "First time in the book: " + name_for(m.newcomers[0]) + (m.newcomers.size() > 1 ? strf(" and %d more.", (int)m.newcomers.size() - 1) : ".");
        body = body.empty() ? nw : body + " " + nw;
    }
    if (!body.empty()) draw_note(1150, 96, 670, head, body, -1.0f, 7210);
}

// ---------------------------------------------------------------- 3: trophies

void poster_trophies(const MonthStory& m)
{
    ui_text(100, 120, "trophies", 112, INK_BLACK, F_HEAD);
    int bottom = 0;
    numeral(96, 280, strf("%d", (int)m.trophies.size()), 560, 420, bottom);
    ui_text(104, bottom + 24, strf("unlocked in %s", month_name(m.month)), 46, INK_BLACK, F_HEAD_IT, 700);
    ui_text(104, bottom + 84, strf("across %s", plural(m.trophy_games, "game", "games").c_str()), 30, INK_GREY, F_TYPE, 700);
    // the four grades
    for (int g = 1; g <= 4; g++) {
        int x = 150 + (g - 1) * 170, y = 770;
        draw_cup((float)x, (float)y, 96, g, 7300 + (uint32_t)g);
        ui_text_center(x, y + 76, strf("%d", m.tcount[g]), 52, m.tcount[g] ? INK_BLACK : INK_GREY, F_DISPLAY);
        ui_text_center(x, y + 140, GRADE_NAME[g], 24, INK_GREY, F_HAND);
    }
    // the best of them, newest first within a grade. With only a few, each gets room to say what it was for.
    const int X = 900, W = SCREEN_W - 100 - X;
    const bool roomy = m.trophies.size() <= 3;
    size_t shown = std::min<size_t>(roomy ? 3 : 7, m.trophies.size());
    const int pitch = roomy ? 236 : 108;
    for (size_t i = 0; i < shown; i++) {
        const Trophy& t = m.trophies[i];
        int y = 190 + (int)i * pitch;
        Civil c = civil_from_days(day_of(t.when));
        std::string title = ui_printable(t.title.empty() ? "a hidden trophy" : t.title, F_HEAD);
        std::string game = t.game.empty() ? ui_printable(t.set_title, F_TYPE) : name_for(t.game);
        if (roomy) {
            if (t.grade == 1) ui_highlighter((float)X + 150, (float)y - 6, (float)W - 130, 214, INK_YELLOW, 150, 7320 + (uint32_t)i);
            else if (i > 0) ui_dashed((float)X, (float)y - 14, (float)X + W, (float)y - 14, 1.2f, 3, 6, ink_a(INK_GREY, 150));
            draw_cup((float)X + 66, (float)y + 92, 118, t.grade, 7330 + (uint32_t)i);
            ui_text(X + 170, y + 4, ui_fit(title, 64, F_HEAD, W - 190), 64, INK_BLACK, F_HEAD);
            ui_text(X + 170, y + 88, ui_fit(game, 30, F_TYPE, W - 440) + "   " + strf("%d %s", c.d, month_short(c.m)), 30, INK_GREY, F_TYPE, W - 190);
            if (!t.desc.empty()) ui_paragraph(X + 170, y + 136, W - 190, ui_printable(t.desc, F_TYPE), 24, INK_BLACK, F_TYPE, 32, 2);
            if (t.grade == 1) ui_text_tilted((float)X + W - 110, (float)y + 40, "platinum!", 48, F_HAND, INK_PINK, -5);
            continue;
        }
        if (t.grade == 1) ui_highlighter((float)X + 84, (float)y - 6, (float)W - 64, 98, INK_YELLOW, 150, 7320 + (uint32_t)i);
        else if (i > 0) ui_dashed((float)X, (float)y - 8, (float)X + W, (float)y - 8, 1.2f, 3, 6, ink_a(INK_GREY, 150));
        draw_cup((float)X + 36, (float)y + 40, 58, t.grade, 7330 + (uint32_t)i);
        ui_text(X + 100, y + 2, ui_fit(title, 40, F_HEAD, W - 120), 40, INK_BLACK, F_HEAD);
        ui_text(X + 100, y + 54, ui_fit(game, 24, F_TYPE, W - 330) + "   " + strf("%d %s", c.d, month_short(c.m)), 24, INK_GREY, F_TYPE, W - 120);
        if (t.grade == 1) ui_text_tilted((float)X + W - 90, (float)y + 28, "platinum!", 40, F_HAND, INK_PINK, -5);
    }
    if (m.trophies.size() > shown) ui_text(X + 100, 190 + (int)shown * pitch + 6, strf("...and %d more.", (int)(m.trophies.size() - shown)), 30, INK_BLUE, F_HAND);
}

// ---------------------------------------------------------------- 4: pictures

void poster_pictures(const MonthStory& m)
{
    ui_text(100, 120, "what you saw", 112, INK_BLACK, F_HEAD);
    ui_text_tilted(1260, 190, strf("%s%s from %s", plural(m.photos, "picture", "pictures").c_str(), m.clips > 0 ? (" and " + plural(m.clips, "clip", "clips")).c_str() : "", month_name(m.month)).c_str(), 40, F_HAND, INK_BLUE, -2);
    size_t n = m.picks.size();
    int pw, ph, cols;
    if (n == 1) { pw = 960; cols = 1; }
    else if (n == 2) { pw = 760; cols = 2; }
    else if (n == 3) { pw = 520; cols = 3; }
    else if (n == 4) { pw = 500; cols = 2; }
    else { pw = 480; cols = 3; }
    ph = pw * 9 / 16;
    const int pad = 14, cap = 64;
    int cw = pw + 2 * pad, ch = ph + pad + cap;
    int rows = (int)((n + cols - 1) / cols);
    int gapx = 54, gapy = 46;
    int gw = cols * cw + (cols - 1) * gapx;
    int x0 = (SCREEN_W - gw) / 2, y0 = rows == 1 ? 340 : 250;
    if (n == 1) y0 = 230;
    for (size_t i = 0; i < n; i++) {
        const Capture& c = m.picks[i];
        int col = (int)(i % cols), row = (int)(i / cols);
        // a short last row is centred
        int in_row = std::min<int>(cols, (int)n - row * cols);
        int rx = x0 + (cols - in_row) * (cw + gapx) / 2;
        int x = rx + col * (cw + gapx) - (row == rows - 1 ? 0 : 0), y = y0 + row * (ch + gapy);
        float tilt = ((int)(ui_hash(7400, (uint32_t)i) % 50) - 25) / 10.0f;   // -2.5 .. 2.4 degrees
        ui_blend(BL_NORMAL);
        ui_card(x, y, cw, ch, tilt, C_CARD, 7400 + (uint32_t)i, 95);
        ui_blend(BL_MULTIPLY);
        ui_grain(true);
        const Halftone* h = ui_halftone_load_photo(c.path, pw, ph, tilt, 0);
        float ccx = x + cw * 0.5f, ccy = y + ch * 0.5f;
        float a = tilt * 3.14159265f / 180.0f;
        // the photo sits in the upper part of the card: its centre is (ch - ph) / 2 - cap / 2 above the card's centre, turned with the card
        float off = -((float)ch * 0.5f - pad - ph * 0.5f);
        float px = ccx - off * sinf(a), py = ccy + off * cosf(a);
        if (h) ui_halftone_draw(h, (int)(px - ui_halftone_size(h) / 2.0f), (int)(py - ui_halftone_height(h) / 2.0f));
        else { ui_fill((int)(px - pw / 2), (int)(py - ph / 2), pw, ph, ink_a(INK_GREY, 60)); ui_text_center((int)px, (int)py - 14, "picture not readable", 26, INK_GREY, F_TYPE); }
        Civil d = civil_from_days(day_of(c.when));
        std::string who = c.game.empty() ? "" : name_for(c.game);
        std::string capt = (who.empty() ? std::string() : ui_fit(who, 28, F_HAND, pw - 180) + ", ") + strf("%d %s", d.d, month_short(d.m));
        float coff = ch * 0.5f - cap * 0.5f - 4;
        ui_text_tilted(ccx - coff * sinf(a), ccy + coff * cosf(a), capt, 28, F_HAND, INK_BLACK, tilt);
        ui_tape((float)x + cw * 0.5f + (int)(ui_hash(7410, (uint32_t)i) % 60) - 30, (float)y + 2, 130, 34, tilt * 1.5f - 3 + (int)(ui_hash(7411, (uint32_t)i) % 6), ink_a(INK_YELLOW, 165), 7420 + (uint32_t)i);
    }
}

// ---------------------------------------------------------------- 5: day by day

void poster_days(const MonthStory& m)
{
    ui_text(100, 120, "day by day", 112, INK_BLACK, F_HEAD);
    int off = weekday_of_day(m.first_day);
    if (g_app.week_sun) off = (off + 1) % 7;
    const int rows = (off + days_in_month(m.year, m.month) + 6) / 7;
    const int X0 = 100, Y0 = 290, CW = 170, CH = rows >= 6 ? 100 : 118;
    static const char* WD_MON[7] = {"Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"};
    static const char* WD_SUN[7] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    for (int i = 0; i < 7; i++) ui_text_center(X0 + i * CW + CW / 2, Y0 - 38, g_app.week_sun ? WD_SUN[i] : WD_MON[i], 22, INK_GREY, F_TYPE_BOLD);
    int nd = days_in_month(m.year, m.month);
    int64_t smax = 1;
    for (int d = 1; d <= nd; d++) smax = std::max(smax, m.dsecs[d]);
    for (int d = 1; d <= nd; d++) {
        int idx = d - 1 + off, col = idx % 7, row = idx / 7;
        int x = X0 + col * CW, y = Y0 + row * CH;
        ui_frame_rect(x, y, CW, CH, ink_a(INK_GREY, 110), 1);
        ui_text(x + 9, y + 5, strf("%d", d), 22, INK_GREY, F_TYPE);
        bool best = m.best_day == m.first_day + d - 1 && m.dsecs[d] > 0;
        if (m.dsecs[d] > 0) {
            float frac = (float)m.dsecs[d] / smax;
            float rx = 34 + 14 * frac, ry = 26 + 8 * frac;
            float cx = (float)x + CW * 0.5f + 4, cy = (float)y + CH * 0.46f;
            if (best) ui_highlighter(cx - rx - 4, cy - ry, rx * 2 + 8, ry * 2, INK_YELLOW, 170, 7500 + (uint32_t)d);
            ui_marker_circle(cx, cy, rx, ry, 4.5f, best ? INK_BLUE : INK_PINK, 7510 + (uint32_t)d);
            ui_text_center((int)cx, (int)cy - 15, fmt_hours(m.dsecs[d], false), 28, INK_BLACK, F_TYPE_BOLD);
        } else if (m.dseen[d]) {
            ui_marker_cross((float)x + CW * 0.5f, (float)y + CH * 0.46f, 24, 4, INK_PINK, 7520 + (uint32_t)d);
        }
        if (m.dtrophies[d] > 0) {
            draw_cup((float)x + 22, (float)y + CH - 24, 24, 2, 7530 + (uint32_t)d);
            if (m.dtrophies[d] > 1) ui_text(x + 38, y + CH - 40, strf("%d", m.dtrophies[d]), 20, INK_BLACK, F_TYPE_BOLD);
        }
        if (m.dphotos[d] > 0) {
            draw_camera((float)x + CW - 36, (float)y + CH - 26, 26, INK_BLUE);
            if (m.dphotos[d] > 1) ui_text(x + CW - 22, y + CH - 40, strf("%d", m.dphotos[d]), 20, INK_BLACK, F_TYPE_BOLD);
        }
    }
    // the cards on the right
    struct Card { std::string head, val, sub; };
    std::vector<Card> cards;
    if (m.best_day) {
        Civil c = civil_from_days(m.best_day);
        cards.push_back({"biggest day", hm_text(m.best_day_secs), strf("%s %d %s", weekday_short(weekday_of_day(m.best_day)), c.d, month_short(c.m))});
    }
    if (m.streak.len > 1) {
        Civil a = civil_from_days(m.streak.start), b = civil_from_days(m.streak.end);
        cards.push_back({"longest run", strf("%d days", m.streak.len), strf("%d %s to %d %s", a.d, month_short(a.m), b.d, month_short(b.m))});
    }
    cards.push_back({"days played", strf("%d", m.days_played), strf("of %d in %s", nd, month_name(m.month))});
    if (m.days_played > 0 && m.secs > 0) cards.push_back({"an average day", hm_text(m.secs / m.days_played), "on the days you played"});
    for (size_t i = 0; i < cards.size() && i < 4; i++) {
        int x = 1356, y = 200 + (int)i * 190;
        ui_blend(BL_NORMAL);
        ui_card(x, y, 470, 164, i % 2 ? 0.8f : -0.9f, C_CARD, 7600 + (uint32_t)i, 85);
        begin_print();
        ui_text(x + 28, y + 12, cards[i].head, 32, INK_PINK, F_HAND);
        ui_text(x + 28, y + 52, ui_fit(cards[i].val, 64, F_HEAD, 420), 64, INK_BLACK, F_HEAD);
        ui_text(x + 28, y + 122, ui_fit(cards[i].sub, 22, F_TYPE, 420), 22, INK_GREY, F_TYPE);
        ui_tape((float)x + 235, (float)y + 3, 120, 30, (float)((int)i % 3 - 1) * 3.0f, ink_a(INK_YELLOW, 165), 7650 + (uint32_t)i);
    }
    // a key to the marks
    int ky = 938;
    int kx = X0;
    ui_marker_circle((float)kx + 20, (float)ky + 14, 18, 13, 3, INK_PINK, 7700);
    ui_text(kx + 50, ky, "hours played", 22, INK_GREY, F_TYPE);
    ui_marker_cross((float)kx + 290, (float)ky + 14, 18, 3, INK_PINK, 7701);
    ui_text(kx + 316, ky, "opened, no time known", 22, INK_GREY, F_TYPE);
    draw_cup((float)kx + 640, (float)ky + 12, 24, 2, 7702);
    ui_text(kx + 664, ky, "trophies", 22, INK_GREY, F_TYPE);
    draw_camera((float)kx + 846, (float)ky + 14, 26, INK_BLUE);
    ui_text(kx + 872, ky, "pictures", 22, INK_GREY, F_TYPE);
}

void poster_empty(const MonthStory& m)
{
    int bottom = 0;
    numeral(76, 190, upper(month_name(m.month)), 1200, 480, bottom);
    std::string body = "No play, trophies or pictures were found for this month.";
    if (capsule_months(g_app.ledger).size() > 1) body += " Pick another month with up and down.";
    draw_note(1060, 560, 700, "nothing in the capsule", body, 0.8f, 7800);
}

}  // namespace

int capsule_page_count(const MonthStory& m) { return (int)kinds_of(m).size(); }

void capsule_poster(const MonthStory& m, int page)
{
    std::vector<int> k = kinds_of(m);
    if (page < 0) page = 0;
    if (page >= (int)k.size()) page = (int)k.size() - 1;
    capsule_frame(m, page, (int)k.size());
    begin_print();
    switch (k[page]) {
    case K_COVER: poster_cover(m); break;
    case K_GAMES: poster_games(m); break;
    case K_TROPHIES: poster_trophies(m); break;
    case K_PICTURES: poster_pictures(m); break;
    case K_DAYS: poster_days(m); break;
    default: poster_empty(m); break;
    }
}
