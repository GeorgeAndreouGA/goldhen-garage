// The want list: trophies the player is after (left page), and the games closest to being finished (right page).
#include "app.h"
#include "platform.h"
#include "timeutil.h"

#include <algorithm>
#include <map>

static const int ROWS = 8;
static const int ROW_H = 98;

std::vector<WantRow> want_rows()
{
    std::vector<WantRow> out;
    if (!g_app.have_book()) return out;
    UserBook& b = g_app.book();
    std::map<std::string, int> by_npwr;
    for (size_t i = 0; i < b.sets.size(); i++) by_npwr[b.sets[i].npwr] = (int)i;
    for (auto& k : hunt_all()) {
        auto it = by_npwr.find(k.first);
        if (it == by_npwr.end()) continue;
        const TrophySet& s = b.sets[it->second];
        if (!hunt_get(k.first, k.second).want) continue;
        for (size_t ti = 0; ti < s.t.size(); ti++)
            if (s.t[ti].id == k.second) {
                if (!s.t[ti].earned) out.push_back({it->second, (int)ti});
                break;
            }
    }
    std::stable_sort(out.begin(), out.end(), [&](const WantRow& a, const WantRow& c) {
        const TrophySet &x = b.sets[a.set], &y = b.sets[c.set];
        if (a.set != c.set) {
            if (x.percent() != y.percent()) return x.percent() > y.percent();
            return a.set < c.set;
        }
        return a.ti < c.ti;
    });
    return out;
}

std::vector<int> nearly_there()
{
    std::vector<int> v;
    if (!g_app.have_book()) return v;
    auto& sets = g_app.book().sets;
    for (size_t i = 0; i < sets.size(); i++)
        if (sets[i].left() > 0 && sets[i].tot.got[0] > 0) v.push_back((int)i);
    std::stable_sort(v.begin(), v.end(), [&](int a, int c) {
        if (sets[a].left() != sets[c].left()) return sets[a].left() < sets[c].left();
        return sets[a].percent() > sets[c].percent();
    });
    return v;
}

static void draw_left(WantsState& w, bool poster)
{
    const int X = 120, W = 798;
    std::vector<WantRow> rows = want_rows();
    UserBook& b = g_app.book();
    page_caps(X, 82, "THE WANT LIST", 30, C_IVORY, 9);
    ui_text_right(X + W, 90, rows.empty() ? "nothing yet" : strf("%d to get", (int)rows.size()), 22, C_IVORY_DIM, F_BODY_IT);
    ui_fill(X, 130, W, 1, alpha_of(C_GOLD_DK, 150));
    if (rows.empty()) {
        ui_text(X + 10, 190, "Nothing is flagged yet.", 34, C_IVORY, F_BODY_B);
        ui_paragraph(X + 10, 246, W - 40,
                     "Open any game, move to a trophy you are after and press the confirm button. It gets a gold flag here and on its stamp. "
                     "Square writes yourself a note about how you mean to get it.",
                     26, C_IVORY_DIM, F_BODY_IT, 36, 6);
        return;
    }
    int sel = std::max(0, std::min(w.sel[0], (int)rows.size() - 1));
    int page = sel / ROWS, pages = ((int)rows.size() + ROWS - 1) / ROWS;
    for (int r = 0; r < ROWS; r++) {
        int pos = page * ROWS + r;
        if (pos >= (int)rows.size()) break;
        const TrophySet& s = b.sets[rows[pos].set];
        const Trophy& t = s.t[rows[pos].ti];
        int y = 142 + r * ROW_H;
        bool on = pos == sel && w.col == 0 && !poster;
        if (on) {
            ui_fill(X - 6, y, W + 12, ROW_H - 6, alpha_of(C_GOLD, 26));
            ui_fill(X - 6, y, 4, ROW_H - 6, C_GOLD);
        }
        draw_mini_stamp(s, t, X + 10, y + 6, 78, false);
        bool secret = t.hidden && !g_app.show_secret;
        std::string nm = secret ? "A secret trophy" : safe_title(t.name, F_BODY_B);
        ui_text(X + 108, y + 4, ui_fit(nm, 27, F_BODY_B, W - 120), 27, C_IVORY, F_BODY_B);
        std::string sub = safe_title(s.name, F_BODY_IT) + "  \xC2\xB7  " + trophy_grade_name(t.grade);
        if (t.rate >= 0) sub += "  \xC2\xB7  " + percent_text(t.rate);
        ui_text(X + 108, y + 38, ui_fit(sub, 20, F_BODY_IT, W - 120), 20, t.rate >= 0 ? rarity_color(rarity_tier(t.rate)) : C_IVORY_DIM, F_BODY_IT);
        HuntMark m = hunt_get(s.npwr, t.id);
        if (!m.note.empty()) ui_text(X + 108, y + 58, ui_fit(m.note, 30, F_HAND, W - 120), 30, C_GOLD_HI, F_HAND);
        else if (on) ui_text(X + 108, y + 62, "(no note; Square writes one)", 19, C_MUTED, F_BODY_IT);
        if (r < ROWS - 1) ui_fill(X + 108, y + ROW_H - 4, W - 108, 1, alpha_of(0xFFFFFFFFu, 18));
    }
    ui_text_right(X + W, 944, strf("page %d of %d", page + 1, pages), 22, C_IVORY_DIM, F_BODY_IT);
}

static void draw_right(WantsState& w, bool poster)
{
    const int X = 1002, W = 798;
    UserBook& b = g_app.book();
    std::vector<int> v = nearly_there();
    page_caps(X, 82, "NEARLY THERE", 30, C_IVORY, 9);
    ui_text_right(X + W, 90, "fewest trophies left first", 22, C_IVORY_DIM, F_BODY_IT);
    ui_fill(X, 130, W, 1, alpha_of(C_GOLD_DK, 150));
    if (v.empty()) {
        ui_text(X + 10, 190, "No game is half done.", 34, C_IVORY, F_BODY_B);
        ui_paragraph(X + 10, 246, W - 40, "Games you have started but not finished are ranked here, the ones with the fewest trophies left on top.", 26, C_IVORY_DIM, F_BODY_IT, 36, 4);
        return;
    }
    const int RH = 98;
    int sel = std::max(0, std::min(w.sel[1], (int)v.size() - 1));
    int page = sel / ROWS, pages = ((int)v.size() + ROWS - 1) / ROWS;
    for (int r = 0; r < ROWS; r++) {
        int pos = page * ROWS + r;
        if (pos >= (int)v.size()) break;
        const TrophySet& s = b.sets[v[pos]];
        int y = 142 + r * RH;
        bool on = pos == sel && w.col == 1 && !poster;
        if (on) {
            ui_fill(X - 6, y, W + 12, RH - 6, alpha_of(C_GOLD, 26));
            ui_fill(X - 6, y, 4, RH - 6, C_GOLD);
        }
        draw_cover_thumb(s, X + 10, y + 8, 72);
        ui_text(X + 106, y + 6, ui_fit(safe_title(s.name, F_BODY_B), 27, F_BODY_B, 470), 27, C_IVORY, F_BODY_B);
        // what is left, by metal
        int sx = X + 116;
        bool any = false;
        for (int g = 1; g <= 4; g++) {
            int left = s.tot.n[g] - s.tot.got[g];
            if (left <= 0) continue;
            any = true;
            draw_seal((float)sx, (float)y + 62, 12, g, "", 10);
            sx += 20;
            sx += ui_text(sx, y + 48, std::to_string(left), 22, C_IVORY, F_BODY_B) + 20;
        }
        if (!any) ui_text(X + 106, y + 46, "nothing left", 22, C_IVORY_DIM, F_BODY_IT);
        ui_text(sx + 4, y + 50, strf("%d to go", s.left()), 20, C_IVORY_DIM, F_BODY_IT);
        draw_perf_meter(X + 596, y + 24, 120, 38, s.tot.n[0] ? (double)s.tot.got[0] / s.tot.n[0] : 0);
        ui_text_right(X + W, y + 28, strf("%d%%", s.percent()), 26, C_IVORY, F_BODY_B);
        if (r < ROWS - 1) ui_fill(X + 106, y + RH - 4, W - 106, 1, alpha_of(0xFFFFFFFFu, 18));
    }
    ui_text_right(X + W, 944, strf("page %d of %d", page + 1, pages), 22, C_IVORY_DIM, F_BODY_IT);
}

void draw_wants(WantsState& w, bool poster)
{
    if (!g_app.have_book()) return;
    draw_left(w, poster);
    draw_right(w, poster);
    draw_tabs(TAB_WANTS);
    if (!poster) {
        if (w.col == 0) draw_hints({{BTN_ACCEPT, "open the game"}, {BTN_SQUARE, "note"}, {BTN_TRIANGLE, "drop from list"}, {BTN_RIGHT, "nearly there"}, {BTN_L1 | 0, "sections"}, {BTN_OPTIONS, "menu"}});
        else draw_hints({{BTN_ACCEPT, "what is left"}, {BTN_LEFT, "want list"}, {BTN_L1, "sections"}, {BTN_OPTIONS, "menu"}});
    }
}

bool wants_input(WantsState& w, uint32_t b, int* open_set, int* open_trophy, int* open_filter)
{
    std::vector<WantRow> rows = want_rows();
    std::vector<int> v = nearly_there();
    int n[2] = {(int)rows.size(), (int)v.size()};
    int& sel = w.sel[w.col];
    int cnt = n[w.col];
    sel = std::max(0, std::min(sel, cnt - 1));     // the list may have shrunk since the cursor was last moved
    if (b & BTN_DOWN) { if (cnt) sel = std::min(sel + 1, cnt - 1); return true; }
    if (b & BTN_UP) { if (cnt) sel = std::max(sel - 1, 0); return true; }
    if (b & BTN_RIGHT) { if (w.col == 0) { w.col = 1; return true; } return true; }
    if (b & BTN_LEFT) { if (w.col == 1) { w.col = 0; return true; } return true; }
    if (!cnt) return false;
    if (w.col == 0) {
        const WantRow& r = rows[sel];
        const TrophySet& s = g_app.book().sets[r.set];
        const Trophy& t = s.t[r.ti];
        if (b & BTN_ACCEPT) { *open_set = r.set; *open_trophy = t.id; *open_filter = 0; return true; }
        if (b & BTN_TRIANGLE) {
            HuntMark m = hunt_get(s.npwr, t.id);
            m.want = false;
            hunt_set(s.npwr, t.id, m);
            toast("Taken off your want list.");
            return true;
        }
        if (b & BTN_SQUARE) {
            HuntMark m = hunt_get(s.npwr, t.id);
            std::string value = m.note;
            auto pump = [&] { frame_begin(false); draw_wants(w, false); ui_end_frame(); };
            if (platform_text_input("Note to yourself", value, pump)) {
                m.note = value;
                hunt_set(s.npwr, t.id, m);
                toast(value.empty() ? "Note removed." : "Note kept.");
            }
            return true;
        }
    } else {
        if (b & BTN_ACCEPT) { *open_set = v[sel]; *open_trophy = -1; *open_filter = 1; return true; }
    }
    return false;
}
