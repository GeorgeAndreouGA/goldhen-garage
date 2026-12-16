#include "net.h"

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
const int kBioSendFailed = -0x0046, kBioRecvFailed = -0x004C, kBioConnReset = -0x0050;

struct Lock {
    pthread_mutex_t m;
    Lock() { pthread_mutex_init(&m, nullptr); }
    void lock() { pthread_mutex_lock(&m); }
    void unlock() { pthread_mutex_unlock(&m); }
};
struct Guard {
    Lock& l;
    explicit Guard(Lock& x) : l(x) { l.lock(); }
    ~Guard() { l.unlock(); }
};

Lock g_pool_lock, g_rng_lock;
bool g_tls_ready = false;
bool g_insecure = false;
mbedtls_ssl_config g_conf;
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
    bool* cancel_flag = nullptr;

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

int bio_send(void* ctx, const unsigned char* buf, size_t len)
{
    Conn* c = (Conn*)ctx;
    for (;;) {
        ssize_t n = ::send(c->fd, buf, len, 0);
        if (n >= 0) return (int)n;
        if (errno == EINTR) continue;
        if (errno == EAGAIN || errno == EWOULDBLOCK) return MBEDTLS_ERR_SSL_TIMEOUT;
        return kBioSendFailed;
    }
}

int bio_recv(void* ctx, unsigned char* buf, size_t len)
{
    Conn* c = (Conn*)ctx;
    for (;;) {
        ssize_t n = ::recv(c->fd, buf, len, 0);
        if (n > 0) return (int)n;
        if (n == 0) return 0;   // EOF -> mbedTLS reports it
        if (errno == EINTR) continue;
        if (errno == EAGAIN || errno == EWOULDBLOCK) return MBEDTLS_ERR_SSL_TIMEOUT;
        return kBioRecvFailed;
    }
}

bool tcp_open(const std::string& host, int port, int timeout_ms, int& fd_out, std::string& err)
{
    struct addrinfo hints;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;       // the console's network is IPv4; skipping AAAA saves seconds on some routers
    hints.ai_socktype = SOCK_STREAM;
    struct addrinfo* res = nullptr;
    int rc = getaddrinfo(host.c_str(), strf("%d", port).c_str(), &hints, &res);
    if (rc != 0 || !res) {
        err = strf("DNS lookup of %s failed (%s)", host.c_str(), rc ? gai_strerror(rc) : "no address");
        return false;
    }
    int fd = -1;
    std::string last = "no address";
    for (struct addrinfo* a = res; a; a = a->ai_next) {
        fd = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
        if (fd < 0) { last = strf("socket: %s", sys_err(errno)); continue; }
        int fl = fcntl(fd, F_GETFL, 0);
        fcntl(fd, F_SETFL, fl | O_NONBLOCK);
        int r = ::connect(fd, a->ai_addr, a->ai_addrlen);
        if (r != 0 && errno != EINPROGRESS) { last = strf("connect: %s", sys_err(errno)); ::close(fd); fd = -1; continue; }
        if (r != 0) {
            struct pollfd p = {fd, POLLOUT, 0};
            r = poll(&p, 1, timeout_ms);
            if (r <= 0) { last = "connect timed out"; ::close(fd); fd = -1; continue; }
            int soerr = 0;
            socklen_t l = sizeof(soerr);
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &soerr, &l);
            if (soerr) { last = strf("connect: %s", sys_err(soerr)); ::close(fd); fd = -1; continue; }
        }
        fcntl(fd, F_SETFL, fl & ~O_NONBLOCK);
        break;
    }
    freeaddrinfo(res);
    if (fd < 0) { err = strf("%s:%d - %s", host.c_str(), port, last.c_str()); return false; }
    int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    struct timeval tv = {timeout_ms / 1000, (timeout_ms % 1000) * 1000};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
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
    if (scheme == "https") { out.tls = true; out.port = 443; }
    else if (scheme == "http") { out.tls = false; out.port = 80; }
    else return false;
    size_t hs = p + 3;
    size_t he = u.find_first_of("/?#", hs);
    std::string hostport = u.substr(hs, he == std::string::npos ? std::string::npos : he - hs);
    out.target = he == std::string::npos ? "/" : u.substr(he);
    if (out.target[0] != '/') out.target = "/" + out.target;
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
    while (done < n) {
        int r;
        if (c->tls) {
            r = mbedtls_ssl_write(&c->ssl, d + done, n - done);
            if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
            if (r < 0) { err = "send: " + tls_err(r); return -1; }
        } else {
            r = (int)::send(c->fd, d + done, n - done, 0);
            if (r < 0 && errno == EINTR) continue;
            if (r < 0) { err = strf("send: %s", sys_err(errno)); return -1; }
        }
        done += (size_t)r;
    }
    return 0;
}

// Returns bytes read, 0 on clean EOF, -1 on error (err set).
int conn_read(Conn* c, uint8_t* d, size_t n, std::string& err)
{
    for (;;) {
        int r;
        if (c->tls) {
            r = mbedtls_ssl_read(&c->ssl, d, n);
            if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
            // a server that just hangs up (no close_notify) is an ordinary end of stream
            if (r == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY || r == MBEDTLS_ERR_SSL_CONN_EOF || r == kBioConnReset) return 0;
            if (r == MBEDTLS_ERR_SSL_TIMEOUT) { err = "timed out waiting for the server"; return -1; }
            if (r < 0) { err = "receive: " + tls_err(r); return -1; }
            return r;
        }
        r = (int)::recv(c->fd, d, n, 0);
        if (r < 0 && errno == EINTR) continue;
        if (r < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) { err = "timed out waiting for the server"; return -1; }
        if (r < 0) { err = strf("receive: %s", sys_err(errno)); return -1; }
        return r;
    }
}

bool conn_open(Conn* c, const Url& u, int timeout_ms, std::string& err)
{
    if (!tcp_open(u.host, u.port, timeout_ms, c->fd, err)) return false;
    c->host = u.host;
    c->port = u.port;
    c->tls = u.tls;
    c->timeout_ms = timeout_ms;
    if (!u.tls) return true;
    if (!g_tls_ready) { err = "TLS is not initialised (no CA bundle loaded)"; c->close_all(); return false; }
    mbedtls_ssl_init(&c->ssl);
    int rc = mbedtls_ssl_setup(&c->ssl, &g_conf);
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
enum RunResult { RUN_OK, RUN_FAIL, RUN_STALE };

RunResult run_on(Conn* c, const Url& u, HttpRequest& req, HttpResponse& resp, bool& keep, std::string& err)
{
    std::string head = req.method + " " + u.target + " HTTP/1.1\r\n";
    bool default_port = (u.tls && u.port == 443) || (!u.tls && u.port == 80);
    head += "Host: " + u.host + (default_port ? "" : strf(":%d", u.port)) + "\r\n";
    head += "User-Agent: Uplink/" APP_VERSION "\r\nAccept: */*\r\nConnection: keep-alive\r\n";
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
        // Only a connection that was closed under us is "stale" and worth one silent resend. After a timeout the server may
        // well have acted on the request, and sending it again could make a second copy of the file.
        if (r < 0) return (got_any || err.compare(0, 9, "timed out") == 0) ? RUN_FAIL : RUN_STALE;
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
    if (head_txt.compare(0, 5, "HTTP/") != 0 || sp == std::string::npos) { err = "bad HTTP response"; return RUN_FAIL; }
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
    keep = conn_hdr.find("close") == std::string::npos;

    uint64_t total = 0;
    const bool redirect_answer = req.max_redirects > 0 && (resp.status == 301 || resp.status == 302 || resp.status == 303 || resp.status == 307 ||
                                                           resp.status == 308) && !resp.header("location").empty();
    auto emit = [&](const uint8_t* d, size_t n) -> bool {
        total += n;
        if (req.on_body && !redirect_answer) return req.on_body(d, n);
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
    int rc = mbedtls_ctr_drbg_seed(&g_drbg, mbedtls_entropy_func, &g_entropy, (const unsigned char*)"uplink", 6);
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

static bool http_once(HttpRequest& req, HttpResponse& resp, std::string& err)
{
    Url u;
    if (!parse_url(req.url, u)) { err = "bad URL: " + req.url; return false; }
    for (int attempt = 0; attempt < 2; attempt++) {
        resp = HttpResponse();
        err.clear();
        bool reused = true;
        Conn* c = pool_take(u);
        if (!c) {
            reused = false;
            c = new Conn();
            if (!conn_open(c, u, req.timeout_ms > 15000 ? 15000 : req.timeout_ms, err)) { delete c; return false; }
        }
        // per-request timeouts on a reused socket
        struct timeval tv = {req.timeout_ms / 1000, (req.timeout_ms % 1000) * 1000};
        setsockopt(c->fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        setsockopt(c->fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
        bool keep = true;
        RunResult r = run_on(c, u, req, resp, keep, err);
        if (r == RUN_OK) {
            if (keep) pool_put(c); else delete c;
            return true;
        }
        delete c;
        if (r == RUN_STALE && reused) continue;   // idle connection had been dropped by the server: retry once on a fresh one
        return false;
    }
    return false;
}

bool http_do(HttpRequest& req, HttpResponse& resp, std::string& err)
{
    if (req.max_redirects <= 0) return http_once(req, resp, err);
    HttpRequest cur = req;
    for (int hop = 0;; hop++) {
        if (!http_once(cur, resp, err)) return false;
        bool redirect = resp.status == 301 || resp.status == 302 || resp.status == 303 || resp.status == 307 || resp.status == 308;
        std::string loc = resp.header("location");
        if (!redirect || loc.empty()) return true;
        if (hop >= req.max_redirects) { err = "too many redirects"; return false; }
        Url from;
        if (!parse_url(cur.url, from)) return true;
        std::string next;
        if (loc.compare(0, 7, "http://") == 0 || loc.compare(0, 8, "https://") == 0) next = loc;
        else if (!loc.empty() && loc[0] == '/') next = std::string(from.tls ? "https://" : "http://") + from.host + (from.port == (from.tls ? 443 : 80) ? "" : strf(":%d", from.port)) + loc;
        else { err = "redirect to an address this app cannot follow"; return false; }
        Url to;
        if (!parse_url(next, to)) { err = "bad redirect address"; return false; }
        if (to.host != from.host) {   // never hand the sign-in token to another host
            for (size_t i = 0; i < cur.headers.size();) {
                if (lower(cur.headers[i].first) == "authorization") cur.headers.erase(cur.headers.begin() + (long)i); else i++;
            }
        }
        // 303 (and the old habit with 301/302) turns the request into a plain GET
        if (resp.status == 303 || ((resp.status == 301 || resp.status == 302) && cur.method != "GET" && cur.method != "HEAD")) {
            cur.method = "GET";
            cur.body = nullptr;
            cur.body_len = 0;
            for (size_t i = 0; i < cur.headers.size();) {
                std::string k = lower(cur.headers[i].first);
                if (k == "content-type" || k == "content-length") cur.headers.erase(cur.headers.begin() + (long)i); else i++;
            }
        }
        cur.url = next;
        resp = HttpResponse();
    }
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
