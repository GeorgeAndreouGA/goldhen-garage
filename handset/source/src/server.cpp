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

#include "../third_party/cJSON.h"

struct Asset { std::string mime, data; };
static std::map<std::string, Asset> g_assets;
static std::atomic<int> g_open{0};

void server_add_asset(const std::string& path, const std::string& mime, const std::string& data) { g_assets[path] = Asset{mime, data}; }

// ---------------------------------------------------------------- http plumbing

struct Req {
    int fd = -1;
    std::string ip, method, path, query, ua;
    std::map<std::string, std::string> h;       // lower-case header names
    std::map<std::string, std::string> q;       // query parameters, decoded
    uint64_t clen = 0;
    std::string body_prefix;                    // body bytes that arrived together with the headers
    std::string body;                           // small bodies, read in full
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
        ssize_t w = send(fd, p, n, 0);
        if (w < 0) { if (errno == EINTR) continue; return false; }
        if (w == 0) return false;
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
    std::string h = strf("HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\nConnection: close\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\n%s\r\n",
                         status, status_text(status), mime.c_str(), body.size(), extra.c_str());
    if (!send_all(r.fd, h.data(), h.size())) return;
    if (!body.empty()) send_all(r.fd, body.data(), body.size());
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
        if (k <= 0) return false;
        if (!sink(buf.data(), (size_t)k)) return false;
        left -= (uint64_t)k;
    }
    return true;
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
    std::vector<LibEntry> lib = library_scan();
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
    std::string kind = qget(r, "kind");
    std::vector<Capture> all = captures_list(400);
    cJSON* j = ok_json();
    cJSON* arr = cJSON_AddArrayToObject(j, "items");
    int n = 0;
    for (auto& c : all) {
        if (kind == "photo" && c.video) continue;
        if (kind == "video" && !c.video) continue;
        if (n++ >= 60) break;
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

static void h_put_status(Req& r)
{
    std::string d = qget(r, "d"), n = clean_name(qget(r, "n"));
    if (!path_allowed(d, true)) return respond_err(r, 403, "can't write there");
    struct stat st;
    uint64_t have = 0;
    std::string part = path_join(platform_path(d), n + ".part");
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

static void h_put(Req& r)
{
    std::string d = qget(r, "d"), n = clean_name(qget(r, "n"));
    uint64_t off = strtoull(qget(r, "o").c_str(), nullptr, 10), total = strtoull(qget(r, "t").c_str(), nullptr, 10);
    if (!path_allowed(d, true)) return respond_err(r, 403, "can't write there");
    if (r.clen == 0 && total != 0) return respond_err(r, 400, "empty chunk");
    if (off + r.clen > total && total != 0) return respond_err(r, 400, "chunk is past the end of the file");
    std::string dir = platform_path(d);
    if (!local_mkdirs(dir)) return respond_err(r, 500, std::string("can't create the folder: ") + sys_err(errno));
    std::string part = path_join(dir, n + ".part"), fin = path_join(dir, n);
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
    if (complete) {
        if (truncate(part.c_str(), (off_t)total) != 0) {}
        if (rename(part.c_str(), fin.c_str()) != 0) {
            err = std::string("can't finish the file: ") + sys_err(errno);
            transfer_end(tid, false, err, "");
            return respond_err(r, 500, err);
        }
        transfer_end(tid, true, "", path_join(d, n));
    } else {
        transfer_progress(tid, pos);
    }
    cJSON* j = ok_json();
    cJSON_AddNumberToObject(j, "have", (double)pos);
    cJSON_AddBoolToObject(j, "done", complete);
    if (complete) cJSON_AddStringToObject(j, "path", path_join(d, n).c_str());   // the name it was really saved under (it may have been tidied)
    respond_json(r, 200, j);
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

static void* conn_thread(void* arg)
{
    int fd = (int)(intptr_t)arg;
    Req r;
    r.fd = fd;
    struct sockaddr_in sa;
    socklen_t sl = sizeof(sa);
    if (getpeername(fd, (struct sockaddr*)&sa, &sl) == 0) r.ip = inet_ntoa(sa.sin_addr);
    struct timeval tv = {25, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
#ifdef __PS4__
    setsockopt(fd, SOL_SOCKET, 0x0800 /* SO_NOSIGPIPE, FreeBSD value */, &one, sizeof(one));   // a phone that drops off must not kill the app
#endif
    if (read_request(r)) route(r);
    shutdown(fd, SHUT_RDWR);
    close(fd);
    g_open--;
    return nullptr;
}

static void* accept_thread(void* arg)
{
    int lfd = (int)(intptr_t)arg;
    for (;;) {
        int fd = accept(lfd, nullptr, nullptr);
        if (fd < 0) { if (errno == EINTR) continue; usleep(100000); continue; }
#ifdef __PS4__
        { int one = 1; setsockopt(fd, SOL_SOCKET, 0x0800 /* SO_NOSIGPIPE, FreeBSD value */, &one, sizeof(one)); }
#endif
        if (g_open >= 24) {
            const char* busy = "HTTP/1.1 503 Service Unavailable\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
            send(fd, busy, strlen(busy), 0);
            close(fd);
            continue;
        }
        g_open++;
        pthread_t th;
        pthread_attr_t at;
        pthread_attr_init(&at);
        pthread_attr_setstacksize(&at, 512 * 1024);
        pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
        if (pthread_create(&th, &at, conn_thread, (void*)(intptr_t)fd) != 0) { g_open--; close(fd); }
        pthread_attr_destroy(&at);
    }
    return nullptr;
}

int server_start(int port, std::string& err)
{
    signal(SIGPIPE, SIG_IGN);
    int lfd = socket(AF_INET, SOCK_STREAM, 0);
    if (lfd < 0) { err = std::string("socket: ") + sys_err(errno); return 0; }
    int one = 1;
    setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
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
    if (listen(lfd, 16) != 0) { err = std::string("listen: ") + sys_err(errno); close(lfd); return 0; }
    pthread_t th;
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 256 * 1024);
    pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&th, &at, accept_thread, (void*)(intptr_t)lfd) != 0) { err = "can't start the server thread"; close(lfd); return 0; }
    logf("web server on port %d", bound);
    return bound;
}
