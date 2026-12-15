// Uplink - send captures, saves and files from a PS4 to Google Drive, Dropbox, OneDrive or MEGA.
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include <sys/time.h>
#include <functional>
#include <algorithm>
#include <map>
#include <memory>

#include "common.h"
#include "platform.h"
#include "ui.h"
#include "net.h"
#include "store.h"
#include "cloud.h"
#include "upload.h"
#include "zipw.h"
#include "sources.h"
#include "../third_party/qrcodegen.hpp"

static NetInfo g_net;

// Button hints are written "x:select|o:back|t:start". x o s t draw the controller symbols.
static const char* H_SELECT = "x:select|o:back";

static std::string lower(std::string s)
{
    for (auto& c : s) if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
    return s;
}

static int64_t now_ms()
{
    struct timeval tv;
    gettimeofday(&tv, nullptr);
    return (int64_t)tv.tv_sec * 1000 + tv.tv_usec / 1000;
}

// ---------------------------------------------------------------- chrome

static const int MX = 132;                 // left margin
static const int CONTENT_W = SCREEN_W - 2 * MX;
static const int FOOT_Y = SCREEN_H - 92;   // footer rule
static const int BODY_Y = 290;             // first line under the title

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
        if (btn) { ui_button_icon(x, FOOT_Y + 30, 34, btn, C_TEXT); x += 44; }
        x += ui_text(x, FOOT_Y + 32, seg, 24, C_DIM) + 56;
    }
}

static void draw_chrome(const std::string& title, const std::string& hints)
{
    ui_text(MX, 40, "uplink", 24, C_TEXT, F_MONO_BOLD);
    ui_text(MX + ui_text_width("uplink", 24, F_MONO_BOLD) + 14, 40, "v" APP_VERSION, 24, C_FAINT);
    std::string right = g_net.ok ? "ps4 online  " + g_net.ip_str : "ps4 offline";
    int rw = ui_text_width(right, 24);
    ui_text(SCREEN_W - MX - rw, 40, right, 24, g_net.ok ? C_DIM : C_WARN);
    ui_fill(MX, 92, CONTENT_W, 2, C_RULE);
    if (!title.empty()) ui_text(MX - 6, 128, lower(title), 92, C_TEXT, F_DISPLAY);
    ui_fill(MX, FOOT_Y, CONTENT_W, 2, C_RULE);
    draw_hints(hints);
}

// ---------------------------------------------------------------- widgets

struct Item {
    std::string text, sub, right;
    uint32_t color = C_TEXT;
    uint32_t right_color = 0;
    bool checkable = false, checked = false;
};

static void draw_list(const std::vector<Item>& items, int sel, int& scroll, int x, int y, int w, int h)
{
    const int rowh = 96;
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
        if (s) {
            ui_fill(x, ry, w, rowh, C_HILITE);
            ui_fill(x, ry, 6, rowh, C_ACCENT);
        }
        ui_fill(x, ry + rowh - 1, w, 1, C_RULE);
        ui_text(x + 30, ry + (it.sub.empty() ? 32 : 18), strf("%02d", idx + 1), 22, s ? C_ACCENT : C_FAINT, F_MONO_BOLD);
        int tx = x + 92;
        if (it.checkable) {
            ui_text(tx, ry + (it.sub.empty() ? 26 : 12), it.checked ? "[x]" : "[ ]", 30, it.checked ? C_ACCENT : C_FAINT, F_MONO_BOLD);
            tx += 88;
        }
        int rw = it.right.empty() ? 0 : ui_text_width(it.right, 24) + 40;
        int maxw = w - (tx - x) - rw - 30;
        uint32_t tc = it.color == C_TEXT ? (s ? C_TEXT : 0xFFC9D1DBu) : it.color;
        if (it.sub.empty()) ui_text(tx, ry + 26, it.text, 32, tc, s ? F_MONO_BOLD : F_MONO, maxw);
        else {
            ui_text(tx, ry + 12, it.text, 32, tc, s ? F_MONO_BOLD : F_MONO, maxw);
            ui_text(tx, ry + 56, it.sub, 22, s ? C_DIM : C_FAINT, F_MONO, maxw);
        }
        if (rw) ui_text(x + w - rw + 10, ry + (it.sub.empty() ? 32 : 18), it.right, 24, it.right_color ? it.right_color : (s ? C_TEXT : C_DIM));
    }
    if ((int)items.size() > rows) {
        std::string pos = strf("%d/%d", (sel < 0 ? 0 : sel) + 1, (int)items.size());
        ui_text(x + w - ui_text_width(pos, 22), y - 40, pos, 22, C_FAINT);
    }
}

// Generic menu. Returns the chosen index, -1 for back, -2 when `extra` handled a button.
static int menu(const std::string& title, const std::string& heading, const std::vector<Item>& items, int start = 0,
                const std::string& hints = "", std::function<bool(uint32_t, int)> extra = nullptr)
{
    int sel = std::max(0, std::min(start, (int)items.size() - 1)), scroll = 0;
    std::string h = hints.empty() ? H_SELECT : hints;
    for (;;) {
        ui_begin_frame();
        draw_chrome(title, h);
        int y = BODY_Y;
        if (!heading.empty()) { ui_text(MX, y, heading, 26, C_DIM, F_MONO, CONTENT_W); y += 64; }
        if (items.empty()) ui_text(MX, y + 20, "nothing here.", 30, C_DIM);
        draw_list(items, sel, scroll, MX, y, CONTENT_W, FOOT_Y - y - 30);
        ui_end_frame();
        uint32_t b = ui_buttons();
        if (b & BTN_UP && !items.empty()) sel = (sel + (int)items.size() - 1) % (int)items.size();
        if (b & BTN_DOWN && !items.empty()) sel = (sel + 1) % (int)items.size();
        if (b & BTN_L1) sel = std::max(0, sel - 8);
        if (b & BTN_R1) sel = std::min((int)items.size() - 1, sel + 8);
        if (extra && (b & ~(BTN_UP | BTN_DOWN | BTN_L1 | BTN_R1)) && extra(b, sel)) return -2;
        if (b & BTN_CROSS && !items.empty()) return sel;
        if (b & BTN_CIRCLE) return -1;
    }
}

static std::vector<std::string> wrap(const std::string& text, int size, int w)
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
            if (!line.empty() && ui_text_width(test, size) > w) { out.push_back(line); line = word; }
            else line = test;
            if (sp == std::string::npos) break;
            i = sp + 1;
        }
        out.push_back(line);
        if (nl == std::string::npos) break;
        p = nl + 1;
    }
    return out;
}

// Full-screen note. The first line is the headline (in `color`), the rest is body text.
// With yesno, returns true for X and false for O.
static bool message(const std::string& title, const std::string& text, bool yesno = false, uint32_t color = C_TEXT)
{
    std::string head = text, body;
    size_t nl = text.find('\n');
    if (nl != std::string::npos) { head = text.substr(0, nl); body = text.substr(nl + 1); while (!body.empty() && body[0] == '\n') body.erase(0, 1); }
    std::vector<std::string> hl = wrap(head, 40, 1400);
    std::vector<std::string> lines = wrap(body, 28, 1400);
    int top = 0;
    const int max_lines = 13 - (int)hl.size();
    for (;;) {
        ui_begin_frame();
        draw_chrome(title, yesno ? "x:yes|o:no" : "x:ok");
        int y = BODY_Y + 10;
        ui_fill(MX, y + 6, 6, (int)hl.size() * 54 - 12, color == C_TEXT ? C_ACCENT : color);
        for (auto& l : hl) { ui_text(MX + 36, y, l, 40, color, F_MONO_BOLD); y += 54; }
        y += 26;
        for (int i = 0; i < max_lines && top + i < (int)lines.size(); i++)
            ui_text(MX + 36, y + i * 42, lines[top + i], 28, lines[top + i].compare(0, 2, "! ") == 0 ? C_WARN : 0xFFC9D1DBu);
        if (top + max_lines < (int)lines.size()) ui_text(MX + 36, FOOT_Y - 50, "more below", 22, C_FAINT);
        ui_end_frame();
        uint32_t b = ui_buttons();
        if (b & BTN_DOWN && top + max_lines < (int)lines.size()) top++;
        if (b & BTN_UP && top > 0) top--;
        if (b & BTN_CROSS) return true;
        if (b & BTN_CIRCLE) return false;
    }
}

static void draw_bar(int x, int y, int w, int h, double frac, uint32_t color)
{
    if (frac < 0) frac = 0;
    if (frac > 1) frac = 1;
    ui_fill(x, y, w, h, C_TRACK);
    ui_fill(x, y, (int)(w * frac), h, color);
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

// Runs fn on a worker thread while the screen shows `text` and whatever status the work reports. O cancels.
// Returns false when the user cancelled.
static bool run_task(const std::string& title, const std::string& text, std::function<void(UploadControl&)> fn)
{
    Task t;
    t.fn = fn;
    pthread_t th;
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 4 * 1024 * 1024);
    pthread_create(&th, &at, [](void* p) -> void* {
        Task* t = (Task*)p;
        UploadControl uc;
        uc.cancel = [t]() { return t->cancel; };
        uc.status = [t](const std::string& s) { pthread_mutex_lock(&t->lock); t->note = s; pthread_mutex_unlock(&t->lock); };
        t->fn(uc);
        t->done = true;
        return nullptr;
    }, &t);
    pthread_attr_destroy(&at);
    int64_t t0 = now_ms();
    int frame = 0;
    while (!t.done) {
        pthread_mutex_lock(&t.lock);
        std::string note = t.note;
        pthread_mutex_unlock(&t.lock);
        ui_begin_frame();
        draw_chrome(title, t.cancel ? "stopping" : "o:cancel");
        ui_text(MX, BODY_Y + 10, text, 36, C_TEXT, F_MONO_BOLD, CONTENT_W);
        if (!note.empty()) ui_text(MX, BODY_Y + 80, note, 28, C_DIM, F_MONO, CONTENT_W);
        // three dots that chase each other, plus the time spent
        for (int i = 0; i < 3; i++) ui_fill(MX + i * 34, BODY_Y + 160, 18, 18, ((frame / 8) % 3) == i ? C_ACCENT : C_TRACK);
        ui_text(MX + 130, BODY_Y + 158, human_dur((now_ms() - t0) / 1000.0), 24, C_FAINT);
        ui_end_frame();
        frame++;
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
        ui_fill(x, y, total, total, 0xFFF4F6F8u);
        for (int j = 0; j < n; j++)
            for (int i = 0; i < n; i++)
                if (q.getModule(i, j)) ui_fill(x + (i + quiet) * mod, y + (j + quiet) * mod, mod, mod, 0xFF0A0D11u);
    } catch (...) {
        ui_text(x, y, "(address too long for a code)", 24, C_WARN);
    }
}

static std::string short_url(const std::string& u)
{
    size_t q = u.find('?');
    std::string s = q == std::string::npos ? u : u.substr(0, q);
    if (s.compare(0, 8, "https://") == 0) s = s.substr(8);
    return s;
}

// ---------------------------------------------------------------- sign in

struct DeviceWait {
    Provider* p;
    DevicePrompt prompt;
    volatile bool done = false, ok = false, cancel = false;
    std::string err;
};

static bool sign_in_device(Provider* p)
{
    DevicePrompt dp;
    std::string err;
    bool began = false;
    if (!run_task("sign in", "Asking " + p->title() + " for a code...", [&](UploadControl&) { began = p->begin_device(dp, err); })) return false;
    if (!began) { message("Sign in", err.empty() ? "Could not get a code." : err, false, C_ERR); return false; }

    DeviceWait w;
    w.p = p;
    w.prompt = dp;
    pthread_t th;
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 2 * 1024 * 1024);
    pthread_create(&th, &at, [](void* a) -> void* {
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
    int64_t t0 = now_ms();
    int frame = 0;
    while (!w.done) {
        ui_begin_frame();
        draw_chrome("sign in", "o:cancel");
        int y = BODY_Y - 30;
        ui_text(MX, y, "1", 60, C_ACCENT, F_DISPLAY);
        ui_text(MX + 70, y + 12, "open this on your phone", 28, C_DIM);
        draw_qr(dp.url, MX, y + 80, 420);
        ui_text(MX, y + 80 + 440, short_url(dp.url), 28, C_TEXT, F_MONO_BOLD, 640);
        int x2 = 900;
        ui_text(x2, y, "2", 60, C_ACCENT, F_DISPLAY);
        ui_text(x2 + 70, y + 12, "type this code and approve", 28, C_DIM);
        ui_text(x2, y + 100, dp.code, 120, C_TEXT, F_MONO_BOLD, SCREEN_W - MX - x2);
        double left = dp.expires_s - (now_ms() - t0) / 1000.0;
        ui_text(x2, y + 300, "waiting for you to approve it", 28, C_TEXT);
        ui_text(x2, y + 346, strf("code valid for another %s", human_dur(left).c_str()), 24, C_FAINT);
        for (int i = 0; i < 3; i++) ui_fill(x2 + i * 34, y + 410, 18, 18, ((frame / 8) % 3) == i ? C_ACCENT : C_TRACK);
        ui_text(x2, y + 480, "this console never sees your password. you can revoke access", 22, C_FAINT);
        ui_text(x2, y + 510, "any time from your " + p->title() + " account settings.", 22, C_FAINT);
        ui_end_frame();
        frame++;
        if (ui_buttons() & BTN_CIRCLE) w.cancel = true;
    }
    pthread_join(th, nullptr);
    if (w.cancel) return false;
    if (!w.ok) { message("Sign in", w.err.empty() ? "Sign-in failed." : w.err, false, C_ERR); return false; }
    return true;
}

static bool sign_in_paste(Provider* p)
{
    DevicePrompt dp;
    std::string err;
    bool began = false;
    if (!run_task("sign in", "Getting a sign-in address...", [&](UploadControl&) { began = p->begin_paste(dp, err); })) return false;
    if (!began) { message("Sign in", err, false, C_ERR); return false; }
    for (;;) {
        ui_begin_frame();
        draw_chrome("sign in", "x:type the code|o:cancel");
        int y = BODY_Y - 30;
        ui_text(MX, y, "1", 60, C_ACCENT, F_DISPLAY);
        ui_text(MX + 70, y + 12, "open this on your phone and approve", 28, C_DIM);
        draw_qr(dp.url, MX, y + 80, 480);
        ui_text(MX, y + 80 + 500, short_url(dp.url), 26, C_TEXT, F_MONO_BOLD, 700);
        int x2 = 960;
        ui_text(x2, y, "2", 60, C_ACCENT, F_DISPLAY);
        ui_text(x2 + 70, y + 12, "then type the code the page shows", 28, C_DIM);
        std::vector<std::string> l = wrap(p->title() + " has no approve-on-your-phone option for apps like this, so it ends on a page with a code. Press X and type that code with the on-screen keyboard.", 26, SCREEN_W - MX - x2);
        for (size_t i = 0; i < l.size(); i++) ui_text(x2, y + 100 + (int)i * 40, l[i], 26, 0xFFC9D1DBu);
        ui_end_frame();
        uint32_t b = ui_buttons();
        if (b & BTN_CIRCLE) return false;
        if (b & BTN_CROSS) {
            std::string code;
            if (!ui_text_input(p->title() + " code", code)) continue;
            bool ok = false;
            if (!run_task("sign in", "Checking the code...", [&](UploadControl&) { ok = p->finish_paste(code, err); })) return false;
            if (ok) return true;
            if (!message("Sign in", err.empty() ? "That code did not work." : err + "\nTry the code again? The same page works for a few minutes.", true, C_ERR)) return false;
        }
    }
}

static bool sign_in_password(Provider* p)
{
    std::string email = store_get(std::string(p->id()) + ".last_email"), password, err;
    if (!ui_text_input(p->title() + " e-mail", email)) return false;
    store_set(std::string(p->id()) + ".last_email", email);
    if (!ui_text_input(p->title() + " password", password, true)) return false;
    std::string mfa;
    for (int round = 0; round < 4; round++) {
        MegaLogin r = MegaLogin::Error;
        err.clear();
        if (!run_task("sign in", "Signing in to " + p->title() + "...", [&](UploadControl& uc) { r = p->password_signin(email, password, mfa, uc, err); })) return false;
        if (r == MegaLogin::Ok) return true;
        if (r == MegaLogin::Need2FA) {
            if (!mfa.empty() && !message("Two-factor code", err + "\nTry another code?", true, C_WARN)) return false;
            mfa.clear();
            if (!ui_text_input("MEGA two-factor code (6 digits)", mfa, false, true)) return false;
            continue;
        }
        message("Sign in", err.empty() ? "Sign-in failed." : err, false, C_ERR);
        return false;
    }
    return false;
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
        message("Signed in", "Signed in to " + p->title() + "\nFiles you send will go to " + p->destination() + ". Sign out any time from accounts.", false, C_OK);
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
    if (!message("set up", p->title() + " needs a " + need + "\n" +
                 "Google, Dropbox and Microsoft only let an app sign people in once its maker has registered it with them, and this build has no registration for " +
                 p->title() + ". SETUP.md in the Uplink folder on GitHub has the steps, about five minutes. Once you have the " + need +
                 ", type " + them + " in here (or put " + them + " in /data/uplink/clients.json).\n\nType " + them + " in now?", true, C_WARN)) return;
    for (auto& k : keys) {
        std::string v = client_id(k.first);
        if (!ui_text_input(k.second, v)) return;
        // trim stray spaces that a keyboard paste can leave
        while (!v.empty() && (v.back() == ' ' || v.back() == '\n')) v.pop_back();
        while (!v.empty() && v.front() == ' ') v.erase(v.begin());
        if (v.empty()) { message(p->title(), "Nothing was typed, so nothing was saved.", false, C_WARN); return; }
        if (!client_set(k.first, v)) { message(p->title(), "Could not save to /data/uplink/clients.json.", false, C_ERR); return; }
    }
    std::string again;
    if (p->configured(again)) message(p->title(), "Saved. Now pick " + p->title() + " again to sign in.", false, C_OK);
}

static void accounts_screen()
{
    int sel = 0;
    for (;;) {
        std::vector<Item> items;
        for (Provider* p : cloud_providers()) {
            Item it;
            it.text = p->title();
            std::string why;
            if (!p->configured(why)) { it.sub = why; it.right = "set up needed"; it.right_color = C_WARN; }
            else if (p->signed_in()) { it.sub = p->account() + "  >  " + p->destination(); it.right = "signed in"; it.right_color = C_OK; }
            else { it.sub = "not signed in"; it.right = "sign in"; }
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

// Walks folders. Ticked files and folders (folders are sent as one ZIP) are collected in `sel`.
static bool browse(const std::string& root, const std::string& title, bool newest_first, std::map<std::string, SendItem>& sel)
{
    std::string cwd = root;
    int pos = 0, scroll = 0;
    std::vector<LocalEntry> ents;
    auto reload = [&]() {
        ents.clear();
        local_list(cwd, ents);
        ents.erase(std::remove_if(ents.begin(), ents.end(), [](const LocalEntry& e) { return !e.name.empty() && e.name[0] == '.'; }), ents.end());
        std::sort(ents.begin(), ents.end(), [&](const LocalEntry& a, const LocalEntry& b) {
            if (a.dir != b.dir) return a.dir;
            return newest_first ? a.name > b.name : a.name < b.name;
        });
        pos = 0;
        scroll = 0;
    };
    reload();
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
            it.checkable = true;
            it.checked = sel.count(full) > 0;
            it.right = e.dir ? "folder" : fmt_size(e.size);
            items.push_back(it);
        }
        std::string rel = cwd.size() > root.size() ? cwd.substr(root.size()) : "/";
        std::string heading = (rel == "/" ? title : title + rel) + (sel.empty() ? "" : strf("      %d picked", (int)sel.size()));
        std::string hints = sel.empty() ? "x:open|s:pick|o:back" : strf("x:open|s:pick|t:send %d|o:back", (int)sel.size());
        ui_begin_frame();
        draw_chrome("send", hints);
        ui_text(MX, BODY_Y, heading, 26, C_DIM, F_MONO, CONTENT_W);
        if (items.empty()) ui_text(MX, BODY_Y + 90, "nothing in this folder.", 30, C_DIM);
        draw_list(items, pos, scroll, MX, BODY_Y + 64, CONTENT_W, FOOT_Y - BODY_Y - 94);
        bool any_dir = false;
        for (auto& kv : sel) if (kv.second.dir) any_dir = true;
        if (any_dir) ui_text(MX, FOOT_Y - 36, "picked folders are zipped before they go", 22, C_FAINT);
        ui_end_frame();
        uint32_t b = ui_buttons();
        int n = (int)ents.size();
        if (b & BTN_UP && n) pos = (pos + n - 1) % n;
        if (b & BTN_DOWN && n) pos = (pos + 1) % n;
        if (b & BTN_L1) pos = std::max(0, pos - 8);
        if (b & BTN_R1) pos = std::min(n - 1, pos + 8);
        if (b & BTN_CROSS && n) {
            if (ents[pos].dir) { cwd = path_join(cwd, ents[pos].name); reload(); }
            else tick(ents[pos]);
        }
        if (b & BTN_SQUARE && n) tick(ents[pos]);
        if (b & BTN_OPTIONS) {   // pick every file in this folder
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
            for (size_t i = 0; i < ents.size(); i++) if (ents[i].name == old) { pos = (int)i; break; }
        }
    }
}

// ---------------------------------------------------------------- sending

static void run_upload(Provider* p, const std::vector<SendItem>& items)
{
    UploadStatus st;
    upload_start(p, items, &st);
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
        ui_begin_frame();
        draw_chrome("sending", st.cancel ? "stopping after this chunk" : "o:cancel");
        int y = BODY_Y - 10;
        ui_text(MX - 6, y, strf("%d%%", (int)(frac * 100)), 180, C_ACCENT, F_DISPLAY);
        ui_text(MX + 560, y + 70, "to " + p->title(), 40, C_TEXT, F_MONO_BOLD, CONTENT_W - 560);
        ui_text(MX + 560, y + 124, p->destination(), 24, C_DIM, F_MONO, CONTENT_W - 560);
        y += 240;
        draw_bar(MX, y, CONTENT_W, 6, frac, C_ACCENT);
        y += 46;
        double eta = speed > 1 ? (double)(all - std::min(all, done)) / speed : 0;
        std::string rate = speed > 1 ? human_size((uint64_t)speed) + "/s" + (eta > 0 ? "   " + human_dur(eta) + " left" : "") : "-";
        std::string what = stage == "zipping" ? "zipping " + cur : cur;
        const char* labels[4] = {"doing", "file", "sent", "speed"};
        std::string vals[4] = {stage == "uploading" ? "uploading (" + strf("%d of %d", idx, total) + ")" : stage,
                               what,
                               human_size(done) + " of " + human_size(all),
                               rate};
        if (stage == "zipping") vals[2] = human_size(fd) + " zipped";
        for (int i = 0; i < 4; i++) {
            ui_text(MX, y, labels[i], 26, C_FAINT);
            ui_text(MX + 180, y, vals[i], 26, C_TEXT, F_MONO, CONTENT_W - 180);
            y += 46;
        }
        if (!note.empty()) ui_text(MX, y + 10, note, 26, C_ACCENT, F_MONO, CONTENT_W);
        if (nerr) ui_text(MX, y + 56, strf("%d problem(s) so far, listed at the end", (int)nerr), 26, C_WARN);
        ui_text(MX, FOOT_Y - 56, "keep the ps4 on and online. you can leave this running while you wait.", 24, C_DIM);
        ui_end_frame();
        if (ui_buttons() & BTN_CIRCLE) st.cancel = true;
    }
    upload_wait();
    std::string text = st.summary;
    if (!st.errors.empty()) text += "\n";
    for (auto& e : st.errors) text += "\n! " + e;
    platform_notify("Uplink: " + st.summary);
    message("sent", text, false, st.ok ? C_OK : (st.ok_count > 0 ? C_WARN : C_ERR));
}

static Provider* choose_provider(const std::vector<Provider*>& signed_in)
{
    if (signed_in.size() == 1) return signed_in[0];
    std::vector<Item> items;
    for (Provider* p : signed_in) {
        Item it;
        it.text = p->title();
        it.sub = p->account() + "  >  " + p->destination();
        items.push_back(it);
    }
    int c = menu("send to", "Which account should get these files?", items);
    return c < 0 ? nullptr : signed_in[c];
}

static void finish_send(std::vector<SendItem> items)
{
    if (items.empty()) return;
    std::vector<Provider*> in;
    for (Provider* p : cloud_providers()) if (p->signed_in()) in.push_back(p);
    if (in.empty()) { message("No account yet", "Sign in to Google Drive, Dropbox, OneDrive or MEGA first.\nOpen accounts from the main menu.", false, C_WARN); return; }
    Provider* p = choose_provider(in);
    if (!p) return;
    // sizes of folders
    uint64_t total = 0;
    bool folders = false;
    for (auto& it : items) {
        if (it.dir) {
            folders = true;
            if (it.size == 0) it.size = dir_size(it.path);
        }
        total += it.size;
    }
    std::string q = strf("Send %d item%s (%s) to %s?", (int)items.size(), items.size() == 1 ? "" : "s", human_size(total).c_str(), p->title().c_str());
    std::string body = "They will land in " + p->destination() + ".";
    if (folders) body += "\nFolders are zipped on the console first, so they need that much free space for a moment.";
    if (!g_net.ok) body += "\n! The console says it is offline.";
    if (!message("send", q + "\n" + body, true)) return;
    run_upload(p, items);
}

static std::string stamp()
{
    std::string t = timestamp_now();   // 2026-11-27_221500
    return t.size() >= 15 ? t.substr(0, 10) : t;
}

static void send_saves()
{
    std::vector<PsUser> users = platform_users();
    if (users.empty()) { message("Save data", "No user folders found on this console.", false, C_WARN); return; }
    PsUser u = users[0];
    if (users.size() > 1) {
        std::vector<Item> items;
        for (auto& us : users) { Item it; it.text = us.name; it.sub = us.hex; items.push_back(it); }
        int c = menu("save data", "Whose saves?", items);
        if (c < 0) return;
        u = users[c];
    }
    std::vector<SaveEntry> saves;
    run_task("save data", "Looking through " + u.name + "'s saves...", [&](UploadControl&) { saves = saves_for_user(u); });
    if (saves.empty()) { message("Save data", "No saves found for " + u.name + ".", false, C_WARN); return; }
    std::vector<bool> ticked(saves.size(), false);
    int sel = 0;
    for (;;) {
        std::vector<Item> items;
        int n = 0;
        for (size_t i = 0; i < saves.size(); i++) {
            Item it;
            it.text = saves[i].name;
            it.sub = saves[i].title_id;
            it.right = human_size(saves[i].bytes);
            it.checkable = true;
            it.checked = ticked[i];
            if (ticked[i]) n++;
            items.push_back(it);
        }
        int c = menu("save data", "Each save goes up as one zip. The files stay encrypted, so only this console and user can restore them.", items, sel,
                     n ? strf("x:pick|t:send %d|o:back", n) : "x:pick|o:back",
                     [&](uint32_t b, int s) { if (b & BTN_TRIANGLE && n) return true; (void)s; return false; });
        if (c == -2) break;
        if (c < 0) return;
        sel = c;
        ticked[c] = !ticked[c];
    }
    std::vector<SendItem> out;
    for (size_t i = 0; i < saves.size(); i++) {
        if (!ticked[i]) continue;
        SendItem it;
        it.path = saves[i].dir;
        it.dir = true;
        it.size = saves[i].bytes;
        it.name = safe_remote_name(saves[i].title_id + " " + saves[i].name + " save " + stamp());
        out.push_back(it);
    }
    finish_send(out);
}

static void send_flow()
{
    bool any = false;
    for (Provider* p : cloud_providers()) if (p->signed_in()) any = true;
    if (!any) {
        if (message("No account yet", "Sign in to an account first\nGoogle Drive, Dropbox, OneDrive and MEGA all work. Open accounts from the main menu.\n\nPress X to open accounts now.", true, C_WARN)) accounts_screen();
        return;
    }
    int sel = 0;
    for (;;) {
        std::vector<Source> srcs = sources_list();
        std::vector<Item> items;
        for (auto& s : srcs) {
            if (s.label == "Console storage") continue;   // listed last
            Item it; it.text = s.label; it.sub = s.hint; items.push_back(it);
        }
        // saves sit between captures and drives
        size_t saves_at = 0;
        for (size_t i = 0; i < srcs.size(); i++) if (srcs[i].label == "Screenshots" || srcs[i].label == "Video clips") saves_at = i + 1;
        Item sv; sv.text = "Save data"; sv.sub = "your games' saves, zipped (encrypted, same console only)";
        items.insert(items.begin() + std::min(saves_at, items.size()), sv);
        Item any_item; any_item.text = "Anywhere on the console"; any_item.sub = "browse /data, /user and the rest"; items.push_back(any_item);
        int c = menu("send", "What do you want to send?", items, sel);
        if (c < 0) return;
        sel = c;
        const std::string label = items[c].text;
        if (label == "Save data") { send_saves(); continue; }
        std::string root, title = label;
        bool newest = false;
        if (label == "Anywhere on the console") root = platform_path("/");
        else for (auto& s : srcs) if (s.label == label) { root = s.path; newest = s.newest_first; }
        std::map<std::string, SendItem> picked;
        if (!browse(root, title, newest, picked)) continue;
        std::vector<SendItem> out;
        for (auto& kv : picked) out.push_back(kv.second);
        finish_send(out);
    }
}

// ---------------------------------------------------------------- help and home

static void help_screen()
{
    message("Help",
            "What it does\n"
            "Uplink sends files from this PS4 to your Google Drive, Dropbox, OneDrive or MEGA. Pick a source (screenshots, video clips, "
            "saves, a USB drive or any folder), tick what you want with square, press triangle to send. Ticked folders are zipped first.\n"
            "\n"
            "Signing in\n"
            "Google Drive and OneDrive show a code: open the address on your phone and type it. Dropbox shows a link and asks for a code "
            "from its page. MEGA has no phone option, so you type your e-mail and password (and your two-factor code if you use one). "
            "Your password is never stored; only the session MEGA hands back is.\n"
            "\n"
            "Where files go\n"
            "Drive and MEGA: a folder called PS4 Uplink. Dropbox and OneDrive: the app folder under Apps that the service makes for the app "
            "registration. Drive, Dropbox and OneDrive only let Uplink see what it uploaded itself. MEGA has no such limit, so a MEGA sign-in "
            "can reach the whole account, although Uplink only makes its own folder and uploads into it.\n"
            "\n"
            "Good to know\n"
            "- MEGA encrypts on the console before it leaves. That is slower than the others, and its sign-in makes the PS4 work for "
            "about ten seconds.\n"
            "- Saves stay encrypted, so a zip restores only on this console, for the same user.\n"
            "- Uploads pick up where they stopped after a dropped connection.\n"
            "- Accounts are kept in " + platform_data_dir() + "/accounts.json. Delete the file to forget everything. A log is in "
            + platform_data_dir() + "/log.txt.\n"
            "\n"
            "Version " APP_VERSION);
}

static int home_menu(int sel)
{
#ifdef __PS4__
    const int n = 3;   // leave with the PS button
#else
    const int n = 4;
#endif
    const char* names[4] = {"send", "accounts", "help", "exit"};
    const char* subs[4] = {"pick files, captures or saves and upload them", "sign in or out of drive, dropbox, onedrive, mega",
                           "what it does, and what it can't", "quit"};
    for (;;) {
        ui_begin_frame();
        draw_chrome("", "x:select");
        int y = 170;
        for (int i = 0; i < n; i++) {
            bool s = i == sel;
            if (s) ui_fill(MX - 6, y + 22, 6, 84, C_ACCENT);
            ui_text(MX + 34, y, names[i], 96, s ? C_TEXT : C_FAINT, F_DISPLAY);
            if (s) ui_text(MX + 40, y + 118, subs[i], 24, C_DIM);
            y += s ? 172 : 128;
        }
        int x = 1240, sy = 210;
        auto row = [&](const char* k, const std::string& v, uint32_t c) {
            ui_text(x, sy, k, 22, C_FAINT);
            ui_text(x, sy + 32, v, 26, c, F_MONO, SCREEN_W - MX - x);
            sy += 100;
        };
        ui_fill(x - 50, 200, 1, 500, C_RULE);
        std::string acc;
        for (Provider* p : cloud_providers()) if (p->signed_in()) acc += (acc.empty() ? "" : ", ") + p->title();
        row("signed in", acc.empty() ? "nothing yet, open accounts" : acc, acc.empty() ? C_WARN : C_TEXT);
        row("this ps4", g_net.ok ? g_net.ip_str : "not connected", g_net.ok ? C_TEXT : C_ERR);
        row("sources", strf("%d folder%s found", (int)sources_list().size(), sources_list().size() == 1 ? "" : "s"), C_TEXT);
        ui_end_frame();
        uint32_t b = ui_buttons();
        if (b & BTN_UP) sel = (sel + n - 1) % n;
        if (b & BTN_DOWN) sel = (sel + 1) % n;
        if (b & BTN_CROSS) return sel;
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
        return 1;
    }
    if (!ok) {
        logf("Platform init failed: %s", err.c_str());
        message("Cannot start", err, false, C_ERR);
        return 1;
    }
    if (!ca_ok || !net_load_ca(ca_pem, err)) {
        logf("CA bundle: %s", ca_ok ? err.c_str() : "cacert.pem missing from the package");
        message("Cannot start", "The certificate list is missing from the package, so secure connections cannot be checked.\nReinstall Uplink.", false, C_ERR);
        return 1;
    }
    store_open(path_join(platform_data_dir(), "accounts.json"));
    clients_open(path_join(platform_data_dir(), "clients.json"));
#ifndef __PS4__
    if (const char* m = getenv("UPLINK_MOCK")) {   // host tests: talk to tests/mock_cloud.py instead of the real services
        std::string base = m;
        CloudEndpoints& e = cloud_endpoints();
        e.google_device = base + "/google/device/code"; e.google_token = base + "/google/token"; e.google_api = base + "/google";
        e.ms_oauth = base + "/ms/common/oauth2/v2.0"; e.ms_graph = base + "/ms/v1.0";
        e.dropbox_authorize = base + "/dbx/authorize"; e.dropbox_api = base + "/dbx"; e.dropbox_content = base + "/dbx-content";
    }
#endif
    platform_net_info(g_net);

    int sel = 0;
    for (;;) {
        int c = home_menu(sel);
        if (c >= 0) sel = c;
        if (c == 0) send_flow();
        else if (c == 1) accounts_screen();
        else if (c == 2) help_screen();
        else if (c == 3) break;
        platform_net_info(g_net);
    }
    ui_shutdown();
    platform_shutdown();
    return 0;
}
