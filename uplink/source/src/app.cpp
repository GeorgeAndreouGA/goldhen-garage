// Uplink - send captures, saves and files from a PS4 to Google Drive, Dropbox, OneDrive or MEGA, and bring files back.
//
// The look is a piece of airmail: cream paper, an airmail border, black-brown ink, and one red stamp colour.
// Everything on screen is drawn from ui.h shapes and art.h pictograms; there are no image files.
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <math.h>
#include <pthread.h>
#include <sys/time.h>
#include <functional>
#include <algorithm>
#include <map>
#include <memory>

#include "common.h"
#include "platform.h"
#include "ui.h"
#include "art.h"
#include "music.h"
#include "mega.h"
#include "net.h"
#include "dns.h"
#include "store.h"
#include "cloud.h"
#include "upload.h"
#include "download.h"
#include "zipw.h"
#include "savepack.h"
#include "sources.h"
#include "screens.h"
#include "../third_party/qrcodegen.hpp"

static NetInfo g_net;

// Button hints are written "x:select|o:back|t:start". x o s t draw the controller symbols.
static const char* H_SELECT = "x:select|o:back";

static std::string upper(std::string s)
{
    for (auto& c : s) if (c >= 'a' && c <= 'z') c = (char)(c - 32);
    return s;
}

static std::string cap(std::string s)
{
    if (!s.empty() && s[0] >= 'a' && s[0] <= 'z') s[0] = (char)(s[0] - 32);
    return s;
}

static int64_t now_ms()
{
    struct timeval tv;
    gettimeofday(&tv, nullptr);
    return (int64_t)tv.tv_sec * 1000 + tv.tv_usec / 1000;
}

// ---------------------------------------------------------------- chrome

static void rule2(int x, int y, int w)
{
    ui_fill(x, y, w, 3, 0xE61F1D1Au);
    ui_fill(x, y + 7, w, 1, 0xB41F1D1Au);
}

static void draw_hints(const std::string& hints)
{
    int x = MX;
    size_t p = 0;
    while (p < hints.size()) {
        size_t e = hints.find('|', p);
        if (e == std::string::npos) e = hints.size();
        std::string seg = hints.substr(p, e - p);
        p = e + 1;
        uint32_t btn = 0;
        if (seg.size() > 2 && seg[1] == ':') {
            switch (seg[0]) {
            case 'x': btn = BTN_CROSS; break;
            case 'o': btn = BTN_CIRCLE; break;
            case 's': btn = BTN_SQUARE; break;
            case 't': btn = BTN_TRIANGLE; break;
            }
            if (btn) seg = seg.substr(2);
        }
        if (btn) { ui_button_icon(x, FOOT_Y + 24, 34, btn, C_INK); x += 44; }
        x += ui_text(x, FOOT_Y + 31, upper(seg), 20, C_INK2, F_LABEL, 0, 2) + 56;
    }
}

static const char* MONTHS[12] = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};

// The round postmark in the corner doubles as the connection light: wavy cancel lines and "ONLINE" when connected,
// a red "OFFLINE" ring when not.
static void draw_postmark()
{
    std::string t = timestamp_now();   // 2026-11-27_221500
    int mon = t.size() >= 7 ? atoi(t.substr(5, 2).c_str()) : 1, day = t.size() >= 10 ? atoi(t.substr(8, 2).c_str()) : 1;
    if (mon < 1 || mon > 12) mon = 1;
    std::string date = strf("%d %s", day, MONTHS[mon - 1]);
    if (g_net.ok) ui_postmark(RX - 74, 118, 60, "ONLINE", date, "PS4", 0xE05B544Au, -11, 215);
    else ui_postmark(RX - 74, 118, 60, "OFFLINE", date, "PS4", 0xE0C8402Fu, -11, 0);
}

// Letterhead (plane + name), title, double rule, footer rule and button hints. `home` makes the name the title.
void draw_chrome(const std::string& title, const std::string& hints, bool home, const std::string& footnote)
{
    if (home) {
        art_plane(MX + 46, 150, 84, -14, C_INK, C_RED);
        ui_text(MX + 112, 92, "Uplink", 96, C_INK, F_SERIF_BOLD);
        ui_text(MX + 112 + ui_text_width("Uplink", 96, F_SERIF_BOLD) + 34, 140, "send your captures, saves and files to the cloud", 30, C_INK2, F_SERIF_IT);
    } else {
        art_plane(MX + 15, 72, 30, -14, C_INK, C_RED);
        ui_text(MX + 42, 54, "Uplink", 32, C_INK, F_SERIF_BOLD);
        ui_text(MX + 42 + ui_text_width("Uplink", 32, F_SERIF_BOLD) + 14, 64, "v" APP_VERSION, 18, C_INK3, F_LABEL, 0, 2);
        if (!title.empty()) ui_text(MX - 2, 110, cap(title), 84, C_INK, F_SERIF_BOLD);
    }
    draw_postmark();
    rule2(MX, RULE_Y, CONTENT_W);
    ui_fill(MX, FOOT_Y, CONTENT_W, 1, 0x8C1F1D1Au);
    draw_hints(hints);
    if (!footnote.empty()) ui_text_right(RX, FOOT_Y + 28, footnote, 26, C_INK2, F_SERIF_IT);
}

// ---------------------------------------------------------------- widgets

// Colours that read well on the ink-black selected row.
static uint32_t on_ink(uint32_t c)
{
    if (c == C_GREEN) return 0xFF8FD3A6u;
    if (c == C_OCHRE) return 0xFFF0B46Au;
    if (c == C_RED || c == C_DEEPRED) return 0xFFFF8F7Cu;
    if (c == C_INK || c == C_INK2 || c == C_INK3 || c == 0) return C_SLIP;
    return c;
}

void draw_list(const std::vector<Item>& items, int sel, int& scroll, int x, int y, int w, int h, int rowh)
{
    int rows = h / rowh;
    if (sel >= 0) {
        if (sel < scroll) scroll = sel;
        if (sel >= scroll + rows) scroll = sel - rows + 1;
    }
    if (scroll < 0) scroll = 0;
    for (int i = 0; i < rows && scroll + i < (int)items.size(); i++) {
        int idx = scroll + i;
        const Item& it = items[idx];
        int ry = y + i * rowh;
        bool s = idx == sel;
        bool next_sel = idx + 1 == sel;
        if (s) {
            ui_shadow(x + 4, ry + 3, w - 8, rowh - 6, 14, 22, 6, 62);
            ui_slip(x, ry + 3, w, rowh - 6, 14, 9, ry + rowh / 2, -1, C_INK);
        } else if (!next_sel && i + 1 < rows && idx + 1 < (int)items.size()) {
            ui_dotted(x + 8, ry + rowh - 1, x + w - 8, ry + rowh - 1, 1.2f, 8.0f, 0xFFB5A98Cu);
        }
        uint32_t ink = s ? C_SLIP : C_INK;
        int tx = x + 36;
        if (it.checkable) {
            int bs = 38;
            art_checkbox(tx, ry + (rowh - bs) / 2, bs, it.checked, s ? C_SLIP : C_INK2);
            tx += bs + 28;
        }
        if (!it.monogram.empty()) {
            art_monogram(tx + 28, ry + rowh * 0.5f, 28, it.monogram, s ? on_ink(it.monogram_color) : it.monogram_color, false, 0);
            tx += 56 + 26;
        } else if (it.icon != IC_NONE) {
            art_icon(it.icon, tx + 22, ry + rowh * 0.5f, 44, s ? C_SLIP : C_INK2);
            tx += 44 + 26;
        }
        int rw = 0;
        if (!it.right.empty()) rw = ui_text_width(it.right, it.right_mono ? 24 : 27, it.right_mono ? F_MONO : F_SERIF_IT) + 44;
        int maxw = w - (tx - x) - rw - 36;
        int psize = it.mono_text ? 29 : 36;
        int pface = it.mono_text ? (s ? F_MONO_BOLD : F_MONO) : (s ? F_SERIF_BOLD : F_SERIF);
        if (it.sub.empty()) {
            int th = ui_text_height(psize, pface);
            ui_text(tx, ry + (rowh - th) / 2 + 1, it.text, psize, ink, pface, maxw);
        } else {
            ui_text(tx, ry + 9, it.text, psize, ink, pface, maxw);
            ui_text(tx, ry + 9 + ui_text_height(psize, pface) - 1, it.sub, 23, s ? 0xFFD3C8AEu : C_INK2, F_SERIF_IT, maxw);
        }
        if (!it.right.empty()) {
            uint32_t rc = it.right_color ? it.right_color : (s ? 0xFFD3C8AEu : C_INK2);
            if (s) rc = on_ink(it.right_color ? it.right_color : C_INK2);
            int rsize = it.right_mono ? 24 : 27;
            int rface = it.right_mono ? F_MONO : F_SERIF_IT;
            int th = ui_text_height(rsize, rface);
            ui_text_right(x + w - 36, ry + (rowh - th) / 2 + 1, it.right, rsize, rc, rface);
        }
    }
    if ((int)items.size() > rows) {   // a slim scroll bar in the margin
        int bx = x + w + 24, bh = rows * rowh - 8;
        ui_fill(bx, y + 4, 3, bh, 0xFFCFC3A8u);
        int th = std::max(36, bh * rows / (int)items.size());
        int ty = y + 4 + (bh - th) * scroll / std::max(1, (int)items.size() - rows);
        ui_rrect(bx - 1, ty, 5, th, 2, C_INK2);
    }
}

// Generic menu. Returns the chosen index, -1 for back, -2 when `extra` handled a button.
int menu(const std::string& title, const std::string& heading, const std::vector<Item>& items, int start, const std::string& hints,
         std::function<bool(uint32_t, int)> extra, int* scroll_io)
{
    int sel = std::max(0, std::min(start, (int)items.size() - 1)), own_scroll = 0;
    int& scroll = scroll_io ? *scroll_io : own_scroll;   // for lists that are shown again after every pick
    std::string h = hints.empty() ? H_SELECT : hints;
    for (;;) {
        ui_begin_frame();
        draw_chrome(title, h);
        int y = BODY_Y;
        if (!heading.empty()) { ui_text(MX, y, heading, 28, C_INK2, F_SERIF_IT, CONTENT_W); y += 56; }
        if (items.empty()) ui_text(MX, y + 20, "Nothing here.", 34, C_INK2, F_SERIF_IT);
        draw_list(items, sel, scroll, MX, y, CONTENT_W, FOOT_Y - y - 24);
        ui_end_frame();
        uint32_t b = ui_buttons();
        if (b & BTN_UP && !items.empty()) sel = (sel + (int)items.size() - 1) % (int)items.size();
        if (b & BTN_DOWN && !items.empty()) sel = (sel + 1) % (int)items.size();
        if (b & BTN_L1) sel = std::max(0, sel - 6);
        if (b & BTN_R1) sel = std::min((int)items.size() - 1, sel + 6);
        if (extra && (b & ~(BTN_UP | BTN_DOWN | BTN_L1 | BTN_R1)) && extra(b, sel)) return -2;
        if (b & BTN_CROSS && !items.empty()) return sel;
        if (b & BTN_CIRCLE) return -1;
    }
}

static std::vector<std::string> wrap(const std::string& text, int size, int w, int face = F_SERIF)
{
    std::vector<std::string> out;
    size_t p = 0;
    while (p <= text.size()) {
        size_t nl = text.find('\n', p);
        std::string para = text.substr(p, nl == std::string::npos ? std::string::npos : nl - p);
        std::string line;
        size_t i = 0;
        while (i <= para.size()) {
            size_t sp = para.find(' ', i);
            std::string word = para.substr(i, sp == std::string::npos ? std::string::npos : sp - i);
            std::string test = line.empty() ? word : line + " " + word;
            if (!line.empty() && ui_text_width(test, size, face) > w) { out.push_back(line); line = word; }
            else line = test;
            // a single word wider than the card (a long file name, a web address) is cut into pieces that fit
            while (ui_text_width(line, size, face) > w) {
                size_t fit = 0;
                for (size_t k = 1; k <= line.size(); k++) {
                    if (k < line.size() && ((unsigned char)line[k] & 0xC0) == 0x80) continue;   // whole characters only
                    if (ui_text_width(line.substr(0, k), size, face) > w) break;
                    fit = k;
                }
                if (fit == 0 || fit >= line.size()) break;
                out.push_back(line.substr(0, fit));
                line.erase(0, fit);
            }
            if (sp == std::string::npos) break;
            i = sp + 1;
        }
        out.push_back(line);
        if (nl == std::string::npos) break;
        p = nl + 1;
    }
    return out;
}

// Body text of a notice. Lines starting "# " are sub-headings, "- " bullets, "! " warnings.
enum { RL_BODY, RL_HEAD, RL_BULLET, RL_CONT, RL_WARN, RL_GAP };
struct RLine { std::string text; int kind; };

static std::vector<RLine> rich_lines(const std::string& body, int size, int w)
{
    std::vector<RLine> out;
    size_t p = 0;
    while (p <= body.size()) {
        size_t nl = body.find('\n', p);
        std::string para = body.substr(p, nl == std::string::npos ? std::string::npos : nl - p);
        p = nl == std::string::npos ? body.size() + 1 : nl + 1;
        if (para.empty()) { if (!out.empty() && out.back().kind != RL_GAP) out.push_back({"", RL_GAP}); continue; }
        int kind = RL_BODY, indent = 0;
        if (para.compare(0, 2, "# ") == 0) { kind = RL_HEAD; para = para.substr(2); }
        else if (para.compare(0, 2, "- ") == 0) { kind = RL_BULLET; indent = 34; para = para.substr(2); }
        else if (para.compare(0, 2, "! ") == 0) { kind = RL_WARN; indent = 34; para = para.substr(2); }
        auto ls = wrap(para, kind == RL_HEAD ? size + 6 : size, w - indent, kind == RL_HEAD ? F_SERIF_BOLD : F_SERIF);
        for (size_t i = 0; i < ls.size(); i++) out.push_back({ls[i], i == 0 ? kind : (kind == RL_BULLET ? RL_CONT : kind == RL_WARN ? RL_CONT + 100 : kind)});
    }
    while (!out.empty() && out.back().kind == RL_GAP) out.pop_back();
    return out;
}

static int rl_pitch(const RLine& l, int size)
{
    switch (l.kind) {
    case RL_HEAD: return size + 26;
    case RL_GAP: return size / 2 + 4;
    default: return size + 12;
    }
}

// A notice laid on the page like a card, with a rubber stamp that says what kind of notice it is. The first line of
// `text` is the headline, the rest is body text. With yesno, returns true for X and false for O.
bool message(const std::string& title, const std::string& text, bool yesno, uint32_t color, const char* triangle)
{
    std::string head = text, body;
    size_t nl = text.find('\n');
    if (nl != std::string::npos) { head = text.substr(0, nl); body = text.substr(nl + 1); while (!body.empty() && body[0] == '\n') body.erase(0, 1); }
    const int TX = MX + 300, TW = CONTENT_W - 300 - 70, BODY = 30;
    head = cap(head);   // error texts from the services start in lower case
    std::vector<std::string> hl = wrap(head, 46, TW, F_SERIF_BOLD);
    if (hl.size() > 4) {   // too long for a headline: a short one, and the whole text underneath where it can scroll
        body = body.empty() ? head : head + "\n\n" + body;
        head = cap(title);
        hl = wrap(head, 46, TW, F_SERIF_BOLD);
    }
    std::vector<RLine> lines = rich_lines(body, BODY, TW);
    int glyph = color == C_GREEN ? SG_TICK : (color == C_RED || color == C_DEEPRED) ? SG_CROSS : color == C_OCHRE ? SG_BANG : SG_QUESTION;
    uint32_t stamp_color = color == C_INK ? C_BLUE : color;
    const int card_y = BODY_Y + 8, max_h = FOOT_Y - 30 - card_y;
    const int head_h = (int)hl.size() * 58;
    const int avail = max_h - 90 - head_h - 30;   // room for body lines
    int top = 0;
    for (;;) {
        // how many lines fit from `top`
        int used = 0, shown = 0;
        for (size_t i = top; i < lines.size(); i++) {
            int ph = rl_pitch(lines[i], BODY);
            if (used + ph > avail) break;
            used += ph;
            shown++;
        }
        int total_h = 90 + head_h + (lines.empty() ? 0 : 30 + used);
        int card_h = std::max(290, std::min(max_h, total_h + 40));
        ui_begin_frame();
        std::string keys = triangle ? "t:" + std::string(triangle) + "|o:no" : yesno ? "x:yes|o:no" : "x:ok";
        draw_chrome(title, keys, false, (top + shown < (int)lines.size()) ? "more below, press down" : "");
        ui_shadow(MX, card_y, CONTENT_W, card_h, 22, 40, 12, 64);
        ui_slip(MX, card_y, CONTENT_W, card_h, 22, 0, -1, -1, C_SLIP);
        ui_stamp_glyph(MX + 150, card_y + 142, 84, glyph, stamp_color, -9);
        int y = card_y + 52;
        if (lines.empty()) y = card_y + 142 - head_h / 2 + 2;   // a lone headline sits level with the stamp
        for (auto& l : hl) { ui_text(TX, y, l, 46, C_INK, F_SERIF_BOLD); y += 58; }
        y += 26;
        for (int i = 0; i < shown; i++) {
            const RLine& l = lines[top + i];
            int kind = l.kind >= 100 ? l.kind - 100 : l.kind;
            switch (l.kind) {
            case RL_HEAD:
                if (top + i > 0) y += 12;
                ui_text(TX, y, l.text, BODY + 6, C_INK, F_SERIF_BOLD);
                break;
            case RL_BULLET:
                ui_circle(TX + 8, y + BODY * 0.62f, 4.5f, C_RED);
                ui_text(TX + 34, y, l.text, BODY, C_INK2);
                break;
            case RL_WARN:
                ui_circle(TX + 8, y + BODY * 0.62f, 4.5f, C_OCHRE);
                ui_text(TX + 34, y, l.text, BODY, C_OCHRE);
                break;
            case RL_CONT: ui_text(TX + 34, y, l.text, BODY, C_INK2); break;
            case RL_CONT + 100: ui_text(TX + 34, y, l.text, BODY, C_OCHRE); break;
            case RL_GAP: break;
            default: ui_text(TX, y, l.text, BODY, C_INK2); break;
            }
            (void)kind;
            y += rl_pitch(l, BODY);
        }
        ui_end_frame();
        uint32_t b = ui_buttons();
        if (b & BTN_DOWN && top + shown < (int)lines.size()) top++;
        if (b & BTN_UP && top > 0) top--;
        if (b & BTN_R1) top = std::min(top + 6, std::max(0, (int)lines.size() - 1));
        if (b & BTN_L1) top = std::max(0, top - 6);
        if (b & (triangle ? BTN_TRIANGLE : BTN_CROSS)) return true;
        if (b & BTN_CIRCLE) return false;
    }
}

static std::string human_dur(double s)
{
    int t = (int)(s + 0.5);
    if (t < 0) t = 0;
    if (t >= 3600) return strf("%dh %02dm", t / 3600, (t % 3600) / 60);
    if (t >= 60) return strf("%dm %02ds", t / 60, t % 60);
    return strf("%ds", t);
}

// ---------------------------------------------------------------- background tasks

struct Task {
    std::function<void(UploadControl&)> fn;
    pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
    std::string note;
    volatile bool cancel = false;
    volatile bool done = false;
};

// A paper plane that keeps flying a dotted arc from `x0` to `x1` while something happens.
static void draw_flying(int x0, int x1, int y, float lift, float t)
{
    art_dotted_arc((float)x0, (float)y, (float)x1, (float)y, lift, 0, 1, 2.6f, 15, 0xFFB5A98Cu);
    art_dotted_arc((float)x0, (float)y, (float)x1, (float)y, lift, 0, t, 3.0f, 15, C_INK2);
    float px, py, ang;
    art_arc_point((float)x0, (float)y, (float)x1, (float)y, lift, t, &px, &py, &ang);
    art_plane(px, py, 64, ang, C_INK, C_RED);
}

// Runs fn on a worker thread while the screen shows `text` and whatever status the work reports. O cancels.
// Returns false when the user cancelled.
bool run_task(const std::string& title, const std::string& text, std::function<void(UploadControl&)> fn)
{
    Task t;
    t.fn = fn;
    pthread_t th;
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 4 * 1024 * 1024);
    auto body = [](void* p) -> void* {
        Task* t = (Task*)p;
        UploadControl uc;
        uc.cancel = [t]() { return t->cancel; };
        uc.status = [t](const std::string& s) { pthread_mutex_lock(&t->lock); t->note = s; pthread_mutex_unlock(&t->lock); };
        t->fn(uc);
        t->done = true;
        return nullptr;
    };
    int prc = pthread_create(&th, &at, body, &t);
    pthread_attr_destroy(&at);
    if (prc != 0) {   // no thread to be had: do the work right here rather than wait for ever for something that never started
        logf("could not start a worker thread (%d), working on the screen thread", prc);
        body(&t);
        return true;
    }
    int64_t t0 = now_ms();
    while (!t.done) {
        pthread_mutex_lock(&t.lock);
        std::string note = t.note;
        pthread_mutex_unlock(&t.lock);
        ui_begin_frame();
        draw_chrome(title, t.cancel ? "stopping" : "o:cancel");
        ui_text(MX, BODY_Y + 36, text, 48, C_INK, F_SERIF_BOLD, CONTENT_W);
        if (!note.empty()) ui_text(MX, BODY_Y + 108, note, 30, C_INK2, F_SERIF_IT, CONTENT_W);
        float tt = fmodf(ui_time() * 0.42f, 1.0f);
        draw_flying(MX + 120, RX - 120, 700, 120, tt);
        ui_text_center(SCREEN_W / 2, 780, human_dur((now_ms() - t0) / 1000.0), 22, C_INK3, F_LABEL, 3);
        ui_end_frame();
        if (ui_buttons() & BTN_CIRCLE) t.cancel = true;
    }
    pthread_join(th, nullptr);
    return !t.cancel;
}

// ---------------------------------------------------------------- QR code

static void draw_qr(const std::string& text, int x, int y, int size)
{
    try {
        qrcodegen::QrCode q = qrcodegen::QrCode::encodeText(text.c_str(), qrcodegen::QrCode::Ecc::LOW);
        int n = q.getSize(), quiet = 3;
        int mod = size / (n + 2 * quiet);
        if (mod < 2) mod = 2;
        int total = (n + 2 * quiet) * mod;
        ui_fill(x, y, total, total, 0xFFFFFDF7u);
        for (int j = 0; j < n; j++)
            for (int i = 0; i < n; i++)
                if (q.getModule(i, j)) ui_fill(x + (i + quiet) * mod, y + (j + quiet) * mod, mod, mod, 0xFF16140Fu);
        ui_frame_rect(x, y, total, total, 0xFFCFC3A8u, 2);
    } catch (...) {
        ui_text(x, y, "(address too long for a code)", 24, C_OCHRE, F_SERIF_IT);
    }
}

static std::string short_url(const std::string& u)
{
    size_t q = u.find('?');
    std::string s = q == std::string::npos ? u : u.substr(0, q);
    if (s.compare(0, 8, "https://") == 0) s = s.substr(8);
    return s;
}

// A small caps label with a red step number in front, like the fields on a form.
static void step_label(int x, int y, const std::string& num, const std::string& label)
{
    int w = ui_text(x, y - 6, num, 34, C_RED, F_SERIF_BOLD);
    ui_text(x + w + 14, y, upper(label), 20, C_INK2, F_LABEL, 0, 3);
}

// ---------------------------------------------------------------- sign in

struct DeviceWait {
    Provider* p;
    DevicePrompt prompt;
    volatile bool done = false, ok = false, cancel = false;
    std::string err;
};

// The boarding pass the device sign-in is drawn on: QR code on the stub, code in boxes on the main part.
static const int PASS_Y = BODY_Y + 6, PASS_H = 650, STUB_W = 660;

static void draw_pass()
{
    ui_shadow(MX, PASS_Y, CONTENT_W, PASS_H, 24, 40, 12, 64);
    ui_slip(MX, PASS_Y, CONTENT_W, PASS_H, 24, 22, -1, MX + STUB_W, C_SLIP);
    ui_dotted((float)(MX + STUB_W), (float)(PASS_Y + 36), (float)(MX + STUB_W), (float)(PASS_Y + PASS_H - 36), 1.6f, 11, 0xFFB5A98Cu);
}

// The code, one character per box.
static void draw_code(int x, int y, const std::string& code, int max_w)
{
    int n = (int)code.size();
    int cw = std::min(104, max_w / std::max(1, n));
    int bw = cw - 10, bh = 136;
    for (int i = 0; i < n; i++) {
        char c = code[i];
        int cx = x + i * cw;
        if (c == '-' || c == ' ') { ui_line(cx + 14, y + bh / 2, cx + bw - 4, y + bh / 2, 5, C_INK3); continue; }
        ui_rrect(cx, y, bw, bh, 12, 0xFFEFE6D0u);
        ui_rrect_outline(cx, y, bw, bh, 12, 2.4f, C_INK2);
        int fs = std::min(96, bw * 10 / 12);
        ui_text_center(cx + bw / 2, y + (bh - ui_text_height(fs, F_MONO_BOLD)) / 2 + 2, std::string(1, c), fs, C_INK, F_MONO_BOLD);
    }
}

static bool sign_in_device(Provider* p)
{
    DevicePrompt dp;
    std::string err;
    bool began = false;
    if (!run_task("sign in", "Asking " + p->title() + " for a code...", [&](UploadControl&) { began = p->begin_device(dp, err); })) return false;
    if (!began) { message("Sign in", err.empty() ? "Could not get a code." : err, false, C_RED); return false; }

    DeviceWait w;
    w.p = p;
    w.prompt = dp;
    pthread_t th;
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 2 * 1024 * 1024);
    int prc = pthread_create(&th, &at, [](void* a) -> void* {
        DeviceWait* w = (DeviceWait*)a;
        int interval = w->prompt.interval_s < 1 ? 5 : w->prompt.interval_s;
        int64_t deadline = now_ms() + (int64_t)w->prompt.expires_s * 1000;
        while (!w->cancel && now_ms() < deadline) {
            for (int i = 0; i < interval * 4 && !w->cancel; i++) usleep(250000);
            if (w->cancel) break;
            std::string e;
            Provider::Poll r = w->p->poll_device(e);
            if (r == Provider::Poll::Done) { w->ok = true; break; }
            if (r == Provider::Poll::SlowDown) interval += 5;
            if (r == Provider::Poll::Failed) { w->err = e; break; }
        }
        if (!w->ok && w->err.empty() && !w->cancel) w->err = "The code expired. Start again.";
        w->done = true;
        return nullptr;
    }, &w);
    pthread_attr_destroy(&at);
    if (prc != 0) { message("Sign in", "Could not start waiting for the code\nClose Uplink, open it again and retry.", false, C_RED); return false; }
    int64_t t0 = now_ms();
    while (!w.done) {
        ui_begin_frame();
        draw_chrome("Sign in to " + p->title(), "o:cancel");
        draw_pass();
        // stub: the QR code
        int qx = MX + (STUB_W - 400) / 2;
        step_label(MX + 56, PASS_Y + 52, "1", "Open this on your phone");
        draw_qr(dp.url, qx, PASS_Y + 112, 400);
        ui_text_center(MX + STUB_W / 2, PASS_Y + 112 + 420, short_url(dp.url), 26, C_INK, F_MONO_BOLD);
        // main part: the code
        int x2 = MX + STUB_W + 64, w2 = RX - x2 - 56;
        step_label(x2, PASS_Y + 52, "2", "Type this code and approve");
        draw_code(x2, PASS_Y + 116, dp.code, w2);
        double left = dp.expires_s - (now_ms() - t0) / 1000.0;
        ui_text(x2, PASS_Y + 292, "Waiting for you to approve it", 36, C_INK, F_SERIF_BOLD, w2);
        ui_text(x2, PASS_Y + 342, strf("The code stays good for another %s.", human_dur(left).c_str()), 26, C_INK2, F_SERIF_IT, w2);
        draw_flying(x2 + 30, x2 + 430, PASS_Y + 470, 46, fmodf(ui_time() * 0.38f, 1.0f));
        std::vector<std::string> fine = wrap("This console never sees your password. You can take the access away any time in your " + p->title() + " account settings.", 24, w2, F_SERIF_IT);
        for (size_t i = 0; i < fine.size() && i < 2; i++) ui_text(x2, PASS_Y + 536 + (int)i * 32, fine[i], 24, C_INK3, F_SERIF_IT);
        ui_end_frame();
        if (ui_buttons() & BTN_CIRCLE) w.cancel = true;
    }
    pthread_join(th, nullptr);
    if (w.cancel) return false;
    if (!w.ok) { message("Sign in", w.err.empty() ? "Sign-in failed." : w.err, false, C_RED); return false; }
    return true;
}

static bool sign_in_paste(Provider* p)
{
    DevicePrompt dp;
    std::string err;
    bool began = false;
    if (!run_task("sign in", "Getting a sign-in address...", [&](UploadControl&) { began = p->begin_paste(dp, err); })) return false;
    if (!began) { message("Sign in", err, false, C_RED); return false; }
    for (;;) {
        ui_begin_frame();
        draw_chrome("Sign in to " + p->title(), "x:type the code|o:cancel");
        draw_pass();
        int qx = MX + (STUB_W - 400) / 2;
        step_label(MX + 56, PASS_Y + 52, "1", "Open this on your phone");
        draw_qr(dp.url, qx, PASS_Y + 112, 400);
        ui_text_center(MX + STUB_W / 2, PASS_Y + 112 + 420, short_url(dp.url), 26, C_INK, F_MONO_BOLD, 0);
        int x2 = MX + STUB_W + 64, w2 = RX - x2 - 56;
        step_label(x2, PASS_Y + 52, "2", "Then type the code the page shows");
        std::vector<std::string> l = wrap(p->title() + " has no approve-on-your-phone option for apps like this one, so the page you open ends on a code. Press X here and type that code with the on-screen keyboard.", 32, w2);
        for (size_t i = 0; i < l.size(); i++) ui_text(x2, PASS_Y + 128 + (int)i * 46, l[i], 32, C_INK);
        // a ready-made empty code box, to show what is wanted
        int by = PASS_Y + 128 + (int)l.size() * 46 + 40;
        ui_rrect(x2, by, 360, 84, 14, 0xFFEFE6D0u);
        ui_rrect_outline(x2, by, 360, 84, 14, 2.4f, C_INK2);
        ui_text(x2 + 28, by + 18, "code from the page", 28, C_INK3, F_SERIF_IT);
        ui_button_icon(x2 + 392, by + 20, 44, BTN_CROSS, C_RED);
        ui_text(x2 + 450, by + 22, "to type it", 30, C_INK2, F_SERIF_IT);
        ui_end_frame();
        uint32_t b = ui_buttons();
        if (b & BTN_CIRCLE) return false;
        if (b & BTN_CROSS) {
            std::string code;
            if (!ui_text_input(p->title() + " code", code)) continue;
            bool ok = false;
            if (!run_task("sign in", "Checking the code...", [&](UploadControl&) { ok = p->finish_paste(code, err); })) return false;
            if (ok) return true;
            if (!message("Sign in", err.empty() ? "That code did not work." : err + "\nTry the code again? The same page works for a few minutes.", true, C_RED)) return false;
        }
    }
}

// Overwrites a string's bytes when it goes out of scope (a typed password should not linger in freed memory).
struct Wipe {
    std::string& s;
    explicit Wipe(std::string& x) : s(x) {}
    ~Wipe() { volatile char* p = (volatile char*)&s[0]; for (size_t i = 0; i < s.size(); i++) p[i] = 0; }
};

static bool sign_in_password(Provider* p)
{
    std::string email = store_get(std::string(p->id()) + ".last_email"), password, err;
    Wipe wipe_password(password);
    if (!ui_text_input(p->title() + " e-mail", email)) return false;
    store_set(std::string(p->id()) + ".last_email", email);
    if (!ui_text_input(p->title() + " password", password, true)) return false;
    std::string mfa;
    for (;;) {   // until it works or the user backs out: every typed code is used
        MegaLogin r = MegaLogin::Error;
        err.clear();
        if (!run_task("sign in", "Signing in to " + p->title() + "...", [&](UploadControl& uc) { r = p->password_signin(email, password, mfa, uc, err); })) return false;
        if (r == MegaLogin::Ok) return true;
        if (r == MegaLogin::Need2FA) {
            if (!mfa.empty() && !message("Two-factor code", err + "\nTry another code?", true, C_OCHRE)) return false;
            mfa.clear();
            if (!ui_text_input("MEGA two-factor code (6 digits)", mfa, false, true)) return false;
            continue;
        }
        std::string shown = err.empty() ? "Sign-in failed." : err;
        if (shown.compare(0, 22, "Could not reach MEGA: ") == 0) {   // a short heading, the detail (which can be long) underneath
            shown = "Could not reach MEGA\n" + shown.substr(22) + "\n\nWhat Uplink tried is written to " + platform_data_dir() + "/log.txt";
        }
        message("Sign in", shown, false, C_RED);
        return false;
    }
}

static void sign_in(Provider* p)
{
    bool ok = false;
    switch (p->kind()) {
    case SignInKind::DeviceCode: ok = sign_in_device(p); break;
    case SignInKind::PasteCode: ok = sign_in_paste(p); break;
    case SignInKind::Password: ok = sign_in_password(p); break;
    }
    if (ok) {
        platform_notify("Uplink: signed in to " + p->title());
        message("Signed in", "Signed in to " + p->title() + "\nFiles you send will go to " + p->destination() + ". Sign out any time from Accounts.", false, C_GREEN);
    }
}

// A service that needs its maker's registration ID (see SETUP.md). The IDs can be typed in here instead of editing clients.json.
static void setup_provider(Provider* p)
{
    auto keys = p->setup_keys();
    if (keys.empty()) return;
    std::string need;
    for (size_t i = 0; i < keys.size(); i++) need += (i ? " and " : "") + keys[i].second;
    const std::string them = keys.size() > 1 ? "them" : "it";
    if (!message("Set up", p->title() + " needs a " + need + "\n" +
                 "Google, Dropbox and Microsoft only let an app sign people in once its maker has registered it with them, and this build has no registration for " +
                 p->title() + ". SETUP.md in the Uplink folder on GitHub has the steps, about five minutes. Once you have the " + need +
                 ", type " + them + " in here (or put " + them + " in /data/uplink/clients.json).\n\nType " + them + " in now?", true, C_OCHRE)) return;
    for (auto& k : keys) {
        std::string v = client_id(k.first);
        if (!ui_text_input(k.second, v)) return;
        // trim stray spaces that a keyboard paste can leave
        while (!v.empty() && (v.back() == ' ' || v.back() == '\n')) v.pop_back();
        while (!v.empty() && v.front() == ' ') v.erase(v.begin());
        if (v.empty()) { message(p->title(), "Nothing was typed, so nothing was saved.", false, C_OCHRE); return; }
        if (!client_set(k.first, v)) { message(p->title(), "Could not save to /data/uplink/clients.json.", false, C_RED); return; }
    }
    std::string again;
    if (p->configured(again)) message(p->title(), "Saved. Now pick " + p->title() + " again to sign in.", false, C_GREEN);
}

static std::string monogram_of(Provider* p)
{
    std::string id = p->id();
    if (id == "gdrive") return "GD";
    if (id == "dropbox") return "DB";
    if (id == "onedrive") return "OD";
    if (id == "mega") return "MG";
    return upper(p->title().substr(0, 2));
}

void accounts_screen()
{
    int sel = 0;
    for (;;) {
        std::vector<Item> items;
        for (Provider* p : cloud_providers()) {
            Item it;
            it.text = p->title();
            it.monogram = monogram_of(p);
            std::string why;
            if (!p->configured(why)) { it.sub = why; it.right = "needs set-up"; it.right_color = C_OCHRE; it.monogram_color = C_OCHRE; }
            else if (p->signed_in()) { it.sub = p->account() + "  to  " + p->destination(); it.right = "signed in"; it.right_color = C_GREEN; it.monogram_color = C_GREEN; }
            else { it.sub = "not signed in"; it.right = "sign in"; it.monogram_color = C_INK2; }
            items.push_back(it);
        }
        int c = menu("accounts", "Pick one to sign in or out. Nothing is uploaded until you choose files to send.", items, sel, "x:select|o:back");
        if (c < 0) return;
        sel = c;
        Provider* p = cloud_providers()[c];
        std::string why;
        if (!p->configured(why)) {
            setup_provider(p);
        } else if (p->signed_in()) {
            if (message(p->title(), "Sign out of " + p->title() + "?\n" + p->account() + "\nThis console forgets the account. Files already sent stay where they are.", true)) p->sign_out();
        } else {
            sign_in(p);
        }
    }
}

// ---------------------------------------------------------------- file browser

static std::string fmt_size(uint64_t b) { return human_size(b); }

// Shortens a path from the left ("...rest of the path") until it fits.
std::string clip_left(const std::string& s, int size, int face, int max_w)
{
    if (ui_text_width(s, size, face) <= max_w) return s;
    size_t i = 0;
    while (i < s.size()) {
        i++;
        while (i < s.size() && ((unsigned char)s[i] & 0xC0) == 0x80) i++;   // whole UTF-8 characters only
        std::string c = "..." + s.substr(i);
        if (ui_text_width(c, size, face) <= max_w) return c;
    }
    return "";
}

// Where the user is under one source, and what is ticked. Kept while a later question is answered, so that backing out of
// it lands on the same folder with the same ticks.
struct LocalBrowser {
    std::string cwd;
    int pos = 0, scroll = 0;
    std::map<std::string, SendItem> sel;
};

// Walks folders. Ticked files and folders (folders are sent as one ZIP) are collected in `sel`.
static bool browse(const std::string& root, const std::string& title, bool newest_first, LocalBrowser& br)
{
    if (br.cwd.empty()) br.cwd = root;
    std::string& cwd = br.cwd;
    int& pos = br.pos;
    int& scroll = br.scroll;
    std::map<std::string, SendItem>& sel = br.sel;
    std::vector<LocalEntry> ents;
    auto reload = [&]() {
        ents.clear();
        local_list(cwd, ents);
        ents.erase(std::remove_if(ents.begin(), ents.end(), [](const LocalEntry& e) { return !e.name.empty() && e.name[0] == '.'; }), ents.end());
        std::sort(ents.begin(), ents.end(), [&](const LocalEntry& a, const LocalEntry& b) {
            if (a.dir != b.dir) return a.dir;
            if (newest_first) return a.mtime != b.mtime ? a.mtime > b.mtime : a.name > b.name;
            return a.name < b.name;
        });
    };
    reload();
    pos = std::max(0, std::min(pos, (int)ents.size() - 1));
    auto tick = [&](const LocalEntry& e) {
        std::string full = path_join(cwd, e.name);
        if (sel.count(full)) { sel.erase(full); return; }
        SendItem it;
        it.path = full;
        it.dir = e.dir;
        it.name = e.name;
        it.size = e.dir ? 0 : e.size;
        sel[full] = it;
    };
    for (;;) {
        std::vector<Item> items;
        for (auto& e : ents) {
            Item it;
            std::string full = path_join(cwd, e.name);
            it.text = e.dir ? e.name + "/" : e.name;
            it.mono_text = true;
            it.icon = e.dir ? IC_FOLDER : IC_FILE;
            it.checkable = true;
            it.checked = sel.count(full) > 0;
            it.right = e.dir ? "folder" : fmt_size(e.size);
            it.right_mono = !e.dir;
            items.push_back(it);
        }
        std::string rel = cwd.size() > root.size() ? cwd.substr(root.size()) : "";
        if (!rel.empty() && rel[0] != '/') rel = "/" + rel;   // the root "/" already ends in the slash
        std::string where = clip_left(title + rel, 26, F_MONO, CONTENT_W - 360);
        std::string hints = sel.empty() ? "x:open|s:tick|o:back" : strf("x:open|s:tick|t:send %d|o:back", (int)sel.size());
        ui_begin_frame();
        bool any_dir = false;
        for (auto& kv : sel) if (kv.second.dir) any_dir = true;
        const bool folders_ok = cloud_provider("mega")->signed_in();
        draw_chrome("send", hints, false, any_dir ? (folders_ok ? "MEGA takes folders as they are; others get a zip" : "ticked folders are zipped first") : "");
        ui_text(MX, BODY_Y + 2, where, 26, C_INK2, F_MONO, CONTENT_W - 360);
        if (!sel.empty()) ui_stamp_text(RX - 150, BODY_Y + 22, strf("%d TICKED", (int)sel.size()), 36, F_LABEL, C_RED, -5);
        if (items.empty()) ui_text(MX, BODY_Y + 110, "Nothing in this folder.", 34, C_INK2, F_SERIF_IT);
        draw_list(items, pos, scroll, MX, BODY_Y + 56, CONTENT_W, FOOT_Y - BODY_Y - 56 - 20, 76);
        ui_end_frame();
        uint32_t b = ui_buttons();
        int n = (int)ents.size();
        if (b & BTN_UP && n) pos = (pos + n - 1) % n;
        if (b & BTN_DOWN && n) pos = (pos + 1) % n;
        if (b & BTN_L1) pos = std::max(0, pos - 8);
        if (b & BTN_R1) pos = std::min(n - 1, pos + 8);
        if (b & BTN_CROSS && n) {
            if (ents[pos].dir) { cwd = path_join(cwd, ents[pos].name); reload(); pos = scroll = 0; }
            else tick(ents[pos]);
        }
        if (b & BTN_SQUARE && n) tick(ents[pos]);
        if (b & BTN_OPTIONS) {   // tick every file in this folder
            bool all = true;
            for (auto& e : ents) if (!e.dir && !sel.count(path_join(cwd, e.name))) all = false;
            for (auto& e : ents) {
                if (e.dir) continue;
                std::string full = path_join(cwd, e.name);
                if (all) sel.erase(full); else if (!sel.count(full)) tick(e);
            }
        }
        if (b & BTN_TRIANGLE && !sel.empty()) return true;
        if (b & BTN_CIRCLE) {
            if (cwd == root || cwd.size() <= root.size()) return false;
            std::string old = path_basename(cwd);
            cwd = path_dirname(cwd);
            reload();
            pos = scroll = 0;
            for (size_t i = 0; i < ents.size(); i++) if (ents[i].name == old) { pos = (int)i; break; }
        }
    }
}

// ---------------------------------------------------------------- sending

// The progress screen for both directions. Sending flies from the console to the cloud, receiving the other way round.
// `start` launches the worker, `wait` joins it; `where` is the second line under the account name, `saved_in` (receiving only)
// is where the files went, for the notice at the end.
static void run_transfer(Provider* p, bool receiving, const std::string& where, const std::string& saved_in,
                         const std::function<void(UploadStatus*)>& start, void (*wait)())
{
    UploadStatus st;
    start(&st);
    while (!st.finished) {
        pthread_mutex_lock(&st.lock);
        std::string stage = st.stage, cur = st.current, note = st.note;
        int idx = st.index, total = st.total;
        uint64_t fd = st.file_done, fs = st.file_size, done = st.done, all = st.all;
        double speed = st.speed;
        size_t nerr = st.errors.size();
        pthread_mutex_unlock(&st.lock);
        double frac = all ? (double)done / (double)all : 0;
        if (stage == "zipping" && fs == 0) frac = 0;
        if (frac > 1) frac = 1;
        ui_begin_frame();
        draw_chrome(receiving ? "receiving" : "sending", st.cancel ? "stopping after this chunk" : "o:cancel", false, "keep the PS4 on and online");
        int y = BODY_Y - 14;
        // the big number, and where it is going
        std::string pct = strf("%d", (int)(frac * 100));
        int pw = ui_text(MX - 6, y, pct, 200, C_INK, F_SERIF_BOLD);
        ui_text(MX - 6 + pw + 8, y + 70, "%", 80, C_RED, F_SERIF_BOLD);
        ui_text(MX + 600, y + 26, receiving ? "RECEIVING FROM" : "SENDING TO", 20, C_INK3, F_LABEL, 0, 3);
        ui_text(MX + 600, y + 54, p->title(), 66, C_INK, F_SERIF_BOLD, CONTENT_W - 600);
        ui_text(MX + 600, y + 138, where, 28, C_INK2, F_SERIF_IT, CONTENT_W - 600);
        // flight path between the console and the cloud; the finished part is inked in, the rest is dotted
        const int fy = 612;
        const int fx0 = MX + 100, fx1 = RX - 100;
        if (receiving) {
            art_cloud(fx0 - 40, fy - 10, 96, C_INK2, C_PAPER);
            art_console(fx1 + 40, fy + 8, 100, C_INK2);
        } else {
            art_console(fx0 - 40, fy + 8, 100, C_INK2);
            art_cloud(fx1 + 40, fy - 10, 96, C_INK2, C_PAPER);
        }
        art_dotted_arc((float)fx0, (float)fy, (float)fx1, (float)fy, 84, 0, 1, 2.6f, 15, 0xFFB5A98Cu);
        float tp = (float)(0.03 + 0.94 * frac);
        art_dotted_arc((float)fx0, (float)fy, (float)fx1, (float)fy, 84, 0, tp, 3.4f, 15, C_RED);
        float px, py, ang;
        art_arc_point((float)fx0, (float)fy, (float)fx1, (float)fy, 84, tp, &px, &py, &ang);
        art_plane(px, py + 3 * sinf(ui_time() * 3.0f), 70, ang, C_INK, C_RED);
        // typewriter details
        y = 702;
        double eta = speed > 1 ? (double)(all - std::min(all, done)) / speed : 0;
        std::string rate = speed > 1 ? human_size((uint64_t)speed) + "/s" + (eta > 0 ? "   " + human_dur(eta) + " left" : "") : "-";
        std::string what = stage == "zipping" ? "zipping " + cur : cur;
        const char* labels[4] = {"DOING", "FILE", receiving ? "RECEIVED" : "SENT", "SPEED"};
        std::string vals[4] = {(stage == "uploading" || stage == "downloading" || stage == "comparing")
                                   ? (stage == "comparing" ? "checking if it is there" : stage) + " (" + strf("%d of %d", idx, total) + ")" : stage,
                               what,
                               human_size(done) + " of " + human_size(all),
                               rate};
        if (stage == "zipping") vals[2] = human_size(fd) + " zipped";
        for (int i = 0; i < 4; i++) {
            ui_text(MX, y + 5, labels[i], 19, C_INK3, F_LABEL, 0, 3);
            ui_text(MX + 190, y, vals[i], 27, C_INK, F_MONO, CONTENT_W - 190);
            y += 42;
        }
        if (!note.empty()) ui_text(MX, y + 14, note, 28, C_RED, F_SERIF_IT, CONTENT_W);
        if (nerr) ui_text(MX, y + 54, strf("%d problem%s so far, listed at the end", (int)nerr, nerr == 1 ? "" : "s"), 28, C_OCHRE, F_SERIF_IT);
        ui_end_frame();
        if (ui_buttons() & BTN_CIRCLE) st.cancel = true;
    }
    wait();
    std::string text = st.summary;
    if (receiving && st.ok_count > 0) text += "\nSaved in " + saved_in + ".";
    if (st.saves_ready > 0)
        text += strf("\n%d save%s ready in PS4/SAVEDATA on the stick. To put %s back: Apollo Save Tool > USB Saves > Bulk Save Management > "
                     "Copy all Saves to HDD (it replaces saves of the same name).",
                     st.saves_ready, st.saves_ready == 1 ? " is" : "s are", st.saves_ready == 1 ? "it" : "them");
    if (st.save_zips_kept > 0) text += "\nTo put a save back into its game, receive it to a USB drive: Uplink unpacks it there, ready for Apollo Save Tool.";
    if (!st.errors.empty()) text += "\n";
    const size_t kShown = 12;
    for (size_t i = 0; i < st.errors.size() && i < kShown; i++) text += "\n! " + st.errors[i];
    if (st.errors.size() > kShown)
        text += strf("\n! and %zu more, all written to ", st.errors.size() - kShown) + platform_data_dir() + "/log.txt";
    platform_notify("Uplink: " + st.summary);
    message(st.cancel ? "stopped" : (receiving ? "received" : "sent"), text, false, st.ok ? C_GREEN : (st.cancel || st.ok_count > 0) ? C_OCHRE : C_RED);
}

static void run_upload(Provider* p, const std::vector<SendItem>& items)
{
    run_transfer(p, false, p->destination(), "", [&](UploadStatus* st) { upload_start(p, items, st); }, upload_wait);
}

static Provider* choose_provider(const std::vector<Provider*>& signed_in, bool receiving = false)
{
    if (signed_in.size() == 1) return signed_in[0];
    std::vector<Item> items;
    for (Provider* p : signed_in) {
        Item it;
        it.text = p->title();
        it.monogram = monogram_of(p);
        it.sub = p->account() + (receiving ? "  from  " + p->receive_root() : "  to  " + p->destination());
        items.push_back(it);
    }
    int c = receiving ? menu("receive from", "Which account should the files come from?", items) : menu("send to", "Which account should get these files?", items);
    return c < 0 ? nullptr : signed_in[c];
}

// Asks which account (unless `to` is given) and whether to go ahead, then sends. False when the user backed out, so the
// list can be shown again. may_keep_folders: ticked folders may go up as folders where the service allows it (saves are
// always zipped).
static bool finish_send(std::vector<SendItem> items, Provider* to = nullptr, bool may_keep_folders = false)
{
    if (items.empty()) return false;
    std::vector<Provider*> in;
    for (Provider* p : cloud_providers()) if (p->signed_in()) in.push_back(p);
    if (in.empty()) { message("No account yet", "Sign in to Google Drive, Dropbox, OneDrive or MEGA first.\nOpen Accounts from the main menu.", false, C_OCHRE); return true; }
    Provider* p = to ? to : choose_provider(in);
    if (!p) return false;

    bool folders = false;
    for (auto& it : items) if (it.dir) folders = true;
    if (folders && may_keep_folders && p->keeps_folders()) {
        std::vector<Item> how(2);
        how[0].text = "As folders"; how[0].icon = IC_FOLDER;
        how[0].sub = "the files stay separate and in the same layout; unchanged ones already there are skipped";
        how[1].text = "As one zip each"; how[1].icon = IC_FILE;
        how[1].sub = "one file per folder, named after it";
        int c = menu("send", "How should the folders go?", how);
        if (c < 0) return false;
        if (c == 0) {
            std::vector<SendItem> flat;
            std::string problems;
            if (!run_task("send", "Looking through the folders...", [&](UploadControl& uc) {
                    for (auto& it : items) {
                        if (uc.cancelled()) return;
                        if (!it.dir) { flat.push_back(it); continue; }
                        std::vector<FolderFile> files;
                        std::string err;
                        if (!folder_files(it.path, it.name, files, err)) { problems += "\n! " + it.name + ": " + err; continue; }
                        for (auto& f : files) {
                            SendItem s;
                            s.path = f.path; s.name = f.name; s.folder = f.folder; s.size = f.size;
                            flat.push_back(s);
                        }
                    }
                })) return false;
            if (!problems.empty() && !message("send", "Some folders cannot be sent" + problems + "\n\nSend the rest?", true, C_OCHRE)) return false;
            if (flat.empty()) { message("send", "Nothing to send\nThe folders you ticked have no files in them.", false, C_OCHRE); return false; }
            items.swap(flat);
            folders = false;
        }
    }
    // sizes of folders (a big tree takes a while to add up, so the screen keeps moving meanwhile)
    uint64_t total = 0;
    bool measure = false;
    for (auto& it : items) if (it.dir && it.size == 0) measure = true;
    if (measure && !run_task("send", "Measuring the folders...", [&](UploadControl& uc) {
            for (auto& it : items) {
                if (uc.cancelled()) return;
                if (it.dir && it.size == 0) it.size = dir_size(it.path);
            }
        })) return false;
    for (auto& it : items) total += it.size;
    std::string q = strf("Send %d item%s (%s) to %s?", (int)items.size(), items.size() == 1 ? "" : "s", human_size(total).c_str(), p->title().c_str());
    std::string body = "They will land in " + p->destination() + ".";
    if (p->keeps_folders()) body += " A file that is already there, unchanged, is not sent again.";
    if (folders) body += "\nFolders are zipped on the console first, so they need that much free space for a moment.";
    if (!g_net.ok) body += "\n! The console says it is offline.";
    if (!message("send", q + "\n" + body, true)) return false;
    run_upload(p, items);
    return true;
}

static std::string stamp()
{
    std::string t = timestamp_now();   // 2026-11-27_221500
    return t.size() >= 15 ? t.substr(0, 10) : t;
}

// True when a send ran.
static bool send_saves(Provider* to)
{
    std::vector<PsUser> users = platform_users();
    if (users.empty()) { message("Save data", "No user folders found on this console.", false, C_OCHRE); return false; }
    PsUser u = users[0];
    if (users.size() > 1) {
        std::vector<Item> items;
        for (auto& us : users) { Item it; it.text = us.name; it.sub = us.hex; it.icon = IC_USER; items.push_back(it); }
        int c = menu("save data", "Whose saves?", items);
        if (c < 0) return false;
        u = users[c];
    }
    std::vector<SaveEntry> saves;
    if (!run_task("save data", "Looking through " + u.name + "'s saves...", [&](UploadControl&) { saves = saves_for_user(u); })) return false;
    if (saves.empty()) { message("Save data", "No saves found for " + u.name + ".", false, C_OCHRE); return false; }
    std::vector<bool> ticked(saves.size(), false);
    int sel = 0, scroll = 0;
    for (;;) {
        std::vector<Item> items;
        int n = 0;
        for (size_t i = 0; i < saves.size(); i++) {
            Item it;
            it.text = saves[i].name;
            it.sub = saves[i].title_id;
            it.right = human_size(saves[i].bytes);
            it.right_mono = true;
            it.checkable = true;
            it.checked = ticked[i];
            if (ticked[i]) n++;
            items.push_back(it);
        }
        int c = menu("save data", "Each save goes up as one zip. The files stay encrypted, so only this console and user can restore them.", items, sel,
                     n ? strf("x:tick|t:send %d|o:back", n) : "x:tick|o:back",
                     [&](uint32_t b, int s) { if (b & BTN_TRIANGLE && n) { sel = s; return true; } return false; }, &scroll);
        if (c == -1) return false;
        if (c >= 0) {
            sel = c;
            ticked[c] = !ticked[c];
            continue;
        }
        std::vector<SendItem> out;
        for (size_t i = 0; i < saves.size(); i++) {
            if (!ticked[i]) continue;
            SendItem it;
            it.path = saves[i].dir;
            it.dir = true;
            it.size = saves[i].bytes;
            it.name = safe_remote_name(saves[i].title_id + " " + saves[i].name + " save " + stamp());
            // inside the zip: the layout Apollo Save Tool reads from a stick, so unzipping at its root is enough
            it.save_root = "PS4/SAVEDATA/" + save_account_folder(u.hex) + "/" + saves[i].title_id;
            out.push_back(it);
        }
        if (finish_send(out, to)) return true;
    }
}

static int source_icon(const std::string& label)
{
    if (label == "Screenshots") return IC_CAMERA;
    if (label == "Video clips") return IC_FILM;
    if (label == "Save data") return IC_SAVE;
    if (label.compare(0, 3, "USB") == 0) return IC_USB;
    if (label == "Anywhere on the console") return IC_DISK;
    return IC_FOLDER;
}

// `to`: the account to send to, or null to ask. With one given, the screens close after a send.
static void send_flow(Provider* to = nullptr)
{
    bool any = false;
    for (Provider* p : cloud_providers()) if (p->signed_in()) any = true;
    if (!any) {
        if (message("No account yet", "Sign in to an account first\nGoogle Drive, Dropbox, OneDrive and MEGA all work. Open Accounts from the main menu.\n\nPress X to open Accounts now.", true, C_OCHRE)) accounts_screen();
        return;
    }
    int sel = 0;
    for (;;) {
        std::vector<Source> srcs = sources_list();
        std::vector<Item> items;
        for (auto& s : srcs) {
            if (s.label == "Console storage") continue;   // listed last
            Item it; it.text = s.label; it.sub = s.hint; it.icon = source_icon(s.label); items.push_back(it);
        }
        // saves sit between captures and drives
        size_t saves_at = 0;
        for (size_t i = 0; i < srcs.size(); i++) if (srcs[i].label == "Screenshots" || srcs[i].label == "Video clips") saves_at = i + 1;
        Item sv; sv.text = "Save data"; sv.sub = "your games' saves, zipped (encrypted, same console only)"; sv.icon = IC_SAVE;
        items.insert(items.begin() + std::min(saves_at, items.size()), sv);
        Item any_item; any_item.text = "Anywhere on the console"; any_item.sub = "browse /data, /user and the rest"; any_item.icon = IC_DISK; items.push_back(any_item);
        int c = menu("send", "What do you want to send?", items, sel);
        if (c < 0) return;
        sel = c;
        const std::string label = items[c].text;
        if (label == "Save data") { if (send_saves(to) && to) return; continue; }
        std::string root, title = label;
        bool newest = false;
        if (label == "Anywhere on the console") root = platform_path("/");
        else for (auto& s : srcs) if (s.label == label) { root = s.path; newest = s.newest_first; }
        LocalBrowser br;
        while (browse(root, title, newest, br)) {
            std::vector<SendItem> out;
            for (auto& kv : br.sel) out.push_back(kv.second);
            if (finish_send(out, to, true)) { if (to) return; break; }
        }
    }
}

void send_to(Provider* p) { send_flow(p); }

// ---------------------------------------------------------------- receiving

struct CloudFrame {
    std::string id, name;
    std::vector<CloudEntry> ents;
    int pos = 0, scroll = 0;
};

static std::string empty_cloud_text(Provider* p, bool at_root)
{
    if (!at_root) return "Nothing in this folder.";
    std::string id = p->id();
    if (id == "gdrive") return "Nothing here yet. Google Drive only lets Uplink see files it sent itself.";
    if (id == "mega") return "Your MEGA Cloud Drive is empty.";
    return "Nothing here yet. Uplink only sees its own app folder (Apps / Uplink).";
}

// Where the user is in one account's folders, and what is ticked. Kept between visits to the browser so that backing out of
// a later question (where to save, are you sure) lands on the same folder with the same ticks.
struct CloudBrowser {
    std::vector<CloudFrame> stack;
    std::map<std::string, CloudEntry> sel;
};

// Walks the folders of one account. Returns true, with what was ticked in `picked`, when the user chose to get it.
static bool cloud_browse(Provider* p, CloudBrowser& br, std::vector<CloudEntry>& picked)
{
    std::vector<CloudFrame>& stack = br.stack;
    std::map<std::string, CloudEntry>& sel = br.sel;
    if (stack.empty()) {
        stack.resize(1);
        stack[0].name = p->receive_root();
        std::string err;
        bool ok = false;
        if (!run_task("receive", "Connecting to " + p->title() + "...", [&](UploadControl& uc) {
                ok = p->browse_open(uc, err) && p->list("", stack[0].ents, uc, err);
            })) { stack.clear(); return false; }
        if (!ok) { stack.clear(); message("receive", "Could not open " + p->title() + "\n" + (err.empty() ? "no answer" : err), false, C_RED); return false; }
    }
    for (;;) {
        std::vector<Item> items;
        for (const CloudEntry& e : stack.back().ents) {
            Item it;
            it.text = e.dir ? e.name + "/" : e.name;
            it.mono_text = true;
            it.icon = e.dir ? IC_FOLDER : IC_FILE;
            it.checkable = true;
            it.checked = sel.count(e.id) > 0;
            it.right = e.dir ? "folder" : fmt_size(e.size);
            it.right_mono = !e.dir;
            items.push_back(it);
        }
        std::string where = p->title();
        for (auto& fr : stack) where += " / " + fr.name;
        where = clip_left(where, 26, F_MONO, CONTENT_W - 360);
        bool any_dir = false;
        for (auto& kv : sel) if (kv.second.dir) any_dir = true;
        std::string hints = sel.empty() ? "x:open|s:tick|o:back" : strf("x:open|s:tick|t:get %d|o:back", (int)sel.size());
        ui_begin_frame();
        draw_chrome("receive", hints, false, any_dir ? "ticked folders come with everything inside" : "");
        ui_text(MX, BODY_Y + 2, where, 26, C_INK2, F_MONO, CONTENT_W - 360);
        if (!sel.empty()) ui_stamp_text(RX - 150, BODY_Y + 22, strf("%d TICKED", (int)sel.size()), 36, F_LABEL, C_RED, -5);
        if (items.empty()) ui_text(MX, BODY_Y + 110, empty_cloud_text(p, stack.size() == 1), 34, C_INK2, F_SERIF_IT, CONTENT_W);
        draw_list(items, stack.back().pos, stack.back().scroll, MX, BODY_Y + 56, CONTENT_W, FOOT_Y - BODY_Y - 56 - 20, 76);
        ui_end_frame();
        uint32_t b = ui_buttons();
        CloudFrame& f = stack.back();
        int n = (int)f.ents.size();
        if (b & BTN_UP && n) f.pos = (f.pos + n - 1) % n;
        if (b & BTN_DOWN && n) f.pos = (f.pos + 1) % n;
        if (b & BTN_L1) f.pos = std::max(0, f.pos - 8);
        if (b & BTN_R1) f.pos = std::min(n - 1, f.pos + 8);
        auto tick = [&](const CloudEntry& e) { if (sel.count(e.id)) sel.erase(e.id); else sel[e.id] = e; };
        if (b & BTN_SQUARE && n) tick(f.ents[f.pos]);
        if (b & BTN_OPTIONS) {   // tick every file in this folder
            bool all = true;
            for (auto& e : f.ents) if (!e.dir && !sel.count(e.id)) all = false;
            for (auto& e : f.ents) {
                if (e.dir) continue;
                if (all) sel.erase(e.id); else sel[e.id] = e;
            }
        }
        if (b & BTN_TRIANGLE && !sel.empty()) {
            picked.clear();
            for (auto& kv : sel) picked.push_back(kv.second);
            std::sort(picked.begin(), picked.end(), [](const CloudEntry& a, const CloudEntry& c) { return a.dir != c.dir ? a.dir : a.name < c.name; });
            return true;
        }
        if (b & BTN_CIRCLE) {
            if (stack.size() == 1) return false;
            stack.pop_back();
            continue;
        }
        if (b & BTN_CROSS && n) {
            CloudEntry e = f.ents[f.pos];
            if (!e.dir) { tick(e); continue; }
            CloudFrame nf;
            nf.id = e.id;
            nf.name = e.name;
            bool lok = false;
            std::string lerr;
            if (!run_task("receive", "Opening " + e.name + "...", [&](UploadControl& uc) { lok = p->list(nf.id, nf.ents, uc, lerr); })) continue;   // cancelled: stay here
            if (!lok) { message("receive", "Could not open " + e.name + "\n" + (lerr.empty() ? "no answer" : lerr), false, C_RED); continue; }
            stack.push_back(nf);   // `f` is no longer valid
        }
    }
}

struct Destination { std::string label, path; };

static std::vector<Destination> receive_destinations()
{
    std::vector<Destination> out;
    out.push_back({"Console storage", path_join(platform_data_dir(), "downloads")});
    for (auto& s : sources_list()) if (s.label.compare(0, 9, "USB drive") == 0) out.push_back({s.label, path_join(s.path, "Uplink")});
    return out;
}

// Free bytes where `dir` is (or would be made); 0 when the console does not say.
static uint64_t free_space_at(std::string dir)
{
    for (int i = 0; i < 12 && !dir.empty() && !local_is_dir(dir); i++) dir = path_dirname(dir);
    uint64_t freeb = 0;
    return platform_free_space(dir, freeb) ? freeb : 0;   // 0 = not known
}

bool receive_picked(Provider* p, const std::vector<CloudEntry>& picked)
{
    // folders turn into the list of files inside them
    std::vector<RecvItem> items;
    std::string note, err;
    bool ok = false;
    bool listed = run_task("receive", "Looking inside the folders...", [&](UploadControl& uc) { ok = download_expand(p, picked, items, note, uc, err); });
    if (!listed) return false;
    if (!ok) { message("receive", "Could not read the folders\n" + (err.empty() ? "no answer" : err), false, C_RED); return false; }
    if (items.empty()) { message("receive", "Nothing to receive\nThe folders you ticked have no files in them.", false, C_OCHRE); return false; }

    // where to put them
    std::vector<Destination> dests = receive_destinations();
    int d = 0;
    if (dests.size() > 1) {
        std::string last = store_get("settings.dest");
        for (size_t i = 0; i < dests.size(); i++) if (dests[i].path == last) d = (int)i;
        std::vector<Item> ds;
        for (auto& x : dests) { Item it; it.text = x.label; it.sub = platform_display_path(x.path); it.icon = x.label.compare(0, 3, "USB") == 0 ? IC_USB : IC_DISK; ds.push_back(it); }
        int c = menu("save to", "Where should the files go?", ds, d);
        if (c < 0) return false;
        d = c;
        store_set("settings.dest", dests[d].path);
        store_save();
    }
    const Destination& dest = dests[d];

    uint64_t total = 0;
    for (auto& it : items) total += it.e.size;
    std::string q = strf("Receive %d file%s (%s) from %s?", (int)items.size(), items.size() == 1 ? "" : "s", human_size(total).c_str(), p->title().c_str());
    std::string body = "They will be saved in " + platform_display_path(dest.path) + ".\nFolders keep their layout. A file you already have, unchanged, is skipped; a different one with the same name is never replaced, the new copy gets a number.";
    if (!note.empty()) body += "\n! " + note;
    std::string usb_root = dest.label.compare(0, 3, "USB") == 0 ? path_dirname(dest.path) : "";
    for (auto& it : items) {
        const std::string& n = it.rel;
        if (n.size() > 4 && n.compare(n.size() - 4, 4, ".zip") == 0 && n.find(" save ") != std::string::npos) {
            body += usb_root.empty() ? "\nSave backups can only be put back from a USB drive: pick one to have them unpacked there."
                                     : "\nSave backups are also unpacked into PS4/SAVEDATA on the stick, ready for Apollo Save Tool.";
            break;
        }
    }
    uint64_t freeb = free_space_at(dest.path);
    if (freeb && freeb < total + (16u << 20)) body += "\n! Only " + human_size(freeb) + " is free there, so some files will be skipped.";
    if (!g_net.ok) body += "\n! The console says it is offline.";
    if (!message("receive", q + "\n" + body, true)) return false;
    download_clean_partials(dest.path);
    run_transfer(p, true, "to " + platform_display_path(dest.path), platform_display_path(dest.path), [&](UploadStatus* st) { download_start(p, items, dest.path, st, usb_root); }, download_wait);
    return true;
}

static void receive_flow()
{
    std::vector<Provider*> in;
    for (Provider* p : cloud_providers()) if (p->signed_in()) in.push_back(p);
    if (in.empty()) {
        if (message("No account yet", "Sign in to an account first\nReceive brings files down from Google Drive, Dropbox, OneDrive or MEGA. Open Accounts from the main menu.\n\nPress X to open Accounts now.", true, C_OCHRE)) accounts_screen();
        return;
    }
    Provider* p = choose_provider(in, true);
    if (!p) return;
    CloudBrowser br;
    for (;;) {
        std::vector<CloudEntry> picked;
        if (!cloud_browse(p, br, picked)) return;
        if (receive_picked(p, picked)) return;
    }
}

// ---------------------------------------------------------------- help and home

static void help_screen()
{
    message("Help",
            "Sending and receiving\n"
            "# What it does\n"
            "Send: pick a source (screenshots, video clips, saves, a USB drive or any folder), tick what you want with square, press "
            "triangle. Ticked folders are zipped first (MEGA can also take them as folders). Uplink sends them to your Google Drive, Dropbox, OneDrive or MEGA.\n"
            "Receive: pick an account, walk through its folders, tick files or whole folders with square and press triangle. They are "
            "copied to the console (or a USB drive) and keep their folder layout.\n"
            "\n"
            "# Files (MEGA)\n"
            "Walk through your Cloud Drive like on a phone. Square ticks, triangle opens what can be done with the ticked (or highlighted) "
            "items: move, copy, rename, get to the console, move to the Rubbish Bin, details. OPTIONS has the folder menu: new folder, send "
            "files into this folder, sort, the Rubbish Bin, and Look again.\n"
            "- Deleting puts things in the Rubbish Bin, where they can be put back. Only there can they be deleted for good.\n"
            "- Google Drive, Dropbox and OneDrive do not have a Files screen yet.\n"
            "\n"
            "# Signing in\n"
            "Google Drive and OneDrive show a code: open the address on your phone and type it. Dropbox shows a link and asks for a code "
            "from its page. MEGA has no phone option, so you type your e-mail and password (and your two-factor code if you use one). "
            "Your password is never stored; only the session MEGA hands back is.\n"
            "\n"
            "# Where files go, and what Receive can see\n"
            "Drive and MEGA: a folder called PS4 Uplink. Dropbox and OneDrive: the app folder under Apps that the service makes for the app "
            "registration. Receive shows the same places: Drive only the files Uplink sent itself, Dropbox and OneDrive their Uplink app "
            "folder. MEGA has no such limit: Receive shows the whole Cloud Drive.\n"
            "- Dropbox needs read permission switched on for the app, and a fresh sign-in after that (SETUP.md explains).\n"
            "- To put a save back: Receive its zip to a USB drive. Uplink also unpacks it into PS4/SAVEDATA on the stick. Then open Apollo "
            "Save Tool > USB Saves > Bulk Save Management > Copy all Saves to HDD.\n"
            "\n"
            "# Good to know\n"
            "- MEGA encrypts on the console before it leaves, and decrypts on the way down. That is slower than the others, and its sign-in "
            "makes the PS4 work for about ten seconds.\n"
            "- A file that is already on the console is never replaced: the new copy gets a number.\n"
            "- Saves stay encrypted, so they restore only on this console, for the same user.\n"
            "- Sends and downloads pick up where they stopped after a dropped connection.\n"
            "- The music on the main screen can be switched off with triangle. It is remembered.\n"
            "- Received files go to " + platform_data_dir() + "/downloads unless you pick a USB drive. Accounts are kept in "
            + platform_data_dir() + "/accounts.json. Delete the file to forget everything. A log is in " + platform_data_dir() + "/log.txt.\n"
            "\n"
            "Version " APP_VERSION);
}

struct HomeTicket { const char* name; const char* desc; };

// One of the five tickets on the main screen: 0 Send, 1 Receive, 2 Files, 3 Accounts, 4 Help.
static void draw_ticket(int idx, int x, int y, int w, int h, bool sel, const std::string& stub, bool no_account)
{
    static const HomeTicket T[5] = {
        {"Send", "Captures, saves or any file, off to your cloud."},
        {"Receive", "Bring files down from your cloud."},
        {"Files", "Move, rename and delete what is in your MEGA."},
        {"Accounts", "Sign in or out of your cloud services."},
        {"Help", "What Uplink does and where files go."},
    };
    if (sel) y -= 18;
    ui_shadow(x, y, w, h, 22, sel ? 48 : 28, sel ? 20 : 8, sel ? 78 : 44);
    uint32_t face = sel ? C_SLIP : 0xFFF2EBD8u;
    ui_slip(x, y, w, h, 22, 17, y + h - 100, -1, face);
    uint32_t ink = sel ? C_INK : C_INK2;
    int cx = x + w / 2, cy = y + 136;
    if (idx == 0) {
        art_cloud(cx + 48, cy - 40, 104, sel ? C_INK : C_INK3, face);
        art_dotted_arc((float)cx - 116, (float)cy + 54, (float)cx + 24, (float)cy - 8, 32, 0, 1, 3, 15, sel ? C_INK2 : C_INK3);
        art_plane((float)cx - 32, (float)cy + 20, 76, -24, ink, sel ? C_RED : C_INK3);
    } else if (idx == 1) {   // the same trip the other way: from the cloud down to the console
        art_console(cx + 76, cy + 54, 90, sel ? C_INK : C_INK3);
        art_cloud(cx - 48, cy - 40, 104, sel ? C_INK : C_INK3, face);
        float x0 = (float)cx - 46, y0 = (float)cy - 2, x1 = (float)cx + 54, y1 = (float)cy + 36;
        art_dotted_arc(x0, y0, x1, y1, 28, 0, 1, 3, 15, sel ? C_INK2 : C_INK3);
        float px, py, ang;
        art_arc_point(x0, y0, x1, y1, 28, 0.55f, &px, &py, &ang);
        art_plane(px, py, 74, ang, ink, sel ? C_RED : C_INK3);
    } else if (idx == 2) {   // a filing folder with two slips in it, one marked in red
        uint32_t line = sel ? C_INK : C_INK3;
        float back[] = {(float)cx - 98, (float)cy + 66, (float)cx - 98, (float)cy - 62, (float)cx - 40, (float)cy - 62, (float)cx - 20, (float)cy - 42,
                        (float)cx + 98, (float)cy - 42, (float)cx + 98, (float)cy + 66};
        ui_polyline(back, 6, 5, line);
        ui_rrect(cx - 74, cy - 34, 92, 74, 6, 0xFFE4D9BEu);
        ui_rrect_outline(cx - 74, cy - 34, 92, 74, 6, 3, line);
        ui_rrect(cx - 24, cy - 20, 92, 74, 6, C_SLIP);
        ui_rrect_outline(cx - 24, cy - 20, 92, 74, 6, 3, line);
        ui_line((float)cx - 6, (float)cy + 2, (float)cx + 48, (float)cy + 2, 4, sel ? C_RED : C_INK3);
        ui_rrect(cx - 102, cy + 12, 204, 58, 8, face);
        ui_rrect_outline(cx - 102, cy + 12, 204, 58, 8, 5, line);
    } else if (idx == 3) {
        const char* m[4] = {"GD", "DB", "OD", "MG"};
        for (int i = 0; i < 4; i++) art_monogram(cx - 93 + i * 62.0f, (float)cy + (i % 2 ? 22 : -14), 33, m[i], sel ? (i == 0 ? C_INK : i == 1 ? C_RED : i == 2 ? C_BLUE : C_GREEN) : C_INK3, false, 0);
    } else {
        ui_stamp_glyph((float)cx, (float)cy, 70, SG_QUESTION, sel ? C_RED : C_INK3, -7);
    }
    ui_text_center(cx, y + 234, T[idx].name, 58, sel ? C_INK : C_INK2, F_SERIF_BOLD);
    std::vector<std::string> d = wrap(T[idx].desc, 25, w - 56, F_SERIF_IT);
    for (size_t i = 0; i < d.size() && i < 3; i++) ui_text_center(cx, y + 308 + (int)i * 32, d[i], 25, sel ? C_INK2 : C_INK3, F_SERIF_IT);
    // perforation, then the stub
    int py = y + h - 100;
    ui_dotted((float)(x + 30), (float)py, (float)(x + w - 30), (float)py, 1.6f, 11, 0xFFB5A98Cu);
    ui_text_center(cx, py + 36, upper(stub), 19, no_account && idx == 3 ? C_RED : (sel ? C_INK2 : C_INK3), F_LABEL, 3);
    if (sel) {   // a red bookmark ribbon says which ticket is picked
        float rib[] = {(float)(x + w - 86), (float)y, (float)(x + w - 36), (float)y, (float)(x + w - 36), (float)y + 76, (float)(x + w - 61), (float)y + 56, (float)(x + w - 86), (float)y + 76};
        ui_poly(rib, 5, C_RED);
    }
}

static int home_menu(int sel)
{
    const int n = 5;
    const int TW = 312, GAP = 28, TY = 300, TH = 500;
    // The online light and the count of places to send from are looked up now and then, not on every frame:
    // the console may be plugged in or a USB drive pushed in while this screen is open.
    int64_t last_look = now_ms();
    size_t nsrc = sources_list().size();
    for (;;) {
        if (now_ms() - last_look > 3000) {
            last_look = now_ms();
            platform_net_info(g_net);
            nsrc = sources_list().size();
        }
        std::string acc;
        int nacc = 0;
        for (Provider* p : cloud_providers()) if (p->signed_in()) { acc += (acc.empty() ? "" : ", ") + p->title(); nacc++; }
        bool music = music_enabled();
        ui_begin_frame();
        draw_chrome("", music ? "x:open|t:music off" : "x:open|t:music on", true);
        // the stubs name the accounts when they fit on the ticket, else just count them
        auto stub_for = [&](const char* word) {
            if (!nacc) return std::string("no account yet");
            std::string s = std::string(word) + " " + acc;
            if (ui_text_width(upper(s), 19, F_LABEL, 3) > TW - 44) s = strf("%s %d account%s", word, nacc, nacc == 1 ? "" : "s");
            return s;
        };
        std::string stubs[5] = {stub_for("to"), stub_for("from"), cloud_provider("mega")->signed_in() ? "your mega" : "needs mega",
                                strf("%d of %d signed in", nacc, (int)cloud_providers().size()), "version " APP_VERSION};
        for (int i = 0; i < n; i++) draw_ticket(i, MX + i * (TW + GAP), TY, TW, TH, i == sel, stubs[i], nacc == 0);
        if (nacc == 0) {   // a note in red pen, pointing at Accounts
            int ax = MX + 3 * (TW + GAP) + TW / 2;
            ui_dotted((float)ax, 846, (float)ax, 824, 2.2f, 9, C_RED);
            float head[] = {(float)ax - 10, 834, (float)ax, 820, (float)ax + 10, 834};
            ui_polyline(head, 3, 3.4f, C_RED);
            ui_stamp_text((float)ax, 872, "start here: sign in", 34, F_SERIF_IT, C_RED, -2, false, 0);
        }
        // status line
        const int sy = 918;
        ui_dotted((float)MX, (float)sy - 14, (float)RX, (float)sy - 14, 1.2f, 8, 0xFFB5A98Cu);
        ui_circle(MX + 8, (float)sy + 20, 7, g_net.ok ? C_GREEN : C_RED);
        ui_text(MX + 28, sy + 3, g_net.ok ? "PS4 online, " + g_net.ip_str : "PS4 not connected", 27, C_INK2, F_SERIF_IT);
        std::string srcs = strf("%d place%s to send from", (int)nsrc, nsrc == 1 ? "" : "s");
        ui_text_center(SCREEN_W / 2 + 40, sy + 3, srcs, 27, C_INK2, F_SERIF_IT);
        std::string mt = !music_available() ? "no sound output" : music ? "music on" : "music off";
        int mw = ui_text_width(mt, 27, F_SERIF_IT);
        art_note(RX - mw - 38, (float)sy + 20, 30, music ? C_INK : C_INK3);
        if (!music) ui_line(RX - mw - 56, (float)sy + 36, RX - mw - 20, (float)sy + 4, 3, C_RED);
        ui_text_right(RX, sy + 3, mt, 27, music ? C_INK2 : C_INK3, F_SERIF_IT);
        ui_end_frame();
        uint32_t b = ui_buttons();
        if (b & BTN_LEFT) sel = (sel + n - 1) % n;
        if (b & BTN_RIGHT) sel = (sel + 1) % n;
        if (b & BTN_L1) sel = (sel + n - 1) % n;
        if (b & BTN_R1) sel = (sel + 1) % n;
        if (b & BTN_TRIANGLE) {
            music_set_enabled(!music);
            cloud_pow_threads() = music ? 6 : 4;
            store_set("settings.music", music ? "0" : "1");
            store_save();
        }
        if (b & BTN_CROSS) return sel;
#ifndef __PS4__
        if (b & BTN_CIRCLE) return 5;   // desktop test build only: leave the program
#endif
    }
}

int main()
{
    setvbuf(stdout, NULL, _IONBF, 0);
    std::string err;
#ifdef __PS4__
    const std::string assets = "/app0/assets";
#else
    const std::string assets = getenv("UPLINK_ASSETS") ? getenv("UPLINK_ASSETS") : "assets";
#endif
    // Everything that lives in the package is read first: /app0 disappears from view once platform_init() escapes the sandbox.
    std::string uerr, ca_pem;
    bool fonts_ok = ui_load_fonts(path_join(assets, "fonts"), uerr);
    bool ca_ok = read_text_file(path_join(assets, "cacert.pem"), ca_pem);
    bool ok = platform_init(err);
    log_init(path_join(platform_data_dir(), "log.txt"));
    if (!fonts_ok) logf("Font load before jailbreak failed: %s", uerr.c_str());
    if (!ui_init(path_join(assets, "fonts"), uerr)) {
        logf("UI init failed: %s", uerr.c_str());
        platform_notify("Uplink: " + uerr);
        return platform_exit(1);
    }
    if (!ok) {
        logf("Platform init failed: %s", err.c_str());
        message("Cannot start", err, false, C_RED);
        return platform_exit(1);
    }
    if (!ca_ok || !net_load_ca(ca_pem, err)) {
        logf("CA bundle: %s", ca_ok ? err.c_str() : "cacert.pem missing from the package");
        message("Cannot start", "The certificate list is missing from the package, so secure connections cannot be checked.\nReinstall Uplink.", false, C_RED);
        return platform_exit(1);
    }
    store_open(path_join(platform_data_dir(), "accounts.json"));
    clients_open(path_join(platform_data_dir(), "clients.json"));
    upload_clean_temp();
#ifndef __PS4__
    if (const char* m = getenv("UPLINK_MOCK")) {   // host tests: talk to tests/mock_cloud.py instead of the real services
        std::string base = m;
        CloudEndpoints& e = cloud_endpoints();
        e.google_device = base + "/google/device/code"; e.google_token = base + "/google/token"; e.google_api = base + "/google";
        e.ms_oauth = base + "/ms/common/oauth2/v2.0"; e.ms_graph = base + "/ms/v1.0";
        e.dropbox_authorize = base + "/dbx/authorize"; e.dropbox_api = base + "/dbx"; e.dropbox_content = base + "/dbx-content";
    }
    if (const char* m = getenv("UPLINK_MEGA_MOCK")) mega_api_url() = m;   // and to tests/mock_mega.py
#endif
    platform_net_info(g_net);
    logf("net: %s; console address %s mask %s", platform_net_status().c_str(), g_net.ok ? g_net.ip_str.c_str() : "none", g_net.ok ? g_net.mask_str.c_str() : "none");
    dns_log_servers();

    // Background music: on unless the user switched it off (the choice is remembered).
    music_set_enabled(store_get("settings.music", "1") != "0");
    cloud_pow_threads() = music_enabled() ? 4 : 6;
    music_start();

    int sel = 0;
    for (;;) {
        int c = home_menu(sel);
        if (c >= 0 && c < 5) sel = c;
        if (c == 0) send_flow();
        else if (c == 1) receive_flow();
        else if (c == 2) files_screen();
        else if (c == 3) accounts_screen();
        else if (c == 4) help_screen();
        else if (c == 5) break;
        platform_net_info(g_net);
    }
    ui_shutdown();
    platform_shutdown();
    return platform_exit(0);
}
