#include "net.h"
#include "dns.h"
#include "platform.h"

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
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <netdb.h>

#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>
#include <mbedtls/entropy.h>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/error.h>

namespace {

// mbedTLS's socket module is not built on the console, so the I/O error codes are our own.
// The OpenOrbis headers carry the Linux numbers for the socket options, the kernel is FreeBSD (0xffff = SOL_SOCKET).
#ifdef __PS4__
const int kSolSocket = 0xffff, kSoError = 0x1007, kSoNoSigPipe = 0x800;
#else
const int kSolSocket = SOL_SOCKET, kSoError = SO_ERROR, kSoNoSigPipe = 0;
#endif
const int kBioSendFailed = -0x0046, kBioRecvFailed = -0x004C, kBioConnReset = -0x0050;

Mutex g_pool_lock, g_rng_lock;
bool g_tls_ready = false;
bool g_insecure = false;
mbedtls_ssl_config g_conf, g_conf_open;   // g_conf_open: no certificate check (a station with an expired certificate is still only music)
mbedtls_x509_crt g_ca;
mbedtls_entropy_context g_entropy;
mbedtls_ctr_drbg_context g_drbg;

int rng_cb(void*, unsigned char* out, size_t n)
{
    Guard g(g_rng_lock);
    return mbedtls_ctr_drbg_random(&g_drbg, out, n);
}

std::string tls_err(int rc)
{
    char b[160];
    mbedtls_strerror(rc, b, sizeof(b));
    return strf("%s (-0x%04x)", b, (unsigned)-rc);
}

struct Conn {
    int fd = -1;
    bool tls = false;
    bool ssl_ready = false;
    std::string host;
    int port = 0;
    mbedtls_ssl_context ssl;
    uint64_t last_used_ms = 0;
    int timeout_ms = 30000;
    const std::function<bool()>* cancel = nullptr;
    bool cert_failed = false;

    Conn() { mbedtls_ssl_init(&ssl); }
    ~Conn() { close_all(); }
    void close_all()
    {
        if (ssl_ready) { mbedtls_ssl_close_notify(&ssl); }
        mbedtls_ssl_free(&ssl);
        mbedtls_ssl_init(&ssl);
        ssl_ready = false;
        if (fd >= 0) { ::close(fd); fd = -1; }
    }
};

uint64_t now_ms()
{
    struct timeval tv;
    gettimeofday(&tv, nullptr);
    return (uint64_t)tv.tv_sec * 1000 + tv.tv_usec / 1000;
}

// Waits until the socket is ready. 1 = ready, 0 = timed out, -1 = cancelled. Polls in slices so a cancel is noticed.
// (No errno anywhere on this path: a worker thread's errno is not trustworthy on the console.)
int wait_fd(Conn* c, short ev)
{
    int left = c->timeout_ms;
    for (;;) {
        if (c->cancel && (*c->cancel)()) return -1;
        int slice = left < 200 ? left : 200;
        struct pollfd p = {c->fd, ev, 0};
        int r = poll(&p, 1, slice);
        if (r > 0) return 1;
        left -= slice;
        if (left <= 0) return 0;
    }
}

int bio_send(void* ctx, const unsigned char* buf, size_t len)
{
    Conn* c = (Conn*)ctx;
    for (int tries = 0; tries < 3; tries++) {
        int w = wait_fd(c, POLLOUT);
        if (w == 0) return MBEDTLS_ERR_SSL_TIMEOUT;
        if (w < 0) return kBioSendFailed;
        ssize_t n = ::send(c->fd, buf, len, 0);
        if (n >= 0) return (int)n;
    }
    return kBioSendFailed;
}

int bio_recv(void* ctx, unsigned char* buf, size_t len)
{
    Conn* c = (Conn*)ctx;
    for (int tries = 0; tries < 3; tries++) {
        int w = wait_fd(c, POLLIN);
        if (w == 0) return MBEDTLS_ERR_SSL_TIMEOUT;
        if (w < 0) return kBioRecvFailed;
        ssize_t n = ::recv(c->fd, buf, len, 0);
        if (n > 0) return (int)n;
        if (n == 0) return 0;   // EOF -> mbedTLS reports it
    }
    return kBioRecvFailed;
}

bool tcp_open(const std::string& host, int port, int timeout_ms, int& fd_out, std::string& err, const std::function<bool()>* cancel)
{
    std::vector<uint32_t> addrs;   // IPv4 only: the console's network is IPv4
    if (!dns_lookup(host, addrs, err, cancel)) return false;
    int fd = -1;
    std::string last = "no address";
    for (uint32_t addr : addrs) {
        struct sockaddr_in sa;
        memset(&sa, 0, sizeof(sa));
#ifdef __PS4__
        sa.sin_len = sizeof(sa);
#endif
        sa.sin_family = AF_INET;
        sa.sin_port = htons((uint16_t)port);
        sa.sin_addr.s_addr = addr;
        fd = socket(AF_INET, SOCK_STREAM, 0);
        if (fd < 0) { last = "socket() failed"; continue; }
        int fl = fcntl(fd, F_GETFL, 0);
        fcntl(fd, F_SETFL, fl | O_NONBLOCK);
        int one = 1;
        if (kSoNoSigPipe) setsockopt(fd, kSolSocket, kSoNoSigPipe, &one, sizeof(one));
        int r = ::connect(fd, (struct sockaddr*)&sa, sizeof(sa));
        if (r != 0) {
            // In progress, or failed at once: either way poll() tells (writable, or an error condition).
            Conn probe;
            probe.fd = fd;
            probe.timeout_ms = timeout_ms;
            probe.cancel = cancel;
            int w = wait_fd(&probe, POLLOUT);
            probe.fd = -1;
            if (w < 0) { last = "cancelled"; ::close(fd); fd = -1; break; }
            if (w == 0) { last = "connect timed out"; ::close(fd); fd = -1; continue; }
            int soerr = 0;
            socklen_t l = sizeof(soerr);
            getsockopt(fd, kSolSocket, kSoError, &soerr, &l);
            if (soerr) { last = strf("connect: %s", sys_err(soerr)); ::close(fd); fd = -1; continue; }
        }
        // stays non-blocking: every read and write waits in poll() first
        break;
    }
    if (fd < 0) { err = strf("%s:%d - %s", host.c_str(), port, last.c_str()); return false; }
    int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    fd_out = fd;
    return true;
}

struct Url {
    bool tls = true;
    std::string host, target;
    int port = 443;
};

bool parse_url(const std::string& u, Url& out)
{
    size_t p = u.find("://");
    if (p == std::string::npos) return false;
    std::string scheme = u.substr(0, p);
    for (auto& ch : scheme) if (ch >= 'A' && ch <= 'Z') ch = (char)(ch + 32);
    if (scheme == "https") { out.tls = true; out.port = 443; }
    else if (scheme == "http") { out.tls = false; out.port = 80; }
    else return false;
    size_t hs = p + 3;
    size_t he = u.find_first_of("/?#", hs);
    std::string hostport = u.substr(hs, he == std::string::npos ? std::string::npos : he - hs);
    // station addresses are typed in by hand: a #fragment is not for the server, and a space would break the request line
    std::string target = he == std::string::npos ? "" : u.substr(he, u.find('#', he) == std::string::npos ? std::string::npos : u.find('#', he) - he);
    out.target.clear();
    for (unsigned char ch : target) {
        if (ch <= 0x20 || ch == 0x7f) out.target += strf("%%%02X", ch);
        else out.target += (char)ch;
    }
    if (out.target.empty() || out.target[0] != '/') out.target = "/" + out.target;
    size_t at = hostport.rfind('@');   // "user:password@host": no log-ins here, but the host is still the host
    if (at != std::string::npos) hostport = hostport.substr(at + 1);
    size_t colon = hostport.rfind(':');
    if (colon != std::string::npos) {
        out.port = atoi(hostport.c_str() + colon + 1);
        hostport = hostport.substr(0, colon);
    }
    out.host = hostport;
    return !out.host.empty() && out.port > 0;
}

// ---- connection I/O

int conn_write(Conn* c, const uint8_t* d, size_t n, std::string& err)
{
    size_t done = 0;
    int bad = 0;
    while (done < n) {
        int r;
        if (c->tls) {
            r = mbedtls_ssl_write(&c->ssl, d + done, n - done);
            if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
            if (r < 0) { err = "send: " + tls_err(r); return -1; }
        } else {
            int w = wait_fd(c, POLLOUT);
            if (w < 0) { err = "cancelled"; return -1; }
            if (w == 0) { err = "timed out sending to the server"; return -1; }
            r = (int)::send(c->fd, d + done, n - done, 0);
            if (r < 0) { if (++bad > 3) { err = "send failed"; return -1; } continue; }
        }
        done += (size_t)r;
    }
    return 0;
}

// Returns bytes read, 0 on clean EOF, -1 on error (err set).
int conn_read(Conn* c, uint8_t* d, size_t n, std::string& err)
{
    int bad = 0;
    for (;;) {
        int r;
        if (c->tls) {
            r = mbedtls_ssl_read(&c->ssl, d, n);
            if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
            if (r == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY || r == kBioConnReset) return 0;
            if (r == MBEDTLS_ERR_SSL_TIMEOUT) { err = "timed out waiting for the server"; return -1; }
            if (r == kBioRecvFailed && c->cancel && (*c->cancel)()) { err = "cancelled"; return -1; }
            if (r < 0) { err = "receive: " + tls_err(r); return -1; }
            return r;
        }
        int w = wait_fd(c, POLLIN);
        if (w < 0) { err = "cancelled"; return -1; }
        if (w == 0) { err = "timed out waiting for the server"; return -1; }
        r = (int)::recv(c->fd, d, n, 0);
        if (r < 0) { if (++bad > 3) { err = "receive failed"; return -1; } continue; }
        return r;
    }
}

bool conn_open(Conn* c, const Url& u, int timeout_ms, bool insecure, const std::function<bool()>* cancel, std::string& err)
{
    c->cancel = cancel;
    if (!tcp_open(u.host, u.port, timeout_ms, c->fd, err, cancel)) return false;
    c->host = u.host;
    c->port = u.port;
    c->tls = u.tls;
    c->timeout_ms = timeout_ms;
    if (!u.tls) return true;
    if (!g_tls_ready) { err = "TLS is not initialised (no CA bundle loaded)"; c->close_all(); return false; }
    mbedtls_ssl_init(&c->ssl);
    int rc = mbedtls_ssl_setup(&c->ssl, insecure ? &g_conf_open : &g_conf);
    if (rc != 0) { err = "TLS setup: " + tls_err(rc); c->close_all(); return false; }
    c->ssl_ready = true;
    mbedtls_ssl_set_hostname(&c->ssl, u.host.c_str());
    mbedtls_ssl_set_bio(&c->ssl, c, bio_send, bio_recv, nullptr);
    for (;;) {
        rc = mbedtls_ssl_handshake(&c->ssl);
        if (rc == 0) break;
        if (rc == MBEDTLS_ERR_SSL_WANT_READ || rc == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
        if (rc == MBEDTLS_ERR_X509_CERT_VERIFY_FAILED) {
            uint32_t fl = mbedtls_ssl_get_verify_result(&c->ssl);
            char b[256];
            mbedtls_x509_crt_verify_info(b, sizeof(b), "", fl);
            std::string s = trim(b);
            err = strf("%s: certificate rejected (%s). Is the console clock right?", u.host.c_str(), s.c_str());
            c->cert_failed = true;
        } else {
            err = strf("%s: TLS handshake failed: %s", u.host.c_str(), tls_err(rc).c_str());
        }
        c->ssl_ready = false;   // no close_notify on a failed handshake
        c->close_all();
        return false;
    }
    return true;
}

// ---- pool (one idle connection per host:port is plenty)

std::vector<Conn*> g_pool;

Conn* pool_take(const Url& u)
{
    Guard g(g_pool_lock);
    uint64_t t = now_ms();
    for (size_t i = 0; i < g_pool.size(); i++) {
        Conn* c = g_pool[i];
        if (c->host == u.host && c->port == u.port && c->tls == u.tls) {
            g_pool.erase(g_pool.begin() + i);
            if (t - c->last_used_ms > 20000) { delete c; return nullptr; }   // servers drop idle connections early
            return c;
        }
    }
    return nullptr;
}

void pool_put(Conn* c)
{
    Guard g(g_pool_lock);
    c->last_used_ms = now_ms();
    while (g_pool.size() >= 4) { delete g_pool.front(); g_pool.erase(g_pool.begin()); }
    g_pool.push_back(c);
}

std::string lower(std::string s)
{
    for (auto& ch : s) if (ch >= 'A' && ch <= 'Z') ch = (char)(ch + 32);
    return s;
}

// One attempt on a given connection. Sets *stale when the connection died before any response byte arrived.
enum RunResult { RUN_OK, RUN_FAIL, RUN_STALE, RUN_HEAD_STOP };

RunResult run_on(Conn* c, const Url& u, HttpRequest& req, HttpResponse& resp, bool& keep, std::string& err)
{
    std::string head = req.method + " " + u.target + " HTTP/1.1\r\n";
    bool default_port = (u.tls && u.port == 443) || (!u.tls && u.port == 80);
    head += "Host: " + u.host + (default_port ? "" : strf(":%d", u.port)) + "\r\n";
    head += "User-Agent: " + (req.user_agent.empty() ? std::string("Longwave/1.0 (PlayStation 4)") : req.user_agent) + "\r\nAccept: */*\r\nConnection: " + (req.keep_alive ? "keep-alive" : "close") + "\r\n";
    bool have_len = false;
    for (auto& h : req.headers) {
        head += h.first + ": " + h.second + "\r\n";
        if (lower(h.first) == "content-length") have_len = true;
    }
    if (!have_len && (req.body_len > 0 || req.method == "POST" || req.method == "PUT"))
        head += strf("Content-Length: %zu\r\n", req.body_len);
    head += "\r\n";

    if (conn_write(c, (const uint8_t*)head.data(), head.size(), err) != 0) return RUN_STALE;
    size_t sent = 0;
    while (sent < req.body_len) {
        if (req.cancel && req.cancel()) { err = "cancelled"; return RUN_FAIL; }
        size_t n = req.body_len - sent;
        if (n > 32768) n = 32768;
        if (conn_write(c, req.body + sent, n, err) != 0) return sent == 0 ? RUN_STALE : RUN_FAIL;
        sent += n;
        if (req.on_send_progress) req.on_send_progress(sent, req.body_len);
    }

    // ---- response head
    std::string buf;
    uint8_t tmp[8192];
    size_t head_end = std::string::npos;
    bool got_any = false;
    while (head_end == std::string::npos) {
        if (req.cancel && req.cancel()) { err = "cancelled"; return RUN_FAIL; }
        int r = conn_read(c, tmp, sizeof(tmp), err);
        if (r < 0) return got_any ? RUN_FAIL : RUN_STALE;
        if (r == 0) { err = "server closed the connection"; return got_any ? RUN_FAIL : RUN_STALE; }
        got_any = true;
        buf.append((char*)tmp, r);
        head_end = buf.find("\r\n\r\n");
        if (buf.size() > 65536 && head_end == std::string::npos) { err = "response header too large"; return RUN_FAIL; }
    }
    std::string head_txt = buf.substr(0, head_end);
    std::string rest = buf.substr(head_end + 4);
    // status line
    size_t sp = head_txt.find(' ');
    // Shoutcast 1 servers answer "ICY 200 OK"
    bool icy = head_txt.compare(0, 4, "ICY ") == 0;
    if ((!icy && head_txt.compare(0, 5, "HTTP/") != 0) || sp == std::string::npos) { err = "bad HTTP response"; return RUN_FAIL; }
    resp.status = atoi(head_txt.c_str() + sp + 1);
    size_t pos = head_txt.find("\r\n");
    while (pos != std::string::npos) {
        size_t nl = head_txt.find("\r\n", pos + 2);
        std::string line = head_txt.substr(pos + 2, nl == std::string::npos ? std::string::npos : nl - pos - 2);
        pos = nl;
        size_t colon = line.find(':');
        if (colon == std::string::npos) continue;
        std::string k = lower(line.substr(0, colon));
        std::string v = trim(line.substr(colon + 1));
        auto it = resp.headers.find(k);
        if (it == resp.headers.end()) resp.headers[k] = v; else it->second += ", " + v;
    }
    std::string te = lower(resp.header("transfer-encoding"));
    std::string cl = resp.header("content-length");
    std::string conn_hdr = lower(resp.header("connection"));
    keep = conn_hdr.find("close") == std::string::npos && req.keep_alive && !icy;
    if (req.on_head && !req.on_head(resp)) { keep = false; err = "aborted"; return RUN_HEAD_STOP; }

    uint64_t total = 0;
    auto emit = [&](const uint8_t* d, size_t n) -> bool {
        total += n;
        if (req.on_body) return req.on_body(d, n);
        if (resp.body.size() + n > req.max_body) { err = "response too large"; return false; }
        resp.body.append((const char*)d, n);
        return true;
    };

    bool no_body = (req.method == "HEAD") || resp.status == 204 || resp.status == 304 || (resp.status >= 100 && resp.status < 200);
    if (no_body) return RUN_OK;

    if (te.find("chunked") != std::string::npos) {
        // chunked decoding: state machine over a byte queue
        std::string q = rest;
        auto fill = [&]() -> bool {
            if (req.cancel && req.cancel()) { err = "cancelled"; return false; }
            int r = conn_read(c, tmp, sizeof(tmp), err);
            if (r <= 0) { if (r == 0) err = "connection closed inside a chunked body"; return false; }
            q.append((char*)tmp, r);
            return true;
        };
        for (;;) {
            size_t nl;
            while ((nl = q.find("\r\n")) == std::string::npos) if (!fill()) return RUN_FAIL;
            size_t chunk = strtoull(q.c_str(), nullptr, 16);
            q.erase(0, nl + 2);
            if (chunk == 0) {
                // trailers until blank line
                for (;;) {
                    while ((nl = q.find("\r\n")) == std::string::npos) if (!fill()) return RUN_FAIL;
                    bool blank = nl == 0;
                    q.erase(0, nl + 2);
                    if (blank) break;
                }
                return RUN_OK;
            }
            while (chunk > 0) {
                if (q.empty() && !fill()) return RUN_FAIL;
                size_t n = q.size() < chunk ? q.size() : chunk;
                if (!emit((const uint8_t*)q.data(), n)) { if (err.empty()) err = "aborted"; return RUN_FAIL; }
                q.erase(0, n);
                chunk -= n;
            }
            while (q.size() < 2) if (!fill()) return RUN_FAIL;
            q.erase(0, 2);
        }
    }

    if (!cl.empty()) {
        uint64_t want = strtoull(cl.c_str(), nullptr, 10);
        uint64_t have = 0;
        if (!rest.empty()) {
            size_t n = rest.size() > want ? (size_t)want : rest.size();
            if (!emit((const uint8_t*)rest.data(), n)) { if (err.empty()) err = "aborted"; return RUN_FAIL; }
            have += n;
        }
        while (have < want) {
            if (req.cancel && req.cancel()) { err = "cancelled"; return RUN_FAIL; }
            size_t n = want - have < sizeof(tmp) ? (size_t)(want - have) : sizeof(tmp);
            int r = conn_read(c, tmp, n, err);
            if (r < 0) return RUN_FAIL;
            if (r == 0) { err = "connection closed before the whole response arrived"; return RUN_FAIL; }
            if (!emit(tmp, r)) { if (err.empty()) err = "aborted"; return RUN_FAIL; }
            have += r;
        }
        return RUN_OK;
    }

    // no length: read to end of stream, connection cannot be reused
    keep = false;
    if (!rest.empty() && !emit((const uint8_t*)rest.data(), rest.size())) { if (err.empty()) err = "aborted"; return RUN_FAIL; }
    for (;;) {
        if (req.cancel && req.cancel()) { err = "cancelled"; return RUN_FAIL; }
        int r = conn_read(c, tmp, sizeof(tmp), err);
        if (r < 0) return RUN_FAIL;
        if (r == 0) return RUN_OK;
        if (!emit(tmp, r)) { if (err.empty()) err = "aborted"; return RUN_FAIL; }
    }
}

} // namespace

bool net_load_ca(const std::string& pem, std::string& err)
{
    Guard g(g_pool_lock);
    if (g_tls_ready) return true;
    mbedtls_ssl_config_init(&g_conf);
    mbedtls_x509_crt_init(&g_ca);
    mbedtls_entropy_init(&g_entropy);
    mbedtls_ctr_drbg_init(&g_drbg);
    int rc = mbedtls_ctr_drbg_seed(&g_drbg, mbedtls_entropy_func, &g_entropy, (const unsigned char*)"longwave", 8);
    if (rc != 0) { err = "random generator: " + tls_err(rc); return false; }
    // Returns the number of certificates that failed to parse (a few exotic roots do); ignore unless nothing loaded.
    rc = mbedtls_x509_crt_parse(&g_ca, (const unsigned char*)pem.c_str(), pem.size() + 1);
    if (g_ca.version == 0) { err = "no usable root certificates in the CA bundle"; return false; }
    if (rc > 0) logf("CA bundle: %d certificate(s) skipped", rc);
    rc = mbedtls_ssl_config_defaults(&g_conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
    if (rc != 0) { err = "TLS config: " + tls_err(rc); return false; }
    mbedtls_ssl_conf_max_tls_version(&g_conf, MBEDTLS_SSL_VERSION_TLS1_2);   // 1.3 would need PSA; every server we talk to has 1.2
    mbedtls_ssl_conf_min_tls_version(&g_conf, MBEDTLS_SSL_VERSION_TLS1_2);
    mbedtls_ssl_conf_authmode(&g_conf, g_insecure ? MBEDTLS_SSL_VERIFY_NONE : MBEDTLS_SSL_VERIFY_REQUIRED);
    mbedtls_ssl_conf_ca_chain(&g_conf, &g_ca, nullptr);
    mbedtls_ssl_conf_rng(&g_conf, rng_cb, nullptr);
    mbedtls_ssl_config_init(&g_conf_open);
    mbedtls_ssl_config_defaults(&g_conf_open, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
    mbedtls_ssl_conf_max_tls_version(&g_conf_open, MBEDTLS_SSL_VERSION_TLS1_2);
    mbedtls_ssl_conf_min_tls_version(&g_conf_open, MBEDTLS_SSL_VERSION_TLS1_2);
    mbedtls_ssl_conf_authmode(&g_conf_open, MBEDTLS_SSL_VERIFY_NONE);
    mbedtls_ssl_conf_rng(&g_conf_open, rng_cb, nullptr);
    g_tls_ready = true;
    return true;
}

void net_set_insecure(bool on)
{
    g_insecure = on;
    if (g_tls_ready) mbedtls_ssl_conf_authmode(&g_conf, on ? MBEDTLS_SSL_VERIFY_NONE : MBEDTLS_SSL_VERIFY_REQUIRED);
}

void net_close_all()
{
    Guard g(g_pool_lock);
    for (Conn* c : g_pool) delete c;
    g_pool.clear();
}

bool net_random(uint8_t* out, size_t n)
{
    if (!g_tls_ready) return false;
    return rng_cb(nullptr, out, n) == 0;
}

bool http_do(HttpRequest& req, HttpResponse& resp, std::string& err)
{
    Url u;
    if (!parse_url(req.url, u)) { err = "bad URL: " + req.url; return false; }
    bool insecure = req.insecure;
    const std::function<bool()>* cancel = req.cancel ? &req.cancel : nullptr;
    for (int attempt = 0; attempt < 3; attempt++) {
        resp = HttpResponse();
        err.clear();
        bool reused = true;
        Conn* c = req.keep_alive ? pool_take(u) : nullptr;
        if (!c) {
            reused = false;
            c = new Conn();
            int ct = req.timeout_ms > 15000 ? 15000 : req.timeout_ms;
            if (!conn_open(c, u, ct, insecure, cancel, err)) {
                bool cert = c->cert_failed;
                delete c;
                if (cert && req.relax_on_cert_error && !insecure) { insecure = true; continue; }   // only music: play it anyway
                return false;
            }
        }
        c->timeout_ms = req.timeout_ms;
        c->cancel = cancel;
        bool keep = true;
        RunResult r = run_on(c, u, req, resp, keep, err);
        c->cancel = nullptr;
        if (r == RUN_OK) {
            if (keep) pool_put(c); else delete c;
            return true;
        }
        delete c;
        if (r == RUN_HEAD_STOP) return false;
        if (r == RUN_STALE && reused) continue;   // idle connection had been dropped by the server: retry once on a fresh one
        return false;
    }
    return false;
}

// ---- helpers

std::string url_encode(const std::string& s)
{
    static const char* hex = "0123456789ABCDEF";
    std::string o;
    for (unsigned char c : s) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') o += (char)c;
        else { o += '%'; o += hex[c >> 4]; o += hex[c & 15]; }
    }
    return o;
}

std::string form_encode(const std::vector<std::pair<std::string, std::string>>& kv)
{
    std::string o;
    for (auto& p : kv) {
        if (!o.empty()) o += '&';
        o += url_encode(p.first) + "=" + url_encode(p.second);
    }
    return o;
}

std::string base64url_encode(const uint8_t* d, size_t n)
{
    static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    std::string o;
    size_t i = 0;
    for (; i + 2 < n; i += 3) {
        o += t[d[i] >> 2];
        o += t[((d[i] & 3) << 4) | (d[i + 1] >> 4)];
        o += t[((d[i + 1] & 15) << 2) | (d[i + 2] >> 6)];
        o += t[d[i + 2] & 63];
    }
    if (n - i == 1) { o += t[d[i] >> 2]; o += t[(d[i] & 3) << 4]; }
    else if (n - i == 2) { o += t[d[i] >> 2]; o += t[((d[i] & 3) << 4) | (d[i + 1] >> 4)]; o += t[(d[i + 1] & 15) << 2]; }
    return o;
}

std::string base64_std_encode(const uint8_t* d, size_t n)
{
    std::string o = base64url_encode(d, n);
    for (auto& c : o) { if (c == '-') c = '+'; else if (c == '_') c = '/'; }
    while (o.size() % 4) o += '=';
    return o;
}

bool base64url_decode(const std::string& s, std::vector<uint8_t>& out)
{
    out.clear();
    uint32_t acc = 0;
    int bits = 0;
    for (char ch : s) {
        int v;
        if (ch >= 'A' && ch <= 'Z') v = ch - 'A';
        else if (ch >= 'a' && ch <= 'z') v = ch - 'a' + 26;
        else if (ch >= '0' && ch <= '9') v = ch - '0' + 52;
        else if (ch == '-' || ch == '+') v = 62;
        else if (ch == '_' || ch == '/') v = 63;
        else if (ch == '=' || ch == ',' || ch == ' ' || ch == '\n' || ch == '\r') continue;
        else return false;
        acc = (acc << 6) | (uint32_t)v;
        bits += 6;
        if (bits >= 8) { bits -= 8; out.push_back((uint8_t)((acc >> bits) & 255)); }
    }
    return true;
}
