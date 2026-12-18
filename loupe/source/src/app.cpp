// Loupe - shared parts of the app: settings, queueing work, merging results, the report, the frame around every page, dialogs.
#include "app.h"
#include "platform.h"
#include "sfo.h"
#include "timeutil.h"

#include <algorithm>
#include <math.h>
#include <stdlib.h>

App g_app;
JobsView g_jv;

// ---------------------------------------------------------------- settings

static std::string settings_path() { return path_join(platform_data_dir(), "settings.ini"); }

void settings_load()
{
    std::string t;
    if (!read_text_file(settings_path(), t)) return;
    size_t p = 0;
    while (p < t.size()) {
        size_t e = t.find('\n', p);
        if (e == std::string::npos) e = t.size();
        std::string line = t.substr(p, e - p);
        p = e + 1;
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = trim(line.substr(0, eq)), v = trim(line.substr(eq + 1));
        bool on = v == "1";
        if (k == "homebrew") g_app.set.homebrew = on;
        else if (k == "look_at_start") g_app.set.look_at_start = on;
        else if (k == "ask_at_start") g_app.set.ask_at_start = on;
    }
}

void settings_save()
{
    std::string t = strf("homebrew=%d\nlook_at_start=%d\nask_at_start=%d\n", g_app.set.homebrew ? 1 : 0, g_app.set.look_at_start ? 1 : 0, g_app.set.ask_at_start ? 1 : 0);
    local_mkdirs(platform_data_dir());
    write_text_file(settings_path(), t);
}

void App::toast_say(const std::string& s)
{
    toast = s;
    toast_until = ui_time() + 3.2;
}

void App::reload()
{
    library_scan(lib, &lib);
    loose_scan(loose);
    int64_t newest = 0;
    for (const Title& t : lib.titles) newest = std::max(newest, t.ed.when);
    last_asked = newest;
    logf("scan: %d titles, %d loose packages", (int)lib.titles.size(), (int)loose.size());
    for (const std::string& n : lib.notes) logf("scan: %s", n.c_str());
}

// ---------------------------------------------------------------- queueing

static std::string label_of(const Title& t, const Part& p)
{
    return t.name + " - " + p.label;
}

void queue_title(const Title& t, Depth depth, bool front)
{
    // front insertion reverses order, so walk backwards to keep the parts in their natural sequence
    std::vector<const Part*> todo;
    for (const Part& p : t.parts)
        if (p.missing.empty() && !p.path.empty()) todo.push_back(&p);
    if (front) std::reverse(todo.begin(), todo.end());
    for (const Part* p : todo) {
        JobItem it;
        it.kind = JOB_PART;
        it.key = t.id;
        it.path = p->path;
        it.label = label_of(t, *p);
        it.depth = depth;
        it.bytes = depth == D_PROOF ? p->size : 65536;
        jobs_add(it, front);
    }
}

void queue_all(Depth depth)
{
    for (const Title& t : g_app.lib.titles)
        if (g_app.is_shown(t)) queue_title(t, depth, false);
    if (depth == D_PROOF)
        for (const Loose& l : g_app.loose) queue_loose(l, depth, false);
}

void queue_loose(const Loose& l, Depth depth, bool front)
{
    JobItem it;
    it.kind = JOB_LOOSE;
    it.key = l.path;
    it.path = l.path;
    it.label = l.name;
    it.depth = depth;
    it.want_icon = true;
    it.bytes = depth == D_PROOF ? l.size : 65536;
    jobs_add(it, front);
}

void queue_editions(const Title* only)
{
    for (const Title& t : g_app.lib.titles) {
        if (!t.retail) continue;
        if (only && only != &t) continue;
        if (!only && !g_app.is_shown(t)) continue;
        JobItem it;
        it.kind = JOB_EDITION;
        it.key = t.id;
        it.label = t.name + " - ask Sony";
        it.depth = D_LOOK;
        jobs_add(it, only != nullptr);
    }
}

void queue_start()
{
    if (g_app.set.look_at_start) {
        for (const Title& t : g_app.lib.titles) {
            if (!g_app.is_shown(t)) continue;
            // only what Loupe has no record of (or whose file changed): the rest keeps its earlier result
            for (const Part& p : t.parts) {
                if (!p.missing.empty() || p.path.empty()) continue;
                if (p.have_proof && !p.stale) continue;
                JobItem it;
                it.kind = JOB_PART;
                it.key = t.id;
                it.path = p.path;
                it.label = label_of(t, p);
                it.depth = D_LOOK;
                it.bytes = 65536;
                jobs_add(it, false);
            }
        }
    }
    for (const Loose& l : g_app.loose) queue_loose(l, D_LOOK, false);
    if (g_app.set.ask_at_start) {
        int64_t now = platform_now();
        for (const Title& t : g_app.lib.titles) {
            if (!t.retail || !g_app.is_shown(t)) continue;
            if (t.ed.looked && now - t.ed.when < 6 * 3600) continue;   // asked a few hours ago: Sony's answer has not changed
            queue_editions(&t);
        }
    }
}

// ---------------------------------------------------------------- results

int app_pump()
{
    JobResult r;
    int merged = 0;
    while (jobs_take(r) && merged < 64) {
        merged++;
        if (r.item.kind == JOB_PART) {
            for (Title& t : g_app.lib.titles) {
                if (t.id != r.item.key) continue;
                for (size_t i = 0; i < t.parts.size(); i++)
                    if (t.parts[i].path == r.item.path) { library_accept(g_app.lib, t.id, (int)i, r.proof); break; }
                break;
            }
            g_app.hist_dirty = true;
        } else if (r.item.kind == JOB_LOOSE) {
            loose_accept(g_app.loose, r.proof);
            g_app.hist_dirty = true;
        } else {
            for (Title& t : g_app.lib.titles) {
                if (t.id != r.item.key) continue;
                if (r.ok) { t.ed = r.ed; g_app.last_asked = std::max(g_app.last_asked, r.ed.when); }
                else t.ed.err = r.ed.err;
                break;
            }
            g_app.ed_dirty = true;
        }
    }
    g_jv = jobs_view();
    if (!g_jv.busy && jobs_idle()) {
        if (g_app.hist_dirty) { history_save(); g_app.hist_dirty = false; }
        if (g_app.ed_dirty) { editions_save(g_app.lib); g_app.ed_dirty = false; }
    }
    return merged;
}

// ---------------------------------------------------------------- counts

int attention_count()
{
    int n = 0;
    for (const Title& t : g_app.lib.titles) if (g_app.is_shown(t) && t.verdict() == V_FLAW) n++;
    return n;
}
int unsure_count()
{
    int n = 0;
    for (const Title& t : g_app.lib.titles) if (g_app.is_shown(t) && t.verdict() == V_UNSURE) n++;
    return n;
}
int behind_count()
{
    int n = 0;
    for (const Title& t : g_app.lib.titles) if (g_app.is_shown(t) && t.edition_state() == Edition::BEHIND) n++;
    return n;
}
int unchecked_count()
{
    int n = 0;
    for (const Title& t : g_app.lib.titles) if (g_app.is_shown(t) && !t.looked()) n++;
    return n;
}

// ---------------------------------------------------------------- words

uint32_t verdict_ink(Verdict v)
{
    switch (v) {
    case V_SOUND: return 0xFF2E7A45;
    case V_UNSURE: return 0xFFB98A00;
    case V_FLAW: return C_RED;
    default: return 0xFF6C7478;
    }
}

const char* title_word(const Title& t)
{
    Verdict v = t.verdict();
    if (v == V_NONE) return "NOT CHECKED";
    return verdict_word(v, !t.full());
}

std::string when_text(int64_t when)
{
    if (!when) return "never";
    Civil c = civil_from_days(day_of(when));
    return strf("%d %s %d", c.d, month_short(c.m), c.y);
}

std::string duration_text(double s)
{
    if (s < 0) return "";
    if (s < 90) return strf("%d s", (int)(s + 0.5));
    int m = (int)(s / 60.0 + 0.5);
    if (m < 90) return strf("%d min", m);
    return strf("%d h %02d min", m / 60, m % 60);
}

const Pic* title_pic(const Title& t, int size)
{
    const Pic* p = nullptr;
    if (!t.icon.empty()) p = pic_load(t.icon, size);
    if (!p) p = pic_generated(ui_hash((uint32_t)std::hash<std::string>()(t.id)), size);
    return p;
}

// ---------------------------------------------------------------- small drawn things

static void rot_pt(float cx, float cy, float ang, float x, float y, float& ox, float& oy)
{
    float c = cosf(ang), s = sinf(ang);
    ox = cx + x * c - y * s;
    oy = cy + x * s + y * c;
}

void draw_stamp(float cx, float cy, float w, float h, float angle_deg, const std::string& word, uint32_t ink, int size, uint32_t seed)
{
    float a = angle_deg * 3.14159265f / 180.0f;
    uint32_t col = (ink & 0x00FFFFFFu) | 0xE4000000u;
    for (int k = 0; k < 2; k++) {
        float hw = w / 2 - k * 10, hh = h / 2 - k * 10;
        float pts[10];
        rot_pt(cx, cy, a, -hw, -hh, pts[0], pts[1]);
        rot_pt(cx, cy, a, hw, -hh, pts[2], pts[3]);
        rot_pt(cx, cy, a, hw, hh, pts[4], pts[5]);
        rot_pt(cx, cy, a, -hw, hh, pts[6], pts[7]);
        pts[8] = pts[0]; pts[9] = pts[1];
        ui_polyline(pts, 5, k ? 3.0f : 7.0f, col);
    }
    // a stamp never inks evenly: a few bare patches over the letters and the frame
    ui_text_tilted(cx, cy, word, size, F_EDGE_B, col, angle_deg, 6);
    for (int i = 0; i < 9; i++) {
        float px = (ui_noise((float)i * 3.1f, (float)seed, seed + 1) * 0.5f) * w, py = (ui_noise((float)i * 5.7f, (float)seed, seed + 2) * 0.5f) * h;
        float ox, oy;
        rot_pt(cx, cy, a, px, py, ox, oy);
        ui_circle(ox, oy, 2.0f + (float)(ui_hash(seed, (uint32_t)i) % 3), 0x70FFFFFF);
    }
}

void draw_update_flag(float cx, float cy, const std::string& ver, float angle_deg, uint32_t seed)
{
    float a = angle_deg * 3.14159265f / 180.0f;
    int tw = ui_text_width(ver, 22, F_BODY_B);
    float w = (float)tw + 56;
    ui_tape(cx, cy, w, 40, angle_deg, 0xFFF1D45B, seed);
    // an arrow pointing up, drawn with the pen
    float ax = -w / 2 + 22;
    float p0x, p0y, p1x, p1y, p2x, p2y, b0x, b0y;
    rot_pt(cx, cy, a, ax, -11, p0x, p0y);
    rot_pt(cx, cy, a, ax - 8, 0, p1x, p1y);
    rot_pt(cx, cy, a, ax + 8, 0, p2x, p2y);
    rot_pt(cx, cy, a, ax, 11, b0x, b0y);
    float tri[6] = {p0x, p0y, p1x, p1y, p2x, p2y};
    ui_poly(tri, 3, 0xFF2A2418);
    ui_line(p0x, p0y + 4, b0x, b0y, 4.0f, 0xFF2A2418);
    float tx, ty;
    rot_pt(cx, cy, a, 14, 0, tx, ty);
    ui_text_tilted(tx, ty, ver, 22, F_BODY_B, 0xFF2A2418, angle_deg);
}

// ---------------------------------------------------------------- the frame around the pages

void draw_chrome(int tab)
{
    ui_text(58, 20, "LOUPE", 70, C_EDGE, F_EDGE_B, 0, 8);
    ui_text(62, 94, "GAME BACKUP AND UPDATE CHECKER", 15, C_EDGE_DIM, F_EDGE_M, 0, 5);

    static const char* names[TAB_COUNT] = {"TABLE", "EDITIONS", "LOOSE PRINTS", "NOTES"};
    int x = 520;
    ui_text(x - 66, 38, "L1", 17, C_EDGE_DIM, F_EDGE_M, 0, 2);
    for (int i = 0; i < TAB_COUNT; i++) {
        bool on = i == tab;
        int w = ui_text_width(names[i], 30, F_EDGE_M, 5);
        ui_text(x, 34, names[i], 30, on ? C_YELLOW : C_EDGE_DIM, F_EDGE_M, 0, 5);
        if (on) ui_marker_underline((float)x - 4, 76, (float)w + 8, 7.0f, C_YELLOW, 7u + (uint32_t)i);
        x += w + 46;
    }
    ui_text(x - 24, 38, "R1", 17, C_EDGE_DIM, F_EDGE_M, 0, 2);

    // what the shelf looks like in two numbers
    int flawed = attention_count(), unsure = unsure_count(), behind = behind_count();
    std::string a = strf("%d FLAWED", flawed), b = strf("%d UNSURE", unsure), c = strf("%d BEHIND", behind);
    int rx = SCREEN_W - 58;
    int wc = ui_text_width(c, 24, F_EDGE_M, 3), wb = ui_text_width(b, 24, F_EDGE_M, 3), wa = ui_text_width(a, 24, F_EDGE_M, 3);
    ui_text(rx - wc, 36, c, 24, behind ? C_YELLOW : C_EDGE_DIM, F_EDGE_M, 0, 3);
    ui_text(rx - wc - 34 - wb, 36, b, 24, unsure ? 0xFFE5B84A : C_EDGE_DIM, F_EDGE_M, 0, 3);
    ui_text(rx - wc - 34 - wb - 34 - wa, 36, a, 24, flawed ? 0xFFFF6B5E : C_EDGE_DIM, F_EDGE_M, 0, 3);

    // the worker, when it is busy and the darkroom is not showing
    if (g_jv.busy && !g_app.develop) {
        std::string s = strf("DEVELOPING  %d / %d", std::min(g_jv.done + 1, g_jv.total), g_jv.total);
        if (g_jv.eta >= 0 && g_jv.proving) s += "   " + duration_text(g_jv.eta) + " LEFT";
        ui_text_right(rx, 76, s, 19, C_SAFE, F_EDGE_M, 3);
        double f = g_jv.bytes_total ? (double)g_jv.bytes_done / (double)g_jv.bytes_total : (g_jv.total ? (double)g_jv.done / g_jv.total : 0.0);
        ui_fill(520, 112, 1342, 3, 0x40E8A133);
        ui_fill(520, 112, (int)(1342 * f), 3, C_SAFE);
    }
}

void draw_hints(const std::vector<Hint>& hints)
{
    int x = 62, y = 1026;
    for (const Hint& h : hints) {
        int icon = 30;
        if (h.btn == BTN_CROSS || h.btn == BTN_CIRCLE || h.btn == BTN_SQUARE || h.btn == BTN_TRIANGLE) {
            ui_button_icon(x, y, icon, h.btn, 0xFFC4CDD1);
            x += icon + 10;
        } else if (h.btn == BTN_UP || h.btn == BTN_DOWN || h.btn == BTN_LEFT || h.btn == BTN_RIGHT) {
            ui_rrect_outline(x, y + 2, 27, 27, 7, 2.0f, 0xFFC4CDD1);
            float cx = (float)x + 13.5f, cy = (float)y + 15.5f;
            float dx = h.btn == BTN_LEFT ? -1.0f : h.btn == BTN_RIGHT ? 1.0f : 0.0f, dy = h.btn == BTN_UP ? -1.0f : h.btn == BTN_DOWN ? 1.0f : 0.0f;
            float tri[6] = {cx + dx * 7 , cy + dy * 7, cx - dx * 4 + dy * 6, cy - dy * 4 + dx * 6, cx - dx * 4 - dy * 6, cy - dy * 4 - dx * 6};
            ui_poly(tri, 3, 0xFFC4CDD1);
            x += 27 + 10;
        } else {
            const char* cap = h.btn == BTN_L2 ? "L2" : h.btn == BTN_R2 ? "R2" : h.btn == BTN_L1 ? "L1" : h.btn == BTN_R1 ? "R1" : h.btn == BTN_OPTIONS ? "OPTIONS" : "";
            int w = ui_text_width(cap, 17, F_EDGE_M, 2) + 18;
            ui_rrect_outline(x, y + 3, w, 25, 7, 2.0f, 0xFFC4CDD1);
            ui_text(x + 9, y + 6, cap, 17, 0xFFC4CDD1, F_EDGE_M, 0, 2);
            x += w + 10;
        }
        ui_text(x, y + 1, h.text, 24, 0xFFD5DCDF, F_BODY);
        x += ui_text_width(h.text, 24, F_BODY) + 46;
    }
}

void draw_toast()
{
    if (g_app.toast.empty() || ui_time() > g_app.toast_until) return;
    int w = ui_text_width(g_app.toast, 32, F_HAND) + 90;
    int cx = TABLE_X + TABLE_W / 2, cy = TABLE_Y + TABLE_H - 40;
    ui_shadow(cx - w / 2, cy - 28, w, 56, 6, 12, 5, 70);
    ui_tape((float)cx, (float)cy, (float)w, 56, -1.2f, C_TAPE, 41u);
    ui_text_center(cx, cy - 22, g_app.toast, 32, C_INK, F_HAND);
}

// ---------------------------------------------------------------- report

std::string save_report()
{
    std::string t = strf("LOUPE %s - report %s\n", APP_VERSION, timestamp_now().c_str());
    t += strf("Console firmware %s\n", fw_text(platform_firmware()).c_str());
    t += strf("%d titles listed, %d loose packages\n\n", (int)g_app.lib.titles.size(), (int)g_app.loose.size());
    auto section = [&](const char* head, const std::function<bool(const Title&)>& pick, const std::function<std::string(const Title&)>& detail) {
        std::string body;
        int n = 0;
        for (const Title& tt : g_app.lib.titles) {
            if (!g_app.is_shown(tt) || !pick(tt)) continue;
            n++;
            body += strf("%s (%s)  %s\n", tt.name.c_str(), tt.id.c_str(), tt.app_ver.c_str());
            body += detail(tt);
        }
        if (n) t += strf("== %s: %d ==\n", head, n) + body + "\n";
    };
    auto problems = [](const Title& tt) {
        std::string s;
        for (const Part& p : tt.parts) {
            if (!p.missing.empty()) s += "   " + p.label + ": MISSING - " + p.missing + "\n";
            else if (p.eff == V_FLAW || p.eff == V_UNSURE) {
                s += strf("   %s: %s - %s\n", p.label.c_str(), verdict_word(p.eff, p.proof.depth != D_PROOF), p.proof.headline.c_str());
                if (!p.proof.advice.empty()) s += "      " + p.proof.advice + "\n";
                if (!p.note.empty()) s += "      " + p.note + "\n";
                s += "      " + p.path + "\n";
            }
        }
        for (const Check& c : tt.inventory) s += strf("   %s: %s - %s\n", c.name.c_str(), verdict_word(c.v, true), c.detail.c_str());
        return s;
    };
    section("FLAWED", [](const Title& tt) { return tt.verdict() == V_FLAW; }, problems);
    section("UNSURE", [](const Title& tt) { return tt.verdict() == V_UNSURE; }, problems);
    section("UPDATES AVAILABLE", [](const Title& tt) { return tt.edition_state() == Edition::BEHIND; }, [](const Title& tt) {
        std::string s = strf("   latest %s", tt.ed.latest.c_str());
        if (tt.ed.size) s += ", " + human_size(tt.ed.size);
        if (tt.ed.sys_ver) s += ", needs firmware " + fw_text(tt.ed.sys_ver);
        return s + "\n";
    });
    section("CHECKED AND SOUND", [](const Title& tt) { return tt.verdict() == V_SOUND; }, [](const Title& tt) { return strf("   %s\n", tt.full() ? "full proof" : "quick look"); });
    section("NOT CHECKED", [](const Title& tt) { return !tt.looked(); }, [](const Title&) { return std::string(); });
    if (!g_app.loose.empty()) {
        t += "== LOOSE PACKAGES ==\n";
        for (const Loose& l : g_app.loose)
            t += strf("%s  %s  %s\n   %s\n", verdict_word(l.verdict(), l.proof.depth != D_PROOF), l.name.c_str(), l.have_proof ? l.proof.headline.c_str() : "not checked", l.path.c_str());
    }
    std::string where;
    std::string dir = platform_data_dir();
    local_mkdirs(dir);
    if (write_text_file(path_join(dir, "report.txt"), t)) where = path_join(dir, "report.txt");
    for (const std::string& u : platform_usb_roots(true)) {
        std::string d = path_join(u, "Loupe");
        local_mkdirs(d);
        std::string f = path_join(d, "loupe-report-" + timestamp_now() + ".txt");
        if (write_text_file(f, t)) { where = f; break; }
    }
    g_app.report_path = where;
    return where;
}

// ---------------------------------------------------------------- dialogs

static void dim_screen() { ui_fill(0, 0, SCREEN_W, SCREEN_H, 0xB0050607); }

bool confirm_dialog(const std::string& title, const std::string& body, const std::string& yes, const std::string& no, const std::function<void()>& backdrop)
{
    for (;;) {
        uint32_t b = ui_buttons();
        app_pump();
        if (b & BTN_ACCEPT) return true;
        if (b & BTN_BACK) return false;
        ui_begin_frame();
        backdrop();
        dim_screen();
        int w = 860, h = 330, x = (SCREEN_W - w) / 2, y = (SCREEN_H - h) / 2 - 20;
        ui_card(x, y, w, h, 0, C_PAPER, 77u, 140);
        ui_text(x + 48, y + 36, title, 40, C_FORM_BLUE, F_EDGE_B, 0, 3);
        ui_line((float)x + 48, (float)y + 88, (float)x + w - 48, (float)y + 88, 2.0f, 0x80314F8A);
        ui_paragraph(x + 48, y + 106, w - 96, body, 25, C_INK, F_BODY, 34, 4);
        int ky = y + h - 66;
        ui_button_icon(x + 48, ky, 30, platform_cross_confirms() ? BTN_CROSS : BTN_CIRCLE, C_INK);
        ui_text(x + 90, ky, yes, 26, C_INK, F_BODY_B);
        int bx = x + w / 2 + 40;
        ui_button_icon(bx, ky, 30, platform_cross_confirms() ? BTN_CIRCLE : BTN_CROSS, C_INK);
        ui_text(bx + 42, ky, no, 26, C_INK, F_BODY);
        ui_end_frame();
    }
}

int menu_dialog(const std::string& title, const std::vector<std::string>& items, const std::function<void()>& backdrop)
{
    int sel = 0;
    for (;;) {
        uint32_t b = ui_buttons();
        app_pump();
        if (b & BTN_UP) sel = (sel + (int)items.size() - 1) % (int)items.size();
        if (b & BTN_DOWN) sel = (sel + 1) % (int)items.size();
        if (b & BTN_ACCEPT) return sel;
        if (b & (BTN_BACK | BTN_OPTIONS)) return -1;
        ui_begin_frame();
        backdrop();
        dim_screen();
        int rows = (int)items.size();
        int w = 760, h = 150 + rows * 64, x = (SCREEN_W - w) / 2, y = (SCREEN_H - h) / 2 - 20;
        ui_card(x, y, w, h, 0, C_PAPER, 91u, 140);
        ui_text(x + 48, y + 30, title, 38, C_FORM_BLUE, F_EDGE_B, 0, 3);
        ui_line((float)x + 48, (float)y + 80, (float)x + w - 48, (float)y + 80, 2.0f, 0x80314F8A);
        for (int i = 0; i < rows; i++) {
            int ry = y + 100 + i * 64;
            if (i == sel) ui_marker_line((float)x + 40, (float)ry + 24, (float)x + w - 40, (float)ry + 24, 40.0f, 0xB0F3CF35, 300u + (uint32_t)i);
            ui_text(x + 64, ry + 6, items[(size_t)i], 29, C_INK, i == sel ? F_BODY_B : F_BODY);
        }
        ui_end_frame();
    }
}

// ---------------------------------------------------------------- names

std::string upper(const std::string& s)
{
    std::string r = s;
    for (auto& c : r) if (c >= 'a' && c <= 'z') c = (char)(c - 32);
    return r;
}

std::string shown_name(const Title& t, int face)
{
    std::string s = trim(ui_printable(t.name, face));
    return s.empty() ? t.id : s;
}

std::string shown_name(const Loose& l, int face)
{
    std::string s = trim(ui_printable(l.proof.pkg.title.empty() ? l.name : l.proof.pkg.title, face));
    if (s.empty()) s = trim(ui_printable(l.name, face));
    return s.empty() ? std::string("package") : s;
}
