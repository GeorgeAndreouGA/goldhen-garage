// One game: its trophies as stamps in clear strips on the right page, the selected trophy's plate on the left.
#include "app.h"
#include "platform.h"
#include "timeutil.h"

#include <algorithm>
#include <ctype.h>

static const int PER_PAGE = 12;
static const int STAMP = 156;
static const int COLW = 199;
static const int GRID_X = 1002;
static const int ROW_Y0 = 142;
static const int ROW_PITCH = 260;

static const char* filter_name(int f)
{
    static const char* n[] = {"all trophies", "still to get", "on my want list", "earned"};
    return n[f & 3];
}

static const TrophySet* set_of(const GameState& g)
{
    if (!g_app.have_book() || g.set < 0 || g.set >= (int)g_app.book().sets.size()) return nullptr;
    return &g_app.book().sets[g.set];
}

static bool passes(const TrophySet& s, const Trophy& t, int filter)
{
    switch (filter & 3) {
    case 1: return !t.earned;
    case 2: return hunt_get(s.npwr, t.id).want;
    case 3: return t.earned;
    default: return true;
    }
}

static void rebuild(GameState& g, int keep_id)
{
    const TrophySet* s = set_of(g);
    g.view.clear();
    g.pages.clear();
    if (!s) return;
    for (size_t i = 0; i < s->t.size(); i++)
        if (passes(*s, s->t[i], g.filter)) g.view.push_back((int)i);
    int start = 0;
    for (int i = 1; i <= (int)g.view.size(); i++) {
        bool brk = i == (int)g.view.size() || i - start >= PER_PAGE || s->t[g.view[i]].group != s->t[g.view[start]].group;
        if (brk) {
            g.pages.push_back({start, i});
            start = i;
        }
    }
    int pos = 0;
    if (keep_id >= 0)
        for (size_t i = 0; i < g.view.size(); i++)
            if (s->t[g.view[i]].id == keep_id) pos = (int)i;
    g.sel = std::max(0, std::min(pos, (int)g.view.size() - 1));
}

void game_open(GameState& g, int set, int filter, int trophy_id)
{
    g.set = set;
    g.filter = filter;
    g.peek_id = -1;
    rebuild(g, trophy_id);
}

const Trophy* game_selected(GameState& g)
{
    const TrophySet* s = set_of(g);
    if (!s || g.view.empty()) return nullptr;
    return &s->t[g.view[std::max(0, std::min(g.sel, (int)g.view.size() - 1))]];
}

static int page_of(const GameState& g, int pos)
{
    for (size_t p = 0; p < g.pages.size(); p++)
        if (pos >= g.pages[p].first && pos < g.pages[p].second) return (int)p;
    return 0;
}

static bool is_secret(const GameState& g, const Trophy& t)
{
    return t.hidden && !t.earned && !g_app.show_secret && g.peek_id != t.id;
}

// ---------------------------------------------------------------- drawing

static void draw_facts(const GameState& g, const TrophySet& s, const Trophy& t, int x, int y, bool secret)
{
    auto label = [&](int yy, const char* l) { ui_text(x, yy + 5, l, 19, C_GOLD, F_TITLE, 0, 4); };
    const int VX = x + 130;
    label(y, "EARNED");
    if (t.earned) ui_text(VX, y, t.when > 0 ? fmt_stamp_long(t.when) : "(the console has no date for it)", 26, C_IVORY, F_BODY);
    else ui_text(VX, y, "not yet", 26, C_IVORY_DIM, F_BODY_IT);
    label(y + 36, "WORTH");
    ui_text(VX, y + 36, strf("%d points  \xC2\xB7  %s", grade_points(t.grade), trophy_grade_name(t.grade).c_str()), 26, C_IVORY, F_BODY);
    label(y + 72, "RARITY");
    if (t.rate >= 0) {
        int tier = rarity_tier(t.rate);
        uint32_t c = rarity_color(tier);
        ui_circle((float)VX + 7, (float)y + 72 + 17, 6, c);
        ui_text(VX + 22, y + 72, strf("%s  \xC2\xB7  %s of players", rarity_label(t.rate), percent_text(t.rate).c_str()), 26, c, F_BODY);
    } else {
        ui_text(VX, y + 72, "not known on this console", 26, C_MUTED, F_BODY_IT);
    }
    (void)g; (void)s; (void)secret;
}

static void draw_left(GameState& g, const TrophySet& s, bool poster)
{
    const int X = 120, W = 798;
    const Trophy* sel = game_selected(g);
    std::string head = "THE TROPHIES";
    if (s.multi_group() && sel) head = s.group_name(sel->group);
    for (auto& c : head) c = (char)toupper((unsigned char)c);
    head = ui_printable(head, F_TITLE);
    page_caps(X, 82, ui_fit(head.empty() ? "THE TROPHIES" : head, 24, F_TITLE, W, 6), 24, C_IVORY_DIM, 6);
    int th = foil_title(X, 108, W, s.name, 56);
    int dy = std::max(0, th - 64);
    int cur = 178 + dy;
    std::string stats = strf("%d of %d trophies  \xC2\xB7  %d%%", s.tot.got[0], s.tot.n[0], s.percent());
    ui_text(X, cur, stats, 26, C_IVORY_DIM, F_BODY_IT);
    if (g.filter != 0) {
        std::string f = strf("showing: %s (%d)", filter_name(g.filter), (int)g.view.size());
        ui_text_right(X + W, cur, f, 24, C_GOLD_HI, F_BODY_IT);
    }
    draw_perf_meter(X, cur + 40, W, 38, s.tot.n[0] ? (double)s.tot.got[0] / s.tot.n[0] : 0);
    // seals
    for (int i = 0; i < 4; i++) {
        int gr = i + 1;
        float cx = X + 34 + i * 200.0f, cy = (float)cur + 124;
        if (s.tot.n[gr] == 0) {
            ui_ring(cx, cy, 24, 1.5f, alpha_of(grade_color(gr), 70));
            ui_text(cx + 36, cy - 13, "none", 22, C_MUTED, F_BODY_IT);
            continue;
        }
        draw_seal(cx, cy, 26, gr, std::to_string(s.tot.got[gr]), 24);
        ui_text((int)cx + 38, (int)cy - 14, strf("of %d", s.tot.n[gr]), 24, C_IVORY_DIM, F_BODY_IT);
    }
    int py = cur + 180;
    ui_fill(X, py - 14, W, 1, alpha_of(C_GOLD_DK, 150));
    if (!sel) {
        ui_text(X, py + 40, "Nothing here.", 34, C_IVORY, F_BODY_B);
        ui_paragraph(X, py + 94, W, g.filter == 1 ? "Every trophy of this game is in the book." : g.filter == 2 ? "Nothing is on the want list for this game. Press the confirm button on a trophy you are after." : "No trophy matches.", 26, C_IVORY_DIM, F_BODY_IT, 36, 4);
        return;
    }
    bool secret = is_secret(g, *sel);
    StampLook lk;
    lk.grade = sel->grade;
    lk.state = sel->earned ? ST_EARNED : (secret ? ST_SECRET : ST_MISSING);
    lk.when = sel->when;
    lk.seed = ui_hash((uint32_t)sel->id, (uint32_t)s.dbid);
    lk.index = sel->id;
    const int BIG = 240;
    const Img* pic = secret ? nullptr : trophy_picture(s, sel->id, stamp_pic_size(BIG));
    draw_stamp(X + 4, py + 6, BIG, pic, lk);
    HuntMark hm = hunt_get(s.npwr, sel->id);
    if (hm.want && !poster) {
        ui_text_tilted(X + BIG * 0.5f + 6, py + BIG + 34, "ON YOUR WANT LIST", 24, F_TITLE, alpha_of(C_RED, 235), -3.0f, 3);
    }
    // name and text
    int tx = X + BIG + 40, tw = W - BIG - 40;
    std::string name = secret ? "A secret trophy" : safe_title(sel->name, F_BODY_B);
    int nh = ui_paragraph(tx, py + 2, tw, name, 36, C_IVORY, F_BODY_B, 42, 2);
    std::string desc = secret ? "The game does not say how to get this one. Press R2 if you would rather know." : ui_printable(sel->desc, F_BODY_IT);
    if (desc.empty() && !secret) desc = "(no description)";
    ui_paragraph(tx, py + nh + 14, tw, desc, 26, C_IVORY_DIM, F_BODY_IT, 34, 5);
    // facts
    draw_facts(g, s, *sel, X, py + BIG + 52, secret);
    if (poster) return;
    // your note, and a way to find a guide
    int ny = py + BIG + 52 + 112;
    if (!hm.note.empty()) {
        draw_slip(X, ny, 560, 150, -1.0f, 0xFFF3ECD8u, 130);
        draw_tape(X + 280.0f, (float)ny + 2, 120, 28, 2.0f);
        ui_text(X + 22, ny + 18, "my note:", 24, C_INK_SOFT, F_BODY_IT);
        ui_paragraph(X + 22, ny + 48, 516, hm.note, 34, 0xFF2A3A63u, F_HAND, 34, 3);
    } else {
        ui_rrect_outline(X, ny, 560, 150, 4, 1.4f, alpha_of(C_MUTED, 160));
        ui_text(X + 24, ny + 28, "Nothing written down yet.", 26, C_IVORY_DIM, F_BODY_IT);
        ui_button_icon(X + 24, ny + 78, 30, BTN_SQUARE, alpha_of(C_IVORY, 200));
        ui_text(X + 64, ny + 78, "jot down how you mean to get it", 24, C_IVORY_DIM, F_BODY_IT);
    }
    if (!secret) {
        int qx = X + W - 176, qy = ny - 30;
        draw_slip(qx - 10, qy - 8, 196, 220, 0.0f, 0xFFF3ECD8u, 120);
        draw_qr(qx, qy, 176, guide_url(s.name, sel->name));
        ui_text_center(qx + 88, qy + 178, "a guide, on your phone", 18, C_INK_SOFT, F_BODY_IT);
    }
}

static void draw_right(GameState& g, const TrophySet& s, bool poster)
{
    const int X = GRID_X, W = 798;
    if (g.view.empty()) {
        page_caps(X, 82, "NO TROPHIES TO SHOW", 26, C_IVORY_DIM, 6);
        return;
    }
    int pg = page_of(g, g.sel);
    auto [first, last] = g.pages[pg];
    const Trophy& t0 = s.t[g.view[first]];
    std::string head = s.multi_group() ? s.group_name(t0.group) : "THE TROPHIES";
    for (auto& c : head) c = (char)toupper((unsigned char)c);
    head = ui_printable(head, F_TITLE);
    page_caps(X, 82, ui_fit(head.empty() ? "THE TROPHIES" : head, 28, F_TITLE, 560, 7), 28, C_IVORY, 7);
    ui_text_right(X + W, 90, strf("page %d of %d", pg + 1, (int)g.pages.size()), 22, C_IVORY_DIM, F_BODY_IT);
    ui_fill(X, 130, W, 1, alpha_of(C_GOLD_DK, 150));
    int n = last - first;
    int rows = (n + 3) / 4;
    for (int r = 0; r < rows; r++) {
        int ry = ROW_Y0 + r * ROW_PITCH;
        draw_pocket(X, ry, W, STAMP + 34);
        for (int c = 0; c < 4; c++) {
            int k = r * 4 + c;
            if (k >= n) break;
            int pos = first + k;
            const Trophy& t = s.t[g.view[pos]];
            bool secret = is_secret(g, t);
            StampLook lk;
            lk.grade = t.grade;
            lk.state = t.earned ? ST_EARNED : (secret ? ST_SECRET : ST_MISSING);
            lk.when = t.when;
            lk.seed = ui_hash((uint32_t)t.id, (uint32_t)s.dbid);
            lk.index = t.id;
            lk.selected = !poster && pos == g.sel;
            lk.wanted = !poster && hunt_get(s.npwr, t.id).want;
            lk.fresh = !poster && g_app.is_fresh(t);
            const Img* pic = (lk.state == ST_SECRET) ? nullptr : trophy_picture(s, t.id, stamp_pic_size(STAMP));
            draw_stamp(X + c * COLW + (COLW - STAMP) / 2, ry + 17, STAMP, pic, lk);
        }
        draw_strip(X, ry, W, STAMP + 34);
        // the labels under the strip
        for (int c = 0; c < 4; c++) {
            int k = r * 4 + c;
            if (k >= n) break;
            int pos = first + k;
            const Trophy& t = s.t[g.view[pos]];
            bool secret = is_secret(g, t);
            int lx = X + c * COLW + 5, lw = COLW - 10;
            std::string nm = secret ? "Secret trophy" : safe_title(t.name, F_BODY_B);
            uint32_t col = t.earned ? C_IVORY : (pos == g.sel && !poster ? C_IVORY : C_IVORY_DIM);
            int h = ui_paragraph(lx, ry + STAMP + 40, lw, nm, 20, col, F_BODY_B, 23, 2);
            std::string sub;
            if (t.earned) sub = t.when > 0 ? fmt_stamp_date(t.when) : "earned";
            else sub = trophy_grade_name(t.grade);
            if (t.rate >= 0 && !t.earned) sub += "  \xC2\xB7  " + percent_text(t.rate);
            uint32_t sc = t.earned ? C_IVORY_DIM : (t.rate >= 0 ? rarity_color(rarity_tier(t.rate)) : C_MUTED);
            ui_text(lx, ry + STAMP + 40 + h + 2, ui_fit(sub, 18, F_BODY_IT, lw), 18, sc, F_BODY_IT);
        }
    }
    ui_text_right(X + W, 944, strf("trophies %d to %d of %d", first + 1, last, (int)g.view.size()), 20, C_IVORY_DIM, F_BODY_IT);
}

void draw_game(GameState& g, bool poster)
{
    const TrophySet* s = set_of(g);
    if (!s) return;
    draw_left(g, *s, poster);
    draw_right(g, *s, poster);
    if (!poster) {
        std::string f = strf("show: %s", filter_name((g.filter + 1) & 3));
        static std::string keep;
        keep = f;
        draw_hints({{BTN_ACCEPT, "want it"}, {BTN_SQUARE, "note"}, {BTN_TRIANGLE, keep.c_str()}, {BTN_L1, "turn the page"}, {BTN_BACK, "back"}, {BTN_OPTIONS, "menu"}});
    }
}

// ---------------------------------------------------------------- input

static void move(GameState& g, int dx, int dy)
{
    if (g.view.empty()) return;
    int pg = page_of(g, g.sel);
    int first = g.pages[pg].first, size = g.pages[pg].second - first;
    int k = g.sel - first;
    if (dx) {
        k += dx;
        if (k < 0) { if (pg > 0) { g.sel = g.pages[pg - 1].second - 1; } return; }
        if (k >= size) { if (pg + 1 < (int)g.pages.size()) g.sel = g.pages[pg + 1].first; return; }
        g.sel = first + k;
        return;
    }
    int nk = k + 4 * dy;
    if (nk >= 0 && nk < size) { g.sel = first + nk; return; }
    if (dy > 0) {
        if (pg + 1 < (int)g.pages.size()) {
            int f2 = g.pages[pg + 1].first, s2 = g.pages[pg + 1].second - f2;
            g.sel = f2 + std::min(k % 4, s2 - 1);
        } else if (k / 4 < (size - 1) / 4) g.sel = first + size - 1;   // last short row: go to its end
    } else if (pg > 0) {
        int f2 = g.pages[pg - 1].first, s2 = g.pages[pg - 1].second - f2;
        int lastrow = (s2 - 1) / 4;
        g.sel = f2 + std::min(lastrow * 4 + k % 4, s2 - 1);
    }
}

static void turn(GameState& g, int dir)
{
    if (g.view.empty()) return;
    int pg = page_of(g, g.sel) + dir;
    if (pg < 0 || pg >= (int)g.pages.size()) return;
    g.sel = g.pages[pg].first;
}

void game_note_edit(GameState& g)
{
    const TrophySet* s = set_of(g);
    const Trophy* t = game_selected(g);
    if (!s || !t) return;
    HuntMark m = hunt_get(s->npwr, t->id);
    std::string value = m.note;
    auto pump = [&] {
        frame_begin(false);
        draw_game(g, false);
        ui_end_frame();
    };
    if (platform_text_input("Note to yourself", value, pump)) {
        m.note = value;
        hunt_set(s->npwr, t->id, m);
        toast(value.empty() ? "Note removed." : "Note kept.");
    }
}

void game_guide_qr(GameState& g)
{
    const TrophySet* s = set_of(g);
    const Trophy* t = game_selected(g);
    if (!s || !t) return;
    if (is_secret(g, *t)) { toast("That one is a secret. Press R2 first if you want its guide."); return; }
    qr_dialog("A guide, on your phone", "Point your phone's camera at the code. It opens a web search for a guide to \"" + safe_title(t->name, F_BODY) + "\" in " + safe_title(s->name, F_BODY) + ".", guide_url(s->name, t->name),
              [&] { frame_begin(false); draw_game(g, false); });
}

bool game_input(GameState& g, uint32_t b, bool* back)
{
    const TrophySet* s = set_of(g);
    if (!s) { *back = true; return true; }
    if (b & BTN_BACK) { *back = true; return true; }
    if (b & BTN_RIGHT) { move(g, 1, 0); return true; }
    if (b & BTN_LEFT) { move(g, -1, 0); return true; }
    if (b & BTN_DOWN) { move(g, 0, 1); return true; }
    if (b & BTN_UP) { move(g, 0, -1); return true; }
    if (b & BTN_R1) { turn(g, 1); return true; }
    if (b & BTN_L1) { turn(g, -1); return true; }
    if (b & BTN_TRIANGLE) {
        const Trophy* t = game_selected(g);
        int keep = t ? t->id : -1;
        g.filter = (g.filter + 1) & 3;
        rebuild(g, keep);
        toast(strf("Showing %s: %d.", filter_name(g.filter), (int)g.view.size()));
        return true;
    }
    if (b & BTN_R2) {
        const Trophy* t = game_selected(g);
        if (t && t->hidden && !t->earned) g.peek_id = g.peek_id == t->id ? -1 : t->id;
        return true;
    }
    if (b & BTN_SQUARE) { game_note_edit(g); return true; }
    if (b & BTN_ACCEPT) {
        const Trophy* t = game_selected(g);
        if (!t) return true;
        if (t->earned) { toast("Already in the book."); return true; }
        HuntMark m = hunt_get(s->npwr, t->id);
        m.want = !m.want;
        hunt_set(s->npwr, t->id, m);
        toast(m.want ? "Put on your want list." : "Taken off your want list.");
        if (g.filter == 2) {      // it has left the page that is showing: stay where we were, not back at the start
            int at = g.sel;
            rebuild(g, -1);
            g.sel = std::max(0, std::min(at, (int)g.view.size() - 1));
        }
        return true;
    }
    return false;
}
