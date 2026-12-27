#include "server.h"
#include "app.h"
#include "platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <pthread.h>
#include <signal.h>
#include <atomic>
#include <map>
#include <algorithm>
#include <exception>

#include "../third_party/cJSON.h"

struct Asset { std::string mime, data; };
static std::map<std::string, Asset> g_assets;

// Socket options. OpenOrbis' <sys/socket.h> carries Linux numbers for most SO_* options (SO_REUSEADDR 2, SO_RCVTIMEO 20,
// SO_SNDTIMEO 21), but the console's kernel is FreeBSD, where those numbers mean something else or nothing: the options were
// silently refused, so the port could not be reused after a restart and a phone that went quiet kept a connection for ever.
// These are FreeBSD's own values.
#ifdef __PS4__
#define HS_SO_REUSEADDR 0x0004
#define HS_SO_SNDTIMEO  0x1005
#define HS_SO_RCVTIMEO  0x1006
#define HS_SO_NOSIGPIPE 0x0800
#define HS_MSG_NOSIGNAL 0x20000
#else
#define HS_SO_REUSEADDR SO_REUSEADDR
#define HS_SO_SNDTIMEO  SO_SNDTIMEO
#define HS_SO_RCVTIMEO  SO_RCVTIMEO
#define HS_MSG_NOSIGNAL MSG_NOSIGNAL
#endif

static int set_opt(int fd, int level, int name, const void* v, socklen_t n)
{
    return setsockopt(fd, level, name, v, n);
}

// What each web worker is doing, so a connection that went quiet can be cut even if the socket's own timeouts don't work.
static const int N_WORKERS = 12;
struct Slot { std::atomic<int> fd{-1}; std::atomic<int> state{0}; std::atomic<double> t_start{0}, t_io{0}; std::atomic<int> reaped{0}; };   // state: 0 idle, 1 reading the request, 2 answering
static Slot g_slot[N_WORKERS + 1];

static void io_touch(int fd)
{
    double t = now_s();
    for (int i = 1; i <= N_WORKERS; i++) if (g_slot[i].fd == fd) { g_slot[i].t_io = t; return; }
}

void server_reap()
{
    transfers_expire();
    double t = now_s();
    for (int i = 1; i <= N_WORKERS; i++) {
        Slot& s = g_slot[i];
        int fd = s.fd, st = s.state;
        if (fd < 0 || st == 0 || s.reaped) continue;
        if ((st == 1 && t - s.t_start > 10.0) || t - s.t_io > 60.0) {
            s.reaped = 1;
            logf("web %d: cutting a connection that went quiet (%s)", i, st == 1 ? "no request came" : "no data moved for 60 s");
            shutdown(fd, SHUT_RDWR);
        }
    }
}

void server_add_asset(const std::string& path, const std::string& mime, const std::string& data) { g_assets[path] = Asset{mime, data}; }

// ---------------------------------------------------------------- http plumbing

struct Req {
    int fd = -1;
    std::string ip, method, path, query, ua;
    std::map<std::string, std::string> h;       // lower-case header names
    std::map<std::string, std::string> q;       // query parameters, decoded
    uint64_t clen = 0;
    int status = 0;                             // what was answered, for the log
    std::string body_prefix;                    // body bytes that arrived together with the headers
    std::string body;                           // small bodies, read in full
    uint64_t got = 0;                           // body bytes taken off the socket so far
    bool gone = false;                          // the other side stopped sending
};

static std::string url_decode(const std::string& s, bool plus)
{
    std::string o;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '%' && i + 2 < s.size() + 0 && isxdigit((unsigned char)s[i + 1]) && isxdigit((unsigned char)s[i + 2])) {
            o += (char)strtol(s.substr(i + 1, 2).c_str(), nullptr, 16);
            i += 2;
        } else if (plus && s[i] == '+') o += ' ';
        else o += s[i];
    }
    return o;
}

static void parse_query(const std::string& qs, std::map<std::string, std::string>& out)
{
    size_t i = 0;
    while (i < qs.size()) {
        size_t amp = qs.find('&', i);
        if (amp == std::string::npos) amp = qs.size();
        std::string kv = qs.substr(i, amp - i);
        size_t eq = kv.find('=');
        if (eq == std::string::npos) out[url_decode(kv, true)] = "";
        else out[url_decode(kv.substr(0, eq), true)] = url_decode(kv.substr(eq + 1), true);
        i = amp + 1;
    }
}

static bool send_all(int fd, const void* d, size_t n)
{
    const char* p = (const char*)d;
    while (n > 0) {
        ssize_t w = send(fd, p, n, HS_MSG_NOSIGNAL);   // a phone that hangs up mid-send must never raise SIGPIPE
        if (w < 0) { if (errno == EINTR) continue; return false; }
        if (w == 0) return false;
        io_touch(fd);
        p += w; n -= (size_t)w;
    }
    return true;
}

static const char* status_text(int s)
{
    switch (s) {
    case 200: return "OK"; case 204: return "No Content"; case 206: return "Partial Content"; case 400: return "Bad Request";
    case 401: return "Unauthorized"; case 403: return "Forbidden"; case 404: return "Not Found"; case 409: return "Conflict";
    case 413: return "Payload Too Large"; case 416: return "Range Not Satisfiable"; case 429: return "Too Many Requests";
    case 500: return "Internal Server Error"; case 503: return "Service Unavailable"; case 507: return "Insufficient Storage";
    }
    return "OK";
}

static void respond(Req& r, int status, const std::string& mime, const std::string& body, const std::string& extra = "")
{
    r.status = status;
    std::string h = strf("HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\nConnection: close\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\n%s\r\n",
                         status, status_text(status), mime.c_str(), body.size(), extra.c_str());
    if (!send_all(r.fd, h.data(), h.size())) return;
    if (!body.empty() && r.method != "HEAD") send_all(r.fd, body.data(), body.size());
}

static void respond_json(Req& r, int status, cJSON* j)
{
    char* s = cJSON_PrintUnformatted(j);
    std::string body = s ? s : "{}";
    free(s);
    cJSON_Delete(j);
    respond(r, status, "application/json; charset=utf-8", body);
}

static void respond_err(Req& r, int status, const std::string& msg)
{
    cJSON* j = cJSON_CreateObject();
    cJSON_AddBoolToObject(j, "ok", 0);
    cJSON_AddStringToObject(j, "err", msg.c_str());
    respond_json(r, status, j);
}

static cJSON* ok_json()
{
    cJSON* j = cJSON_CreateObject();
    cJSON_AddBoolToObject(j, "ok", 1);
    return j;
}

static std::string qget(Req& r, const char* k)
{
    auto it = r.q.find(k);
    return it == r.q.end() ? "" : it->second;
}

// ---------------------------------------------------------------- auth

static bool key_ok(const std::string& given)
{
    Lock l(g.m);
    const std::string& want = g.key;
    if (want.empty() || given.size() != want.size()) return false;   // no code made yet (the server starts a moment before it) means nobody gets in
    unsigned diff = 0;
    for (size_t i = 0; i < want.size(); i++) diff |= (unsigned char)(given[i] ^ want[i]);
    return diff == 0;
}

struct Strikes { int n = 0; double until = 0; };
static std::map<std::string, Strikes> g_strikes;
static pthread_mutex_t g_strike_mu = PTHREAD_MUTEX_INITIALIZER;

static bool authorised(Req& r)
{
    std::string k = qget(r, "k");
    if (k.empty()) { auto it = r.h.find("x-handset-key"); if (it != r.h.end()) k = it->second; }
    {
        Lock l(g_strike_mu);
        Strikes& s = g_strikes[r.ip];
        if (s.until > now_s()) { respond_err(r, 429, "too many wrong codes, wait a minute"); return false; }
    }
    if (!key_ok(k)) {
        Lock l(g_strike_mu);
        Strikes& s = g_strikes[r.ip];
        if (++s.n >= 8) { s.until = now_s() + 60; s.n = 0; }
        respond_err(r, 401, "wrong code");
        return false;
    }
    {
        Lock l(g_strike_mu);
        g_strikes[r.ip].n = 0;
    }
    client_seen(r.ip, r.ua);
    return true;
}

static std::string who_is(Req& r) { return pretty_ua(r.ua); }

// ---------------------------------------------------------------- reading a request

static bool read_request(Req& r)
{
    std::string buf;
    char tmp[4096];
    size_t hend = std::string::npos;
    while (hend == std::string::npos) {
        ssize_t n = recv(r.fd, tmp, sizeof(tmp), 0);
        if (n <= 0) return false;
        io_touch(r.fd);
        buf.append(tmp, (size_t)n);
        hend = buf.find("\r\n\r\n");
        if (buf.size() > 16384 && hend == std::string::npos) return false;
    }
    std::string head = buf.substr(0, hend);
    r.body_prefix = buf.substr(hend + 4);
    size_t le = head.find("\r\n");
    std::string line = head.substr(0, le);
    size_t s1 = line.find(' '), s2 = line.rfind(' ');
    if (s1 == std::string::npos || s2 == s1) return false;
    r.got = r.body_prefix.size();
    r.method = line.substr(0, s1);
    std::string target = line.substr(s1 + 1, s2 - s1 - 1);
    size_t qm = target.find('?');
    r.path = url_decode(qm == std::string::npos ? target : target.substr(0, qm), false);
    if (qm != std::string::npos) { r.query = target.substr(qm + 1); parse_query(r.query, r.q); }
    size_t i = le == std::string::npos ? head.size() : le + 2;
    while (i < head.size()) {
        size_t e = head.find("\r\n", i);
        if (e == std::string::npos) e = head.size();
        std::string hl = head.substr(i, e - i);
        size_t c = hl.find(':');
        if (c != std::string::npos) {
            std::string k = hl.substr(0, c);
            for (auto& ch : k) ch = (char)tolower((unsigned char)ch);
            r.h[k] = trim(hl.substr(c + 1));
        }
        i = e + 2;
    }
    auto cl = r.h.find("content-length");
    if (cl != r.h.end()) r.clen = strtoull(cl->second.c_str(), nullptr, 10);
    auto ua = r.h.find("user-agent");
    if (ua != r.h.end()) r.ua = ua->second;
    return true;
}

// Reads exactly n body bytes (the part that came with the headers first), handing them to sink in pieces.
template <class Sink>
static bool read_body(Req& r, uint64_t n, Sink sink)
{
    uint64_t left = n;
    if (!r.body_prefix.empty()) {
        size_t take = (size_t)std::min<uint64_t>(left, r.body_prefix.size());
        if (!sink((const uint8_t*)r.body_prefix.data(), take)) return false;
        left -= take;
        r.body_prefix.clear();
    }
    std::vector<uint8_t> buf(64 * 1024);
    while (left > 0) {
        ssize_t k = recv(r.fd, buf.data(), (size_t)std::min<uint64_t>(left, buf.size()), 0);
        if (k <= 0) { r.gone = true; return false; }
        r.got += (uint64_t)k;
        io_touch(r.fd);
        if (!sink(buf.data(), (size_t)k)) return false;
        left -= (uint64_t)k;
    }
    return true;
}

// An answer can be ready before the upload it refuses has arrived (wrong folder, disk full). Closing then resets the
// connection, and the phone sees "the connection dropped" in place of the reason. So the rest is read and thrown away.
static void drain_body(Req& r)
{
    if (r.gone || r.clen <= r.got) return;
    uint64_t left = std::min<uint64_t>(r.clen - r.got, 8u * 1024 * 1024);
    std::vector<uint8_t> buf(64 * 1024);
    while (left > 0) {
        ssize_t k = recv(r.fd, buf.data(), (size_t)std::min<uint64_t>(left, buf.size()), 0);
        if (k <= 0) return;
        io_touch(r.fd);
        left -= (uint64_t)k;
    }
}

static bool read_small_body(Req& r)
{
    if (r.clen > 256 * 1024) return false;
    r.body.clear();
    return read_body(r, r.clen, [&](const uint8_t* d, size_t n) { r.body.append((const char*)d, n); return true; });
}

// ---------------------------------------------------------------- handlers

static cJSON* jstr(const std::string& s) { return cJSON_CreateString(s.c_str()); }

static const char* mime_of(const std::string& name)
{
    size_t d = name.rfind('.');
    std::string e = d == std::string::npos ? "" : name.substr(d + 1);
    for (auto& c : e) c = (char)tolower((unsigned char)c);
    if (e == "jpg" || e == "jpeg") return "image/jpeg";
    if (e == "png") return "image/png";
    if (e == "gif") return "image/gif";
    if (e == "mp4" || e == "m4v") return "video/mp4";
    if (e == "webm") return "video/webm";
    if (e == "mov") return "video/quicktime";
    if (e == "txt" || e == "log" || e == "ini" || e == "json" || e == "md") return "text/plain; charset=utf-8";
    return "application/octet-stream";
}

static void h_hello(Req& r)
{
    std::string tz = qget(r, "tz");
    if (!tz.empty()) {
        Lock l(g.m);
        g.tz_min = atoi(tz.c_str());
        g.tz_known = true;
        g.rev++;
    }
    cJSON* j = ok_json();
    cJSON_AddStringToObject(j, "app", APP_NAME);
    cJSON_AddStringToObject(j, "version", APP_VERSION);
    {
        Lock l(g.m);
        cJSON_AddStringToObject(j, "fw", g.fw.c_str());
        cJSON_AddStringToObject(j, "ip", g.ip.c_str());
        cJSON_AddNumberToObject(j, "port", g.port);
    }
    cJSON_AddStringToObject(j, "you", who_is(r).c_str());
    respond_json(r, 200, j);
}

static void h_state(Req& r)
{
    games_scan(false);
    cJSON* j = ok_json();
    {
    Lock l(g.m);
    cJSON_AddNumberToObject(j, "rev", g.rev);
    cJSON_AddStringToObject(j, "launching", g.launching.c_str());
    double t = now_s();
    int phones = 0;
    for (auto& c : g.clients) if (!c.gone && t - c.last_seen < 8) phones++;
    cJSON_AddNumberToObject(j, "phones", phones);
    cJSON_AddNumberToObject(j, "games", (double)g.games.size());
    cJSON_AddNumberToObject(j, "notes", (double)g.notes.size());
    cJSON* ev = cJSON_AddArrayToObject(j, "events");
    int skip = (int)g.events.size() > 14 ? (int)g.events.size() - 14 : 0;
    int idx = 0;
    for (auto& e : g.events) {
        if (idx++ < skip) continue;
        cJSON* o = cJSON_CreateObject();
        cJSON_AddNumberToObject(o, "t", (double)e.ts);
        cJSON_AddNumberToObject(o, "c", e.colour);
        cJSON_AddStringToObject(o, "s", e.text.c_str());
        cJSON_AddItemToArray(ev, o);
    }
    cJSON* tr = cJSON_AddArrayToObject(j, "transfers");
    for (auto& x : g.transfers) {
        cJSON* o = cJSON_CreateObject();
        cJSON_AddNumberToObject(o, "id", x.id);
        cJSON_AddStringToObject(o, "n", x.name.c_str());
        cJSON_AddStringToObject(o, "w", x.where.c_str());
        cJSON_AddNumberToObject(o, "done", (double)x.done);
        cJSON_AddNumberToObject(o, "total", (double)x.total);
        cJSON_AddBoolToObject(o, "fin", x.finished);
        cJSON_AddBoolToObject(o, "fail", x.failed);
        cJSON_AddStringToObject(o, "err", x.err.c_str());
        cJSON_AddStringToObject(o, "p", x.path.c_str());
        cJSON_AddItemToArray(tr, o);
    }
    }
    respond_json(r, 200, j);
}

static void h_games(Req& r)
{
    games_scan(r.q.count("rescan") > 0);
    games_load_icons_async();   // the TV's halftone icons
    cJSON* j = ok_json();
    cJSON* arr = cJSON_AddArrayToObject(j, "games");
    {
        Lock l(g.m);
        for (auto& x : g.games) {
            cJSON* o = cJSON_CreateObject();
            cJSON_AddStringToObject(o, "id", x.id.c_str());
            cJSON_AddStringToObject(o, "name", x.name.c_str());
            cJSON_AddStringToObject(o, "cat", x.cat.c_str());
            cJSON_AddItemToArray(arr, o);
        }
    }
    respond_json(r, 200, j);
}

// Everything the phone app keeps as its copy: titles with versions, patch and add-ons. "rev" changes whenever any of it does.
static void h_library(Req& r)
{
    std::vector<LibEntry> lib = library_scan(r.q.count("fresh") > 0);
    uint32_t h = 2166136261u;
    auto mix = [&](const std::string& s) { for (unsigned char c : s) { h ^= c; h *= 16777619u; } h ^= 0xff; h *= 16777619u; };
    cJSON* j = ok_json();
    cJSON* arr = cJSON_AddArrayToObject(j, "games");
    for (auto& e : lib) {
        cJSON* o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "id", e.id.c_str());
        cJSON_AddStringToObject(o, "name", e.name.c_str());
        cJSON_AddStringToObject(o, "cat", e.cat.c_str());
        cJSON_AddStringToObject(o, "appVer", e.app_ver.c_str());
        cJSON_AddStringToObject(o, "ver", e.ver.c_str());
        cJSON_AddStringToObject(o, "sysVer", e.sys_ver.c_str());
        cJSON_AddNumberToObject(o, "size", (double)e.size);
        cJSON_AddBoolToObject(o, "patch", e.patch);
        cJSON_AddNumberToObject(o, "patchSize", (double)e.patch_size);
        cJSON* dl = cJSON_AddArrayToObject(o, "dlc");
        mix(e.id); mix(e.name); mix(e.app_ver); mix(e.ver); mix(e.sys_ver); mix(strf("%llu %d %llu", (unsigned long long)e.size, e.patch ? 1 : 0, (unsigned long long)e.patch_size));
        for (auto& d : e.dlc) {
            cJSON* x = cJSON_CreateObject();
            cJSON_AddStringToObject(x, "id", d.id.c_str());
            cJSON_AddStringToObject(x, "name", d.name.c_str());
            cJSON_AddNumberToObject(x, "size", (double)d.size);
            cJSON_AddItemToArray(dl, x);
            mix(d.id); mix(d.name); mix(strf("%llu", (unsigned long long)d.size));
        }
        cJSON_AddItemToArray(arr, o);
    }
    cJSON_AddStringToObject(j, "rev", strf("%08x", h).c_str());
    cJSON_AddStringToObject(j, "app", APP_NAME);
    cJSON_AddStringToObject(j, "version", APP_VERSION);
    {
        Lock l(g.m);
        cJSON* c = cJSON_AddObjectToObject(j, "console");
        cJSON_AddStringToObject(c, "ip", g.ip.c_str());
        cJSON_AddNumberToObject(c, "port", g.port);
        cJSON_AddStringToObject(c, "fw", g.fw.c_str());
    }
    respond_json(r, 200, j);
}

// No code needed: lets the phone app tell a Handset from any other web server while it looks for the console.
static void h_ping(Req& r)
{
    respond(r, 200, "application/json", strf("{\"app\":\"%s\",\"version\":\"%s\"}", APP_NAME, APP_VERSION));
}

static void h_launch(Req& r)
{
    if (!read_small_body(r)) return respond_err(r, 400, "bad body");
    cJSON* in = cJSON_Parse(r.body.c_str());
    cJSON* id = in ? cJSON_GetObjectItem(in, "id") : nullptr;
    if (!id || !cJSON_IsString(id)) { cJSON_Delete(in); return respond_err(r, 400, "missing id"); }
    std::string tid = id->valuestring;
    cJSON_Delete(in);
    std::string err;
    if (!app_launch(tid, who_is(r), err)) return respond_err(r, 500, err);
    respond_json(r, 200, ok_json());
}

static void h_roots(Req& r)
{
    cJSON* j = ok_json();
    cJSON* arr = cJSON_AddArrayToObject(j, "roots");
    for (auto& x : roots_list(true)) {
        cJSON* o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "id", x.id.c_str());
        cJSON_AddStringToObject(o, "label", x.label.c_str());
        cJSON_AddStringToObject(o, "path", x.path.c_str());
        cJSON_AddBoolToObject(o, "write", x.write);
        cJSON_AddNumberToObject(o, "free", (double)x.free_b);
        cJSON_AddNumberToObject(o, "total", (double)x.total_b);
        cJSON_AddItemToArray(arr, o);
    }
    respond_json(r, 200, j);
}

static void h_ls(Req& r)
{
    std::string d = qget(r, "d");
    if (!path_allowed(d, false)) return respond_err(r, 403, "that folder isn't available");
    std::vector<LocalEntry> ents;
    if (!local_list(platform_path(d), ents)) {
        // the inbox and package folders only exist once something was put there
        ents.clear();
    }
    ents.erase(std::remove_if(ents.begin(), ents.end(), [](const LocalEntry& e) {   // half-sent uploads are not files yet
        return e.name.size() > 5 && e.name.compare(e.name.size() - 5, 5, ".part") == 0;
    }), ents.end());
    std::sort(ents.begin(), ents.end(), [](const LocalEntry& a, const LocalEntry& b) {
        if (a.dir != b.dir) return a.dir;
        return strcasecmp(a.name.c_str(), b.name.c_str()) < 0;
    });
    cJSON* j = ok_json();
    cJSON_AddStringToObject(j, "d", d.c_str());
    cJSON* arr = cJSON_AddArrayToObject(j, "items");
    int count = 0;
    for (auto& e : ents) {
        if (count++ >= 500) break;
        cJSON* o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "n", e.name.c_str());
        cJSON_AddBoolToObject(o, "d", e.dir);
        cJSON_AddNumberToObject(o, "s", (double)e.size);
        struct stat st;
        if (stat(path_join(platform_path(d), e.name).c_str(), &st) == 0) cJSON_AddNumberToObject(o, "t", (double)st.st_mtime);
        cJSON_AddItemToArray(arr, o);
    }
    cJSON_AddNumberToObject(j, "more", (double)std::max(0, (int)ents.size() - 500));
    respond_json(r, 200, j);
}

static void h_captures(Req& r)
{
    std::vector<Capture> all = captures_list(60, qget(r, "kind"));
    cJSON* j = ok_json();
    cJSON* arr = cJSON_AddArrayToObject(j, "items");
    for (auto& c : all) {
        cJSON* o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "p", c.path.c_str());
        cJSON_AddStringToObject(o, "n", c.name.c_str());
        cJSON_AddNumberToObject(o, "s", (double)c.size);
        cJSON_AddNumberToObject(o, "t", (double)c.mtime);
        cJSON_AddBoolToObject(o, "v", c.video);
        cJSON_AddItemToArray(arr, o);
    }
    respond_json(r, 200, j);
}

// A small picture for the phone to print: a game's icon (?game=ID) or a screenshot (?p=PATH).
static void h_pic(Req& r)
{
    std::string out, gid = qget(r, "game");
    if (!gid.empty()) {
        if (!game_icon_rgb(gid, out)) return respond_err(r, 404, "no icon");
    } else {
        std::string p = qget(r, "p");
        if (!path_allowed(p, false)) return respond_err(r, 403, "not available");
        if (!thumb_rgb(platform_path(p), 192, 108, out)) return respond_err(r, 404, "no picture");
    }
    r.status = 200;
    std::string h = strf("HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\nContent-Length: %zu\r\nConnection: close\r\n"
                         "Cache-Control: private, max-age=3600\r\nX-Content-Type-Options: nosniff\r\n\r\n", out.size());
    if (send_all(r.fd, h.data(), h.size()) && r.method != "HEAD") send_all(r.fd, out.data(), out.size());
}

static void h_get(Req& r)
{
    std::string p = qget(r, "p");
    if (!path_allowed(p, false)) return respond_err(r, 403, "that file isn't available");
    std::string real = platform_path(p);
    struct stat st;
    if (stat(real.c_str(), &st) != 0 || S_ISDIR(st.st_mode)) return respond_err(r, 404, "no such file");
    uint64_t size = (uint64_t)st.st_size, from = 0, to = size ? size - 1 : 0;
    int status = 200;
    auto rg = r.h.find("range");
    if (rg != r.h.end() && rg->second.compare(0, 6, "bytes=") == 0) {
        std::string spec = rg->second.substr(6);
        size_t dash = spec.find('-');
        if (dash != std::string::npos) {
            std::string a = spec.substr(0, dash), b = spec.substr(dash + 1);
            if (a.empty()) { uint64_t suf = strtoull(b.c_str(), nullptr, 10); from = suf > size ? 0 : size - suf; }
            else { from = strtoull(a.c_str(), nullptr, 10); if (!b.empty()) to = strtoull(b.c_str(), nullptr, 10); }
            if (to >= size) to = size ? size - 1 : 0;
            if (from > to || from >= size) return respond(r, 416, "text/plain", "", strf("Content-Range: bytes */%llu\r\n", (unsigned long long)size));
            status = 206;
        }
    }
    int fd = open(real.c_str(), O_RDONLY);
    if (fd < 0) return respond_err(r, 404, "can't open it");
    r.status = status;
    uint64_t len = size ? to - from + 1 : 0;
    std::string name = path_basename(p);
    std::string disp = r.q.count("dl") ? "attachment" : "inline";
    std::string enc;
    for (unsigned char c : name) { if (isalnum(c) || c == '.' || c == '-' || c == '_') enc += (char)c; else enc += strf("%%%02X", c); }
    std::string h = strf("HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %llu\r\nAccept-Ranges: bytes\r\nConnection: close\r\nContent-Disposition: %s; filename*=UTF-8''%s\r\n",
                         status, status_text(status), mime_of(name), (unsigned long long)len, disp.c_str(), enc.c_str());
    if (status == 206) h += strf("Content-Range: bytes %llu-%llu/%llu\r\n", (unsigned long long)from, (unsigned long long)to, (unsigned long long)size);
    h += "\r\n";
    if (send_all(r.fd, h.data(), h.size()) && len > 0 && r.method != "HEAD") {
        lseek(fd, (off_t)from, SEEK_SET);
        std::vector<char> buf(128 * 1024);
        uint64_t left = len;
        while (left > 0) {
            ssize_t n = read(fd, buf.data(), (size_t)std::min<uint64_t>(left, buf.size()));
            if (n <= 0) break;
            if (!send_all(r.fd, buf.data(), (size_t)n)) break;
            left -= (uint64_t)n;
        }
    }
    close(fd);
}

// The half-sent file. The size is part of its name, so that two phones sending different files that are both called
// "image.jpg" at the same time do not write into each other.
static std::string part_of(const std::string& dir, const std::string& n, uint64_t total)
{
    return path_join(dir, strf("%s.%llu.part", n.c_str(), (unsigned long long)total));
}

static void h_put_status(Req& r)
{
    std::string d = qget(r, "d"), n = clean_name(qget(r, "n"));
    if (!path_allowed(d, true)) return respond_err(r, 403, "can't write there");
    struct stat st;
    uint64_t have = 0;
    std::string part = part_of(platform_path(d), n, strtoull(qget(r, "t").c_str(), nullptr, 10));
    if (stat(part.c_str(), &st) == 0) have = (uint64_t)st.st_size;
    cJSON* j = ok_json();
    cJSON_AddNumberToObject(j, "have", (double)have);
    uint64_t f = 0, t = 0;
    std::string probe = platform_path(d);
    while (!local_is_dir(probe) && probe.size() > 1) probe = path_dirname(probe);
    platform_disk_space(probe, f, t);
    cJSON_AddNumberToObject(j, "free", (double)f);
    respond_json(r, 200, j);
}

// The name a finished upload is saved under. A file of the same size is taken to be the same one sent again and is
// replaced; anything else keeps its place and the new one gets a number, as phones name many different pictures alike.
static std::string free_name(const std::string& dir, const std::string& n, uint64_t size)
{
    size_t dot = n.rfind('.');
    std::string stem = n, ext;
    if (dot != std::string::npos && dot > 0 && n.size() - dot <= 12) { stem = n.substr(0, dot); ext = n.substr(dot); }
    std::string cand = n;
    for (int i = 2; i < 1000; i++) {
        struct stat st;
        if (stat(path_join(dir, cand).c_str(), &st) != 0 || (!S_ISDIR(st.st_mode) && (uint64_t)st.st_size == size)) break;
        cand = clean_name(strf("%s (%d)%s", stem.c_str(), i, ext.c_str()));
    }
    return cand;
}

static void h_put(Req& r)
{
    std::string d = qget(r, "d"), n = clean_name(qget(r, "n"));
    uint64_t off = strtoull(qget(r, "o").c_str(), nullptr, 10), total = strtoull(qget(r, "t").c_str(), nullptr, 10);
    if (!path_allowed(d, true)) return respond_err(r, 403, "can't write there");
    if (r.clen == 0 && total != 0) return respond_err(r, 400, "empty chunk");
    if (off + r.clen > total && total != 0) return respond_err(r, 400, "chunk is past the end of the file");
    std::string dir = platform_path(d);
    if (!local_mkdirs(dir)) return respond_err(r, 500, std::string("can't create the folder: ") + sys_err(errno));
    std::string part = part_of(dir, n, total);
    int fd = open(part.c_str(), O_WRONLY | (off == 0 ? O_CREAT : 0), 0666);
    if (fd < 0 && off > 0 && errno == ENOENT) return respond_err(r, 409, "chunk out of order");   // nothing there to carry on: the phone starts again
    if (fd < 0) return respond_err(r, 500, std::string("can't create the file: ") + sys_err(errno));
    struct stat st;
    if (fstat(fd, &st) == 0 && off == 0) { if (ftruncate(fd, 0) != 0) {} }
    else if (fstat(fd, &st) == 0 && (uint64_t)st.st_size < off) { close(fd); return respond_err(r, 409, "chunk out of order"); }
    int tid = transfer_begin(n, d, who_is(r), total, off);
    uint64_t pos = off, last_report = off;
    bool ok = true;
    std::string err;
    if (lseek(fd, (off_t)off, SEEK_SET) < 0) { ok = false; err = sys_err(errno); }
    if (ok) ok = read_body(r, r.clen, [&](const uint8_t* data, size_t len) {
        size_t done = 0;
        while (done < len) {
            ssize_t w = write(fd, data + done, len - done);
            if (w <= 0) { err = w < 0 ? sys_err(errno) : "write failed"; return false; }
            done += (size_t)w;
        }
        pos += len;
        if (pos - last_report >= 512 * 1024) { transfer_progress(tid, pos); last_report = pos; }
        return true;
    });
    if (!ok && err.empty()) err = "the phone stopped sending";
    if (close(fd) != 0 && ok) { ok = false; err = sys_err(errno); }
    if (!ok) {
        transfer_end(tid, false, err, "");
        return respond_err(r, err.find("space") != std::string::npos || err.find("quota") != std::string::npos ? 507 : 500, err);
    }
    bool complete = (off + r.clen >= total);
    std::string saved = n;
    if (complete) {
        if (truncate(part.c_str(), (off_t)total) != 0) {}
        saved = free_name(dir, n, total);
        if (rename(part.c_str(), path_join(dir, saved).c_str()) != 0) {
            err = std::string("can't finish the file: ") + sys_err(errno);
            transfer_end(tid, false, err, "");
            return respond_err(r, 500, err);
        }
        transfer_end(tid, true, "", path_join(d, saved));
    } else {
        transfer_progress(tid, pos);
    }
    cJSON* j = ok_json();
    cJSON_AddNumberToObject(j, "have", (double)pos);
    cJSON_AddBoolToObject(j, "done", complete);
    if (complete) cJSON_AddStringToObject(j, "path", path_join(d, saved).c_str());   // the name it was really saved under (tidied, or numbered)
    respond_json(r, 200, j);
}

// "Drop it" on the phone: the half that arrived would otherwise stay on the console, hidden from every list.
static void h_put_drop(Req& r)
{
    std::string d = qget(r, "d"), n = clean_name(qget(r, "n"));
    if (!path_allowed(d, true)) return respond_err(r, 403, "can't write there");
    uint64_t total = strtoull(qget(r, "t").c_str(), nullptr, 10);
    std::string part = part_of(platform_path(d), n, total);
    if (unlink(part.c_str()) == 0) logf("dropped a half-sent file: %s", part.c_str());
    transfer_forget(n, d, total);
    respond_json(r, 200, ok_json());
}

static void h_mkdir(Req& r)
{
    std::string d = qget(r, "d");
    if (!path_allowed(d, true)) return respond_err(r, 403, "can't write there");
    if (!local_mkdirs(platform_path(d))) return respond_err(r, 500, sys_err(errno));
    respond_json(r, 200, ok_json());
}

static void h_delete(Req& r)
{
    std::string p = qget(r, "p");
    // Only inside Handset's own folders and the Package Installer folder: this is a clean-up button, not a file manager.
    bool mine = p.compare(0, 20, "/data/handset/inbox/") == 0 || p.compare(0, 10, "/data/pkg/") == 0;
    if (!mine || !path_allowed(p, true)) return respond_err(r, 403, "that file can't be deleted from here");
    struct stat st;
    std::string real = platform_path(p);
    if (stat(real.c_str(), &st) != 0) return respond_err(r, 404, "no such file");
    if (S_ISDIR(st.st_mode)) return respond_err(r, 403, "folders can't be deleted from here");
    if (unlink(real.c_str()) != 0) return respond_err(r, 500, sys_err(errno));
    ev_add("Deleted " + path_basename(p), Y);
    respond_json(r, 200, ok_json());
}

static void h_install(Req& r)
{
    std::string p = qget(r, "p");
    if (!path_allowed(p, false) || p.size() < 5 || strcasecmp(p.c_str() + p.size() - 4, ".pkg") != 0) return respond_err(r, 403, "only .pkg files can be installed");
    std::string err;
    std::string name = path_basename(p);
    if (!platform_install_pkg(platform_path(p), name, err)) {
        ev_add("Install of " + name + " failed: " + err, R);
        return respond_err(r, 500, err);
    }
    ev_add("Installing " + name + " (see the PS4 notification)", C);
    respond_json(r, 200, ok_json());
}

static cJSON* note_json(const Note& n)
{
    cJSON* o = cJSON_CreateObject();
    cJSON_AddNumberToObject(o, "id", n.id);
    cJSON_AddNumberToObject(o, "t", (double)n.ts);
    cJSON_AddBoolToObject(o, "phone", n.from_phone);
    cJSON_AddStringToObject(o, "who", n.who.c_str());
    cJSON_AddStringToObject(o, "text", n.text.c_str());
    return o;
}

static void h_notes(Req& r)
{
    cJSON* j = ok_json();
    cJSON* arr = cJSON_AddArrayToObject(j, "notes");
    {
        Lock l(g.m);
        for (auto it = g.notes.rbegin(); it != g.notes.rend(); ++it) cJSON_AddItemToArray(arr, note_json(*it));
    }
    respond_json(r, 200, j);
}

static void h_note_add(Req& r)
{
    if (!read_small_body(r)) return respond_err(r, 400, "bad body");
    cJSON* in = cJSON_Parse(r.body.c_str());
    cJSON* t = in ? cJSON_GetObjectItem(in, "text") : nullptr;
    if (!t || !cJSON_IsString(t)) { cJSON_Delete(in); return respond_err(r, 400, "missing text"); }
    std::string text = trim(t->valuestring);
    cJSON_Delete(in);
    if (text.empty()) return respond_err(r, 400, "nothing to send");
    if (text.size() > 4000) {   // cut between characters: a half character is not valid text
        size_t cut = 4000;
        while (cut > 0 && ((unsigned char)text[cut] & 0xC0) == 0x80) cut--;
        text.resize(cut);
        text = trim(text);
    }
    std::string who = who_is(r);
    int id = note_add(true, who, text);
    ev_add("Note from " + who + ": " + ellipsize(text, 30), M);
    platform_notify("Handset note: " + ellipsize(text, 60));
    cJSON* j = ok_json();
    cJSON_AddNumberToObject(j, "id", id);
    respond_json(r, 200, j);
}

static void h_note_delete(Req& r)
{
    note_delete(atoi(qget(r, "id").c_str()));
    respond_json(r, 200, ok_json());
}

static void h_status(Req& r)
{
    cJSON* j = ok_json();
    {
        Lock l(g.m);
        cJSON_AddStringToObject(j, "ip", g.ip.c_str());
        cJSON_AddNumberToObject(j, "port", g.port);
        cJSON_AddStringToObject(j, "fw", g.fw.c_str());
        cJSON_AddNumberToObject(j, "up", now_s() - g.started);
        cJSON* ph = cJSON_AddArrayToObject(j, "phones");
        double t = now_s();
        for (auto& c : g.clients) {
            if (c.gone) continue;
            cJSON* o = cJSON_CreateObject();
            cJSON_AddStringToObject(o, "name", c.name.c_str());
            cJSON_AddStringToObject(o, "ip", c.ip.c_str());
            cJSON_AddBoolToObject(o, "live", t - c.last_seen < 8);
            cJSON_AddItemToArray(ph, o);
        }
    }
    uint64_t f = 0, t = 0;
    if (platform_disk_space(platform_path("/data"), f, t)) {
        cJSON_AddNumberToObject(j, "free", (double)f);
        cJSON_AddNumberToObject(j, "total", (double)t);
    }
    respond_json(r, 200, j);
}

static void h_newkey(Req& r)
{
    app_new_key();
    ev_add("New code made, phones have to sign in again", Y);
    cJSON* j = ok_json();
    {
        Lock l(g.m);
        cJSON_AddStringToObject(j, "key", g.key.c_str());   // the phone that asked stays signed in because it gets the new code
    }
    respond_json(r, 200, j);
}

// ---------------------------------------------------------------- routing

static int g_listen_fd = -1;

static void route(Req& r)
{
    if (r.method != "GET" && r.method != "POST" && r.method != "HEAD") return respond_err(r, 400, "method not supported");
    if (r.path == "/ping") return h_ping(r);
    if (r.path.compare(0, 5, "/api/") != 0) {
        std::string p = r.path == "/" ? "/index.html" : r.path;
        auto it = g_assets.find(p);
        if (it == g_assets.end()) {
            if (p == "/favicon.ico") return respond(r, 204, "image/x-icon", "");
            return respond(r, 404, "text/plain", "Not found");
        }
        bool font = it->second.mime.compare(0, 4, "font") == 0 || it->second.mime == "image/png";   // fonts and pictures never change within a version
        r.status = 200;
        std::string h = strf("HTTP/1.1 200 OK\r\nContent-Type: %s\r\nContent-Length: %zu\r\nConnection: close\r\nCache-Control: %s\r\n\r\n",
                             it->second.mime.c_str(), it->second.data.size(), font ? "max-age=86400" : "no-cache");
        if (send_all(r.fd, h.data(), h.size()) && r.method != "HEAD") send_all(r.fd, it->second.data.data(), it->second.data.size());
        return;
    }
    if (!authorised(r)) return;
    const std::string& p = r.path;
    if (p == "/api/hello") return h_hello(r);
    if (p == "/api/state") return h_state(r);
    if (p == "/api/games") return h_games(r);
    if (p == "/api/library") return h_library(r);
    if (p == "/api/launch" && r.method == "POST") return h_launch(r);
    if (p == "/api/roots") return h_roots(r);
    if (p == "/api/ls") return h_ls(r);
    if (p == "/api/captures") return h_captures(r);
    if (p == "/api/pic") return h_pic(r);
    if (p == "/api/get") return h_get(r);
    if (p == "/api/put/status") return h_put_status(r);
    if (p == "/api/put" && r.method == "POST") return h_put(r);
    if (p == "/api/put/drop" && r.method == "POST") return h_put_drop(r);
    if (p == "/api/mkdir" && r.method == "POST") return h_mkdir(r);
    if (p == "/api/delete" && r.method == "POST") return h_delete(r);
    if (p == "/api/install" && r.method == "POST") return h_install(r);
    if (p == "/api/notes") return h_notes(r);
    if (p == "/api/note" && r.method == "POST") return h_note_add(r);
    if (p == "/api/note/delete" && r.method == "POST") return h_note_delete(r);
    if (p == "/api/status") return h_status(r);
    if (p == "/api/newkey" && r.method == "POST") return h_newkey(r);
    respond_err(r, 404, "no such call");
}

// One web worker. The workers are made once, at start, and each one waits in accept() on the same listening socket: a
// thread made and thrown away for every request (the phone page asks every 1.5 s, a picture list asks sixty times) is
// exactly the kind of churn a console runtime handles badly, and it let a burst of requests pile up without limit.
static void handle_connection(int fd, int slot)
{
    Req r;
    r.fd = fd;
    Slot& sl_ = g_slot[slot];
    sl_.reaped = 0; sl_.t_start = sl_.t_io = now_s(); sl_.state = 1; sl_.fd = fd;
    struct sockaddr_in sa;
    socklen_t sl = sizeof(sa);
    if (getpeername(fd, (struct sockaddr*)&sa, &sl) == 0) {
        const unsigned char* q = (const unsigned char*)&sa.sin_addr;   // by hand: inet_ntoa() uses one shared buffer, and the workers run together
        r.ip = strf("%u.%u.%u.%u", q[0], q[1], q[2], q[3]);
    }
    struct timeval tv = {8, 0};   // a request line and its headers come at once; a longer wait means a phone that only opened a spare connection
    int one = 1;
    int a = set_opt(fd, SOL_SOCKET, HS_SO_RCVTIMEO, &tv, sizeof(tv));
    tv.tv_sec = 25;
    int b = set_opt(fd, SOL_SOCKET, HS_SO_SNDTIMEO, &tv, sizeof(tv));
    int c = set_opt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    int d = 0;
#ifdef __PS4__
    d = set_opt(fd, SOL_SOCKET, HS_SO_NOSIGPIPE, &one, sizeof(one));   // a phone that drops off must not kill the app
#endif
    static std::atomic<int> told{0};
    if (told.fetch_add(1) == 0) logf("first connection: receive timeout %d, send timeout %d, no-delay %d, no-sigpipe %d (0 = accepted)", a, b, c, d);
    double t0 = now_s();
    std::string tag;
    try {
        if (read_request(r)) {
            std::string shown = r.query;
            size_t kp = shown.find("k=");   // the code is not written to the log
            if (kp != std::string::npos && (kp == 0 || shown[kp - 1] == '&')) {
                size_t e = shown.find('&', kp);
                shown.erase(kp, e == std::string::npos ? std::string::npos : e - kp + 1);
                while (!shown.empty() && shown.back() == '&') shown.pop_back();
            }
            tag = r.method + " " + r.path + (shown.empty() ? "" : "?" + shown);
            crumb_set(slot, tag);
            sl_.state = 2;
            { struct timeval t2 = {25, 0}; set_opt(fd, SOL_SOCKET, HS_SO_RCVTIMEO, &t2, sizeof(t2)); }   // now the body may take longer
            // the phone's once-a-second poll and the page's own files would fill the log
            bool quiet = r.path == "/api/state" || r.path == "/ping" || r.path.compare(0, 5, "/api/") != 0;
            if (!quiet) logf("web %d (%s): %s", slot, r.ip.c_str(), tag.c_str());
            route(r);
        }
    } catch (const std::exception& e) {
        logf("web %d: %s failed with an exception: %s", slot, tag.c_str(), e.what());
        if (r.status == 0) respond_err(r, 500, "the console hit an error");
    } catch (...) {
        logf("web %d: %s failed with an unknown exception", slot, tag.c_str());
        if (r.status == 0) respond_err(r, 500, "the console hit an error");
    }
    double dt = now_s() - t0;
    if (r.status != 0) drain_body(r);
    if (!tag.empty() && (r.status >= 500 || (dt > 4.0 && r.status != 200 && r.status != 206) || (r.status == 0))) logf("web %d: %s -> %d after %.1f s", slot, tag.c_str(), r.status, dt);
    crumb_set(slot, "");
    sl_.state = 0;
    sl_.fd = -1;
    shutdown(fd, SHUT_RDWR);
    close(fd);
}

static void* worker_thread(void* arg)
{
    int slot = (int)(intptr_t)arg;
    int lfd = g_listen_fd;
    for (;;) {
        int fd = accept(lfd, nullptr, nullptr);
        if (fd < 0) { if (errno == EINTR) continue; usleep(100000); continue; }
        handle_connection(fd, slot);
    }
    return nullptr;
}

int server_start(int port, std::string& err)
{
    signal(SIGPIPE, SIG_IGN);
    int lfd = socket(AF_INET, SOCK_STREAM, 0);
    if (lfd < 0) { err = std::string("socket: ") + sys_err(errno); return 0; }
    int one = 1;
    int ra = set_opt(lfd, SOL_SOCKET, HS_SO_REUSEADDR, &one, sizeof(one));
    int bound = 0;
    for (int p = port; p < port + 10; p++) {
        struct sockaddr_in sa;
        memset(&sa, 0, sizeof(sa));
        sa.sin_family = AF_INET;
        sa.sin_addr.s_addr = htonl(INADDR_ANY);
        sa.sin_port = htons((uint16_t)p);
        if (bind(lfd, (struct sockaddr*)&sa, sizeof(sa)) == 0) { bound = p; break; }
    }
    if (!bound) { err = std::string("can't open a port: ") + sys_err(errno); close(lfd); return 0; }
    if (listen(lfd, 32) != 0) { err = std::string("listen: ") + sys_err(errno); close(lfd); return 0; }
    g_listen_fd = lfd;
    int made = 0;
    for (int i = 1; i <= N_WORKERS; i++) {
        pthread_t th;
        pthread_attr_t at;
        pthread_attr_init(&at);
        pthread_attr_setstacksize(&at, 1024 * 1024);
        pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
        if (pthread_create(&th, &at, worker_thread, (void*)(intptr_t)i) == 0) made++;
        pthread_attr_destroy(&at);
    }
    if (made == 0) { err = "can't start the server threads"; close(lfd); return 0; }
    logf("web server on port %d, %d workers (reuse-address %d)", bound, made, ra);
    return bound;
}
