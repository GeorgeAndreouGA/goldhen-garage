#include "dns.h"
#include "platform.h"

#include <algorithm>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#ifdef __PS4__
#include <orbis/NetCtl.h>
// libSceNet. The OpenOrbis header declares the resolver functions as void(); these are the real signatures, bound to the same
// symbols under other names so the header can stay out of this file.
extern "C" {
struct LwDnsInfo { uint32_t primary, secondary; };
int lw_get_dns_info(LwDnsInfo*, int) __asm__("sceNetGetDnsInfo");
int lw_pool_create(const char*, int, int) __asm__("sceNetPoolCreate");
int lw_resolver_create(const char*, int, int) __asm__("sceNetResolverCreate");
int lw_resolver_ntoa(int, const char*, uint32_t*, int, int, int) __asm__("sceNetResolverStartNtoa");
int lw_resolver_destroy(int) __asm__("sceNetResolverDestroy");
}
#endif

namespace {

Mutex g_mx;

// ---------------------------------------------------------------- remembered answers

struct Cached {
    std::string host;
    std::vector<uint32_t> addrs;
    double when = 0;
};
std::vector<Cached> g_cache;
const double kFreshSeconds = 600;   // a radio host does not move within ten minutes

std::string lower(const std::string& s)
{
    std::string o = s;
    for (auto& c : o) if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
    return o;
}

// max_age < 0: whatever is there, however old
bool cache_get(const std::string& key, double max_age, std::vector<uint32_t>& out)
{
    Guard g(g_mx);
    for (auto& c : g_cache) {
        if (c.host != key) continue;
        if (max_age >= 0 && now_s() - c.when > max_age) return false;
        out = c.addrs;
        return true;
    }
    return false;
}

void cache_put(const std::string& key, const std::vector<uint32_t>& addrs)
{
    Guard g(g_mx);
    for (auto& c : g_cache) if (c.host == key) { c.addrs = addrs; c.when = now_s(); return; }
    if (g_cache.size() >= 256) g_cache.erase(g_cache.begin());
    Cached c;
    c.host = key;
    c.addrs = addrs;
    c.when = now_s();
    g_cache.push_back(std::move(c));
}

// ---------------------------------------------------------------- our own DNS question

uint16_t next_id()
{
    static uint32_t s = 0;
    Guard g(g_mx);
    s = s * 1103515245u + 12345u + (uint32_t)(now_s() * 1000.0);
    return (uint16_t)(s >> 8);
}

// One question to one server. 1 = it answered (rcode and addrs filled in), 0 = no usable answer (why says what), -1 = cancelled.
int udp_ask(uint32_t server, int port, const std::string& host, int timeout_ms, int tries, const std::function<bool()>* cancel,
            std::vector<uint32_t>& addrs, int& rcode, std::string& why)
{
    uint16_t id = next_id();
    std::vector<uint8_t> q;
    if (!dns_build_query(host, id, q)) { why = "not a host name"; return 0; }
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) { why = "no socket"; return 0; }
    int fl = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, fl | O_NONBLOCK);
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
#ifdef __PS4__
    sa.sin_len = sizeof(sa);
#endif
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    sa.sin_addr.s_addr = server;
    // a connected datagram socket only hears from that server
    if (connect(fd, (struct sockaddr*)&sa, sizeof(sa)) != 0) { ::close(fd); why = "connect failed"; return 0; }
    int ret = 0;
    why = "no answer";
    for (int t = 0; t < tries && ret == 0; t++) {
        if (send(fd, q.data(), q.size(), 0) != (ssize_t)q.size()) { why = "send failed"; break; }
        double end = now_s() + timeout_ms / 1000.0;
        int bad = 0;
        while (now_s() < end) {
            if (cancel && (*cancel)()) { ret = -1; break; }
            struct pollfd p = {fd, POLLIN, 0};
            if (poll(&p, 1, 100) <= 0) continue;
            uint8_t buf[1500];
            ssize_t n = recv(fd, buf, sizeof(buf), 0);
            if (n < 0) {   // an ICMP "port unreachable" comes back this way: nobody is listening there
                if (++bad >= 3) { why = "refused"; t = tries; break; }
                sleep_ms(20);
                continue;
            }
            std::vector<uint32_t> got;
            int rc = 0;
            if (dns_parse_reply(buf, (size_t)n, id, got, rc) != 0) continue;   // not the answer to our question
            addrs = got;
            rcode = rc;
            ret = 1;
            break;
        }
    }
    ::close(fd);
    return ret;
}

// ---------------------------------------------------------------- where the questions go

struct Servers {
    std::vector<uint32_t> configured;   // what the console is set up with
    std::vector<uint32_t> router;       // its gateway: most routers answer DNS questions too
    std::vector<uint32_t> fallback;     // public servers, last resort
    int port = 53;
};

void add_server(std::vector<uint32_t>& v, uint32_t a)
{
    if (a == 0 || a == 0xffffffffu) return;
    if (std::find(v.begin(), v.end(), a) == v.end()) v.push_back(a);
}

uint32_t parse_ip(const char* s)
{
    struct in_addr a;
    return s && s[0] && inet_pton(AF_INET, s, &a) == 1 ? a.s_addr : 0;
}

Servers servers()
{
    static Servers sv;
    static bool done = false;
    Guard g(g_mx);
    if (done) return sv;
    sv = Servers();
#ifdef __PS4__
    std::string said;
    LwDnsInfo di = {0, 0};
    int r = lw_get_dns_info(&di, 0);
    add_server(sv.configured, di.primary);
    add_server(sv.configured, di.secondary);
    said += strf("sceNetGetDnsInfo %d: %s / %s", r, dns_ip_str(di.primary).c_str(), dns_ip_str(di.secondary).c_str());
    OrbisNetCtlInfo info;
    memset(&info, 0, sizeof(info));
    int r1 = sceNetCtlGetInfo(ORBIS_NET_CTL_INFO_PRIMARY_DNS, &info);
    uint32_t p1 = r1 >= 0 ? parse_ip(info.primary_dns) : 0;
    memset(&info, 0, sizeof(info));
    int r2 = sceNetCtlGetInfo(ORBIS_NET_CTL_INFO_SECONDARY_DNS, &info);
    uint32_t p2 = r2 >= 0 ? parse_ip(info.secondary_dns) : 0;
    memset(&info, 0, sizeof(info));
    int r3 = sceNetCtlGetInfo(ORBIS_NET_CTL_INFO_DEFAULT_ROUTE, &info);
    uint32_t gw = r3 >= 0 ? parse_ip(info.default_route) : 0;
    add_server(sv.configured, p1);
    add_server(sv.configured, p2);
    add_server(sv.router, gw);
    said += strf("; NetCtl (%d/%d/%d): %s / %s, router %s", r1, r2, r3, dns_ip_str(p1).c_str(), dns_ip_str(p2).c_str(), dns_ip_str(gw).c_str());
    add_server(sv.fallback, parse_ip("1.1.1.1"));
    add_server(sv.fallback, parse_ip("8.8.8.8"));
    logf("dns: %s", said.c_str());
#else
    // the desktop test build asks the system's resolver, or the test server named in LONGWAVE_DNS ("127.0.0.1:5353")
    if (const char* e = getenv("LONGWAVE_DNS")) {
        std::string s = e;
        size_t c = s.find(':');
        if (c != std::string::npos) { sv.port = atoi(s.c_str() + c + 1); s = s.substr(0, c); }
        add_server(sv.configured, parse_ip(s.c_str()));
    }
#endif
    done = !sv.configured.empty();   // none named (the console was not online yet): ask again at the next lookup
    return sv;
}

// ---------------------------------------------------------------- the steps

enum Res { RS_OK, RS_FAIL, RS_CANCEL };

Res step_udp(const std::vector<uint32_t>& list, int port, int timeout_ms, int tries, const char* label, const std::string& host,
             const std::function<bool()>* cancel, std::vector<uint32_t>& addrs, std::string& note, std::string& via)
{
    for (uint32_t srv : list) {
        int rcode = 0;
        std::string why;
        std::vector<uint32_t> got;
        int r = udp_ask(srv, port, host, timeout_ms, tries, cancel, got, rcode, why);
        if (r < 0) return RS_CANCEL;
        std::string ip = dns_ip_str(srv);
        if (r == 1 && !got.empty()) {
            addrs = got;
            via = strf("%s %s", label, ip.c_str());
            return RS_OK;
        }
        if (r == 1) note += strf("%s %s said %s; ", label, ip.c_str(), rcode == 3 ? "no such name" : rcode == 0 ? "nothing" : strf("error %d", rcode).c_str());
        else note += strf("%s %s: %s; ", label, ip.c_str(), why.c_str());
    }
    return RS_FAIL;
}

#ifdef __PS4__
Res step_resolver(const std::string& host, std::vector<uint32_t>& addrs, std::string& note, std::string& via)
{
    static int pool = -2;
    {
        Guard g(g_mx);
        if (pool == -2) pool = lw_pool_create("longwave_dns", 64 * 1024, 0);
    }
    if (pool < 0) { note += strf("libSceNet pool 0x%08x; ", (unsigned)pool); return RS_FAIL; }
    int rid = lw_resolver_create("longwave", pool, 0);
    if (rid < 0) { note += strf("libSceNet resolver 0x%08x; ", (unsigned)rid); return RS_FAIL; }
    uint32_t a = 0;
    int r = lw_resolver_ntoa(rid, host.c_str(), &a, 3000000, 1, 0);   // 3 s per try, in microseconds
    lw_resolver_destroy(rid);
    if (r < 0 || a == 0) { note += strf("libSceNet 0x%08x; ", (unsigned)r); return RS_FAIL; }
    addrs.push_back(a);
    via = "libSceNet";
    return RS_OK;
}
#endif

Res step_libc(const std::string& host, std::vector<uint32_t>& addrs, std::string& note, std::string& via)
{
    struct addrinfo hints;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;   // the console's network is IPv4; skipping AAAA saves seconds on some routers
    hints.ai_socktype = SOCK_STREAM;
    struct addrinfo* res = nullptr;
    int rc = getaddrinfo(host.c_str(), nullptr, &hints, &res);
    if (rc != 0 || !res) {
        note += strf("getaddrinfo: %s; ", rc ? gai_strerror(rc) : "no address");
        return RS_FAIL;
    }
    for (struct addrinfo* a = res; a; a = a->ai_next)
        if (a->ai_family == AF_INET && a->ai_addr) addrs.push_back(((struct sockaddr_in*)a->ai_addr)->sin_addr.s_addr);
    freeaddrinfo(res);
    if (addrs.empty()) { note += "getaddrinfo: no IPv4 address; "; return RS_FAIL; }
    via = "getaddrinfo";
    return RS_OK;
}

} // namespace

// ---------------------------------------------------------------- the packets

bool dns_build_query(const std::string& host_in, uint16_t id, std::vector<uint8_t>& q)
{
    std::string host = host_in;
    if (!host.empty() && host.back() == '.') host.pop_back();
    if (host.empty() || host.size() > 253) return false;
    q.clear();
    q.push_back((uint8_t)(id >> 8));
    q.push_back((uint8_t)id);
    q.push_back(0x01); q.push_back(0x00);        // standard query, recursion wanted
    q.push_back(0); q.push_back(1);              // one question
    for (int i = 0; i < 6; i++) q.push_back(0);  // no answers, authority or extra records
    size_t pos = 0;
    while (pos <= host.size()) {
        size_t dot = host.find('.', pos);
        if (dot == std::string::npos) dot = host.size();
        size_t len = dot - pos;
        if (len == 0 || len > 63) return false;
        q.push_back((uint8_t)len);
        for (size_t i = pos; i < dot; i++) {
            unsigned char c = (unsigned char)host[i];
            if (c <= 32 || c >= 127) return false;
            q.push_back(c);
        }
        pos = dot + 1;
    }
    q.push_back(0);
    q.push_back(0); q.push_back(1);              // type A
    q.push_back(0); q.push_back(1);              // class IN
    return true;
}

int dns_parse_reply(const uint8_t* p, size_t n, uint16_t id, std::vector<uint32_t>& out, int& rcode)
{
    if (n < 12) return -1;
    if ((uint16_t)((p[0] << 8) | p[1]) != id) return -1;
    if (!(p[2] & 0x80)) return -1;               // a question, not an answer
    rcode = p[3] & 15;
    int qd = (p[4] << 8) | p[5];
    int an = (p[6] << 8) | p[7];
    size_t i = 12;
    auto skip_name = [&](void) -> bool {
        for (int hops = 0; hops < 128; hops++) {
            if (i >= n) return false;
            uint8_t l = p[i];
            if (l == 0) { i++; return true; }
            if ((l & 0xC0) == 0xC0) { if (i + 1 >= n) return false; i += 2; return true; }   // a pointer ends the name
            if (l & 0xC0) return false;
            i += 1 + (size_t)l;
        }
        return false;
    };
    for (int k = 0; k < qd; k++) {
        if (!skip_name()) return -1;
        i += 4;
        if (i > n) return -1;
    }
    out.clear();
    for (int k = 0; k < an; k++) {
        if (!skip_name()) return -1;
        if (i + 10 > n) return -1;
        int type = (p[i] << 8) | p[i + 1];
        size_t rdlen = (size_t)((p[i + 8] << 8) | p[i + 9]);
        i += 10;
        if (i + rdlen > n) return -1;
        if (type == 1 && rdlen == 4) {           // an A record; the CNAMEs in front of it are skipped
            uint32_t a;
            memcpy(&a, p + i, 4);
            out.push_back(a);
        }
        i += rdlen;
    }
    return 0;
}

std::string dns_ip_str(uint32_t a)
{
    const uint8_t* b = (const uint8_t*)&a;
    return strf("%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
}

bool dns_lookup(const std::string& host_in, std::vector<uint32_t>& addrs, std::string& err, const std::function<bool()>* cancel)
{
    addrs.clear();
    std::string host = host_in;
    if (!host.empty() && host.back() == '.') host.pop_back();
    if (host.empty()) { err = "no host name"; return false; }
    uint32_t lit = parse_ip(host.c_str());
    if (lit) { addrs.push_back(lit); return true; }
    std::string key = lower(host);
    if (cache_get(key, kFreshSeconds, addrs)) return true;

    const Servers sv = servers();
    double t0 = now_s();
    std::string note, via;
    Res r = RS_FAIL;
#ifdef __PS4__
    if (!sv.configured.empty()) r = step_udp(sv.configured, sv.port, 1500, 2, "dns", host, cancel, addrs, note, via);
    else note += "the console names no DNS server; ";
    if (r == RS_FAIL) { addrs.clear(); r = step_resolver(host, addrs, note, via); }
    if (r == RS_FAIL) { addrs.clear(); r = step_libc(host, addrs, note, via); }
    if (r == RS_FAIL) { addrs.clear(); r = step_udp(sv.router, sv.port, 1500, 1, "router", host, cancel, addrs, note, via); }
    if (r == RS_FAIL) { addrs.clear(); r = step_udp(sv.fallback, sv.port, 2000, 1, "public", host, cancel, addrs, note, via); }
#else
    if (!sv.configured.empty()) r = step_udp(sv.configured, sv.port, 1500, 2, "dns", host, cancel, addrs, note, via);
    else r = step_libc(host, addrs, note, via);
#endif
    int ms = (int)((now_s() - t0) * 1000);
    if (r == RS_OK && !addrs.empty()) {
        cache_put(key, addrs);
        logf("dns: %s = %s (%s, %d ms)", host.c_str(), dns_ip_str(addrs[0]).c_str(), via.c_str(), ms);
        return true;
    }
    addrs.clear();
    if (r == RS_CANCEL) { err = "cancelled"; return false; }
    // an old answer beats none (the router may be briefly out of reach)
    if (cache_get(key, -1, addrs)) {
        logf("dns: %s: no fresh answer (%s), using the old one %s", host.c_str(), note.c_str(), dns_ip_str(addrs[0]).c_str());
        return true;
    }
    logf("dns: %s FAILED after %d ms: %s", host.c_str(), ms, note.c_str());
    std::string shown = note;
    while (!shown.empty() && (shown.back() == ' ' || shown.back() == ';')) shown.pop_back();
    if (shown.size() > 110) shown = shown.substr(0, 107) + "...";
    err = strf("can't find %s (%s)", host.c_str(), shown.empty() ? "no answer" : shown.c_str());
    return false;
}
