// The contents spread: a summary on the left page, an index of every game on the right.
#include "app.h"
#include "platform.h"
#include "timeutil.h"

#include <algorithm>
#include <ctype.h>

static const int ROWS = 9;
static const int ROW_H = 90;

const char* sort_name(int sort)
{
    static const char* n[] = {"last earned", "most complete", "A to Z", "most left to get"};
    return n[sort & 3];
}

static std::string lower_of(std::string s)
{
    for (auto& c : s) c = (char)tolower((unsigned char)c);
    return s;
}

const std::vector<int>& contents_order(int sort)
{
    static std::vector<int> v;
    v.clear();
    if (!g_app.have_book()) return v;
    auto& sets = g_app.book().sets;
    for (size_t i = 0; i < sets.size(); i++) v.push_back((int)i);
    std::stable_sort(v.begin(), v.end(), [&](int a, int b) {
        const TrophySet &x = sets[a], &y = sets[b];
        switch (sort & 3) {
        case 1: {
            if (x.percent() != y.percent()) return x.percent() > y.percent();
            return x.tot.got[0] > y.tot.got[0];
        }
        case 2: return lower_of(x.name) < lower_of(y.name);
        case 3: {
            if (x.left() != y.left()) return x.left() > y.left();
            return lower_of(x.name) < lower_of(y.name);
        }
        default: return false;   // the books's own order: last earned first
        }
    });
    return v;
}

void draw_cover_thumb(const TrophySet& s, int x, int y, int size)
{
    // a small print held down by its corners
    ui_shadow(x, y, size, size, 2, 8, 3, 150);
    ui_fill(x - 3, y - 3, size + 6, size + 6, alpha_of(C_PAPER, 255));
    const Img* pic = trophy_picture(s, -1, size);
    if (pic) ui_blit(*pic, x, y, 255);
    else {
        uint32_t seed = ui_hash((uint32_t)s.dbid, 5);
        uint32_t c1 = 0xFF000000u | ((seed & 0x7F) + 0x30) << 16 | (((seed >> 8) & 0x7F) + 0x30) << 8 | (((seed >> 16) & 0x7F) + 0x50);
        ui_fill(x, y, size, size, c1);
        std::string title = safe_title(s.name, F_BODY_B);
        size_t first = 1;
        while (first < title.size() && ((unsigned char)title[first] & 0xC0) == 0x80) first++;    // a whole letter, not its first byte
        ui_text_center(x + size / 2, y + size / 2 - 22, title.substr(0, first), 44, alpha_of(0xFFFFFFFFu, 170), F_TITLE);
    }
    // little photo corners
    uint32_t pc = alpha_of(C_COVER_DK, 255);
    float t = 10;
    float a[6] = {(float)x - 3, (float)y - 3, (float)x - 3 + t, (float)y - 3, (float)x - 3, (float)y - 3 + t};
    float b[6] = {(float)x + size + 3, (float)y + size + 3, (float)x + size + 3 - t, (float)y + size + 3, (float)x + size + 3, (float)y + size + 3 - t};
    ui_poly(a, 3, pc);
    ui_poly(b, 3, pc);
}

static void draw_left(bool poster)
{
    (void)poster;
    UserBook& b = g_app.book();
    const int X = 120, W = 798;
    page_caps(X, 82, "THE COLLECTION OF", 24, C_IVORY_DIM, 7);
    foil_title(X, 108, W, b.name, 58);
    draw_rule(X, X + W, 196);

    // the big number
    std::string big = count_text(b.tot.got[0]);
    int bw = ui_text(X, 206, big, 124, C_IVORY, F_BODY_B);
    ui_text(X + bw + 18, 276, "of " + count_text(b.tot.n[0]), 38, C_IVORY_DIM, F_BODY_IT);
    ui_text(X + 4, 350, strf("trophies earned across %d game%s", (int)b.sets.size(), b.sets.size() == 1 ? "" : "s"), 26, C_IVORY_DIM, F_BODY_IT);
    int pct = b.tot.n[0] ? b.tot.got[0] * 100 / b.tot.n[0] : 0;
    draw_perf_meter(X, 394, W - 110, 44, b.tot.n[0] ? (double)b.tot.got[0] / b.tot.n[0] : 0);
    ui_text_right(X + W, 396, strf("%d%%", pct), 40, C_IVORY, F_TITLE, 1);

    // the four metals
    static const char* names[4] = {"PLATINUM", "GOLD", "SILVER", "BRONZE"};
    for (int i = 0; i < 4; i++) {
        int g = i + 1;
        float cx = X + 48 + i * 200.0f, cy = 520;
        draw_seal(cx, cy, 40, g, std::to_string(b.tot.got[g]), 34);
        ui_text_center((int)cx, 570, names[i], 19, C_IVORY_DIM, F_TITLE, 4);
        ui_text_center((int)cx, 596, strf("of %d", b.tot.n[g]), 22, C_MUTED, F_BODY_IT);
    }

    // latest additions
    ui_fill(X, 640, W, 1, alpha_of(C_GOLD_DK, 150));
    page_caps(X, 652, "LATEST ADDITIONS", 22, C_GOLD, 6);
    int fresh = g_app.fresh_count();
    if (fresh > 0) ui_text_right(X + W, 650, strf("%d new since you last looked", fresh), 24, C_GOLD_HI, F_BODY_IT);
    struct Item { const TrophySet* s; const Trophy* t; };
    std::vector<Item> latest;
    for (auto& s : b.sets)
        for (auto& t : s.t)
            if (t.earned && t.when > 0) latest.push_back({&s, &t});
    std::stable_sort(latest.begin(), latest.end(), [](const Item& a, const Item& c) { return a.t->when > c.t->when; });
    if (latest.empty()) {
        ui_paragraph(X, 710, W, "Nothing has been earned yet. The first trophy goes on the page that was waiting for it.", 26, C_IVORY_DIM, F_BODY_IT, 36, 3);
    }
    for (size_t i = 0; i < latest.size() && i < 4; i++) {
        int y = 692 + (int)i * 72;
        draw_mini_stamp(*latest[i].s, *latest[i].t, X, y, 62, false);
        ui_text(X + 84, y + 2, ui_fit(safe_title(latest[i].t->name, F_BODY_B), 26, F_BODY_B, W - 84), 26, C_IVORY, F_BODY_B);
        std::string sub = safe_title(latest[i].s->name, F_BODY_IT) + "  \xC2\xB7  " + fmt_stamp_date(latest[i].t->when);
        ui_text(X + 84, y + 34, ui_fit(sub, 21, F_BODY_IT, W - 84), 21, C_IVORY_DIM, F_BODY_IT);
    }
}

static void draw_right(ContentsState& st, bool poster)
{
    UserBook& b = g_app.book();
    const int X = 1002, W = 798;
    page_caps(X, 82, "CONTENTS", 30, C_IVORY, 9);
    ui_text_right(X + W, 90, strf("in order of: %s", sort_name(st.sort)), 22, C_IVORY_DIM, F_BODY_IT);
    ui_fill(X, 130, W, 1, alpha_of(C_GOLD_DK, 150));
    const std::vector<int>& ord = contents_order(st.sort);
    if (ord.empty()) {
        ui_text(X + 10, 190, "No trophies yet.", 34, C_IVORY, F_BODY_B);
        ui_paragraph(X + 10, 246, W - 40, g_app.load_error.empty() ? "This console has no trophy list for this profile yet. Play a game that has trophies, then come back and they will be here." : g_app.load_error, 26, C_IVORY_DIM, F_BODY_IT, 36, 6);
        return;
    }
    st.sel = std::max(0, std::min(st.sel, (int)ord.size() - 1));
    int page = st.sel / ROWS;
    int pages = ((int)ord.size() + ROWS - 1) / ROWS;
    for (int r = 0; r < ROWS; r++) {
        int pos = page * ROWS + r;
        if (pos >= (int)ord.size()) break;
        const TrophySet& s = b.sets[ord[pos]];
        int y = 142 + r * ROW_H;
        bool sel = pos == st.sel && !poster;
        if (sel) {
            ui_fill(X - 6, y, W + 12, ROW_H - 6, alpha_of(C_GOLD, 26));
            ui_fill(X - 6, y, 4, ROW_H - 6, C_GOLD);
        }
        draw_cover_thumb(s, X + 10, y + 5, 72);
        ui_text(X + 106, y + 6, ui_fit(safe_title(s.name, F_BODY_B), 29, F_BODY_B, 436), 29, C_IVORY, F_BODY_B);
        std::string sub = strf("%d of %d", s.tot.got[0], s.tot.n[0]);
        if (s.last_when > 0) sub += "  \xC2\xB7  last " + fmt_since(s.last_when, g_app.now);
        else if (s.tot.got[0] == 0) sub += "  \xC2\xB7  not started";
        ui_text(X + 106, y + 44, ui_fit(sub, 21, F_BODY_IT, 436), 21, C_IVORY_DIM, F_BODY_IT);
        // little platinum seal when that one is earned, a ring when it is still to get
        if (s.has_platinum()) {
            if (s.platinum_got()) draw_seal(X + 560.0f, (float)y + 40, 15, G_PLATINUM, "", 10);
            else ui_ring(X + 560.0f, (float)y + 40, 13, 1.6f, alpha_of(grade_color(G_PLATINUM), 150));
        }
        draw_perf_meter(X + 596, y + 22, 120, 38, s.tot.n[0] ? (double)s.tot.got[0] / s.tot.n[0] : 0);
        ui_text_right(X + W, y + 26, strf("%d%%", s.percent()), 26, C_IVORY, F_BODY_B);
        if (r < ROWS - 1) ui_fill(X + 106, y + ROW_H - 4, W - 106, 1, alpha_of(0xFFFFFFFFu, 18));
    }
    ui_text_right(X + W, 944, strf("page %d of %d", page + 1, pages), 22, C_IVORY_DIM, F_BODY_IT);
}

void draw_contents(ContentsState& st, bool poster)
{
    if (!g_app.have_book()) return;
    draw_left(poster);
    draw_right(st, poster);
    draw_tabs(TAB_CONTENTS);
    if (!poster) {
        draw_hints({{BTN_ACCEPT, "open a game"}, {BTN_TRIANGLE, "change the order"}, {BTN_L1, "sections"}, {BTN_OPTIONS, "menu"}});
    }
}

bool contents_input(ContentsState& st, uint32_t b, int* open_set)
{
    const std::vector<int>& ord = contents_order(st.sort);
    int n = (int)ord.size();
    if (b & BTN_DOWN) { if (n) st.sel = std::min(st.sel + 1, n - 1); return true; }
    if (b & BTN_UP) { if (n) st.sel = std::max(st.sel - 1, 0); return true; }
    if (b & BTN_RIGHT) { if (n) st.sel = std::min(st.sel + ROWS, n - 1); return true; }
    if (b & BTN_LEFT) { if (n) st.sel = std::max(st.sel - ROWS, 0); return true; }
    if (b & BTN_TRIANGLE) {
        int cur = n ? ord[std::min(st.sel, n - 1)] : -1;
        st.sort = (st.sort + 1) & 3;
        const std::vector<int>& o2 = contents_order(st.sort);
        st.sel = 0;
        for (size_t i = 0; i < o2.size(); i++)
            if (o2[i] == cur) st.sel = (int)i;
        return true;
    }
    if ((b & BTN_ACCEPT) && n) {
        *open_set = ord[std::min(st.sel, n - 1)];
        return true;
    }
    return false;
}
