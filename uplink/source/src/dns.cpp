#include "dns.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#ifdef __PS4__
#include <orbis/NetCtl.h>
// Sony's resolver. OpenOrbis' orbis/Net.h declares these as void(), so the real signatures live here (this file does not
// include that header).
extern "C" {
int sceNetGetDnsInfo(void* info, int flags);                     // two in_addr values (primary, secondary); the return value is NOT a count
int sceNetPoolCreate(const char* name, int size, int flags);
int sceNetResolverCreate(const char* name, int memid, int flags);
int sceNetResolverStartNtoa(int rid, const char* hostname, uint32_t* addr, int timeout_us, int retry, int flags);
int sceNetResolverDestroy(int rid);
}
#endif

namespace {

uint64_t now_ms()
{
    struct timeval tv;
    gettimeofday(&tv, nullptr);
    return (uint64_t)tv.tv_sec * 1000 + tv.tv_usec / 1000;
}

std::string lower(std::string s)
{
    for (auto& ch : s) if (ch >= 'A' && ch <= 'Z') ch = (char)(ch + 32);
    return s;
}

// "a.b.c.d" -> network order address. No libc involved: this must work wherever the resolver does not.
bool parse_ipv4(const std::string& s, uint32_t& be)
{
    uint8_t b[4];
    int part = 0;
    size_t i = 0;
    while (part < 4) {
        if (i >= s.size() || s[i] < '0' || s[i] > '9') return false;
        int v = 0, digits = 0;
        while (i < s.size() && s[i] >= '0' && s[i] <= '9') {
            v = v * 10 + (s[i] - '0');
            if (++digits > 3 || v > 255) return false;
            i++;
        }
        b[part++] = (uint8_t)v;
        if (part < 4) {
            if (i >= s.size() || s[i] != '.') return false;
            i++;
        }
    }
    if (i != s.size()) return false;
    memcpy(&be, b, 4);
    return true;
}

// ---- cache

struct CacheEntry {
    std::string host;
    std::vector<uint32_t> addrs;
    uint64_t at_ms;
};
pthread_mutex_t g_cache_lock = PTHREAD_MUTEX_INITIALIZER;
std::vector<CacheEntry> g_cache;
const uint64_t kCacheMs = 5 * 60 * 1000;

bool cache_get(const std::string& host, std::vector<uint32_t>& out)
{
    pthread_mutex_lock(&g_cache_lock);
    bool hit = false;
    uint64_t t = now_ms();
    for (size_t i = 0; i < g_cache.size(); i++) {
        if (g_cache[i].host != host) continue;
        if (t - g_cache[i].at_ms < kCacheMs) { out = g_cache[i].addrs; hit = true; }
        else g_cache.erase(g_cache.begin() + (long)i);
        break;
    }
    pthread_mutex_unlock(&g_cache_lock);
    return hit;
}

void cache_put(const std::string& host, const std::vector<uint32_t>& addrs)
{
    pthread_mutex_lock(&g_cache_lock);
    for (size_t i = 0; i < g_cache.size(); i++) if (g_cache[i].host == host) { g_cache.erase(g_cache.begin() + (long)i); break; }
    if (g_cache.size() >= 32) g_cache.erase(g_cache.begin());
    g_cache.push_back({host, addrs, now_ms()});
    pthread_mutex_unlock(&g_cache_lock);
}

// ---- DNS wire format (RFC 1035)

bool skip_name(const uint8_t* d, size_t n, size_t& p)
{
    for (int guard = 0; guard < 128; guard++) {
        if (p >= n) return false;
        uint8_t l = d[p];
        if (l == 0) { p++; return true; }
        if ((l & 0xC0) == 0xC0) { if (p + 2 > n) return false; p += 2; return true; }
        if (l & 0xC0) return false;
        p += 1 + (size_t)l;
    }
    return false;
}

bool read_name(const uint8_t* d, size_t n, size_t p, std::string& out)
{
    out.clear();
    int jumps = 0;
    for (;;) {
        if (p >= n) return false;
        uint8_t l = d[p];
        if (l == 0) return true;
        if ((l & 0xC0) == 0xC0) {
            if (p + 1 >= n) return false;
            size_t q = (size_t)((l & 0x3F) << 8) | d[p + 1];
            if (++jumps > 16 || q >= n) return false;
            p = q;
            continue;
        }
        if (l & 0xC0) return false;
        if (p + 1 + l > n) return false;
        if (!out.empty()) out += '.';
        out.append((const char*)d + p + 1, l);
        if (out.size() > 255) return false;
        p += 1 + (size_t)l;
    }
}

// ---- the console's DNS servers

void add_server(std::vector<uint32_t>& v, uint32_t be)
{
    if (be == 0 || be == 0xFFFFFFFFu) return;
    for (uint32_t x : v) if (x == be) return;
    v.push_back(be);
}

// Fills `out` with the servers the console uses, `router` with its gateway (most routers answer DNS questions too) and `note` with
// where they came from (for the log).
void console_servers(std::vector<uint32_t>& out, std::vector<uint32_t>& router, std::string& note)
{
    out.clear();
    router.clear();
    note.clear();
#ifdef __PS4__
    struct { uint32_t primary, secondary; } info;
    memset(&info, 0, sizeof(info));
    int rc = sceNetGetDnsInfo(&info, 0);
    note += strf("sceNetGetDnsInfo rc=0x%x %s %s; ", (unsigned)rc, dns_addr_text(info.primary).c_str(), dns_addr_text(info.secondary).c_str());
    add_server(out, info.primary);
    add_server(out, info.secondary);
    OrbisNetCtlInfo ci;
    memset(&ci, 0, sizeof(ci));
    rc = sceNetCtlGetInfo(ORBIS_NET_CTL_INFO_PRIMARY_DNS, &ci);
    ci.primary_dns[15] = 0;
    note += strf("NetCtl primary rc=0x%x '%s'", (unsigned)rc, rc >= 0 ? ci.primary_dns : "");
    uint32_t a;
    if (rc >= 0 && parse_ipv4(ci.primary_dns, a)) add_server(out, a);
    memset(&ci, 0, sizeof(ci));
    rc = sceNetCtlGetInfo(ORBIS_NET_CTL_INFO_SECONDARY_DNS, &ci);
    ci.secondary_dns[15] = 0;
    note += strf(" secondary rc=0x%x '%s'", (unsigned)rc, rc >= 0 ? ci.secondary_dns : "");
    if (rc >= 0 && parse_ipv4(ci.secondary_dns, a)) add_server(out, a);
    memset(&ci, 0, sizeof(ci));
    rc = sceNetCtlGetInfo(ORBIS_NET_CTL_INFO_DEFAULT_ROUTE, &ci);
    ci.default_route[15] = 0;
    note += strf(" router rc=0x%x '%s'", (unsigned)rc, rc >= 0 ? ci.default_route : "");
    if (rc >= 0 && parse_ipv4(ci.default_route, a)) add_server(router, a);
#else
    if (const char* e = getenv("UPLINK_DNS")) {
        std::string s = e;
        size_t c = s.find(':');
        uint32_t a;
        if (parse_ipv4(c == std::string::npos ? s : s.substr(0, c), a)) add_server(out, a);
        note = "UPLINK_DNS";
        return;
    }
    note = "host";
#endif
}

int dns_port()
{
#ifndef __PS4__
    if (const char* e = getenv("UPLINK_DNS")) {
        const char* c = strchr(e, ':');
        if (c && atoi(c + 1) > 0) return atoi(c + 1);
    }
#endif
    return 53;
}

enum Ask { ASK_ANSWER, ASK_CNAME, ASK_NXDOMAIN, ASK_FAIL, ASK_CANCEL };

bool cancelled(const std::function<bool()>* cancel) { return cancel && (*cancel)(); }

// Asks one server for the A record(s) of `name` over UDP. Plain socket(AF_INET, SOCK_DGRAM, 0): no flag in the type argument,
// no errno, no setsockopt - only calls that are known to behave the same on the console and on the host.
Ask ask_server(uint32_t server_be, const std::string& name, std::vector<uint32_t>& addrs, std::string& cname, std::string& err,
               const std::function<bool()>* cancel)
{
    static uint32_t counter = 0x5a17;
    std::vector<uint8_t> q;
    uint16_t id = (uint16_t)((now_ms() * 2654435761u) ^ (++counter * 40503u));   // (a spoofed answer still has to pass the TLS certificate check)
    if (!dns_build_query(name, id, q)) { err = "bad host name"; return ASK_FAIL; }

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) { err = "could not open a UDP socket"; return ASK_FAIL; }
    int fl = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, fl | O_NONBLOCK);
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
#ifdef __PS4__
    sa.sin_len = sizeof(sa);
#endif
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)dns_port());
    sa.sin_addr.s_addr = server_be;
    if (connect(fd, (struct sockaddr*)&sa, sizeof(sa)) != 0) {
        err = "could not reach the DNS server (connect failed)";
        close(fd);
        return ASK_FAIL;
    }

    Ask result = ASK_FAIL;
    err = "no answer";
    for (int attempt = 0; attempt < 2 && result == ASK_FAIL; attempt++) {
        if (send(fd, q.data(), q.size(), 0) < 0) { err = "could not send the DNS query"; continue; }
        uint64_t deadline = now_ms() + 2500;
        for (;;) {
            if (cancelled(cancel)) { result = ASK_CANCEL; break; }
            uint64_t t = now_ms();
            if (t >= deadline) { err = "no answer"; break; }
            int slice = (int)(deadline - t);
            if (slice > 100) slice = 100;
            struct pollfd p = {fd, POLLIN, 0};
            if (poll(&p, 1, slice) <= 0) continue;
            uint8_t buf[1500];
            ssize_t n = recv(fd, buf, sizeof(buf), 0);
            if (n <= 0) continue;
            std::vector<uint32_t> got;
            std::string cn, perr;
            int r = dns_parse_reply(buf, (size_t)n, id, got, cn, perr);
            if (r == 3) continue;   // not the answer to our question (stray or late packet)
            if (r == 1) { addrs = got; result = ASK_ANSWER; break; }
            if (r == 2) { cname = cn; result = ASK_CNAME; break; }
            if (r == -1) { err = perr; result = ASK_NXDOMAIN; break; }
            err = perr;
            result = ASK_FAIL;
            break;
        }
        if (result == ASK_FAIL && err != "no answer") break;   // a real error from the server: asking again won't change it
    }
    close(fd);
    return result;
}

// Resolves through one server, following a CNAME with no address (recursive servers normally include the address).
Ask resolve_via(uint32_t server_be, const std::string& host, std::vector<uint32_t>& addrs, std::string& err, const std::function<bool()>* cancel)
{
    std::string name = host;
    for (int hop = 0; hop < 5; hop++) {
        std::string cname;
        Ask a = ask_server(server_be, name, addrs, cname, err, cancel);
        if (a != ASK_CNAME) return a;
        name = cname;
    }
    err = "too many CNAME redirects";
    return ASK_FAIL;
}

#ifdef __PS4__
const uint32_t kPublicDns[2] = {0x01010101u /* 1.1.1.1 */, 0x08080808u /* 8.8.8.8 */};   // same bytes in either order
#endif

// All of `servers`, in order. Returns true with addrs on success; `definite_no` is set when a server said the name does not exist.
bool resolve_udp(const std::vector<uint32_t>& servers, const std::string& host, std::vector<uint32_t>& addrs, std::string& err,
                 const std::function<bool()>* cancel, bool& definite_no, bool& cancelled_out)
{
    definite_no = false;
    cancelled_out = false;
    std::string why;
    for (uint32_t s : servers) {
        std::string e;
        Ask a = resolve_via(s, host, addrs, e, cancel);
        if (a == ASK_ANSWER) {
            logf("DNS: %s -> %s via %s", host.c_str(), dns_addr_text(addrs[0]).c_str(), dns_addr_text(s).c_str());
            return true;
        }
        if (a == ASK_CANCEL) { cancelled_out = true; err = "cancelled"; return false; }
        logf("DNS: server %s could not resolve %s: %s", dns_addr_text(s).c_str(), host.c_str(), e.c_str());
        if (!why.empty()) why += "; ";
        why += dns_addr_text(s) + ": " + e;
        if (a == ASK_NXDOMAIN) { definite_no = true; err = why; return false; }
    }
    err = servers.empty() ? "no DNS server to ask" : why;
    return false;
}

#ifdef __PS4__
bool resolve_sony(const std::string& host, std::vector<uint32_t>& addrs, std::string& err)
{
    static int pool = -2;
    if (pool == -2) {
        pool = sceNetPoolCreate("uplink_dns", 16 * 1024, 0);
        if (pool < 0) logf("DNS: sceNetPoolCreate failed (0x%08x)", (unsigned)pool);
    }
    if (pool < 0) { err = strf("sceNetPoolCreate failed (0x%08x)", (unsigned)pool); return false; }
    int rid = sceNetResolverCreate("uplink", pool, 0);
    if (rid < 0) { err = strf("sceNetResolverCreate failed (0x%08x)", (unsigned)rid); return false; }
    uint32_t a = 0;
    int rc = sceNetResolverStartNtoa(rid, host.c_str(), &a, 0, 0, 0);   // 0, 0 = the system's default timeout and retries
    sceNetResolverDestroy(rid);
    if (rc < 0 || a == 0) { err = strf("the console's resolver failed (0x%08x)", (unsigned)rc); return false; }
    addrs.assign(1, a);
    logf("DNS: %s -> %s via the console's resolver", host.c_str(), dns_addr_text(a).c_str());
    return true;
}
#endif

} // namespace

std::string dns_addr_text(uint32_t addr_be)
{
    uint8_t b[4];
    memcpy(b, &addr_be, 4);
    return strf("%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
}

bool dns_build_query(const std::string& host_in, uint16_t id, std::vector<uint8_t>& out)
{
    std::string host = host_in;
    if (!host.empty() && host.back() == '.') host.pop_back();
    if (host.empty() || host.size() > 253) return false;
    out.clear();
    out.push_back((uint8_t)(id >> 8)); out.push_back((uint8_t)id);
    out.push_back(0x01); out.push_back(0x00);                  // flags: recursion desired
    out.push_back(0); out.push_back(1);                        // one question
    for (int i = 0; i < 6; i++) out.push_back(0);              // no answer / authority / additional records
    size_t start = 0;
    while (start <= host.size()) {
        size_t dot = host.find('.', start);
        size_t end = dot == std::string::npos ? host.size() : dot;
        size_t len = end - start;
        if (len == 0 || len > 63) return false;
        out.push_back((uint8_t)len);
        out.insert(out.end(), host.begin() + (long)start, host.begin() + (long)end);
        if (dot == std::string::npos) break;
        start = dot + 1;
    }
    out.push_back(0);
    out.push_back(0); out.push_back(1);                        // type A
    out.push_back(0); out.push_back(1);                        // class IN
    return true;
}

int dns_parse_reply(const uint8_t* d, size_t n, uint16_t id, std::vector<uint32_t>& addrs, std::string& cname, std::string& err)
{
    addrs.clear();
    cname.clear();
    if (n < 12) { err = "reply too short"; return 3; }
    if ((uint16_t)((d[0] << 8) | d[1]) != id) { err = "reply for another query"; return 3; }
    unsigned flags = (unsigned)((d[2] << 8) | d[3]);
    if (!(flags & 0x8000)) { err = "not a reply"; return 3; }
    unsigned rcode = flags & 15;
    if (rcode == 3) { err = "no such host name"; return -1; }
    if (rcode != 0) {
        static const char* names[] = {"no error", "format error", "server failure", "no such name", "not implemented", "refused"};
        err = strf("the DNS server answered: %s (code %u)", rcode < 6 ? names[rcode] : "error", rcode);
        return 0;
    }
    unsigned qd = (unsigned)((d[4] << 8) | d[5]), an = (unsigned)((d[6] << 8) | d[7]);
    size_t p = 12;
    for (unsigned i = 0; i < qd; i++) {
        if (!skip_name(d, n, p) || p + 4 > n) { err = "damaged reply"; return 0; }
        p += 4;
    }
    for (unsigned i = 0; i < an; i++) {
        if (!skip_name(d, n, p) || p + 10 > n) { err = "damaged reply"; return 0; }
        unsigned type = (unsigned)((d[p] << 8) | d[p + 1]), cls = (unsigned)((d[p + 2] << 8) | d[p + 3]);
        size_t rdlen = (size_t)((d[p + 8] << 8) | d[p + 9]);
        p += 10;
        if (p + rdlen > n) { err = "damaged reply"; return 0; }
        if (type == 1 && cls == 1 && rdlen == 4) {
            uint32_t a;
            memcpy(&a, d + p, 4);
            addrs.push_back(a);
        } else if (type == 5 && cls == 1) {
            std::string c;
            if (read_name(d, n, p, c)) cname = c;
        }
        p += rdlen;
    }
    if (!addrs.empty()) return 1;
    if (!cname.empty()) return 2;
    err = (flags & 0x200) ? "the reply was cut short" : "the DNS server has no address for that name";
    return 0;
}

void dns_log_servers()
{
    std::vector<uint32_t> servers, router;
    std::string note;
    console_servers(servers, router, note);
    std::string list;
    for (uint32_t s : servers) list += (list.empty() ? "" : ", ") + dns_addr_text(s);
    logf("DNS: servers [%s] (%s)", list.empty() ? "none" : list.c_str(), note.c_str());
}

bool dns_resolve(const std::string& host_in, std::vector<uint32_t>& addrs, std::string& err, const std::function<bool()>* cancel)
{
    std::string host = lower(host_in);
    if (!host.empty() && host.back() == '.') host.pop_back();
    addrs.clear();
    uint32_t lit;
    if (parse_ipv4(host, lit)) { addrs.push_back(lit); return true; }
    if (host.empty()) { err = "no host name"; return false; }
    if (cache_get(host, addrs)) return true;

    uint64_t t0 = now_ms();
    std::vector<uint32_t> servers, router;
    std::string note, failures;
    console_servers(servers, router, note);

#ifdef __PS4__
    bool use_udp = true;
#else
    bool use_udp = getenv("UPLINK_DNS") != nullptr;   // the host's own resolver otherwise (the tests talk to 127.0.0.1)
#endif

    if (use_udp) {
        bool no = false, stop = false;
        std::string e;
        if (servers.empty()) logf("DNS: the console reports no DNS server (%s)", note.c_str());
        if (resolve_udp(servers, host, addrs, e, cancel, no, stop)) { cache_put(host, addrs); return true; }
        if (stop) { err = "cancelled"; return false; }
        if (no) { err = strf("DNS: %s does not exist (%s)", host.c_str(), e.c_str()); return false; }
        failures = e;
#ifdef __PS4__
        std::string se;
        if (resolve_sony(host, addrs, se)) { cache_put(host, addrs); return true; }
        logf("DNS: console resolver failed for %s: %s", host.c_str(), se.c_str());
        failures += "; console resolver: " + se;
        // The router, then public DNS: only reached when the console's own servers and resolver gave no answer at all.
        if (!router.empty()) {
            logf("DNS: asking the router (%s) for %s", dns_addr_text(router[0]).c_str(), host.c_str());
            if (resolve_udp(router, host, addrs, e, cancel, no, stop)) { cache_put(host, addrs); return true; }
            if (stop) { err = "cancelled"; return false; }
            failures += "; router: " + e;
        }
        std::vector<uint32_t> pub(kPublicDns, kPublicDns + 2);
        logf("DNS: asking public DNS (1.1.1.1, 8.8.8.8) for %s", host.c_str());
        if (resolve_udp(pub, host, addrs, e, cancel, no, stop)) { cache_put(host, addrs); return true; }
        if (stop) { err = "cancelled"; return false; }
        failures += "; public DNS: " + e;
#endif
        err = strf("DNS lookup of %s failed (%s)", host.c_str(), failures.c_str());
        dns_log_servers();
        logf("DNS: lookup of %s failed after %llu ms", host.c_str(), (unsigned long long)(now_ms() - t0));
        return false;
    }

    // host build: the system resolver
    struct addrinfo hints;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    struct addrinfo* res = nullptr;
    int rc = getaddrinfo(host.c_str(), nullptr, &hints, &res);
    if (rc != 0 || !res) {
        err = strf("DNS lookup of %s failed (%s)", host.c_str(), rc ? gai_strerror(rc) : "no address");
        return false;
    }
    for (struct addrinfo* a = res; a; a = a->ai_next)
        if (a->ai_family == AF_INET) addrs.push_back(((struct sockaddr_in*)a->ai_addr)->sin_addr.s_addr);
    freeaddrinfo(res);
    if (addrs.empty()) { err = strf("DNS lookup of %s failed (no IPv4 address)", host.c_str()); return false; }
    cache_put(host, addrs);
    return true;
}
