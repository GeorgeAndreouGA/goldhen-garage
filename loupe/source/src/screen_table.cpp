// Loupe - the contact sheet (every game as a frame on strips of film) and the loupe page (one game under the lens).
#include "app.h"
#include "platform.h"
#include "sfo.h"
#include "timeutil.h"

#include <algorithm>
#include <math.h>

namespace {
const int kFrame = 192;
const int kPerStrip = 8;
const int kStrips = 3;
const int kStripH = 244;
const int kStripPitch = 254;
const int kBandX = 108, kBandW = 1704;
const int kFirstStripY = TABLE_Y + 46;

const char* kFilters[3] = {"ALL", "ATTENTION", "NOT CHECKED"};
const int kFilterCount = 3;
}

// The whole game is gone (as opposed to out of reach on a drive that cannot be seen).
static bool is_gone(const Title& t) { return !t.parts.empty() && t.parts[0].kind == PK_GAME && !t.parts[0].missing.empty() && !t.parts[0].away; }

// ---------------------------------------------------------------- film

void draw_film_band(int x, int y, int w, int h, uint32_t seed, bool edge_print)
{
    ui_shadow(x, y + 4, w, h, 8, 20, 10, 130);
    ui_rrect(x, y, w, h, 8, C_FILM);
    ui_rrect_outline(x + 1, y + 1, w - 2, h - 2, 8, 1.5f, 0x2CFFFFFF);
    // the printing along the edge: brand, an arrow, "safety film", over and over
    int px = x + 26 + (int)(ui_hash(seed) % 120);
    int py = y + 5;
    while (edge_print && px < x + w - 240) {
        int a = ui_text_width("LOUPE 400", 15, F_EDGE_M, 3);
        ui_text(px, py, "LOUPE 400", 15, C_EDGE_DIM, F_EDGE_M, 0, 3);
        float tri[6] = {(float)px + a + 18, (float)py + 4, (float)px + a + 18, (float)py + 16, (float)px + a + 30, (float)py + 10};
        ui_poly(tri, 3, C_EDGE_DIM);
        ui_text(px + a + 44, py, "SAFETY FILM", 15, C_EDGE_DIM, F_EDGE_M, 0, 3);
        px += 470;
    }
}

void draw_verdict_marks(Verdict v, bool full, bool gone, int x, int y, int size, uint32_t seed)
{
    // what was found, written on the frame
    if (gone || v == V_FLAW) {
        float k = (float)size * 0.09f;
        ui_marker_line((float)x + k, (float)y + k, (float)x + size - k, (float)y + size - k, 17.0f, 0x78000000, seed + 1);
        ui_marker_line((float)x + size - k, (float)y + k, (float)x + k, (float)y + size - k, 17.0f, 0x78000000, seed + 2);
        ui_marker_line((float)x + k, (float)y + k, (float)x + size - k, (float)y + size - k, 10.0f, C_RED, seed + 1);
        ui_marker_line((float)x + size - k, (float)y + k, (float)x + k, (float)y + size - k, 10.0f, C_RED, seed + 2);
    } else if (v == V_UNSURE) {
        int big = std::max(70, size * 6 / 10);
        ui_text(x + size - big * 6 / 10 + 3, y + size - big * 105 / 100 + 3, "?", big, 0xA0000000, F_HAND);
        ui_text(x + size - big * 6 / 10, y + size - big * 105 / 100, "?", big, C_YELLOW, F_HAND);
    } else if (v == V_SOUND) {
        float cx = (float)x + size - 32, cy = (float)y + size - 32;
        ui_circle(cx, cy, 25, 0x80000000);   // so the chalk shows on a pale picture too
        ui_ring(cx, cy, 19, 8.0f, 0x98000000);
        ui_ring(cx, cy, 19, 4.0f, C_CHALK);
        if (full) {
            ui_marker_check(cx + 2, cy, 36, 11.0f, 0x98000000, seed + 3);
            ui_marker_check(cx + 2, cy, 36, 6.0f, C_CHALK, seed + 3);
        }
    }
}

void draw_frame(const Title& t, int x, int y, int size, bool selected, uint32_t seed, bool live)
{
    Verdict v = t.verdict();
    bool gone = is_gone(t);
    bool full = t.full();
    bool working = live && g_jv.busy && g_jv.current.kind == JOB_PART && g_jv.current.key == t.id;
    if (gone) {
        // nothing was ever exposed here: the light of the table shows through the empty frame
        ui_fill(x, y, size, size, 0xFFE4EEEF);
        ui_dashed((float)x + 6, (float)y + 6, (float)x + size - 6, (float)y + 6, 2.0f, 8, 6, 0xFFB3C2C6);
        ui_dashed((float)x + 6, (float)y + size - 6, (float)x + size - 6, (float)y + size - 6, 2.0f, 8, 6, 0xFFB3C2C6);
        ui_dashed((float)x + 6, (float)y + 6, (float)x + 6, (float)y + size - 6, 2.0f, 8, 6, 0xFFB3C2C6);
        ui_dashed((float)x + size - 6, (float)y + 6, (float)x + size - 6, (float)y + size - 6, 2.0f, 8, 6, 0xFFB3C2C6);
    } else {
        float dev = v == V_NONE ? 0.0f : v == V_SOUND ? (full ? 1.0f : 0.58f) : v == V_UNSURE ? 0.82f : 0.42f;
        if (working && g_jv.file_total > 0 && g_jv.current.depth == D_PROOF) dev = std::max(dev, (float)g_jv.file_done / (float)g_jv.file_total);
        pic_draw(title_pic(t, size), x, y, dev);
    }
    draw_verdict_marks(v, full, gone, x, y, size, seed);
    if (working) {
        float pulse = 0.5f + 0.5f * sinf(ui_time() * 5.0f);
        ui_frame_rect(x, y, size, size, ((uint32_t)(120 + 120 * pulse) << 24) | (C_SAFE & 0xFFFFFF), 4);
        if (g_jv.file_total > 0 && g_jv.current.depth == D_PROOF) {
            ui_fill(x, y + size - 8, size, 8, 0xB0000000);
            ui_fill(x, y + size - 8, (int)((double)size * (double)g_jv.file_done / (double)g_jv.file_total), 8, C_SAFE);
        }
    }
    if (selected) {
        float x0 = (float)x - 6, y0 = (float)y - 6, x1 = (float)x + size + 6, y1 = (float)y + size + 5;
        ui_marker_line(x0 - 6, y0, x1 + 5, y0 + 2, 8.0f, C_YELLOW, seed + 20);
        ui_marker_line(x1, y0 - 5, x1 + 2, y1 + 6, 8.0f, C_YELLOW, seed + 21);
        ui_marker_line(x1 + 6, y1, x0 - 4, y1 - 2, 8.0f, C_YELLOW, seed + 22);
        ui_marker_line(x0, y1 + 5, x0 - 2, y0 - 6, 8.0f, C_YELLOW, seed + 23);
    }
}

// ---------------------------------------------------------------- list

std::vector<int> table_list(int filter)
{
    std::vector<int> v;
    const Library& lib = g_app.lib;
    for (size_t i = 0; i < lib.titles.size(); i++) {
        const Title& t = lib.titles[i];
        if (!g_app.is_shown(t)) continue;
        Verdict w = t.verdict();
        if (filter == 1 && !(w == V_FLAW || w == V_UNSURE)) continue;
        if (filter == 2 && t.looked()) continue;
        v.push_back((int)i);
    }
    if (filter == 1) std::stable_sort(v.begin(), v.end(), [&](int a, int b) { return lib.titles[(size_t)a].verdict() > lib.titles[(size_t)b].verdict(); });
    return v;
}

static int filter_count(int f)
{
    switch (f) {
    case 0: return (int)table_list(0).size();
    case 1: return attention_count() + unsure_count();
    default: return unchecked_count();
    }
}

static void clamp_state(TableState& s, int n)
{
    if (s.sel >= n) s.sel = n - 1;
    if (s.sel < 0) s.sel = 0;
    int row = s.sel / kPerStrip;
    if (row < s.top) s.top = row;
    if (row >= s.top + kStrips) s.top = row - kStrips + 1;
    int rows = (n + kPerStrip - 1) / kPerStrip;
    if (s.top > std::max(0, rows - kStrips)) s.top = std::max(0, rows - kStrips);
    if (s.top < 0) s.top = 0;
}

// What the page shows: the filtered list, or (while the loupe page is open) the games as listed when it was opened, so that the
// one being read does not slide away when its result moves it elsewhere. The cursor follows its game.
static std::vector<int> shown_list(TableState& s)
{
    std::vector<int> v;
    if (s.detail) {
        for (const std::string& id : s.sheet)
            for (size_t i = 0; i < g_app.lib.titles.size(); i++)
                if (g_app.lib.titles[i].id == id) { if (g_app.is_shown(g_app.lib.titles[i])) v.push_back((int)i); break; }
    }
    if (v.empty()) v = table_list(s.filter);
    for (size_t i = 0; i < v.size(); i++)
        if (g_app.lib.titles[(size_t)v[i]].id == s.sel_id) { s.sel = (int)i; break; }
    if (s.sel >= (int)v.size()) s.sel = (int)v.size() - 1;
    if (s.sel < 0) s.sel = 0;
    s.sel_id = v.empty() ? std::string() : g_app.lib.titles[(size_t)v[(size_t)s.sel]].id;
    return v;
}

// The cursor moved: it is on this game now.
static void move_to(TableState& s, const std::vector<int>& list, int sel)
{
    s.sel = sel;
    s.sel_id = g_app.lib.titles[(size_t)list[(size_t)sel]].id;
}

static void proof_title(const Title& t)
{
    if (queue_title(t, D_PROOF, true)) open_darkroom();
    else g_app.toast_say("There is nothing left of this game to proof");
}

static void look_title(const Title& t)
{
    g_app.toast_say(queue_title(t, D_LOOK, true) ? "Quick look queued" : "There is nothing left of this game to look at");
}

// ---------------------------------------------------------------- contact sheet

static void draw_header_row(const TableState& s, int n)
{
    int x = kBandX;
    int y = TABLE_Y + 12;
    for (int f = 0; f < kFilterCount; f++) {
        std::string lab = strf("%s  %d", kFilters[f], filter_count(f));
        int w = ui_text_width(lab, 21, F_EDGE_M, 3) + 34;
        if (f == s.filter) {
            ui_rrect(x, y, w, 32, 16, C_INK);
            ui_text(x + 17, y + 4, lab, 21, C_CHALK, F_EDGE_M, 0, 3);
        } else {
            ui_rrect_outline(x, y, w, 32, 16, 1.8f, 0xFF4B5A60);
            ui_text(x + 17, y + 4, lab, 21, 0xFF3C4A50, F_EDGE_M, 0, 3);
        }
        x += w + 12;
    }
    int rows = (n + kPerStrip - 1) / kPerStrip;
    if (rows > kStrips) ui_text_right(kBandX + kBandW - 4, y + 4, strf("STRIPS %d-%d OF %d", s.top + 1, std::min(rows, s.top + kStrips), rows), 21, 0xFF3C4A50, F_EDGE_M, 3);
    ui_text_right(kBandX + kBandW - (rows > kStrips ? 270 : 4), y + 4, "L2 / R2  CHANGE FILTER", 17, 0xFF5B6A70, F_EDGE_M, 3);
}

static void draw_caption(const Title& t, int idx, int n)
{
    int y = TABLE_Y + TABLE_H - 52;
    std::string name = ui_fit(upper(shown_name(t, F_EDGE_B)), 36, F_EDGE_B, 760, 2);
    ui_text(kBandX, y, name, 36, C_INK, F_EDGE_B, 0, 2);
    int nw = ui_text_width(name, 36, F_EDGE_B, 2);
    std::string info = t.id;
    if (!t.app_ver.empty()) info += "  -  VERSION " + t.app_ver;
    info += "  -  " + human_size(t.bytes);
    int parts = 0;
    for (const Part& p : t.parts) if (p.missing.empty()) parts++;
    info += strf("  -  %d FILE%s", parts, parts == 1 ? "" : "S");
    if (t.checked_at() > 0) info += "  -  " + std::string(t.full() ? "PROVED " : "LOOKED AT ") + upper(when_text(t.checked_at()));
    ui_text(kBandX + nw + 26, y + 11, ui_fit(info, 21, F_EDGE_M, 1000 - nw, 2), 21, 0xFF3C4A50, F_EDGE_M, 0, 2);
    Verdict v = t.verdict();
    std::string word = title_word(t);
    ui_text_right(kBandX + kBandW - 4, y, word, 36, v == V_NONE ? 0xFF5B6A70 : verdict_ink(v), F_EDGE_B, 4);
    (void)idx; (void)n;
}

static int frame_x(int c) { return kBandX + 42 + c * (kFrame + 12); }
static uint32_t frame_seed(const Title& t) { return ui_hash((uint32_t)std::hash<std::string>()(t.id)); }

// What stands still: the strips and the pictures on them.
static void draw_strips_still(TableState& s, const std::vector<int>& list)
{
    int n = (int)list.size();
    for (int r = 0; r < kStrips; r++) {
        int row = s.top + r;
        if (row * kPerStrip >= n) break;
        int by = kFirstStripY + r * kStripPitch;
        draw_film_band(kBandX, by, kBandW, kStripH, (uint32_t)row * 17u + 3u);
        for (int c = 0; c < kPerStrip; c++) {
            int i = row * kPerStrip + c;
            if (i >= n) break;
            const Title& t = g_app.lib.titles[(size_t)list[(size_t)i]];
            draw_frame(t, frame_x(c), by + 26, kFrame, false, frame_seed(t), false);
        }
    }
}

// What moves: the frame that is selected and the one being worked on, and the numbers and names on the lower edge of the film.
static void draw_strips_live(TableState& s, const std::vector<int>& list)
{
    int n = (int)list.size();
    struct Live { const Title* t; int x, y; bool on; };
    std::vector<Live> live;
    for (int r = 0; r < kStrips; r++) {
        int row = s.top + r;
        if (row * kPerStrip >= n) break;
        int by = kFirstStripY + r * kStripPitch;
        for (int c = 0; c < kPerStrip; c++) {
            int i = row * kPerStrip + c;
            if (i >= n) break;
            const Title& t = g_app.lib.titles[(size_t)list[(size_t)i]];
            bool working = g_jv.busy && g_jv.current.kind == JOB_PART && g_jv.current.key == t.id;
            if (i == s.sel || working) live.push_back({&t, frame_x(c), by + 26, i == s.sel});
        }
    }
    // all the places first, so that a frame painted afterwards is not wiped by the next one's patch
    for (const Live& l : live) ui_snapshot_patch(SNAP_PAGE, l.x - 16, l.y - 16, kFrame + 32, kFrame + 32);
    for (const Live& l : live) draw_frame(*l.t, l.x, l.y, kFrame, l.on, frame_seed(*l.t), true);
    // numbers and names on the lower edge, the way a roll of film carries them
    for (int r = 0; r < kStrips; r++) {
        int row = s.top + r;
        if (row * kPerStrip >= n) break;
        int by = kFirstStripY + r * kStripPitch;
        for (int c = 0; c < kPerStrip; c++) {
            int i = row * kPerStrip + c;
            if (i >= n) break;
            const Title& t = g_app.lib.titles[(size_t)list[(size_t)i]];
            int fx = frame_x(c), ey = by + 26 + kFrame + 5;
            bool on = i == s.sel;
            uint32_t col = on ? C_YELLOW : C_EDGE;
            ui_text(fx, ey, strf("%d", i + 1), 17, col, F_EDGE_B, 0, 1);
            int nw = ui_text_width(strf("%d", i + 1), 17, F_EDGE_B, 1);
            ui_text(fx + nw + 9, ey + 1, ui_fit(upper(shown_name(t, F_EDGE_M)), 15, F_EDGE_M, kFrame - nw - 12, 1), 15, on ? C_YELLOW : C_EDGE_DIM, F_EDGE_M, 0, 1);
        }
    }
}

// ---------------------------------------------------------------- the loupe page

static void draw_lens(const Title& t, float cx, float cy, float r)
{
    // handle first, so the rim lies over it
    float dx = -0.58f, dy = 0.81f;
    float sx = cx + dx * (r + 10), sy = cy + dy * (r + 10);
    float ex = cx + dx * (r + 270), ey = cy + dy * (r + 270);
    ui_line(sx + 6, sy + 8, ex + 6, ey + 8, 62.0f, 0x50000000);
    ui_line(sx, sy, ex, ey, 56.0f, 0xFF3A2315);
    ui_line(sx + 9, sy - 6, ex + 9, ey - 6, 9.0f, 0x66D9A066);
    float cx2 = sx + dx * 46, cy2 = sy + dy * 46;
    ui_line(sx, sy, cx2, cy2, 66.0f, 0xFF9C7B33);
    ui_line(sx + 9, sy - 6, cx2 + 9, cy2 - 6, 8.0f, 0x88F1DC9A);
    // the rim
    for (int i = 0; i < 7; i++) ui_circle(cx + 6 + i * 2.0f, cy + 12 + i * 3.0f, r + 28 + 4 + i * 4.0f, 0x16000000);   // the shadow it throws, softened by stacking
    ui_circle(cx, cy, r + 28, 0xFF2B2114);
    ui_ring(cx, cy, r + 14, 28.0f, 0xFFB38C3E);
    ui_ring(cx, cy, r + 26, 4.0f, 0xFFE3C877);
    ui_ring(cx, cy, r + 3, 6.0f, 0xFF7C5E24);
    for (int i = 0; i < 90; i++) {   // knurling
        float a = (float)i / 90.0f * 6.2831853f;
        ui_line(cx + cosf(a) * (r + 22), cy + sinf(a) * (r + 22), cx + cosf(a) * (r + 30), cy + sinf(a) * (r + 30), 2.5f, 0xFF6C5120);
    }
    ui_circle(cx, cy, r + 1, 0xFF100D09);
    // the picture
    Verdict v = t.verdict();
    bool gone = is_gone(t);
    float dev = v == V_NONE ? 0.0f : v == V_SOUND ? (t.full() ? 1.0f : 0.6f) : v == V_UNSURE ? 0.85f : 0.45f;
    if (gone) {
        ui_circle(cx, cy, r, 0xFFE6EFF0);
        draw_verdict_marks(V_FLAW, false, true, (int)(cx - r * 0.62f), (int)(cy - r * 0.62f), (int)(r * 1.24f), 7u);
    } else {
        pic_draw_lens(title_pic(t, 472), cx, cy, r, dev);
    }
    // light on the glass
    float arc[14];
    for (int i = 0; i < 7; i++) {
        float a = (205.0f + i * 7.5f) * 3.14159265f / 180.0f;
        arc[i * 2] = cx + cosf(a) * (r * 0.80f);
        arc[i * 2 + 1] = cy + sinf(a) * (r * 0.80f);
    }
    ui_polyline(arc, 7, 16.0f, 0x38FFFFFF);
    ui_circle(cx - r * 0.5f, cy - r * 0.62f, 9, 0x44FFFFFF);
}

static void check_box(float x, float y, Verdict v, uint32_t seed)
{
    ui_rrect_outline((int)x, (int)y, 24, 24, 3, 2.0f, 0xFF5F7DB3);
    if (v == V_SOUND) ui_marker_check(x + 13, y + 11, 30, 4.5f, 0xFF1B3E86, seed);
    else if (v == V_FLAW) ui_marker_cross(x + 12, y + 12, 22, 5.0f, C_RED, seed);
    else if (v == V_UNSURE) ui_text((int)x + 6, (int)y - 8, "?", 36, 0xFFB98A00, F_HAND);
}

static void draw_detail_still(TableState& s, const Title& t, int idx, int n);
static void draw_detail_file(TableState& s, const Title& t);

static void draw_detail(TableState& s, const Title& t, int idx, int n)
{
    int ntabs = (int)t.parts.size() + (t.inventory.empty() ? 0 : 1);
    if (s.part >= ntabs) s.part = ntabs - 1;
    if (s.part < 0) s.part = 0;
    // the sheet stands still until another game is picked; the file under it is painted on top each time
    uint64_t key = SnapKey().add(0x7A).add(g_library_gen).add(std::hash<std::string>()(t.id)).add((uint64_t)idx).add((uint64_t)n).get();
    if (!ui_snapshot_restore(SNAP_PAGE, key)) {
        draw_detail_still(s, t, idx, n);
        ui_snapshot_save(SNAP_PAGE, key);
    }
    draw_chrome_busy();
    draw_detail_file(s, t);
}

static void draw_detail_still(TableState& s, const Title& t, int idx, int n)
{
    draw_chrome_static(TAB_TABLE);
    // name and facts above the lens
    ui_text(64, TABLE_Y + 22, ui_fit(upper(shown_name(t, F_EDGE_B)), 50, F_EDGE_B, 700, 2), 50, C_INK, F_EDGE_B, 0, 2);
    std::string sub = t.id;
    if (!t.app_ver.empty()) sub += "   VERSION " + t.app_ver;
    sub += "   " + human_size(t.bytes);
    ui_text(66, TABLE_Y + 84, sub, 22, 0xFF3C4A50, F_EDGE_M, 0, 3);
    float lcx = 392, lcy = TABLE_Y + 430, lr = 218;
    draw_lens(t, lcx, lcy, lr);
    Verdict v = t.verdict();
    if (v != V_NONE) draw_stamp(lcx + 150, lcy + 196, 330, 100, -10.0f, title_word(t), verdict_ink(v) == C_RED ? C_RED : verdict_ink(v), 74, ui_hash((uint32_t)std::hash<std::string>()(t.id)));
    else draw_stamp(lcx + 150, lcy + 196, 360, 100, -10.0f, "NOT CHECKED", 0xFF55656B, 56, 5u);

    // the proof sheet
    int fx = 800, fy = TABLE_Y + 16, fw = 1050, fh = TABLE_H - 34;
    ui_card(fx, fy, fw, fh, 0, C_PAPER, 31u, 120);
    ui_text(fx + 40, fy + 26, "PROOF SHEET", 40, C_FORM_BLUE, F_EDGE_B, 0, 5);
    ui_text_right(fx + fw - 40, fy + 38, strf("FRAME %d OF %d", idx + 1, n), 22, C_FORM_BLUE, F_EDGE_M, 3);
    ui_line((float)fx + 40, (float)fy + 80, (float)fx + fw - 40, (float)fy + 80, 2.0f, 0xA0314F8A);

    // what is installed, at the foot of the sheet (read from the game's own files, nothing is asked of anyone)
    int ey = fy + fh - 128;
    ui_dashed((float)fx + 40, (float)ey, (float)fx + fw - 40, (float)ey, 2.0f, 9, 7, 0xA0314F8A);
    ui_text(fx + 40, ey + 16, "INSTALLED", 26, C_FORM_BLUE, F_EDGE_B, 0, 5);
    std::string line = t.app_ver.empty() ? "Version unknown." : "Version " + t.app_ver + ".";
    uint32_t lc = C_INK;
    if (t.need_fw) {
        line += " Asks for system software " + fw_text(t.need_fw) + " or newer.";
        uint32_t have = platform_firmware();
        if (have && t.need_fw > have) { line += " This console has " + fw_text(have) + "."; lc = 0xFF8A5B00; }
    }
    ui_paragraph(fx + 40, ey + 54, fw - 80, line, 23, lc, F_BODY, 30, 2);

    draw_hints({{BTN_SQUARE, "Proof this game"}, {BTN_TRIANGLE, "Quick look"}, {BTN_LEFT, "Other file"}, {BTN_UP, "Other game"}, {BTN_BACK, "Back"}});
}

// The part of the sheet that follows the file picked: tabs, what was found in it, and what to do about it.
static void draw_detail_file(TableState& s, const Title& t)
{
    int fx = 800, fy = TABLE_Y + 16, fw = 1050;
    int ntabs = (int)t.parts.size() + (t.inventory.empty() ? 0 : 1);
    if (s.part >= ntabs) s.part = ntabs - 1;
    if (s.part < 0) s.part = 0;
    // tabs: a window of four around the selected one
    int first = std::max(0, std::min(s.part - 1, ntabs - 4));
    int tx = fx + 40, ty = fy + 98;
    for (int i = first; i < ntabs && i < first + 4; i++) {
        bool inv = i >= (int)t.parts.size();
        std::string lab = inv ? "Title info" : t.parts[(size_t)i].label;
        Verdict pv = V_NONE;
        if (inv) { for (const Check& c : t.inventory) pv = std::max(pv, c.v); if (pv == V_NONE) pv = V_SOUND; }
        else pv = t.parts[(size_t)i].eff;
        int w = 232;
        bool on = i == s.part;
        ui_rrect(tx, ty, w, 42, 6, on ? C_PAPER_DK : 0x00000000);
        ui_rrect_outline(tx, ty, w, 42, 6, on ? 2.4f : 1.4f, on ? C_FORM_BLUE : 0x905F7DB3);
        ui_circle((float)tx + 20, (float)ty + 21, 7, pv == V_NONE ? 0xFFB6BDC0 : verdict_ink(pv));
        ui_text(tx + 36, ty + 7, ui_fit(lab, 22, on ? F_BODY_B : F_BODY, w - 46), 22, C_INK, on ? F_BODY_B : F_BODY);
        tx += w + 12;
    }
    if (first > 0) ui_text(fx + 8, ty + 6, "<", 28, C_FORM_BLUE, F_BODY_B);
    if (first + 4 < ntabs) ui_text(fx + fw - 30, ty + 6, ">", 28, C_FORM_BLUE, F_BODY_B);

    int y = fy + 164;
    bool inv = s.part >= (int)t.parts.size();
    uint32_t seed = ui_hash((uint32_t)std::hash<std::string>()(t.id), (uint32_t)s.part);
    if (inv) {
        ui_text(fx + 40, y, "What the console's own records say about this title", 22, 0xFF4B5A60, F_BODY);
        y += 56;
        for (const Check& c : t.inventory) {
            check_box((float)fx + 40, (float)y, c.v, seed + (uint32_t)y);
            ui_text(fx + 82, y + 1, c.name, 21, C_INK, F_MONO_B);
            ui_paragraph(fx + 82, y + 34, fw - 130, c.detail, 21, 0xFF3A4348, F_BODY, 28, 3);
            y += 118;
        }
    } else {
        const Part& p = t.parts[(size_t)s.part];
        if (!p.path.empty()) ui_text(fx + 40, y, ui_fit(p.path, 17, F_MONO, fw - 80), 17, 0xFF4B5A60, F_MONO);
        std::string facts;
        if (p.missing.empty()) facts = human_size(p.size);
        if (p.have_proof && p.eff != V_NONE) {
            facts += std::string(facts.empty() ? "" : "   ") + (p.proof.depth == D_PROOF ? "full proof" : "quick look") + "   " + when_text(p.proof_when);
            if (p.proof.seconds >= 1.0) facts += "   " + duration_text(p.proof.seconds);
        }
        ui_text(fx + 40, y + 28, facts, 19, 0xFF4B5A60, F_MONO);
        y += 68;
        std::string headline = !p.missing.empty() ? p.missing : p.eff != V_NONE ? p.proof.headline : p.stale ? p.note : "Nothing has been checked in this file yet.";
        uint32_t hc = p.eff == V_NONE && p.missing.empty() ? 0xFF4B5A60 : verdict_ink(p.eff);
        y += ui_paragraph(fx + 40, y, fw - 80, headline, 28, hc, F_BODY_B, 35, 2) + 8;
        if (p.have_proof && p.eff != V_NONE && !p.proof.checks.empty()) {
            int shown = 0;
            for (const Check& c : p.proof.checks) {
                if (shown++ >= 12) break;
                check_box((float)fx + 40, (float)y, c.v, seed + (uint32_t)(y * 3));
                ui_text(fx + 80, y + 1, c.name, 19, C_INK, F_MONO_B);
                ui_text(fx + 340, y + 1, ui_fit(c.detail, 18, F_MONO, fw - 380), 18, c.v == V_FLAW ? C_RED : 0xFF3A4348, F_MONO);
                y += 31;
            }
        } else if (p.eff == V_NONE && p.missing.empty()) {
            double est = (double)p.size / 190.0e6;
            ui_paragraph(fx + 40, y, fw - 80, strf("A quick look reads a few kilobytes. A full proof reads all %s and takes about %s on this drive.", human_size(p.size).c_str(), duration_text(est).c_str()), 23, 0xFF3A4348, F_BODY, 32, 3);
            y += 110;
        }
        if (!p.note.empty() && !p.stale) { y += 8; y += ui_paragraph(fx + 40, y, fw - 80, p.note, 22, 0xFF2B3A55, F_BODY, 30, 4) + 6; }
        // advice to replace it only for real damage: an "unsure" verdict has just said the file is probably fine
        std::string adv = p.eff != V_FLAW ? std::string() : !p.missing.empty() ? std::string("Reinstall it from the library, or restore it from a backup.") : p.proof.advice;
        if (!adv.empty()) {
            y += 6;
            int room = TABLE_Y + 16 + (TABLE_H - 34) - 128 - y;   // down to the "installed" line at the foot of the sheet
            int h = ui_paragraph(fx + 40, y, fw - 80, adv, 31, C_RED, F_HAND, 38, std::max(1, std::min(3, room / 38)));
            ui_marker_underline((float)fx + 40, (float)y + h + 2, 180, 4.0f, C_RED, seed + 5);
        }
    }
}

void draw_table(TableState& s)
{
    std::vector<int> list = shown_list(s);
    int n = (int)list.size();
    clamp_state(s, n);
    if (s.detail && n > 0) {
        draw_detail(s, g_app.lib.titles[(size_t)list[(size_t)s.sel]], s.sel, n);
        draw_toast();
        return;
    }
    s.detail = false;
    s.sheet.clear();
    // what stands still (the strips, their pictures, the page's frame) is painted once; moving the cursor only repaints the frames
    // it leaves and enters, the numbers under them and the caption
    uint64_t key = SnapKey().add(0x7B).add(g_library_gen).add((uint64_t)s.filter).add((uint64_t)s.top).add((uint64_t)n).get();
    if (!ui_snapshot_restore(SNAP_PAGE, key)) {
        draw_chrome_static(TAB_TABLE);
        draw_header_row(s, n);
        if (n == 0) {
            const char* msg = !g_app.lib.db_ok && g_app.lib.titles.empty() ? "Loupe could not read the console's list of games."
                              : s.filter == 0 ? "No games found." : s.filter == 1 ? "Nothing needs attention." : "Everything has been looked at.";
            ui_text_center(TABLE_X + TABLE_W / 2, TABLE_Y + 330, msg, 54, 0xFF3C4A50, F_HAND);
            if (g_app.lib.titles.empty() && !g_app.lib.db_err.empty()) ui_text_center(TABLE_X + TABLE_W / 2, TABLE_Y + 420, ui_fit(g_app.lib.db_err, 22, F_MONO, 1400), 22, 0xFF5B6A70, F_MONO);
        } else {
            draw_strips_still(s, list);
        }
        draw_hints({{BTN_ACCEPT, "Open under the loupe"}, {BTN_SQUARE, "Proof this game"}, {BTN_TRIANGLE, "Quick look"}, {BTN_OPTIONS, "More"}, {BTN_L1, "Page"}});
        ui_snapshot_save(SNAP_PAGE, key);
    }
    draw_chrome_busy();
    if (n > 0) {
        draw_strips_live(s, list);
        draw_caption(g_app.lib.titles[(size_t)list[(size_t)s.sel]], s.sel, n);
    }
    draw_toast();
}

// ---------------------------------------------------------------- input

bool table_input(TableState& s, uint32_t b)
{
    std::vector<int> list = shown_list(s);
    int n = (int)list.size();
    if (!s.detail && (b & (BTN_L2 | BTN_R2))) {
        s.filter = (s.filter + (b & BTN_L2 ? kFilterCount - 1 : 1)) % kFilterCount;
        s.sel = 0; s.top = 0; s.sel_id.clear();
        return true;
    }
    if (n == 0) return (b & (BTN_UP | BTN_DOWN | BTN_LEFT | BTN_RIGHT)) != 0;
    const Title& cur = g_app.lib.titles[(size_t)list[(size_t)s.sel]];
    if (s.detail) {
        int parts = (int)cur.parts.size() + (cur.inventory.empty() ? 0 : 1);
        if (b & BTN_BACK) { s.detail = false; s.sheet.clear(); return true; }
        if (b & BTN_LEFT) { s.part = std::max(0, s.part - 1); return true; }
        if (b & BTN_RIGHT) { s.part = std::min(parts - 1, s.part + 1); return true; }
        if (b & BTN_UP && s.sel > 0) { move_to(s, list, s.sel - 1); s.part = 0; return true; }
        if (b & BTN_DOWN && s.sel < n - 1) { move_to(s, list, s.sel + 1); s.part = 0; return true; }
        if (b & BTN_SQUARE) { proof_title(cur); return true; }
        if (b & BTN_TRIANGLE) { look_title(cur); return true; }
        return (b & (BTN_ACCEPT | BTN_UP | BTN_DOWN | BTN_LEFT | BTN_RIGHT)) != 0;
    }
    if (b & BTN_LEFT) { if (s.sel > 0) move_to(s, list, s.sel - 1); return true; }
    if (b & BTN_RIGHT) { if (s.sel < n - 1) move_to(s, list, s.sel + 1); return true; }
    if (b & BTN_UP) { if (s.sel >= kPerStrip) move_to(s, list, s.sel - kPerStrip); return true; }
    if (b & BTN_DOWN) { if (s.sel + kPerStrip < n) move_to(s, list, s.sel + kPerStrip); else if (s.sel / kPerStrip < (n - 1) / kPerStrip) move_to(s, list, n - 1); return true; }
    if (b & BTN_ACCEPT) {
        s.detail = true;
        s.sheet.clear();
        for (int i : list) s.sheet.push_back(g_app.lib.titles[(size_t)i].id);
        s.part = 0;
        const Part* w = cur.worst_part();
        if (w) s.part = (int)(w - &cur.parts[0]);
        Verdict inv = V_NONE;
        for (const Check& c : cur.inventory) inv = std::max(inv, c.v);
        if (inv != V_NONE && (!w || inv > w->eff)) s.part = (int)cur.parts.size();   // the title info tab holds the worst news
        return true;
    }
    if (b & BTN_SQUARE) { proof_title(cur); return true; }
    if (b & BTN_TRIANGLE) { look_title(cur); return true; }
    return false;
}
