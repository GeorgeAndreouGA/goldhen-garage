// Loupe - the Editions page (is there a newer version?), the Loose Prints page (packages outside the library) and Notes.
#include "app.h"
#include "platform.h"
#include "sfo.h"
#include "timeutil.h"

#include <algorithm>
#include <math.h>

namespace {
const int kBandX = 92, kBandW = 1736;
}

// ================================================================ editions

static int edition_rank(const Title& t)
{
    switch (t.edition_state()) {
    case Edition::BEHIND: return 0;
    case Edition::FAILED: return 1;
    case Edition::UNKNOWN: return 2;
    case Edition::CURRENT: return 3;
    default: return 4;
    }
}

static std::vector<int> edition_list()
{
    std::vector<int> v;
    for (size_t i = 0; i < g_app.lib.titles.size(); i++) {
        const Title& t = g_app.lib.titles[i];
        if (t.retail && g_app.is_shown(t)) v.push_back((int)i);
    }
    std::stable_sort(v.begin(), v.end(), [](int a, int b) { return edition_rank(g_app.lib.titles[(size_t)a]) < edition_rank(g_app.lib.titles[(size_t)b]); });
    return v;
}

static const int kRows = 9, kRowPitch = 88, kRowH = 78;

void draw_editions(EditionsState& s)
{
    std::vector<int> list = edition_list();
    int n = (int)list.size();
    if (s.sel >= n) s.sel = n - 1;
    if (s.sel < 0) s.sel = 0;
    if (s.sel < s.top) s.top = s.sel;
    if (s.sel >= s.top + kRows) s.top = s.sel - kRows + 1;
    draw_chrome(TAB_EDITIONS);

    int behind = 0, current = 0, unasked = 0, failed = 0;
    for (int i : list) {
        switch (g_app.lib.titles[(size_t)i].edition_state()) {
        case Edition::BEHIND: behind++; break;
        case Edition::CURRENT: case Edition::NOUPDATE: current++; break;
        case Edition::FAILED: failed++; break;
        default: unasked++; break;
        }
    }
    int hy = TABLE_Y + 14;
    std::string sum = strf("%d BEHIND", behind);
    ui_text(kBandX, hy, sum, 28, behind ? 0xFF8A5B00 : 0xFF3C4A50, F_EDGE_B, 0, 3);
    int x = kBandX + ui_text_width(sum, 28, F_EDGE_B, 3) + 28;
    std::string rest = strf("%d UP TO DATE   -   %d NOT ASKED YET", current, unasked) + (failed ? strf("   -   %d COULD NOT BE ASKED", failed) : "");
    ui_text(x, hy + 4, rest, 21, 0xFF3C4A50, F_EDGE_M, 0, 3);
    uint32_t fw = platform_firmware();
    std::string right = (fw ? "THIS CONSOLE  FIRMWARE " + fw_text(fw) : std::string()) + (g_app.last_asked ? "    LAST ASKED " + upper(when_text(g_app.last_asked)) : "    NEVER ASKED");
    ui_text_right(kBandX + kBandW - 4, hy + 4, right, 21, 0xFF3C4A50, F_EDGE_M, 3);

    if (n == 0) {
        ui_text_center(TABLE_X + TABLE_W / 2, TABLE_Y + 330, "No store games to ask about.", 54, 0xFF3C4A50, F_HAND);
    }
    for (int r = 0; r < kRows; r++) {
        int i = s.top + r;
        if (i >= n) break;
        const Title& t = g_app.lib.titles[(size_t)list[(size_t)i]];
        int y = TABLE_Y + 60 + r * kRowPitch;
        draw_film_band(kBandX, y, kBandW, kRowH, (uint32_t)i * 5u + 11u, false);
        bool on = i == s.sel;
        // thumbnail
        Verdict v = t.verdict();
        float dev = v == V_NONE ? 0.0f : v == V_SOUND ? (t.full() ? 1.0f : 0.6f) : v == V_UNSURE ? 0.85f : 0.45f;
        pic_draw(title_pic(t, 54), kBandX + 14, y + 17, dev);
        // name and id on the lower edge
        std::string nm = ui_fit(shown_name(t, F_BODY_B), 26, F_BODY_B, 520);
        ui_text(kBandX + 84, y + 21, nm, 26, on ? C_YELLOW : 0xFFF1EDE4, F_BODY_B);
        ui_text(kBandX + 84, y + 4, t.id, 14, C_EDGE_DIM, F_EDGE_M, 0, 3);
        // version you have -> latest
        std::string have = t.app_ver.empty() ? "--" : t.app_ver;
        int vx = 740;
        ui_text(vx, y + 22, have, 28, 0xFFF1EDE4, F_MONO_B);
        if (t.ed.looked && t.ed.found) {
            int hw = ui_text_width(have, 28, F_MONO_B);
            float ax = (float)(vx + hw + 18), ay = (float)(y + 38);
            ui_line(ax, ay, ax + 36, ay, 3.0f, C_EDGE);
            float head[6] = {ax + 40, ay, ax + 28, ay - 8, ax + 28, ay + 8};
            ui_poly(head, 3, C_EDGE);
            bool behind_t = t.edition_state() == Edition::BEHIND;
            ui_text(vx + hw + 70, y + 22, t.ed.latest, 28, behind_t ? C_YELLOW : 0xFFF1EDE4, F_MONO_B);
        }
        // size and firmware
        if (t.ed.looked && t.ed.found) {
            if (t.ed.size) ui_text(1130, y + 26, human_size(t.ed.size), 21, 0xFFC9C2B2, F_MONO);
            if (t.ed.sys_ver) {
                bool too_new = fw && t.ed.sys_ver > fw;
                ui_text(1270, y + 26, "FW " + fw_text(t.ed.sys_ver), 21, too_new ? 0xFFFF7566 : 0xFFC9C2B2, F_MONO_B);
                if (too_new && t.edition_state() == Edition::BEHIND) ui_text(1270, y + 5, "NEEDS NEWER SYSTEM SOFTWARE", 13, 0xFFFF7566, F_EDGE_M, 0, 2);
            }
        }
        // verdict tag at the right
        int tx = kBandX + kBandW - 40;
        switch (t.edition_state()) {
        case Edition::BEHIND: {
            ui_tape((float)tx - 92, (float)y + 40, 190, 46, -2.5f, 0xFFF1D45B, ui_hash((uint32_t)i));
            ui_text_tilted((float)tx - 92, (float)y + 40, "UPDATE", 28, F_EDGE_B, 0xFF2A2418, -2.5f, 4);
            break;
        }
        case Edition::CURRENT:
            ui_marker_check((float)tx - 140, (float)y + 38, 34, 6.0f, C_CHALK, ui_hash((uint32_t)i, 4));
            ui_text_right(tx, y + 24, "UP TO DATE", 24, C_CHALK, F_EDGE_M, 4);
            break;
        case Edition::NOUPDATE: ui_text_right(tx, y + 26, "NO UPDATE LISTED", 21, 0xFF9C9588, F_EDGE_M, 4); break;
        case Edition::FAILED: ui_text_right(tx, y + 26, "COULD NOT ASK", 22, 0xFFFF7566, F_EDGE_M, 4); break;
        default: ui_text_right(tx, y + 26, "NOT ASKED YET", 21, C_EDGE_DIM, F_EDGE_M, 4); break;
        }
        bool asking = g_jv.busy && g_jv.current.kind == JOB_EDITION && g_jv.current.key == t.id;
        if (asking) ui_text_right(tx - 230, y + 26, "ASKING...", 21, C_SAFE, F_EDGE_M, 4);
        if (on) {
            ui_marker_line((float)kBandX - 12, (float)y + 4, (float)kBandX - 10, (float)y + kRowH - 4, 9.0f, C_YELLOW, 71u);
            ui_frame_rect(kBandX, y, kBandW, kRowH, 0xC0F3CF35, 3);
        }
    }
    if (n > kRows) {
        // a marker for how far down the list we are
        int top = TABLE_Y + 60, h = kRows * kRowPitch - 10;
        ui_fill(kBandX + kBandW + 14, top, 4, h, 0x30000000);
        int kh = std::max(30, h * kRows / n), ky = top + (h - kh) * s.top / std::max(1, n - kRows);
        ui_rrect(kBandX + kBandW + 12, ky, 8, kh, 4, 0xFF3C4A50);
    }
    draw_toast();
    draw_hints({{BTN_CROSS, "Ask Sony about this one"}, {BTN_SQUARE, "Ask about every game"}, {BTN_OPTIONS, "More"}, {BTN_L1, "Page"}});
}

bool editions_input(EditionsState& s, uint32_t b)
{
    std::vector<int> list = edition_list();
    int n = (int)list.size();
    if (b & BTN_UP) { if (s.sel > 0) s.sel--; return true; }
    if (b & BTN_DOWN) { if (s.sel < n - 1) s.sel++; return true; }
    if (b & BTN_LEFT) { s.sel = std::max(0, s.sel - kRows); return true; }
    if (b & BTN_RIGHT) { s.sel = std::min(n - 1, s.sel + kRows); return true; }
    if ((b & BTN_ACCEPT) && n > 0) {
        const Title& t = g_app.lib.titles[(size_t)list[(size_t)s.sel]];
        queue_editions(&t);
        g_app.toast_say("Asking Sony about " + shown_name(t, F_HAND));
        return true;
    }
    if (b & BTN_SQUARE) {
        queue_editions(nullptr);
        g_app.toast_say(strf("Asking Sony about %d games", n));
        return true;
    }
    return false;
}

// ================================================================ loose prints

static const int kCols = 6, kCardW = 270, kCardH = 336, kCardGapX = 18, kLooseRows = 2, kLooseRowPitch = 354;

static const Pic* loose_pic(const Loose& l, int size)
{
    const Pic* p = nullptr;
    if (!l.icon.empty()) p = pic_from_png(l.path, l.icon, size);
    if (!p) p = pic_generated(ui_hash((uint32_t)std::hash<std::string>()(l.path)), size);
    return p;
}

void draw_loose(LooseState& s)
{
    int n = (int)g_app.loose.size();
    if (s.sel >= n) s.sel = n - 1;
    if (s.sel < 0) s.sel = 0;
    int row = s.sel / kCols;
    if (row < s.top) s.top = row;
    if (row >= s.top + kLooseRows) s.top = row - kLooseRows + 1;
    draw_chrome(TAB_LOOSE);

    int hy = TABLE_Y + 14;
    int flawed = 0, sound = 0, open = 0;
    for (const Loose& l : g_app.loose) { Verdict v = l.verdict(); if (v == V_FLAW) flawed++; else if (v == V_SOUND) sound++; else open++; }
    ui_text(kBandX, hy, strf("%d PACKAGES", n), 28, 0xFF2B3238, F_EDGE_B, 0, 3);
    ui_text(kBandX + ui_text_width(strf("%d PACKAGES", n), 28, F_EDGE_B, 3) + 28, hy + 4, strf("%d FLAWED   -   %d SOUND   -   %d NOT PROVED", flawed, sound, open), 21, 0xFF3C4A50, F_EDGE_M, 0, 3);
    ui_text_right(kBandX + kBandW - 4, hy + 4, "ON USB DRIVES, IN /DATA/PKG AND THE HANDSET INBOX", 19, 0xFF5B6A70, F_EDGE_M, 3);

    if (n == 0) {
        ui_text_center(TABLE_X + TABLE_W / 2, TABLE_Y + 250, "No loose packages found.", 62, 0xFF3C4A50, F_HAND);
        ui_paragraph(TABLE_X + 480, TABLE_Y + 360, 890, "Put game or update .pkg files on a USB drive (any folder, two levels deep) or send them to /data/pkg, then press Triangle. Loupe looks inside each one and tells you if a download is cut short or damaged before you install it.", 26, 0xFF3C4A50, F_BODY, 38, 6);
    }
    int x0 = TABLE_X + (TABLE_W - (kCols * kCardW + (kCols - 1) * kCardGapX)) / 2;
    int y0 = TABLE_Y + 62;
    for (int r = 0; r < kLooseRows; r++) {
        for (int c = 0; c < kCols; c++) {
            int i = (s.top + r) * kCols + c;
            if (i >= n) break;
            const Loose& l = g_app.loose[(size_t)i];
            uint32_t seed = ui_hash((uint32_t)std::hash<std::string>()(l.path));
            int x = x0 + c * (kCardW + kCardGapX), y = y0 + r * kLooseRowPitch + (int)(seed % 7) - 3;
            ui_card(x, y, kCardW, kCardH, 0, 0xFFF7F4EA, seed, 120);
            Verdict v = l.verdict();
            bool full = l.have_proof && l.proof.depth == D_PROOF;
            float dev = v == V_NONE ? 0.0f : v == V_SOUND ? (full ? 1.0f : 0.6f) : v == V_UNSURE ? 0.85f : 0.45f;
            bool working = g_jv.busy && g_jv.current.kind == JOB_LOOSE && g_jv.current.key == l.path;
            if (working && g_jv.file_total > 0 && g_jv.current.depth == D_PROOF) dev = std::max(dev, (float)g_jv.file_done / (float)g_jv.file_total);
            const int pic = 230;
            ui_fill(x + 20, y + 20, pic, pic, C_FILM);
            pic_draw(loose_pic(l, pic), x + 20, y + 20, dev);
            draw_verdict_marks(v, full, false, x + 20, y + 20, pic, seed + 2);
            if (working) {
                float pulse = 0.5f + 0.5f * sinf(ui_time() * 5.0f);
                ui_frame_rect(x + 20, y + 20, pic, pic, ((uint32_t)(120 + 120 * pulse) << 24) | (C_SAFE & 0xFFFFFF), 4);
            }
            ui_tape((float)x + kCardW / 2.0f + (float)((int)(seed % 60) - 30), (float)y + 4, 96, 30, (float)((int)(seed % 13) - 6), C_TAPE, seed + 5);
            // caption
            std::string nm = ui_fit(shown_name(l, F_BODY_B), 22, F_BODY_B, kCardW - 40);
            ui_text(x + 20, y + 256, nm, 22, 0xFF222A2E, F_BODY_B);
            std::string facts;
            if (l.have_proof && !l.proof.pkg.app_ver.empty()) facts = "v" + l.proof.pkg.app_ver + "   ";
            facts += human_size(l.size);
            ui_text(x + 20, y + 284, facts, 17, 0xFF4B5A60, F_MONO);
            std::string w2 = l.where;
            if (l.have_proof && l.proof.pkg.sys_ver) w2 += "   FW " + fw_text(l.proof.pkg.sys_ver);
            ui_text(x + 20, y + 306, ui_fit(w2, 16, F_MONO, kCardW - 40), 16, 0xFF6A777C, F_MONO);
            if (i == s.sel) {
                float x0f = (float)x - 8, y0f = (float)y - 8, x1 = (float)x + kCardW + 8, y1 = (float)y + kCardH + 8;
                ui_marker_line(x0f - 5, y0f, x1 + 4, y0f + 2, 8.0f, C_YELLOW, seed + 20);
                ui_marker_line(x1, y0f - 4, x1 + 2, y1 + 5, 8.0f, C_YELLOW, seed + 21);
                ui_marker_line(x1 + 5, y1, x0f - 3, y1 - 2, 8.0f, C_YELLOW, seed + 22);
                ui_marker_line(x0f, y1 + 4, x0f - 2, y0f - 5, 8.0f, C_YELLOW, seed + 23);
            }
        }
    }
    if (n > 0) {
        const Loose& l = g_app.loose[(size_t)s.sel];
        int y = TABLE_Y + TABLE_H - 62;
        Verdict v = l.verdict();
        std::string word = v == V_NONE ? "NOT CHECKED" : verdict_word(v, l.proof.depth != D_PROOF);
        ui_text(kBandX, y, word, 32, v == V_NONE ? 0xFF5B6A70 : verdict_ink(v), F_EDGE_B, 0, 4);
        int ww = ui_text_width(word, 32, F_EDGE_B, 4);
        std::string msg = l.have_proof ? l.proof.headline : "Not looked at yet.";
        if (l.have_proof && !l.proof.advice.empty() && v != V_SOUND) msg += std::string(!msg.empty() && msg.back() != '.' ? ". " : " ") + l.proof.advice;
        ui_text(kBandX + ww + 26, y + 3, ui_fit(msg, 23, F_BODY, kBandW - ww - 40), 23, 0xFF2B3238, F_BODY);
        ui_text(kBandX + ww + 26, y + 33, ui_fit(l.path, 16, F_MONO, kBandW - ww - 40), 16, 0xFF5B6A70, F_MONO);
    }
    draw_toast();
    draw_hints({{BTN_CROSS, "Proof this package"}, {BTN_SQUARE, "Proof all packages"}, {BTN_TRIANGLE, "Look for new files"}, {BTN_OPTIONS, "More"}, {BTN_L1, "Page"}});
}

bool loose_input(LooseState& s, uint32_t b)
{
    int n = (int)g_app.loose.size();
    if (b & BTN_LEFT) { if (s.sel > 0) s.sel--; return true; }
    if (b & BTN_RIGHT) { if (s.sel < n - 1) s.sel++; return true; }
    if (b & BTN_UP) { if (s.sel >= kCols) s.sel -= kCols; return true; }
    if (b & BTN_DOWN) { if (s.sel + kCols < n) s.sel += kCols; else if (n > 0 && s.sel / kCols < (n - 1) / kCols) s.sel = n - 1; return true; }
    if ((b & BTN_ACCEPT) && n > 0) { queue_loose(g_app.loose[(size_t)s.sel], D_PROOF, true); g_app.develop = true; ui_set_room(1); return true; }
    if ((b & BTN_SQUARE) && n > 0) {
        for (const Loose& l : g_app.loose) queue_loose(l, D_PROOF, false);
        g_app.develop = true;
        ui_set_room(1);
        return true;
    }
    if (b & BTN_TRIANGLE) {
        loose_scan(g_app.loose);
        for (const Loose& l : g_app.loose) if (!l.have_proof || l.stale || l.icon.empty()) queue_loose(l, D_LOOK, false);
        g_app.toast_say(strf("%d packages found", (int)g_app.loose.size()));
        return true;
    }
    return false;
}

// ================================================================ notes

struct NoteRow { const char* title; const char* sub; int kind; };   // kind 0 switch, 1 action
static const NoteRow kNotes[] = {
    {"Show homebrew and other apps", "Off: only store games are listed and checked.", 0},
    {"Look at everything when Loupe starts", "A quick look takes a moment a game. Files Loupe already knows are skipped.", 0},
    {"Ask Sony about updates when Loupe starts", "Only title ids go to Sony's patch server, the same ones your console sends.", 0},
    {"Save a report", "A text file in /data/loupe, and in a Loupe folder on a USB drive if one is plugged in.", 1},
    {"Look the console over again", "Reads the game folders and the package lists once more.", 1},
    {"Forget what Loupe remembers", "Clears every earlier result and update answer. The games are not touched.", 1},
};
static const int kNoteCount = 6;

static bool note_on(int i)
{
    return i == 0 ? g_app.set.homebrew : i == 1 ? g_app.set.look_at_start : i == 2 ? g_app.set.ask_at_start : false;
}

void draw_notes(NotesState& s)
{
    draw_chrome(TAB_NOTES);
    // left: the set-up form
    int fx = 96, fy = TABLE_Y + 22, fw = 880, fh = TABLE_H - 50;
    ui_card(fx, fy, fw, fh, 0, C_PAPER, 12u, 120);
    ui_text(fx + 40, fy + 26, "SET-UP", 40, C_FORM_BLUE, F_EDGE_B, 0, 6);
    ui_line((float)fx + 40, (float)fy + 80, (float)fx + fw - 40, (float)fy + 80, 2.0f, 0xA0314F8A);
    for (int i = 0; i < kNoteCount; i++) {
        int y = fy + 100 + i * 100;
        bool on = i == s.sel;
        if (on) ui_marker_line((float)fx + 28, (float)y + 38, (float)fx + fw - 28, (float)y + 38, 84.0f, 0x90F3CF35, 500u + (uint32_t)i);
        if (kNotes[i].kind == 0) {
            ui_rrect_outline(fx + 48, y + 12, 32, 32, 4, 2.4f, 0xFF3A5C98);
            if (note_on(i)) ui_marker_check((float)fx + 65, (float)y + 28, 40, 5.5f, 0xFF1B3E86, 600u + (uint32_t)i);
        } else {
            ui_button_icon(fx + 48, y + 12, 32, platform_cross_confirms() ? BTN_CROSS : BTN_CIRCLE, 0xFF3A5C98);
        }
        ui_text(fx + 104, y + 6, kNotes[i].title, 28, C_INK, F_BODY_B);
        ui_paragraph(fx + 104, y + 44, fw - 150, kNotes[i].sub, 19, 0xFF4B5A60, F_BODY, 24, 2);
    }
    std::string foot = strf("Loupe %s", APP_VERSION);
    if (!g_app.report_path.empty()) foot += "   -   last report: " + g_app.report_path;
    ui_text(fx + 40, fy + fh - 44, ui_fit(foot, 17, F_MONO, fw - 80), 17, 0xFF4B5A60, F_MONO);

    // right: how verdicts are reached, and what the console said
    int rx = 1020, rw = 810;
    ui_card(rx, fy, rw, fh, 0, C_PAPER, 14u, 120);
    ui_text(rx + 40, fy + 26, "HOW LOUPE DECIDES", 34, C_FORM_BLUE, F_EDGE_B, 0, 5);
    ui_line((float)rx + 40, (float)fy + 72, (float)rx + rw - 40, (float)fy + 72, 2.0f, 0xA0314F8A);
    int y = fy + 92;
    struct Line { const char* head; uint32_t ink; const char* text; };
    static const Line lines[] = {
        {"SOUND", 0xFF2E7A45, "Every fingerprint the package keeps of itself still matches the bytes on disk."},
        {"LOOKS FINE", 0xFF2E7A45, "A quick look read the headers and the end of the file and found nothing wrong. Proof reads it all."},
        {"FLAWED", 0xFFD93A2F, "A fingerprint does not match, the file is cut short, or the drive cannot read it."},
        {"UNSURE", 0xFFB98A00, "The signs point at the console, not the file. See the note on the loupe page."},
    };
    for (const Line& l : lines) {
        ui_text(rx + 40, y + 2, l.head, 22, l.ink, F_EDGE_B, 0, 4);
        y += ui_paragraph(rx + 40 + 150, y, rw - 230, l.text, 21, C_INK, F_BODY, 27, 3) + 12;
    }
    ui_paragraph(rx + 40, y + 4, rw - 80, "Loupe cannot check Sony's signature on a package. That needs keys it does not have, and a signature cannot tell damage from tampering anyway.", 20, 0xFF4B5A60, F_BODY, 26, 3);
    y += 96;
    ui_dashed((float)rx + 40, (float)y, (float)rx + rw - 40, (float)y, 2.0f, 9, 7, 0xA0314F8A);
    ui_text(rx + 40, y + 14, "WHAT THE CONSOLE SAID", 26, C_FORM_BLUE, F_EDGE_B, 0, 5);
    int ly = y + 54;
    for (const std::string& n : g_app.lib.notes) {
        if (ly > fy + fh - 40) break;
        ui_text(rx + 40, ly, ui_fit(n, 16, F_MONO, rw - 80), 16, 0xFF3A4348, F_MONO);
        ly += 22;
    }
    draw_toast();
    draw_hints({{BTN_CROSS, "Switch or run"}, {BTN_OPTIONS, "More"}, {BTN_L1, "Page"}});
}

static void forget_all()
{
    local_remove(path_join(platform_data_dir(), "history.tsv"));
    local_remove(path_join(platform_data_dir(), "updates.tsv"));
    history_load();
    library_scan(g_app.lib, nullptr);
    loose_scan(g_app.loose);
    g_app.last_asked = 0;
}

bool notes_input(NotesState& s, uint32_t b)
{
    if (b & BTN_UP) { s.sel = (s.sel + kNoteCount - 1) % kNoteCount; return true; }
    if (b & BTN_DOWN) { s.sel = (s.sel + 1) % kNoteCount; return true; }
    if (b & BTN_ACCEPT) {
        switch (s.sel) {
        case 0: g_app.set.homebrew = !g_app.set.homebrew; settings_save(); if (g_app.set.homebrew) queue_start(); break;
        case 1: g_app.set.look_at_start = !g_app.set.look_at_start; settings_save(); break;
        case 2: g_app.set.ask_at_start = !g_app.set.ask_at_start; settings_save(); break;
        case 3: {
            std::string w = save_report();
            g_app.toast_say(w.empty() ? "Could not write the report" : "Report saved: " + w);
            break;
        }
        case 4:
            if (!g_jv.busy) { g_app.reload(); g_app.toast_say(strf("%d games found", (int)g_app.lib.titles.size())); }
            else g_app.toast_say("Wait for the current work to finish");
            break;
        case 5:
            if (g_jv.busy) { g_app.toast_say("Wait for the current work to finish"); break; }
            if (confirm_dialog("Forget everything?", "Loupe will no longer know which games it has checked, or what Sony said about updates. Your games and saves are not touched.", "forget", "keep", [&] { draw_notes(s); })) {
                forget_all();
                g_app.toast_say("Forgotten");
            }
            break;
        }
        return true;
    }
    return false;
}
