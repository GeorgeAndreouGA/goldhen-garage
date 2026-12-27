#include "app.h"
#include "platform.h"
#include "timeutil.h"

#include <algorithm>
#include <ctype.h>
#include <stdlib.h>

App g_app;

// ---------------------------------------------------------------- state

void App::load_user(int idx)
{
    user = idx;
    load_error.clear();
    if (!have_book()) return;
    std::string err;
    if (!trophy_load(users[user], err)) {
        load_error = err;
        logf("loading %s's trophies failed: %s", users[user].name.c_str(), err.c_str());
    } else {
        logf("%s: %zu games, %d of %d trophies earned, %d with a rarity number", users[user].name.c_str(), users[user].sets.size(),
             users[user].tot.got[0], users[user].tot.n[0], users[user].rarity_found);
    }
    // the whole of what the console said: the Notes page only has room for the start of it
    for (const std::string* rep : {&users[user].local_report, &users[user].net_report})
        for_lines(*rep, [](const std::string& l) { if (!l.empty()) logf("%s", l.c_str()); });
    trophy_pictures_clear();
}

int App::fresh_count() const
{
    if (users.empty() || last_visit <= 0) return 0;
    int n = 0;
    for (auto& s : users[user].sets)
        for (auto& t : s.t)
            if (is_fresh(t)) n++;
    return n;
}

// ---------------------------------------------------------------- small helpers

std::string count_text(int n)
{
    std::string s = std::to_string(n), o;
    int c = 0;
    for (int i = (int)s.size() - 1; i >= 0; i--) {
        o.insert(o.begin(), s[i]);
        if (++c % 3 == 0 && i > 0) o.insert(o.begin(), ',');
    }
    return o;
}

int foil_title(int x, int y, int w, const std::string& raw, int max_size)
{
    std::string s = safe_title(raw, F_BODY_B);
    for (int size = max_size; size >= 38; size -= 6)
        if (ui_text_width(s, size, F_BODY_B) <= w) {
            ui_text_foil(x, y, s, size, F_BODY_B, 0);
            return ui_text_height(size, F_BODY_B);
        }
    // two lines at 38 px, split at the space nearest the middle
    int size = 38;
    size_t best = std::string::npos;
    int bestd = 1 << 30;
    for (size_t i = 0; i < s.size(); i++)
        if (s[i] == ' ') {
            int a = ui_text_width(s.substr(0, i), size, F_BODY_B), b = ui_text_width(s.substr(i + 1), size, F_BODY_B);
            int d = abs(a - b);
            if (a <= w && b <= w * 11 / 10 && d < bestd) { bestd = d; best = i; }
        }
    std::string l1 = best == std::string::npos ? s : s.substr(0, best), l2 = best == std::string::npos ? "" : s.substr(best + 1);
    ui_text_foil(x, y, l1, size, F_BODY_B, 0, w);
    if (!l2.empty()) ui_text_foil(x, y + size + 4, l2, size, F_BODY_B, 0, w);
    return l2.empty() ? ui_text_height(size, F_BODY_B) : 2 * size + 8;
}

void draw_mini_stamp(const TrophySet& s, const Trophy& t, int x, int y, int size, bool fresh)
{
    StampLook lk;
    lk.grade = t.grade;
    lk.state = t.earned ? ST_EARNED : (t.hidden && !g_app.show_secret ? ST_SECRET : ST_MISSING);
    lk.when = 0;     // too small for a postmark
    lk.seed = ui_hash((uint32_t)t.id, (uint32_t)s.dbid);
    lk.fresh = false;
    lk.index = t.id;
    (void)fresh;
    const Img* pic = lk.state == ST_SECRET ? nullptr : trophy_picture(s, t.id, stamp_pic_size(size));
    draw_stamp(x, y, size, pic, lk);
}

// ---------------------------------------------------------------- frame

static std::vector<uint32_t> g_spread, g_cover;

void frame_begin(bool cover)
{
    if (g_spread.empty()) g_spread = album_make_spread();
    if (cover && g_cover.empty()) g_cover = album_make_cover();
    ui_set_backdrop(cover ? &g_cover : &g_spread);
    ui_begin_frame();
}

void draw_tabs(int tab)
{
    static const char* names[TAB_COUNT] = {"CONTENTS", "WANT LIST", "NOTES"};
    static const uint32_t tints[TAB_COUNT] = {0xFFEFE6CBu, 0xFFF1D78Au, 0xFFC9D3DCu};
    for (int i = 0; i < TAB_COUNT; i++) {
        bool on = i == tab;
        int y = 120 + i * 196, h = 176;
        int x = on ? 1830 : 1836, w = on ? 62 : 44;
        ui_shadow(x, y, w, h, 6, 8, 3, 150);
        ui_rrect(x, y, w, h, 7, tints[i]);
        ui_fill(x, y, 8, h, alpha_of(tints[i], 255));   // the square edge that tucks under the page
        ui_fill(x + 8, y + 2, w - 16, 2, alpha_of(0xFFFFFFFFu, 90));
        ui_rrect_outline(x, y, w, h, 7, 1.0f, alpha_of(0xFF000000u, 60));
        ui_text_tilted(x + w / 2.0f + 2, y + h / 2.0f, names[i], on ? 25 : 22, F_TITLE, on ? C_COVER_DK : alpha_of(C_INK, 190), 90.0f, 3);
    }
}

// ---------------------------------------------------------------- toast

static std::string g_toast;
static float g_toast_until = 0;

void toast(const std::string& msg)
{
    g_toast = msg;
    g_toast_until = ui_time() + 4.0f;
}

bool toast_active() { return !g_toast.empty() && ui_time() < g_toast_until; }

void draw_toast()
{
    if (!toast_active()) return;
    float left = g_toast_until - ui_time();
    int a = left < 0.6f ? (int)(255 * left / 0.6f) : 255;
    std::string m = ui_fit(g_toast, 24, F_BODY, 1100);
    int tw = ui_text_width(m, 24, F_BODY) + 56;
    int x = (SCREEN_W - tw) / 2, y = 1010;
    ui_shadow(x, y, tw, 46, 2, 14, 5, 150 * a / 255);
    ui_rrect(x, y, tw, 46, 2, alpha_of(C_PAPER, a));
    ui_text_center(SCREEN_W / 2, y + 7, m, 24, alpha_of(C_INK, a), F_BODY);
}

// ---------------------------------------------------------------- dialogs

// A card as tall as its text needs, never smaller than `least`.
static int card_height(int w, const std::string& body, int least)
{
    int need = 124 + (int)ui_wrap(body, w - 108, 28, F_BODY).size() * 38 + 100;
    return std::min(SCREEN_H - 60, std::max(least, need));
}

static void present(const std::function<void()>& behind, const std::function<void()>& card)
{
    behind();
    card();
    ui_end_frame();
}

bool confirm_dialog(const std::string& title, const std::string& body, const std::string& yes, const std::string& no, const std::function<void()>& behind)
{
    const int h = card_height(860, body, 330);
    ui_flush_input();     // a second press meant for the last page must not answer this
    for (;;) {
        uint32_t b = ui_buttons();
        if (b & BTN_ACCEPT) return true;
        if (b & BTN_BACK) return false;
        present(behind, [&] {
            draw_card(860, h, title, body, 28);
            int y = (SCREEN_H + h) / 2 - 62;
            int x = (SCREEN_W - 860) / 2 + 60;
            ui_button_icon(x, y, 34, BTN_ACCEPT, C_INK);
            ui_text(x + 46, y + 2, yes, 28, C_INK, F_BODY_B);
            int w = ui_text_width(no, 28, F_BODY_B) + 46;
            int x2 = (SCREEN_W + 860) / 2 - 60 - w;
            ui_button_icon(x2, y, 34, BTN_BACK, C_INK);
            ui_text(x2 + 46, y + 2, no, 28, C_INK, F_BODY_B);
        });
    }
}

void message_dialog(const std::string& title, const std::string& body, const std::function<void()>& behind)
{
    const int h = card_height(900, body, 380);
    ui_flush_input();
    for (;;) {
        uint32_t b = ui_buttons();
        if (b & (BTN_ACCEPT | BTN_BACK)) return;
        present(behind, [&] {
            draw_card(900, h, title, body, 28);
            int x = (SCREEN_W - 900) / 2 + 60, y = (SCREEN_H + h) / 2 - 62;
            ui_button_icon(x, y, 34, BTN_ACCEPT, C_INK);
            ui_text(x + 46, y + 2, "ok", 28, C_INK, F_BODY_B);
        });
    }
}

int menu_dialog(const std::string& title, const std::vector<std::string>& items, const std::function<void()>& behind)
{
    int sel = 0;
    int h = 150 + (int)items.size() * 58 + 70;
    for (;;) {
        uint32_t b = ui_buttons();
        if (b & BTN_UP) sel = (sel + (int)items.size() - 1) % (int)items.size();
        if (b & BTN_DOWN) sel = (sel + 1) % (int)items.size();
        if (b & BTN_ACCEPT) return sel;
        if (b & (BTN_BACK | BTN_OPTIONS)) return -1;
        present(behind, [&] {
            int w = 760;
            ui_fill(0, 0, SCREEN_W, SCREEN_H, alpha_of(0xFF000000u, 150));
            int x = (SCREEN_W - w) / 2, y = (SCREEN_H - h) / 2;
            draw_slip(x, y, w, h, 0.0f, C_PAPER, 170);
            draw_tape(x + w / 2.0f, (float)y + 2, 150, 34, -1.5f);
            ui_text_center(x + w / 2, y + 36, title, 38, C_INK, F_TITLE, 3);
            draw_rule(x + 60, x + w - 60, y + 92, alpha_of(C_INK, 110));
            for (size_t i = 0; i < items.size(); i++) {
                int ry = y + 116 + (int)i * 58;
                if ((int)i == sel) {
                    ui_fill(x + 36, ry - 2, w - 72, 52, alpha_of(C_GOLD, 90));
                    ui_fill(x + 36, ry - 2, 5, 52, C_COVER);
                }
                ui_text(x + 60, ry + 6, ui_fit(items[i], 30, F_BODY, w - 120), 30, C_INK, (int)i == sel ? F_BODY_B : F_BODY);
            }
            int hy = y + h - 52;
            ui_button_icon(x + 60, hy, 30, BTN_ACCEPT, C_INK_SOFT);
            ui_text(x + 98, hy + 1, "choose", 24, C_INK_SOFT, F_BODY_IT);
            ui_button_icon(x + 250, hy, 30, BTN_BACK, C_INK_SOFT);
            ui_text(x + 288, hy + 1, "close", 24, C_INK_SOFT, F_BODY_IT);
        });
    }
}

void qr_dialog(const std::string& title, const std::string& caption, const std::string& url, const std::function<void()>& behind)
{
    ui_flush_input();
    for (;;) {
        uint32_t b = ui_buttons();
        if (b & (BTN_ACCEPT | BTN_BACK | BTN_OPTIONS)) return;
        present(behind, [&] {
            int w = 700, h = 840;
            ui_fill(0, 0, SCREEN_W, SCREEN_H, alpha_of(0xFF000000u, 160));
            int x = (SCREEN_W - w) / 2, y = (SCREEN_H - h) / 2;
            draw_slip(x, y, w, h, 0.0f, C_PAPER, 180);
            draw_tape(x + w / 2.0f, (float)y + 2, 160, 34, 1.0f);
            ui_text_center(x + w / 2, y + 38, title, 38, C_INK, F_TITLE, 3);
            draw_rule(x + 60, x + w - 60, y + 94, alpha_of(C_INK, 110));
            if (!draw_qr(x + (w - 460) / 2, y + 120, 460, url)) ui_text_center(x + w / 2, y + 300, "(too long for a code)", 26, C_INK_SOFT, F_BODY_IT);
            ui_paragraph(x + 60, y + 600, w - 120, caption, 26, C_INK, F_BODY, 34, 5);
            ui_button_icon(x + w / 2 - 15, y + h - 56, 30, BTN_ACCEPT, C_INK_SOFT);
        });
    }
}
