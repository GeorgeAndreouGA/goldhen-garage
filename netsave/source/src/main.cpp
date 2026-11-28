// PS4 NetSave - back up PS4 save data to SMB / FTP / SFTP / NFS shares on the local network.
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include <functional>
#include <memory>

#include "common.h"
#include "platform.h"
#include "ui.h"
#include "remote.h"
#include "scan.h"
#include "saves.h"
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
    pthread_create(&th, nullptr, [](void* p) -> void* { ((Ctx*)p)->fn(); return nullptr; }, &ctx);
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

// Connects, creates PS4Saves/ and writes a small test file. Returns true if the share is usable.
static bool test_server(const ServerConfig& s, std::string& err)
{
    std::unique_ptr<Remote> r(remote_create(s.proto));
    if (!r->connect(s)) { err = r->error(); return false; }
    std::string root = backup_root(s);
    if (!remote_mkdirs(*r, root)) { err = "Connected, but could not create " + root + ": " + r->error(); return false; }
    std::string msg = "PS4 NetSave write test " + timestamp_now() + "\n";
    std::string tp = path_join(root, ".netsave-test");
    if (!r->open_write(tp) || !r->write(msg.data(), msg.size()) || !r->close_write()) {
        err = "Connected, but could not write a file in " + root + ": " + r->error();
        return false;
    }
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

    std::vector<Item> it(2);
    it[0].text = "Put PS4Saves at the top level";
    it[0].sub = s.proto == Proto::SFTP || s.proto == Proto::FTP ? "Inside the login's home folder" : "Inside the share";
    it[1].text = "Choose a subfolder...";
    it[1].sub = "For example backups/ps4";
    int c = menu("Backup folder", "Where should the PS4Saves folder go?", it);
    if (c < 0) return;
    s.base.clear();
    if (c == 1 && !input("Folder (inside the share), e.g. backups/ps4", s.base)) return;

    std::string name = hostname.empty() ? s.host : hostname;
    s.label = name + " " + proto_name(s.proto) + (s.share.empty() ? "" : " " + s.share);

    busy("Testing", "Connecting to " + server_desc(s) + "...");
    std::string err;
    bool works = test_server(s, err);
    if (!works && !message("Connection test failed", err + "\n\nSave this server anyway?", true, C_ERR)) return;
    // Replace an existing entry for the same place, otherwise add.
    int idx = -1;
    for (size_t i = 0; i < g_cfg.servers.size(); i++) {
        auto& o = g_cfg.servers[i];
        if (o.host == s.host && o.proto == s.proto && o.share == s.share && o.base == s.base) idx = (int)i;
    }
    if (idx < 0) { g_cfg.servers.push_back(s); idx = (int)g_cfg.servers.size() - 1; }
    else g_cfg.servers[idx] = s;
    g_cfg.active = idx;
    config_save(g_cfg);
    if (works) message("Connected", "Backups will go to " + server_desc(s) + "/PS4Saves\n\nThis server is now selected.", false, C_OK);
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
    pthread_create(&th, nullptr, [](void* p) -> void* { run_scan(*(ScanState*)p); return nullptr; }, &st);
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
        int c = menu("Servers", "", it, start);
        if (c < 0) return;
        start = c;
        if (c == 0) { scan_screen(); continue; }
        if (c == 1) { add_by_ip(); continue; }
        int idx = c - 2;
        std::vector<Item> act(4);
        act[0].text = "Use this server";
        act[1].text = "Test connection";
        act[2].text = "Change login / folder";
        act[3].text = "Remove";
        act[3].color = C_ERR;
        int a = menu(g_cfg.servers[idx].label, server_desc(g_cfg.servers[idx]), act);
        if (a == 0) { g_cfg.active = idx; config_save(g_cfg); return; }
        if (a == 1) {
            busy("Testing", "Connecting to " + server_desc(g_cfg.servers[idx]) + "...");
            std::string err;
            if (test_server(g_cfg.servers[idx], err)) message("Connection test", "Works. The PS4 can write to " + backup_root(g_cfg.servers[idx]) + ".", false, C_OK);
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

static bool need_server()
{
    if (active_server()) return true;
    message("No server yet", "First choose where backups should go. The next screen can scan your network for shares.");
    servers_screen();
    return active_server() != nullptr;
}

// ---------------------------------------------------------------- backup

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

static void backup_screen()
{
    if (!need_server()) return;
    PsUser user;
    if (!pick_user("Back up", "Whose saves?", user)) return;
    busy("Back up", "Reading saves for " + user.name + "...");
    std::vector<SaveTitle> titles = saves_for_user(user);
    if (titles.empty()) { message("Back up", user.name + " has no save data on this PS4."); return; }
    std::vector<bool> chk(titles.size(), true);
    int sel = 0;
    for (;;) {
        std::vector<Item> it;
        uint64_t total = 0;
        int n = 0;
        for (size_t i = 0; i < titles.size(); i++) {
            Item x;
            x.checkable = true;
            x.checked = chk[i];
            x.text = titles[i].name;
            x.sub = titles[i].title_id + strf("  -  %d file(s)", titles[i].files);
            x.right = human_size(titles[i].bytes);
            it.push_back(x);
            if (chk[i]) { total += titles[i].bytes; n++; }
        }
        std::string heading = strf("%s: %d of %d games selected (%s)", user.name.c_str(), n, (int)titles.size(), human_size(total).c_str());
        std::string hints = "x:tick|s:all / none|t:start backup|o:back";
        bool start = false;
        int c = menu("Back up", heading, it, sel, hints, [&](uint32_t b, int s) {
            sel = s;
            if (b & BTN_SQUARE) {
                bool any = false;
                for (bool v : chk) any |= !v;
                for (size_t i = 0; i < chk.size(); i++) chk[i] = any;
                return true;
            }
            if (b & BTN_TRIANGLE) { start = true; return true; }
            return false;
        });
        if (c == -1) return;
        if (c >= 0) { chk[c] = !chk[c]; sel = c; continue; }
        if (!start) continue;
        std::vector<SaveTitle> pick;
        for (size_t i = 0; i < titles.size(); i++) if (chk[i]) pick.push_back(titles[i]);
        if (pick.empty()) { message("Back up", "Tick at least one game first."); continue; }
        const ServerConfig s = *active_server();
        if (!message("Back up", strf("Back up %d game(s), %s, to %s?\n\nClose any running game first, so its save is not changing while it is copied.",
                                    (int)pick.size(), human_size(total).c_str(), server_desc(s).c_str()), true))
            continue;
        JobProgress prog;
        run_job("Back up", prog, [&]() { run_backup(s, user, pick, prog); });
        return;
    }
}

// ---------------------------------------------------------------- restore

static void restore_screen()
{
    if (!need_server()) return;
    const ServerConfig s = *active_server();
    busy("Restore", "Connecting to " + server_desc(s) + "...");
    std::unique_ptr<Remote> r(remote_create(s.proto));
    if (!r->connect(s)) { message("Restore", "Could not connect: " + r->error(), false, C_ERR); return; }
    std::vector<std::string> folders;
    std::string err;
    if (!list_backup_users(*r, s, folders, err) || folders.empty()) {
        message("Restore", folders.empty() && err.empty() ? "No backups on this server yet." : err);
        return;
    }
    std::string ufolder;
    if (folders.size() == 1) ufolder = folders[0];
    else {
        std::vector<Item> it;
        for (auto& f : folders) { Item i; i.text = f; it.push_back(i); }
        int c = menu("Restore", "Backups from which user?", it);
        if (c < 0) return;
        ufolder = folders[c];
    }
    std::string upath = path_join(backup_root(s), ufolder);
    busy("Restore", "Reading backups...");
    std::vector<RemoteTitle> titles;
    if (!list_backup_titles(*r, upath, titles, err)) { message("Restore", err, false, C_ERR); return; }
    if (titles.empty()) { message("Restore", "No game backups in " + upath + "."); return; }
    int tsel = 0;
    for (;;) {
        std::vector<Item> it;
        for (auto& t : titles) {
            Item i;
            std::string installed = game_name(t.title_id);   // proper name if the game is installed
            i.text = !installed.empty() ? installed : t.label.size() > 12 ? t.label.substr(12) : t.label;
            i.sub = t.title_id;
            it.push_back(i);
        }
        int c = menu("Restore", "Which game? (" + ufolder + ")", it, tsel);
        if (c < 0) return;
        tsel = c;
        const RemoteTitle& t = titles[c];
        std::vector<RemoteSnapshot> snaps;
        busy("Restore", "Reading backups of " + t.label + "...");
        if (!list_snapshots(*r, t.path, snaps, err)) { message("Restore", err, false, C_ERR); continue; }
        if (snaps.empty()) { message("Restore", "This folder has no backups in it."); continue; }
        std::vector<Item> si;
        for (size_t k = 0; k < snaps.size(); k++) {
            Item i;
            std::string w = snaps[k].when;
            // 2026-11-27_221500 -> 2026-11-27 22:15:00
            if (w.size() == 17 && w[10] == '_') w = w.substr(0, 10) + "  " + w.substr(11, 2) + ":" + w.substr(13, 2) + ":" + w.substr(15, 2);
            i.text = w;
            i.sub = k == 0 ? "Newest" : "";
            si.push_back(i);
        }
        int sc = menu("Restore", "Which backup of " + it[c].text + "?", si);
        if (sc < 0) continue;
        PsUser target;
        if (!pick_user("Restore", "Restore into which PS4 user?", target)) continue;
        if (ufolder.size() < 8 || ufolder.substr(ufolder.size() - 8) != target.hex) {
            if (!message("Restore", "This backup came from a different user (" + ufolder + "). Encrypted saves are tied to the user and console they came from, so the game will probably refuse it.\n\nRestore anyway?", true, C_WARN))
                continue;
        }
        if (!message("Restore", "Replace " + target.name + "'s save for " + it[c].text + " with the backup from " + si[sc].text +
                                    "?\n\nClose the game first. The current save is copied to " + platform_data_dir() + "/undo before anything changes.",
                     true, C_WARN))
            continue;
        r->disconnect();
        JobProgress prog;
        std::string path = snaps[sc].path, tid = t.title_id;
        run_job("Restore", prog, [&]() { run_restore(s, path, tid, target, prog); });
        return;
    }
}

// ---------------------------------------------------------------- help

static void help_screen()
{
    message("Help",
            "How it works\n"
            "PS4 NetSave copies the save files from /user/home/<user>/savedata on this PS4 to a network share "
            "(SMB, FTP, SFTP or NFS). Each backup goes into its own dated folder, so older backups are kept.\n"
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
    const int n = 4;   // leave with the PS button
#else
    const int n = 5;
#endif
    const char* names[5] = {"back up", "restore", "servers", "help", "exit"};
    const char* subs[5] = {"copy saves from this ps4 to the server", "put a backup back on this ps4",
                           "find a share on your network, or add one", "how it works, and what it can't do", "quit"};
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

    int sel = 0;
    for (;;) {
        int c = home_menu(sel);
        if (c >= 0) sel = c;
        if (c == 0) backup_screen();
        else if (c == 1) restore_screen();
        else if (c == 2) servers_screen();
        else if (c == 3) help_screen();
        else if (c == 4) break;
        platform_net_info(g_net);
    }
    ui_shutdown();
    platform_shutdown();
    return 0;
}
