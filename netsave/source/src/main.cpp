// PS4 NetSave - back up PS4 save data to SMB / FTP / SFTP / NFS shares on the local network.
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include <functional>
#include <algorithm>
#include <memory>

#include "common.h"
#include "platform.h"
#include "ui.h"
#include "remote.h"
#include "scan.h"
#include "saves.h"
#include "savedb.h"
#include "config.h"

static AppConfig g_cfg;
static NetInfo g_net;

// Button hints are written "x:select|o:back|t:start". x o s t draw the controller symbols.
static const char* H_SELECT = "x:select|o:back";

// ---------------------------------------------------------------- chrome

static const ServerConfig* active_server()
{
    if (g_cfg.active < 0 || g_cfg.active >= (int)g_cfg.servers.size()) return nullptr;
    return &g_cfg.servers[g_cfg.active];
}

static std::string server_desc(const ServerConfig& s)
{
    std::string where;
    switch (s.proto) {
    case Proto::SMB: where = "\\\\" + s.host + "\\" + s.share; break;
    case Proto::NFS: where = s.host + ":" + s.share; break;
    default: where = strf("%s://%s%s", s.proto == Proto::FTP ? "ftp" : "sftp", s.user.empty() ? "" : (s.user + "@").c_str(), s.host.c_str()); break;
    }
    if (!s.base.empty()) where += (s.base[0] == '/' || s.base[0] == '\\' ? "" : "/") + s.base;
    return where;
}

static std::string lower(std::string s)
{
    for (auto& c : s) if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
    return s;
}

static const int MX = 132;                 // left margin
static const int CONTENT_W = SCREEN_W - 2 * MX;
static const int FOOT_Y = SCREEN_H - 92;   // footer rule
static int g_frame = 0;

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

// Top strip, big lowercase title, footer with button hints.
static void draw_chrome(const std::string& title, const std::string& hints)
{
    ui_text(MX, 40, "netsave", 24, C_TEXT, F_MONO_BOLD);
    ui_text(MX + ui_text_width("netsave", 24, F_MONO_BOLD) + 14, 40, "v" APP_VERSION, 24, C_FAINT);
    const ServerConfig* s = active_server();
    std::string right = (g_net.ok ? "ps4 " + g_net.ip_str : "ps4 offline") + "   ->   " + (s ? server_desc(*s) : "no server yet");
    int rw = std::min(ui_text_width(right, 24), 1100);
    ui_text(SCREEN_W - MX - rw, 40, right, 24, s ? C_DIM : C_WARN, F_MONO, 1100);
    ui_fill(MX, 92, CONTENT_W, 2, C_RULE);
    if (!title.empty()) ui_text(MX - 6, 128, lower(title), 92, C_TEXT, F_DISPLAY);
    ui_fill(MX, FOOT_Y, CONTENT_W, 2, C_RULE);
    draw_hints(hints);
}

static const int BODY_Y = 290;   // first line under the title

// ---------------------------------------------------------------- widgets

struct Item {
    std::string text, sub, right;
    uint32_t color = C_TEXT;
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
        uint32_t tc = it.color == C_TEXT ? (s ? C_TEXT : 0xFFCFC7B6u) : it.color;
        if (it.sub.empty()) ui_text(tx, ry + 26, it.text, 32, tc, s ? F_MONO_BOLD : F_MONO, maxw);
        else {
            ui_text(tx, ry + 12, it.text, 32, tc, s ? F_MONO_BOLD : F_MONO, maxw);
            ui_text(tx, ry + 56, it.sub, 22, s ? C_DIM : C_FAINT, F_MONO, maxw);
        }
        if (rw) ui_text(x + w - rw + 10, ry + (it.sub.empty() ? 32 : 18), it.right, 24, s ? C_TEXT : C_DIM);
    }
    if ((int)items.size() > rows) {
        std::string pos = strf("%d/%d", (sel < 0 ? 0 : sel) + 1, (int)items.size());
        ui_text(x + w - ui_text_width(pos, 22), y - 40, pos, 22, C_FAINT);
    }
}

// Generic menu. Returns the chosen index, or -1 for back. `extra` receives other button presses.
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
        if (items.empty()) ui_text(MX, y + 20, "nothing here yet.", 30, C_DIM);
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

// Wraps text into lines that fit `w` pixels.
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
            ui_text(MX + 36, y + i * 42, lines[top + i], 28, lines[top + i].compare(0, 2, "! ") == 0 ? C_WARN : 0xFFCFC7B6u);
        if (top + max_lines < (int)lines.size()) ui_text(MX + 36, FOOT_Y - 50, "more below", 22, C_FAINT);
        ui_end_frame();
        uint32_t b = ui_buttons();
        if (b & BTN_DOWN && top + max_lines < (int)lines.size()) top++;
        if (b & BTN_UP && top > 0) top--;
        if (b & BTN_CROSS) return true;
        if (b & BTN_CIRCLE) return false;
    }
}

static void busy(const std::string& title, const std::string& text)
{
    ui_begin_frame();
    draw_chrome(title, "");
    ui_text(MX, BODY_Y + 10, text, 32, C_TEXT);
    ui_text(MX, BODY_Y + 70, "working on it", 24, C_FAINT);
    ui_end_frame();
}

static void draw_bar(int x, int y, int w, int h, double frac, uint32_t color)
{
    if (frac < 0) frac = 0;
    if (frac > 1) frac = 1;
    ui_fill(x, y, w, h, C_TRACK);
    ui_fill(x, y, (int)(w * frac), h, color);
}

// Runs fn in a thread while drawing progress. O asks to cancel.
static void run_job(const std::string& title, JobProgress& prog, std::function<void()> fn)
{
    struct Ctx { std::function<void()> fn; };
    Ctx ctx{fn};
    pthread_t th;
    // Worker threads get a big stack: the PS4 default is small, and SQLite, the save mount and the
    // network libraries need more than it (a too-small stack crashed backups and restores in 0.1.5).
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 4 * 1024 * 1024);
    pthread_create(&th, &at, [](void* p) -> void* { ((Ctx*)p)->fn(); return nullptr; }, &ctx);
    pthread_attr_destroy(&at);
    while (!prog.finished) {
        pthread_mutex_lock(&prog.lock);
        std::string stage = prog.stage, cur = prog.current;
        uint64_t bd = prog.bytes_done, bt = prog.bytes_total;
        int id = prog.items_done, it = prog.items_total;
        size_t nerr = prog.errors.size();
        pthread_mutex_unlock(&prog.lock);
        double frac = bt ? (double)bd / bt : 0;
        ui_begin_frame();
        draw_chrome(title, prog.cancel ? "stopping after this file" : "o:cancel");
        int y = BODY_Y;
        ui_text(MX - 6, y, strf("%d%%", (int)(frac * 100)), 180, C_ACCENT, F_DISPLAY);
        y += 250;
        draw_bar(MX, y, CONTENT_W, 6, frac, C_ACCENT);
        y += 50;
        const char* labels[4] = {"doing", "file", "moved", "games"};
        std::string vals[4] = {lower(stage), cur, human_size(bd) + " of " + human_size(bt),
                               it > 0 ? strf("%d of %d", id, it) : "-"};
        for (int i = 0; i < 4; i++) {
            ui_text(MX, y, labels[i], 26, C_FAINT);
            ui_text(MX + 180, y, vals[i], 26, C_TEXT, F_MONO, CONTENT_W - 180);
            y += 46;
        }
        if (nerr) ui_text(MX, y + 10, strf("%d problem(s) so far, listed at the end", (int)nerr), 26, C_WARN);
        ui_text(MX, FOOT_Y - 56, "keep the ps4 on, and don't start a game until this is done.", 24, C_DIM);
        ui_end_frame();
        g_frame++;
        if (ui_buttons() & BTN_CIRCLE) prog.cancel = true;
    }
    pthread_join(th, nullptr);
    std::string text = prog.summary;
    if (!prog.errors.empty()) text += "\n";
    for (auto& e : prog.errors) text += "\n! " + e;
    platform_notify(prog.summary);
    message(title, text, false, prog.ok ? C_OK : (prog.errors.empty() ? C_TEXT : C_WARN));
}

static bool input(const std::string& title, std::string& value, bool password = false, bool numeric = false)
{
    return ui_text_input(title, value, password, numeric);
}

// ---------------------------------------------------------------- server setup

static void browse_screen(int sidx);

// Connects and reads the start folder. Writes nothing: many logins can't write at the top level, and the user
// picks the backup folder later in the browser.
static bool test_server(const ServerConfig& s, std::string& err)
{
    std::unique_ptr<Remote> r(remote_create(s.proto));
    if (!r->connect(s)) { err = r->error(); return false; }
    std::vector<RemoteEntry> l;
    std::string start = s.base.empty() ? r->home() : s.base;
    if (!r->list(start, l) && !r->list(r->home(), l)) { err = "Connected, but could not list " + start + ": " + r->error(); return false; }
    r->disconnect();
    return true;
}

static bool ask_login(ServerConfig& s, bool allow_guest)
{
    if (allow_guest) {
        std::vector<Item> it(2);
        it[0].text = s.proto == Proto::FTP ? "Anonymous login" : "Guest login (no password)";
        it[1].text = "Enter user name and password";
        int c = menu("Sign in", s.host + " (" + proto_name(s.proto) + ")", it);
        if (c < 0) return false;
        if (c == 0) { s.user.clear(); s.pass.clear(); return true; }
    }
    if (!input(std::string(proto_name(s.proto)) + " user name for " + s.host, s.user)) return false;
    std::string pw = s.pass;
    if (!input("Password for " + s.user, pw, true)) return false;
    s.pass = pw;
    return true;
}

static bool choose_from_list(const std::string& title, const std::string& heading, const std::vector<std::string>& opts,
                             const std::string& type_label, std::string& value)
{
    std::vector<Item> it;
    for (auto& o : opts) { Item i; i.text = o; it.push_back(i); }
    Item t; t.text = type_label; t.color = C_ACCENT; it.push_back(t);
    int c = menu(title, heading, it);
    if (c < 0) return false;
    if (c == (int)opts.size()) return input(type_label, value);
    value = opts[c];
    return true;
}

// Walks through login / share / folder for a host and saves it as the active server.
static void setup_server(ServerConfig s, const std::string& hostname)
{
    if (s.proto == Proto::SMB) {
        std::vector<std::string> shares;
        std::string err;
        for (;;) {
            if (!ask_login(s, true)) return;
            busy("SMB", "Reading shares on " + s.host + "...");
            if (smb_list_shares(s, shares, err)) break;
            std::vector<Item> it(3);
            it[0].text = "Try a different login";
            it[1].text = "Type the share name";
            it[2].text = "Cancel";
            int c = menu("SMB", err, it);
            if (c == 1) break;
            if (c != 0) return;
        }
        if (!choose_from_list("Choose a share", "Shares on " + s.host, shares, "Type a share name...", s.share)) return;
    } else if (s.proto == Proto::NFS) {
        std::vector<std::string> ex;
        std::string err;
        busy("NFS", "Reading exports on " + s.host + "...");
        nfs_list_exports(s.host, ex, err);
        if (!choose_from_list("Choose an export", ex.empty() ? err : "Exports on " + s.host, ex, "Type an export path...", s.share))
            return;
    } else {
        if (!ask_login(s, s.proto == Proto::FTP)) return;
    }

    std::string name = hostname.empty() ? s.host : hostname;
    s.label = name + " " + proto_name(s.proto) + (s.share.empty() ? "" : " " + s.share);

    s.base.clear();
    busy("Testing", "Connecting to " + server_desc(s) + "...");
    std::string err;
    bool works = test_server(s, err);
    if (!works && !message("Connection test failed", err + "\n\nSave this server anyway?", true, C_ERR)) return;
    // Replace an existing entry for the same place, otherwise add.
    int idx = -1;
    for (size_t i = 0; i < g_cfg.servers.size(); i++) {
        auto& o = g_cfg.servers[i];
        if (o.host == s.host && o.proto == s.proto && o.share == s.share && o.port == s.port && o.user == s.user) idx = (int)i;
    }
    if (idx < 0) { g_cfg.servers.push_back(s); idx = (int)g_cfg.servers.size() - 1; }
    else g_cfg.servers[idx] = s;
    g_cfg.active = idx;
    config_save(g_cfg);
    if (works) browse_screen(idx);
}

static bool pick_proto(const std::string& host, const bool* avail, Proto& out)
{
    std::vector<Item> it;
    std::vector<Proto> map;
    const char* desc[4] = {"Windows share / Samba / NAS", "FTP server", "SSH file transfer", "Unix/Linux NFS export"};
    for (int p = 0; p < 4; p++) {
        if (avail && !avail[p]) continue;
        Item i;
        i.text = proto_name((Proto)p);
        i.sub = desc[p];
        it.push_back(i);
        map.push_back((Proto)p);
    }
    if (it.size() == 1) { out = map[0]; return true; }
    int c = menu("Protocol", "How should the PS4 talk to " + host + "?", it);
    if (c < 0) return false;
    out = map[c];
    return true;
}

static void scan_screen()
{
    ScanState st;
    pthread_t th;
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 1024 * 1024);
    pthread_create(&th, &at, [](void* p) -> void* { run_scan(*(ScanState*)p); return nullptr; }, &st);
    pthread_attr_destroy(&at);
    int sel = 0, scroll = 0;
    for (;;) {
        pthread_mutex_lock(&st.lock);
        std::vector<FoundHost> hosts = st.hosts;
        int probed = st.probed, total = st.total;
        std::string range = st.range;
        pthread_mutex_unlock(&st.lock);
        bool done = st.finished;
        std::vector<Item> items;
        for (auto& h : hosts) {
            Item i;
            i.text = h.name.empty() ? h.ip_str : h.name + "  (" + h.ip_str + ")";
            std::string svcs;
            for (int p = 0; p < 4; p++) {
                if (!h.svc[p]) continue;
                svcs += std::string(svcs.empty() ? "" : "  ") + lower(proto_name((Proto)p));
                if (h.port[p] && h.port[p] != proto_default_port((Proto)p)) svcs += strf(":%d", h.port[p]);
            }
            i.right = svcs;
            items.push_back(i);
        }
        if (sel >= (int)items.size()) sel = std::max(0, (int)items.size() - 1);
        ui_begin_frame();
        draw_chrome("Scan", done ? "x:use this server|o:back|t:scan again" : "o:stop");
        int y = BODY_Y;
        if (!st.error.empty()) ui_text(MX, y, st.error, 28, C_ERR);
        else if (!done) {
            ui_text(MX, y, "knocking on " + range + "  ·  smb 445  ftp 21  sftp 22  nfs 2049", 26, C_DIM);
            draw_bar(MX, y + 48, CONTENT_W, 4, total ? (double)probed / total : 0, C_ACCENT);
        } else {
            ui_text(MX, y, strf("%d machine(s) with something to offer on %s", (int)hosts.size(), range.c_str()), 26, C_DIM);
            if (hosts.empty())
                ui_text(MX, y + 90, "nothing answered. is the server on, and on the same network? you can also add it by ip.", 28, C_TEXT);
        }
        draw_list(items, done ? sel : -1, scroll, MX, BODY_Y + 80, CONTENT_W, FOOT_Y - BODY_Y - 110);
        ui_end_frame();
        uint32_t b = ui_buttons();
        if (!done) {
            if (b & BTN_CIRCLE) st.cancel = true;
            continue;
        }
        if (b & BTN_UP && !items.empty()) sel = (sel + (int)items.size() - 1) % (int)items.size();
        if (b & BTN_DOWN && !items.empty()) sel = (sel + 1) % (int)items.size();
        if (b & BTN_CIRCLE) break;
        if (b & BTN_TRIANGLE) {
            pthread_join(th, nullptr);
            scan_screen();
            return;
        }
        if (b & BTN_CROSS && !hosts.empty()) {
            FoundHost h = hosts[sel];
            ServerConfig s;
            s.host = h.ip_str;
            if (!pick_proto(h.ip_str, h.svc, s.proto)) continue;
            int hp = h.port[(int)s.proto];
            if (hp && hp != proto_default_port(s.proto)) s.port = hp;
            pthread_join(th, nullptr);
            setup_server(s, h.name);
            return;
        }
    }
    pthread_join(th, nullptr);
}

static void add_by_ip()
{
    std::string ip = g_net.ok ? g_net.ip_str.substr(0, g_net.ip_str.rfind('.') + 1) : "192.168.1.";
    if (!input("Server IP address", ip)) return;
    ServerConfig s;
    s.host = trim(ip);
    if (!pick_proto(s.host, nullptr, s.proto)) return;
    if (s.proto == Proto::SMB || s.proto == Proto::FTP || s.proto == Proto::SFTP) {
        // Non-standard port?
        std::vector<Item> it(2);
        it[0].text = strf("Default port (%d)", proto_default_port(s.proto));
        it[1].text = "Other port...";
        int c = menu("Port", "", it);
        if (c < 0) return;
        if (c == 1) {
            std::string p;
            if (!input("Port", p, false, true)) return;
            s.port = atoi(p.c_str());
        }
    }
    setup_server(s, "");
}

static void servers_screen()
{
    int start = 0;
    for (;;) {
        std::vector<Item> it;
        Item scan; scan.text = "+ scan the network"; scan.sub = "finds smb, ftp, sftp and nfs servers on your lan"; scan.color = C_ACCENT;
        Item add; add.text = "+ add one by ip address"; add.sub = "if the scan misses it, or it uses an odd port"; add.color = C_ACCENT;
        it.push_back(scan);
        it.push_back(add);
        for (size_t i = 0; i < g_cfg.servers.size(); i++) {
            Item s;
            s.text = g_cfg.servers[i].label;
            s.sub = server_desc(g_cfg.servers[i]);
            s.right = (int)i == g_cfg.active ? "in use" : "";
            s.color = (int)i == g_cfg.active ? C_OK : C_TEXT;
            it.push_back(s);
        }
        int opt = -1;
        int c = menu("Servers", g_cfg.servers.empty() ? "" : "x opens a server. triangle for more.", it, start,
                     "x:open|t:options|o:back", [&](uint32_t b, int s) {
            if ((b & BTN_TRIANGLE) && s >= 2) { opt = s; return true; }
            return false;
        });
        if (c == -1) return;
        if (c == -2) c = opt;
        start = c;
        if (c == 0) { scan_screen(); continue; }
        if (c == 1) { add_by_ip(); continue; }
        int idx = c - 2;
        if (opt < 0) { g_cfg.active = idx; config_save(g_cfg); browse_screen(idx); continue; }
        std::vector<Item> act(4);
        act[0].text = "Open";
        act[1].text = "Test connection";
        act[2].text = "Change login";
        act[3].text = "Remove";
        act[3].color = C_ERR;
        int a = menu(g_cfg.servers[idx].label, server_desc(g_cfg.servers[idx]), act);
        if (a == 0) { g_cfg.active = idx; config_save(g_cfg); browse_screen(idx); continue; }
        if (a == 1) {
            busy("Testing", "Connecting to " + server_desc(g_cfg.servers[idx]) + "...");
            std::string err;
            if (test_server(g_cfg.servers[idx], err)) message("Connection test", "Works. The PS4 connected and read the folder list.", false, C_OK);
            else message("Connection test failed", err, false, C_ERR);
        }
        if (a == 2) {
            ServerConfig s = g_cfg.servers[idx];
            g_cfg.servers.erase(g_cfg.servers.begin() + idx);
            if (g_cfg.active == idx) g_cfg.active = -1;
            else if (g_cfg.active > idx) g_cfg.active--;
            std::string name = s.label.substr(0, s.label.find(' '));
            setup_server(s, name == s.host ? "" : name);
            config_save(g_cfg);
        }
        if (a == 3 && message("Remove server", "Remove " + g_cfg.servers[idx].label + "? Backups on it are not deleted.", true)) {
            g_cfg.servers.erase(g_cfg.servers.begin() + idx);
            if (g_cfg.active == idx) g_cfg.active = g_cfg.servers.empty() ? -1 : 0;
            else if (g_cfg.active > idx) g_cfg.active--;
            config_save(g_cfg);
            start = 0;
        }
    }
}

// ---------------------------------------------------------------- browse: ps4 saves | server folders

static bool pick_user(const std::string& title, const std::string& heading, PsUser& out)
{
    std::vector<PsUser> users = platform_users();
    if (users.empty()) { message(title, "No user folders found under " + platform_home_root() + ".", false, C_ERR); return false; }
    if (users.size() == 1) { out = users[0]; return true; }
    std::vector<Item> it;
    int start = 0;
    for (size_t i = 0; i < users.size(); i++) {
        Item u;
        u.text = users[i].name;
        u.sub = "User ID " + users[i].hex;
        it.push_back(u);
        if (users[i].id == platform_initial_user()) start = (int)i;
    }
    int c = menu(title, heading, it, start);
    if (c < 0) return false;
    out = users[c];
    return true;
}

static std::string nice_when(std::string w)
{
    // 2026-11-27_221500 -> 2026-11-27 22:15:00
    if (w.size() == 17 && w[10] == '_') w = w.substr(0, 10) + "  " + w.substr(11, 2) + ":" + w.substr(13, 2) + ":" + w.substr(15, 2);
    return w;
}

struct Browser {
    ServerConfig s;
    int sidx = -1;
    std::unique_ptr<Remote> r;
    PsUser user;
    std::vector<SaveTitle> titles;
    std::vector<bool> chk;
    std::string cwd = "/";
    std::vector<RemoteEntry> ents;    // dirs first; ents[0] is ".." unless cwd is "/"
    std::string list_err;
    int focus = 0;                    // 0 = ps4 (left), 1 = server (right)
    int lsel = 0, lscroll = 0, rsel = 0, rscroll = 0;

    bool reconnect()
    {
        r.reset(remote_create(s.proto));
        return r->connect(s);
    }
    bool load(const std::string& dir)
    {
        std::vector<RemoteEntry> l;
        if (!r->list(dir, l) && !(reconnect() && r->list(dir, l))) { list_err = r->error(); return false; }
        cwd = dir.empty() ? "/" : dir;
        list_err.clear();
        std::vector<RemoteEntry> d, f;
        for (auto& e : l) {
            if (e.name.empty() || e.name[0] == '.') continue;   // ., .. and hidden files
            (e.dir ? d : f).push_back(e);
        }
        auto by_name = [](const RemoteEntry& a, const RemoteEntry& b) { return lower(a.name) < lower(b.name); };
        std::sort(d.begin(), d.end(), by_name);
        std::sort(f.begin(), f.end(), by_name);
        ents.clear();
        if (cwd != "/") { RemoteEntry up; up.name = ".."; up.dir = true; ents.push_back(up); }
        ents.insert(ents.end(), d.begin(), d.end());
        ents.insert(ents.end(), f.begin(), f.end());
        rsel = 0; rscroll = 0;
        return true;
    }
    void load_saves()
    {
        titles = saves_for_user(user);
        chk.assign(titles.size(), false);
        lsel = 0; lscroll = 0;
    }
    void remember_folder()
    {
        if (sidx < 0 || sidx >= (int)g_cfg.servers.size()) return;
        g_cfg.servers[sidx].base = cwd;
        s.base = cwd;
        config_save(g_cfg);
    }
};

static void browse_backup(Browser& b)
{
    std::vector<SaveTitle> pick;
    uint64_t total = 0;
    for (size_t i = 0; i < b.titles.size(); i++) if (b.chk[i]) { pick.push_back(b.titles[i]); total += b.titles[i].bytes; }
    if (pick.empty() && !b.titles.empty()) { pick.push_back(b.titles[b.lsel]); total = pick[0].bytes; }
    if (pick.empty()) return;
    std::string what = pick.size() == 1 ? pick[0].name : strf("%d games", (int)pick.size());
    if (!message("Back up", strf("Back up %s (%s) into\n%s\n\nEach game gets its own folder there, with a dated folder inside for this backup. "
                                 "Close any running game first.", what.c_str(), human_size(total).c_str(), b.cwd.c_str()), true))
        return;
    JobProgress prog;
    ServerConfig s = b.s;
    PsUser u = b.user;
    std::string dest = b.cwd;
    run_job("Back up", prog, [&]() { run_backup(s, u, pick, dest, prog); });
    b.remember_folder();
    std::fill(b.chk.begin(), b.chk.end(), false);
    b.reconnect();
    b.load(b.cwd);
}

static void browse_restore(Browser& b)
{
    std::string path = b.cwd;
    if (!b.ents.empty() && b.ents[b.rsel].dir && b.ents[b.rsel].name != "..") path = path_join(b.cwd, b.ents[b.rsel].name);
    busy("Restore", "Looking at " + path + "...");
    BackupInfo info;
    std::string err;
    if (!inspect_backup_folder(*b.r, path, info, err) && !(b.reconnect() && inspect_backup_folder(*b.r, path, info, err))) {
        message("Restore", err, false, C_ERR);
        return;
    }
    if (info.kind == BackupInfo::NONE) {
        message("Restore", "There is no NetSave backup in " + path + ".\n\nHighlight a game folder (like \"CUSA12345 - Game\") or one of the dated folders inside it, then press square.");
        return;
    }
    std::string snap = path, when = path_basename(path);
    if (info.kind == BackupInfo::GAME) {
        std::vector<Item> si;
        for (size_t k = 0; k < info.snapshots.size(); k++) {
            Item i;
            i.text = nice_when(info.snapshots[k].when);
            i.sub = k == 0 ? "Newest" : "";
            si.push_back(i);
        }
        int c = menu("Restore", "Which backup of " + path_basename(path) + "?", si);
        if (c < 0) return;
        snap = info.snapshots[c].path;
        when = info.snapshots[c].when;
        BackupInfo m;
        read_backup_manifest(*b.r, snap, m);
        if (!m.user_hex.empty()) info.user_hex = m.user_hex;
        if (info.title_id.empty()) info.title_id = m.title_id;
    }
    if (info.title_id.empty() || !is_title_id(info.title_id)) {
        std::string t;
        if (!input("Which game is this? Title ID, e.g. CUSA12345", t)) return;
        info.title_id = trim(t);
        if (!is_title_id(info.title_id)) { message("Restore", "That is not a title ID.", false, C_ERR); return; }
    }
    info.title_id = info.title_id.substr(0, 9);
    std::string gname = game_name(info.title_id);
    std::string label = gname.empty() ? info.title_id : gname;
    if (!info.user_hex.empty() && info.user_hex != b.user.hex) {
        if (!message("Restore", "This backup came from a different PS4 user (" + info.user_hex + "). Encrypted saves are tied to the user and console "
                                "they came from, so the game will probably refuse it.\n\nRestore it into " + b.user.name + " anyway?", true, C_WARN))
            return;
    }
    if (!message("Restore", "Replace " + b.user.name + "'s save for " + label + " with the backup from " + nice_when(when) +
                            "?\n\nClose the game first. The current save is copied to " + platform_data_dir() + "/undo before anything changes.",
                 true, C_WARN))
        return;
    JobProgress prog;
    ServerConfig s = b.s;
    PsUser u = b.user;
    std::string tid = info.title_id;
    run_job("Restore", prog, [&]() { run_restore(s, snap, tid, u, prog); });
    b.load_saves();
    b.reconnect();
}

static void browse_new_folder(Browser& b)
{
    std::string name;
    if (!input("New folder in " + b.cwd, name)) return;
    name = sanitize_name(trim(name));
    if (name.empty()) return;
    std::string p = path_join(b.cwd, name);
    if (!b.r->mkdir(p)) { message("New folder", "Could not create " + p + ": " + b.r->error(), false, C_ERR); return; }
    b.load(b.cwd);
    for (size_t i = 0; i < b.ents.size(); i++) if (b.ents[i].name == name) b.rsel = (int)i;
}

static void browse_screen(int sidx)
{
    Browser b;
    b.sidx = sidx;
    b.s = g_cfg.servers[sidx];
    if (!pick_user("Browse", "Whose saves?", b.user)) return;
    busy("Connecting", "Connecting to " + server_desc(b.s) + "...");
    if (!b.reconnect()) { message("Could not connect", b.r->error(), false, C_ERR); return; }
    std::string start = b.s.base.empty() ? b.r->home() : b.s.base;
    if (start.empty() || start[0] != '/') start = "/" + start;
    if (!b.load(start) && !b.load(b.r->home()) && !b.load("/")) { message("Could not read the server", b.list_err, false, C_ERR); return; }
    busy("Browse", "Reading saves for " + b.user.name + "...");
    b.load_saves();

    const int GAP = 60, PW = (CONTENT_W - GAP) / 2, RX = MX + PW + GAP;
    for (;;) {
        std::vector<Item> li, ri;
        int nchk = 0;
        for (size_t i = 0; i < b.titles.size(); i++) {
            Item x;
            x.checkable = true;
            x.checked = b.chk[i];
            x.text = b.titles[i].name;
            x.sub = b.titles[i].title_id;
            x.right = human_size(b.titles[i].bytes);
            li.push_back(x);
            nchk += b.chk[i] ? 1 : 0;
        }
        for (auto& e : b.ents) {
            Item x;
            if (e.name == "..") { x.text = ".."; x.sub = "up one folder"; x.color = C_DIM; }
            else if (e.dir) {
                x.text = e.name + "/";
                if (is_title_id(e.name)) { x.sub = "game backups"; x.color = C_ACCENT; }
                else if (e.name.size() == 17 && e.name[10] == '_' && e.name[4] == '-') { x.sub = "backup " + nice_when(e.name); x.color = C_ACCENT; }
            } else { x.text = e.name; x.right = human_size(e.size); x.color = C_DIM; }
            ri.push_back(x);
        }
        std::string hints = b.focus == 0
            ? (nchk ? "x:tick|s:back up ticked here|t:switch user|o:close" : "x:tick|s:back up this game here|t:switch user|o:close")
            : "x:open|s:restore to ps4|t:new folder|o:up";
        ui_begin_frame();
        draw_chrome("Browse", hints);
        // pane headers
        int hy = BODY_Y - 40;
        uint32_t lc = b.focus == 0 ? C_ACCENT : C_FAINT, rc = b.focus == 1 ? C_ACCENT : C_FAINT;
        ui_text(MX, hy, "ps4", 22, lc, F_MONO_BOLD);
        ui_text(MX, hy + 32, b.user.name + strf("  -  %d games%s", (int)b.titles.size(), nchk ? strf(", %d ticked", nchk).c_str() : ""), 26,
                b.focus == 0 ? C_TEXT : C_DIM, F_MONO, PW);
        ui_text(RX, hy, lower(proto_name(b.s.proto)) + " " + b.s.host, 22, rc, F_MONO_BOLD, PW);
        ui_text(RX, hy + 32, b.cwd, 26, b.focus == 1 ? C_TEXT : C_DIM, F_MONO, PW);
        ui_fill(MX, hy + 80, PW, b.focus == 0 ? 3 : 1, b.focus == 0 ? C_ACCENT : C_RULE);
        ui_fill(RX, hy + 80, PW, b.focus == 1 ? 3 : 1, b.focus == 1 ? C_ACCENT : C_RULE);
        ui_fill(MX + PW + GAP / 2, hy, 1, FOOT_Y - hy - 30, C_RULE);
        int ly = hy + 100, lh = FOOT_Y - ly - 20;
        if (li.empty()) ui_text(MX + 30, ly + 30, "no save data for this user.", 28, C_DIM);
        draw_list(li, b.focus == 0 ? b.lsel : -1, b.lscroll, MX, ly, PW, lh);
        if (!b.list_err.empty()) ui_text(RX + 30, ly + 30, b.list_err, 24, C_ERR, F_MONO, PW - 60);
        else if (ri.empty()) ui_text(RX + 30, ly + 30, "empty folder.", 28, C_DIM);
        draw_list(ri, b.focus == 1 ? b.rsel : -1, b.rscroll, RX, ly, PW, lh);
        ui_end_frame();

        uint32_t k = ui_buttons();
        int& sel = b.focus == 0 ? b.lsel : b.rsel;
        int n = b.focus == 0 ? (int)li.size() : (int)ri.size();
        if (k & BTN_LEFT) b.focus = 0;
        if (k & BTN_RIGHT) b.focus = 1;
        if (n > 0) {
            if (k & BTN_UP) sel = (sel + n - 1) % n;
            if (k & BTN_DOWN) sel = (sel + 1) % n;
            if (k & BTN_L1) sel = std::max(0, sel - 8);
            if (k & BTN_R1) sel = std::min(n - 1, sel + 8);
        }
        if (b.focus == 0) {
            if (k & BTN_CIRCLE) { b.remember_folder(); return; }
            if (k & BTN_CROSS && n > 0) b.chk[b.lsel] = !b.chk[b.lsel];
            if (k & BTN_SQUARE) browse_backup(b);
            if (k & BTN_TRIANGLE) {
                PsUser u;
                if (pick_user("Browse", "Whose saves?", u)) { b.user = u; busy("Browse", "Reading saves for " + u.name + "..."); b.load_saves(); }
            }
        } else {
            bool up = (k & BTN_CIRCLE) || (k & BTN_CROSS && n > 0 && b.ents[b.rsel].name == "..");
            if (up) {
                if (b.cwd == "/") { if (k & BTN_CIRCLE) b.focus = 0; }
                else {
                    std::string from = path_basename(b.cwd);
                    busy("Browse", "Opening " + path_dirname(b.cwd) + "...");
                    if (b.load(path_dirname(b.cwd)))
                        for (size_t i = 0; i < b.ents.size(); i++) if (b.ents[i].name == from) b.rsel = (int)i;
                }
            } else if (k & BTN_CROSS && n > 0 && b.ents[b.rsel].dir) {
                std::string to = path_join(b.cwd, b.ents[b.rsel].name);
                busy("Browse", "Opening " + to + "...");
                if (!b.load(to)) { message("Could not open the folder", b.list_err, false, C_ERR); b.list_err.clear(); }
            }
            if (k & BTN_SQUARE) browse_restore(b);
            if (k & BTN_TRIANGLE) browse_new_folder(b);
        }
    }
}

// ---------------------------------------------------------------- help

static void help_screen()
{
    message("Help",
            "How it works\n"
            "PS4 NetSave copies the save files from /user/home/<user>/savedata on this PS4 to a network share "
            "(SMB, FTP, SFTP or NFS). Open a server from browse: your saves are on the left, the server's folders on the right. "
            "Go into the folder you want, then press square on a game to back it up there. Each backup goes into its own dated "
            "folder, so older backups are kept. To restore, highlight a game folder or a dated folder on the right and press square.\n"
            "\n"
            "Encryption\n"
            "PS4 saves are encrypted, and the key file is sealed to this console. The files are copied exactly as they are, "
            "so a backup restores on THIS PS4 for the SAME user. It cannot be opened on a PC or moved to another console.\n"
            "\n"
            "Tips\n"
            "- Close the game before a backup or restore.\n"
            "- Restore keeps a safety copy of the current save in " + platform_data_dir() + "/undo.\n"
            "- NFS servers may need the 'insecure' export option.\n"
            "- A log is written to " + platform_data_dir() + "/log.txt.\n"
            "\n"
            "Version " APP_VERSION);
}

// ---------------------------------------------------------------- home

static int home_menu(int sel)
{
#ifdef __PS4__
    const int n = 3;   // leave with the PS button
#else
    const int n = 4;
#endif
    const char* names[4] = {"browse", "servers", "help", "exit"};
    const char* subs[4] = {"ps4 saves on the left, the server on the right", "find a share on your network, or add one",
                           "how it works, and what it can't do", "quit"};
    std::vector<PsUser> users = platform_users();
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
        // Status column
        int x = 1240, sy = 210;
        const ServerConfig* srv = active_server();
        auto row = [&](const char* k, const std::string& v, uint32_t c) {
            ui_text(x, sy, k, 22, C_FAINT);
            ui_text(x, sy + 32, v, 26, c, F_MONO, SCREEN_W - MX - x);
            sy += 100;
        };
        ui_fill(x - 50, 200, 1, 500, C_RULE);
        row("server", srv ? server_desc(*srv) : "none yet, pick one in servers", srv ? C_TEXT : C_WARN);
        row("protocol", srv ? lower(proto_name(srv->proto)) : "-", C_TEXT);
        row("this ps4", g_net.ok ? g_net.ip_str : "not connected", g_net.ok ? C_TEXT : C_ERR);
        std::string un;
        for (auto& u : users) un += (un.empty() ? "" : ", ") + u.name;
        row("users", un.empty() ? "-" : un, C_TEXT);
        ui_end_frame();
        uint32_t b = ui_buttons();
        if (b & BTN_UP) sel = (sel + n - 1) % n;
        if (b & BTN_DOWN) sel = (sel + 1) % n;
        if (b & BTN_CROSS) return sel;
    }
}

// ---------------------------------------------------------------- main

int main()
{
    setvbuf(stdout, NULL, _IONBF, 0);
    std::string err;
#ifdef __PS4__
    const std::string fonts = "/app0/assets/fonts";
#else
    const std::string fonts = "assets/fonts";
#endif
    // Fonts first: /app0 disappears from view once platform_init() escapes the sandbox.
    std::string uerr;
    bool fonts_ok = ui_load_fonts(fonts, uerr);
    bool ok = platform_init(err);
    log_init(path_join(platform_data_dir(), "log.txt"));
    if (!fonts_ok) logf("Font load before jailbreak failed: %s", uerr.c_str());
    if (!ui_init(fonts, uerr)) {
        logf("UI init failed: %s", uerr.c_str());
        platform_notify("PS4 NetSave: " + uerr);
        return 1;
    }
    if (!ok) {
        logf("Platform init failed: %s", err.c_str());
        message("Cannot start", err, false, C_ERR);
        return 1;
    }
    platform_net_info(g_net);
    config_load(g_cfg);
    for (auto& u : platform_users()) if (u.id == platform_initial_user()) savedb_log_schema(u);

    int sel = 0;
    for (;;) {
        int c = home_menu(sel);
        if (c >= 0) sel = c;
        if (c == 0) {
            if (active_server()) browse_screen(g_cfg.active);
            else {
                message("No server yet", "First pick a server. The next screen can scan your network for shares.");
                servers_screen();
            }
        }
        else if (c == 1) servers_screen();
        else if (c == 2) help_screen();
        else if (c == 3) break;
        platform_net_info(g_net);
    }
    ui_shutdown();
    platform_shutdown();
    return 0;
}
