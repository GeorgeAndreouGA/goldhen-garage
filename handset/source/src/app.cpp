#include "app.h"
#include "platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>
#include <algorithm>
#include <atomic>
#include <exception>
#include <map>

#include "../third_party/cJSON.h"

#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STBI_NO_SIMD    // pictures are shrunk to thumbnails: the plain decoder is fast enough and needs no 16-byte aligned stack
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#include "../third_party/stb_image.h"

App g;

double now_s()
{
    static const double t0 = platform_monotonic();
    return platform_monotonic() - t0;
}

std::string clock_hhmm()
{
    time_t t = time(nullptr) + (time_t)g.tz_min * 60;
    struct tm tmv;
    gmtime_r(&t, &tmv);
    return strf("%02d:%02d", tmv.tm_hour, tmv.tm_min);
}

void touch_rev() { Lock l(g.m); g.rev++; }

void ev_add(const std::string& text, int colour)
{
    Lock l(g.m);
    Event e;
    e.ts = (int64_t)time(nullptr);
    e.colour = colour;
    e.text = text;
    e.born = now_s();
    g.events.push_back(e);
    while (g.events.size() > 40) g.events.pop_front();
    g.rev++;
    logf("event: %s", text.c_str());
}

std::string make_key()
{
    uint8_t b[4] = {0};
    if (!platform_random(b, 4)) {   // without this every code would be 100000
        logf("the system gave no random number, the code is made from the clock");
        uint64_t t = (uint64_t)(platform_monotonic() * 1e9) ^ ((uint64_t)time(nullptr) << 20);
        for (int i = 0; i < 4; i++) b[i] = (uint8_t)((t * 2654435761u) >> (24 + i * 8));
    }
    uint32_t v = ((uint32_t)b[0] << 24 | b[1] << 16 | b[2] << 8 | b[3]) % 900000u + 100000u;   // 100000..999999
    return strf("%06u", v);
}

void app_new_key()
{
    Lock l(g.m);
    g.key = make_key();
    g.clients.clear();
    g.rev++;
}

void app_init(const std::string& ip, int port)
{
    std::string fw = platform_fw_version(), key = make_key();
    int tz = platform_utc_offset_minutes();
    double started = now_s();
    {
        Lock l(g.m);   // the web server is already answering
        g.started = started;
        g.ip = ip;
        g.port = port;
        g.fw = fw;
        g.key = key;
        if (!g.tz_known) g.tz_min = tz;   // a phone that signs in gives its own
    }
    notes_load();
}

// ---------------------------------------------------------------- titles

static uint32_t rd32(const unsigned char* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }
static uint16_t rd16(const unsigned char* p) { return (uint16_t)(p[0] | (p[1] << 8)); }

static bool sfo_string(const std::string& d, const char* key, std::string& out)
{
    if (d.size() < 20) return false;
    const unsigned char* b = (const unsigned char*)d.data();
    if (memcmp(b, "\0PSF", 4) != 0) return false;
    uint32_t keys = rd32(b + 8), data = rd32(b + 12), n = rd32(b + 16);
    for (uint32_t i = 0; i < n; i++) {
        size_t e = 20 + (size_t)i * 16;
        if (e + 16 > d.size()) return false;
        uint16_t koff = rd16(b + e);
        uint32_t len = rd32(b + e + 4), doff = rd32(b + e + 12);
        size_t kp = (size_t)keys + koff;
        if (kp >= d.size()) return false;
        if (strcmp((const char*)b + kp, key) != 0) continue;
        size_t dp = (size_t)data + doff;
        if (dp + len > d.size()) return false;
        out.assign((const char*)b + dp, len);
        while (!out.empty() && out.back() == 0) out.pop_back();
        return true;
    }
    return false;
}

static bool sfo_uint(const std::string& d, const char* key, uint32_t& out)
{
    if (d.size() < 20) return false;
    const unsigned char* b = (const unsigned char*)d.data();
    if (memcmp(b, "\0PSF", 4) != 0) return false;
    uint32_t keys = rd32(b + 8), data = rd32(b + 12), n = rd32(b + 16);
    for (uint32_t i = 0; i < n; i++) {
        size_t e = 20 + (size_t)i * 16;
        if (e + 16 > d.size()) return false;
        uint16_t koff = rd16(b + e), fmt = rd16(b + e + 2);
        uint32_t len = rd32(b + e + 4), doff = rd32(b + e + 12);
        size_t kp = (size_t)keys + koff;
        if (kp >= d.size()) return false;
        if (strcmp((const char*)b + kp, key) != 0) continue;
        size_t dp = (size_t)data + doff;
        if (fmt != 0x0404 || len != 4 || dp + 4 > d.size()) return false;
        out = rd32(b + dp);
        return true;
    }
    return false;
}

static bool looks_like_title_id(const std::string& s)
{
    if (s.size() != 9) return false;
    for (int i = 0; i < 4; i++) if (s[i] < 'A' || s[i] > 'Z') return false;
    for (int i = 4; i < 9; i++) if (s[i] < '0' || s[i] > '9') return false;
    return true;
}

static bool launchable_category(const std::string& c)
{
    // gd = digital game or homebrew app, gde/gdk/... = other game flavours. gdd is a system daemon, gp patch, ac add-on.
    return c.size() >= 2 && c[0] == 'g' && c[1] == 'd' && c != "gdd";
}

static std::string lower(std::string s) { for (auto& c : s) c = (char)tolower((unsigned char)c); return s; }

// The folder of a title under <kind> ("app", "patch", "addcont"): on the console's own drive, or on USB extended
// storage. "" if neither has it.
static std::string title_dir(const char* kind, const std::string& id)
{
    for (const char* store : {"/user", "/mnt/ext0/user", "/mnt/ext1/user"}) {
        std::string d = platform_path(path_join(path_join(store, kind), id));
        if (local_is_dir(d)) return d;
    }
    return "";
}

void games_scan(bool force)
{
    {
        Lock l(g.m);
        if (!force && g.games_scanned > 0 && now_s() - g.games_scanned < 30) return;
    }
    std::vector<Game> found;
    bool have_app_root = local_is_dir(platform_path("/user/app"));
    for (auto& root : platform_appmeta_roots()) {
        std::vector<LocalEntry> ents;
        if (!local_list(root, ents)) continue;
        for (auto& e : ents) {
            if (!e.dir || !looks_like_title_id(e.name) || e.name == g.self_title) continue;
            if (have_app_root && title_dir("app", e.name).empty()) continue;   // metadata of something that is no longer installed
            bool dup = false;
            for (auto& f : found) if (f.id == e.name) { dup = true; break; }
            if (dup) continue;
            std::string sfo;
            if (!read_text_file(path_join(path_join(root, e.name), "param.sfo"), sfo)) continue;
            std::string cat, title;
            sfo_string(sfo, "CATEGORY", cat);
            sfo_string(sfo, "TITLE", title);
            if (!launchable_category(cat)) continue;
            for (auto& c : title) if (c == '\n' || c == '\r') c = ' ';
            Game gm;
            gm.id = e.name;
            gm.cat = cat;
            gm.name = title.empty() ? e.name : title;
            gm.dir = path_join(root, e.name);
            found.push_back(gm);
        }
    }
    std::sort(found.begin(), found.end(), [](const Game& a, const Game& b) { return fold_latin(a.name) < fold_latin(b.name); });
    Lock l(g.m);
    // keep icons that were already converted
    for (auto& f : found)
        for (auto& o : g.games)
            if (o.id == f.id && o.icon_ready) { f.icon = o.icon; f.icon_ready = true; break; }
    // Only a different list counts as a change: every phone poll asks for a rescan, and a bumped revision makes the TV and
    // every open phone page redraw.
    bool same = found.size() == g.games.size();
    for (size_t i = 0; same && i < found.size(); i++)
        same = found[i].id == g.games[i].id && found[i].name == g.games[i].name && found[i].cat == g.games[i].cat && found[i].dir == g.games[i].dir;
    g.games = found;
    g.games_scanned = now_s();
    if (!same) g.rev++;
}

// ---- the library copy: versions, patch, add-ons

static uint64_t files_size(const std::string& dir)
{
    std::vector<LocalEntry> ents;
    uint64_t n = 0;
    if (local_list(dir, ents)) for (auto& e : ents) if (!e.dir) n += e.size;
    return n;
}

static std::string sfo_title_in(const std::vector<std::string>& dirs, const std::string& fallback)
{
    for (auto& d : dirs) {
        std::string sfo, t;
        if (read_text_file(path_join(d, "param.sfo"), sfo) || read_text_file(path_join(path_join(d, "sce_sys"), "param.sfo"), sfo)) {
            if (sfo_string(sfo, "TITLE", t) && !t.empty()) { for (auto& c : t) if (c == '\n' || c == '\r') c = ' '; return t; }
        }
    }
    return fallback;
}

static void dump_layout_once(const char* what, const std::string& dir)
{
    // The folder layout for patches and add-ons comes from notes, not from a console. Write what is really there to the log once.
    static std::atomic<int> logged{0};
    if (logged.fetch_add(1) >= 6) return;
    std::vector<LocalEntry> ents;
    if (!local_list(dir, ents)) { logf("layout: %s %s: not readable", what, dir.c_str()); return; }
    std::string s;
    for (size_t i = 0; i < ents.size() && i < 12; i++) s += (i ? ", " : "") + ents[i].name + (ents[i].dir ? "/" : strf(" (%llu)", (unsigned long long)ents[i].size));
    logf("layout: %s %s: %s", what, dir.c_str(), s.c_str());
}

static std::vector<LibEntry> library_scan_now();

std::vector<LibEntry> library_scan(bool fresh)
{
    // Two phones (or one phone page and the app's copy) asking together share one pass over the console's folders.
    static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
    static std::vector<LibEntry> cache;
    static double when = -100;
    Lock l(mu);
    if (!fresh && now_s() - when < 8.0) return cache;
    cache = library_scan_now();
    when = now_s();
    return cache;
}

static std::vector<LibEntry> library_scan_now()
{
    games_scan(true);
    std::vector<Game> list;
    {
        Lock l(g.m);
        list = g.games;
    }
    std::vector<LibEntry> out;
    for (auto& gm : list) {
        LibEntry e;
        e.id = gm.id; e.name = gm.name; e.cat = gm.cat;
        std::string sfo;
        if (read_text_file(path_join(gm.dir, "param.sfo"), sfo)) {
            std::string v;
            if (sfo_string(sfo, "APP_VER", v)) e.app_ver = v;
            if (sfo_string(sfo, "VERSION", v)) e.ver = v;
            uint32_t sv = 0;
            if (sfo_uint(sfo, "SYSTEM_VER", sv) && sv) e.sys_ver = strf("%x.%02x", (sv >> 24) & 0xff, (sv >> 16) & 0xff);
        }
        std::string ap = title_dir("app", gm.id);
        e.size = ap.empty() ? 0 : files_size(ap);
        std::string pd = title_dir("patch", gm.id);
        if (!pd.empty()) {
            e.patch = true;
            e.patch_size = files_size(pd);
            dump_layout_once("patch", pd);
        }
        std::string ad = title_dir("addcont", gm.id);
        std::vector<LocalEntry> labels;
        if (!ad.empty() && local_list(ad, labels)) {
            dump_layout_once("addcont", ad);
            std::sort(labels.begin(), labels.end(), [](const LocalEntry& a, const LocalEntry& b) { return a.name < b.name; });
            for (auto& lb : labels) {
                if (!lb.dir) continue;
                Dlc d;
                d.id = lb.name;
                std::string dir = path_join(ad, lb.name);
                std::vector<std::string> metas = {dir};
                for (auto& root : platform_appmeta_roots()) metas.push_back(path_join(path_join(path_join(root, "addcont"), gm.id), lb.name));
                d.name = sfo_title_in(metas, lb.name);
                d.size = files_size(dir);
                e.dlc.push_back(d);
            }
        }
        out.push_back(e);
    }
    return out;
}

bool game_find(const std::string& id, Game& out)
{
    Lock l(g.m);
    for (auto& x : g.games) if (x.id == id) { out = x; return true; }
    return false;
}

static void* icons_thread(void*)
{
    for (;;) {
        std::string id;
        {
            Lock l(g.m);
            for (auto& x : g.games) if (!x.icon_ready) { id = x.id; break; }
        }
        if (id.empty()) break;
        std::string rgb;
        std::shared_ptr<const std::string> icon;
        if (game_icon_rgb(id, rgb)) icon = std::make_shared<const std::string>(rgb);
        Lock l(g.m);
        for (auto& x : g.games) if (x.id == id) { x.icon = icon; x.icon_ready = true; }
        g.rev++;
    }
    return nullptr;
}

void games_load_icons_async()
{
    static bool running = false;
    static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
    {
        Lock l(mu);
        if (running) return;
        running = true;
    }
    pthread_t th;
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 1 << 20);
    pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&th, &at, [](void*) -> void* {
            for (;;) {
                icons_thread(nullptr);
                sleep(2);   // pick up titles found by a later scan
            }
            return nullptr;
        }, nullptr) != 0) {
        Lock l(mu);
        running = false;
    }
}

bool app_launch(const std::string& id, const std::string& who, std::string& err)
{
    Game gm;
    if (!game_find(id, gm)) { err = "that title isn't installed any more"; return false; }
    {
        Lock l(g.m);
        g.launching = gm.name;
        g.launch_t = now_s();
        g.rev++;
    }
    ev_add("Starting " + gm.name + (who.empty() ? "" : " for " + who), Y);
    bool ok = platform_launch_app(id, err);
    if (!ok) {
        {
            Lock l(g.m);
            g.launching.clear();
            g.rev++;
        }
        ev_add("Couldn't start " + gm.name + ": " + err, R);
    }
    return ok;
}

// ---------------------------------------------------------------- notes

static std::string notes_path() { return path_join(platform_data_dir(), "notes.json"); }

static void notes_save_locked()
{
    cJSON* arr = cJSON_CreateArray();
    for (auto& n : g.notes) {
        cJSON* o = cJSON_CreateObject();
        cJSON_AddNumberToObject(o, "id", n.id);
        cJSON_AddNumberToObject(o, "ts", (double)n.ts);
        cJSON_AddBoolToObject(o, "p", n.from_phone);
        cJSON_AddStringToObject(o, "who", n.who.c_str());
        cJSON_AddStringToObject(o, "text", n.text.c_str());
        cJSON_AddItemToArray(arr, o);
    }
    char* s = cJSON_PrintUnformatted(arr);
    if (s) { write_text_file(notes_path(), s); free(s); }
    cJSON_Delete(arr);
}

void notes_load()
{
    std::string d;
    if (!read_text_file(notes_path(), d)) return;
    cJSON* arr = cJSON_Parse(d.c_str());
    if (!arr) return;
    Lock l(g.m);
    cJSON* o;
    cJSON_ArrayForEach(o, arr) {
        Note n;
        cJSON* v;
        if ((v = cJSON_GetObjectItem(o, "id")) && cJSON_IsNumber(v)) n.id = v->valueint;
        if ((v = cJSON_GetObjectItem(o, "ts")) && cJSON_IsNumber(v)) n.ts = (int64_t)v->valuedouble;
        if ((v = cJSON_GetObjectItem(o, "p")) && cJSON_IsBool(v)) n.from_phone = cJSON_IsTrue(v);
        if ((v = cJSON_GetObjectItem(o, "who")) && cJSON_IsString(v)) n.who = v->valuestring;
        if ((v = cJSON_GetObjectItem(o, "text")) && cJSON_IsString(v)) n.text = v->valuestring;
        if (n.id <= 0 || n.text.empty()) continue;
        g.notes.push_back(n);
        g.next_note = std::max(g.next_note, n.id + 1);
    }
    cJSON_Delete(arr);
}

int note_add(bool from_phone, const std::string& who, const std::string& text)
{
    Lock l(g.m);
    Note n;
    n.id = g.next_note++;
    n.ts = (int64_t)time(nullptr);
    n.from_phone = from_phone;
    n.who = who;
    n.text = text;
    g.notes.push_back(n);
    while (g.notes.size() > 100) g.notes.pop_front();
    notes_save_locked();
    g.rev++;
    return n.id;
}

void note_delete(int id)
{
    Lock l(g.m);
    for (auto it = g.notes.begin(); it != g.notes.end(); ++it)
        if (it->id == id) { g.notes.erase(it); break; }
    notes_save_locked();
    g.rev++;
}

// ---------------------------------------------------------------- phones

std::string pretty_ua(const std::string& ua)
{
    auto has = [&](const char* s) { return ua.find(s) != std::string::npos; };
    if (has("iPhone")) return "iPhone";
    if (has("iPad")) return "iPad";
    size_t a = ua.find("Android");
    if (a != std::string::npos) {
        size_t s = ua.find(';', a), e = ua.find(')', a);
        if (s != std::string::npos && e != std::string::npos && s < e) {
            std::string m = trim(ua.substr(s + 1, e - s - 1));
            size_t sc = m.find(';');
            if (sc != std::string::npos) m = trim(m.substr(0, sc));
            size_t bp = m.find(" Build");
            if (bp != std::string::npos) m = m.substr(0, bp);
            if (!m.empty() && m != "K" && m.size() < 24) return m;
        }
        return "Android phone";
    }
    if (has("Windows")) return "Windows PC";
    if (has("Macintosh")) return "Mac";
    if (has("Linux")) return "Linux PC";
    return "A phone";
}

void client_seen(const std::string& ip, const std::string& ua)
{
    double t = now_s();
    bool joined = false;
    std::string name;
    {
        Lock l(g.m);
        Client* c = nullptr;
        for (auto& x : g.clients) if (x.ip == ip) { c = &x; break; }
        if (!c) {
            g.clients.push_back(Client());
            c = &g.clients.back();
            c->ip = ip;
            c->first_seen = t;
            c->gone = true;
        }
        if (!ua.empty()) c->name = pretty_ua(ua);
        if (c->name.empty()) c->name = "A phone";
        if (c->gone) { joined = true; c->gone = false; name = c->name; g.rev++; }
        c->last_seen = t;
    }
    if (joined) {
        ev_add(name + " connected", G);
        platform_notify("Handset: " + name + " connected");
    }
}

int clients_online()
{
    Lock l(g.m);
    double t = now_s();
    int n = 0;
    for (auto& c : g.clients) if (!c.gone && t - c.last_seen < 8) n++;
    return n;
}

// ---------------------------------------------------------------- folders

std::vector<Root> roots_list(bool with_space)
{
    std::vector<Root> r;
    auto add = [&](const char* id, const char* label, const std::string& path, bool write, bool always) {
        if (!always && !local_is_dir(platform_path(path))) return;
        Root x;
        x.id = id; x.label = label; x.path = path; x.write = write;
        if (with_space) {
            std::string probe = platform_path(path);
            while (!local_is_dir(probe) && probe.size() > 1) probe = path_dirname(probe);
            platform_disk_space(probe, x.free_b, x.total_b);
        }
        r.push_back(x);
    };
    add("inbox", "Handset inbox", "/data/handset/inbox", true, true);
    add("pkg", "Package Installer", "/data/pkg", true, true);
    for (int i = 0; i < 8; i++) add(strf("usb%d", i).c_str(), strf("USB drive %d", i).c_str(), strf("/mnt/usb%d", i), true, false);
    add("photo", "Screenshots", "/user/av_contents/photo", false, false);
    add("video", "Video clips", "/user/av_contents/video", false, false);
    add("data", "Console /data", "/data", true, false);
    return r;
}

bool path_allowed(const std::string& p, bool write)
{
    if (p.empty() || p[0] != '/' || p.size() > 1024) return false;
    if (p.find('\0') != std::string::npos) return false;
    // no ".." segments, no empty segments
    size_t i = 0;
    while (i < p.size()) {
        size_t j = p.find('/', i + 1);
        if (j == std::string::npos) j = p.size();
        std::string seg = p.substr(i + 1, j - i - 1);
        if (seg == ".." || seg == ".") return false;
        if (seg.empty() && j < p.size()) return false;
        i = j;
    }
    for (auto& r : roots_list(false)) {
        if (write && !r.write) continue;
        if (p == r.path || (p.size() > r.path.size() && p.compare(0, r.path.size(), r.path) == 0 && p[r.path.size()] == '/')) return true;
    }
    return false;
}

std::string clean_name(const std::string& n)
{
    std::string o;
    for (unsigned char c : n) {
        if (c < 0x20 || c == '/' || c == '\\' || c == 0x7F) continue;
        o += (char)c;
    }
    o = trim(o);
    while (!o.empty() && o[0] == '.') o.erase(0, 1);
    if (o.size() > 200) {   // too long for the file system: shorten the name but keep the ending (".pkg" is what makes it installable)
        size_t dot = o.rfind('.');
        std::string ext = dot != std::string::npos && o.size() - dot <= 12 ? o.substr(dot) : "";
        size_t cut = 200 - ext.size();
        while (cut > 0 && ((unsigned char)o[cut] & 0xC0) == 0x80) cut--;
        o = o.substr(0, cut) + ext;
    }
    return o.empty() ? "file" : o;
}

// ---------------------------------------------------------------- captures

static bool is_capture(const std::string& n, bool& video)
{
    size_t d = n.rfind('.');
    if (d == std::string::npos) return false;
    std::string e = lower(n.substr(d + 1));
    if (e == "jpg" || e == "jpeg" || e == "png") { video = false; return true; }
    if (e == "mp4" || e == "webm" || e == "m4v" || e == "mov") { video = true; return true; }
    return false;
}

// A console that has taken thousands of captures must not make one request walk for ever: stop after a fixed number of entries.
static void walk_captures(const std::string& real, const std::string& console, int depth, std::vector<Capture>& out, int& budget)
{
    if (budget <= 0) return;
    std::vector<LocalEntry> ents;
    if (!local_list(real, ents)) return;
    for (auto& e : ents) {
        if (--budget <= 0) return;
        std::string rp = path_join(real, e.name), cp = path_join(console, e.name);
        if (e.dir) {
            if (depth < 4) walk_captures(rp, cp, depth + 1, out, budget);
            continue;
        }
        bool video = false;
        if (!is_capture(e.name, video)) continue;
        struct stat st;
        if (stat(rp.c_str(), &st) != 0) continue;
        Capture c;
        c.path = cp; c.name = e.name; c.size = (uint64_t)st.st_size; c.mtime = (int64_t)st.st_mtime; c.video = video;
        out.push_back(c);
    }
}

std::vector<Capture> captures_list(int max, const std::string& kind)
{
    std::vector<Capture> out;
    int budget = 30000;
    const char* trees[] = {"/user/av_contents/photo", "/user/av_contents/video"};
    for (int i = 0; i < 2; i++) {
        const char* t = trees[kind == "video" ? 1 - i : i];   // the tree that holds what was asked for is walked first
        walk_captures(platform_path(t), t, 0, out, budget);
    }
    // the kind is chosen before the list is cut to length: hundreds of newer clips must not crowd out the pictures
    out.erase(std::remove_if(out.begin(), out.end(), [&](const Capture& c) { return (kind == "photo" && c.video) || (kind == "video" && !c.video); }), out.end());
    std::sort(out.begin(), out.end(), [](const Capture& a, const Capture& b) { return a.mtime > b.mtime; });
    if ((int)out.size() > max) out.resize((size_t)max);
    return out;
}

// Pictures are decoded one at a time, whatever the number of phones and requests: a full-size screenshot is 8 MB (33 MB at 4K)
// once decoded, and a list of sixty of them used to start several decoders together on a console with little spare memory.
static bool thumb_decode(const std::string& real, int maxw, int maxh, std::string& out)
{
    struct stat st;
    if (stat(real.c_str(), &st) != 0) return false;
    if (st.st_size <= 0 || st.st_size > 16 * 1024 * 1024) return false;
    std::string d;
    if (!read_text_file(real, d) || d.empty()) return false;
    int w = 0, h = 0, n = 0;
    if (!stbi_info_from_memory((const unsigned char*)d.data(), (int)d.size(), &w, &h, &n)) return false;
    if (w <= 0 || h <= 0 || (int64_t)w * h > 9000000) return false;   // 4K is 8.3 million pixels
    unsigned char* px = stbi_load_from_memory((const unsigned char*)d.data(), (int)d.size(), &w, &h, &n, 4);
    if (!px) return false;
    d.clear(); d.shrink_to_fit();
    double sc = std::min((double)maxw / w, (double)maxh / h);
    if (sc > 1.0) sc = 1.0;
    int dw = std::max(1, (int)(w * sc + 0.5)), dh = std::max(1, (int)(h * sc + 0.5));
    // area average: every source pixel adds to the destination pixel it falls in
    std::vector<uint32_t> acc((size_t)dw * dh * 3, 0), cnt((size_t)dw * dh, 0);
    for (int y = 0; y < h; y++) {
        int dy = (int)((int64_t)y * dh / h);
        for (int x = 0; x < w; x++) {
            const unsigned char* q = px + ((size_t)y * w + x) * 4;
            int dx = (int)((int64_t)x * dw / w);
            size_t di = (size_t)dy * dw + dx;
            unsigned a = q[3];
            acc[di * 3 + 0] += (q[0] * a + 255 * (255 - a)) / 255;
            acc[di * 3 + 1] += (q[1] * a + 255 * (255 - a)) / 255;
            acc[di * 3 + 2] += (q[2] * a + 255 * (255 - a)) / 255;
            cnt[di]++;
        }
    }
    stbi_image_free(px);
    out.assign(4 + (size_t)dw * dh * 3, '\0');
    out[0] = (char)(dw & 255); out[1] = (char)(dw >> 8); out[2] = (char)(dh & 255); out[3] = (char)(dh >> 8);
    for (size_t i = 0; i < (size_t)dw * dh; i++)
        for (int c = 0; c < 3; c++) out[4 + i * 3 + c] = (char)(cnt[i] ? acc[i * 3 + c] / cnt[i] : 255);
    return true;
}

bool thumb_rgb(const std::string& real, int maxw, int maxh, std::string& out)
{
    static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;        // the cache
    static pthread_mutex_t decode_mu = PTHREAD_MUTEX_INITIALIZER; // one decoder at a time
    static std::map<std::string, std::string> cache;
    struct stat st;
    if (stat(real.c_str(), &st) != 0) return false;
    std::string key = strf("%s|%lld|%d|%d", real.c_str(), (long long)st.st_mtime, maxw, maxh);
    {
        Lock l(mu);
        auto it = cache.find(key);
        if (it != cache.end()) { out = it->second; return true; }
    }
    Lock dec(decode_mu);
    {
        Lock l(mu);   // another request may have made it while this one waited
        auto it = cache.find(key);
        if (it != cache.end()) { out = it->second; return true; }
    }
    try {
        if (!thumb_decode(real, maxw, maxh, out)) return false;
    } catch (const std::exception& e) {   // out of memory: no picture for this one, and the app carries on
        logf("picture %s: %s", real.c_str(), e.what());
        return false;
    }
    Lock l(mu);
    if (cache.size() > 80) cache.clear();
    cache[key] = out;
    return true;
}

bool game_icon_rgb(const std::string& id, std::string& out)
{
    std::string dir;
    {
        Lock l(g.m);
        for (auto& x : g.games) {
            if (x.id != id) continue;
            if (x.icon_ready) {   // the screen already made it: no second decode
                if (!x.icon) return false;
                out = *x.icon;
                return true;
            }
            dir = x.dir;
            break;
        }
    }
    if (dir.empty()) return false;
    return thumb_rgb(path_join(dir, "icon0.png"), 128, 128, out);
}

// ---------------------------------------------------------------- transfers

int transfer_begin(const std::string& name, const std::string& where, const std::string& who, uint64_t total, uint64_t at)
{
    Lock l(g.m);
    for (auto& t : g.transfers)   // a resumed upload carries on in its old row
        if (!t.finished && t.name == name && t.where == where && t.total == total) {
            t.failed = false; t.err.clear(); t.done = at; t.t_last = now_s(); g.rev++;
            return t.id;
        }
    Transfer t;
    t.id = g.next_transfer++;
    t.name = name; t.where = where; t.who = who; t.total = total; t.done = at;
    t.t0 = t.t_last = now_s();
    g.transfers.push_back(t);
    while (g.transfers.size() > 12) g.transfers.erase(g.transfers.begin());
    g.rev++;
    return t.id;
}

void transfer_progress(int id, uint64_t done)
{
    Lock l(g.m);
    for (auto& t : g.transfers)
        if (t.id == id) { t.done = done; t.failed = false; t.err.clear(); t.t_last = now_s(); g.rev++; }
}

// An upload the phone gave up on (page closed, Wi-Fi gone) sends nothing more: without this it "arrives" for ever.
void transfers_expire()
{
    Lock l(g.m);
    double t = now_s();
    for (auto& x : g.transfers)
        if (!x.finished && !x.failed && t - x.t_last > 60) { x.failed = true; x.err = "the phone stopped sending"; x.t_last = t; g.rev++; }
}

void transfer_forget(const std::string& name, const std::string& where, uint64_t total)
{
    Lock l(g.m);
    for (size_t i = g.transfers.size(); i-- > 0;) {
        const Transfer& x = g.transfers[i];
        if (!x.finished && x.name == name && x.where == where && x.total == total) { g.transfers.erase(g.transfers.begin() + i); g.rev++; }
    }
}

void transfer_end(int id, bool ok, const std::string& err, const std::string& final_path)
{
    std::string name, who, where;
    uint64_t total = 0;
    {
        Lock l(g.m);
        for (auto& t : g.transfers)
            if (t.id == id) {
                t.finished = ok; t.failed = !ok; t.err = err; t.path = final_path; t.t_last = now_s();
                if (ok) t.done = t.total;
                name = t.name; who = t.who; where = t.where; total = t.total;
            }
        g.rev++;
    }
    if (ok) {
        ev_add(name + " received (" + human_size(total) + ")", G);
        platform_notify("Handset: received " + name);
    } else {
        ev_add(name + " failed: " + err, R);
    }
}
