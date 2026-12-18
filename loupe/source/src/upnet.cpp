#include "upnet.h"
#include "platform.h"
#include "sony_root.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <poll.h>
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

// The console's socket options carry FreeBSD numbers, the OpenOrbis headers Linux ones (see openorbis-build-env notes).
#ifdef __PS4__
const int kSolSocket = 0xffff, kSoError = 0x1007, kSoNoSigPipe = 0x800;
#else
const int kSolSocket = SOL_SOCKET, kSoError = SO_ERROR, kSoNoSigPipe = 0;
#endif
const int kBioSendFailed = -0x0046, kBioRecvFailed = -0x004C;

// Sony's certificate chain is signed with SHA-1. Allowed here, for this one pinned root only.
const mbedtls_x509_crt_profile kProfile = {
    MBEDTLS_X509_ID_FLAG(MBEDTLS_MD_SHA1) | MBEDTLS_X509_ID_FLAG(MBEDTLS_MD_SHA256) | MBEDTLS_X509_ID_FLAG(MBEDTLS_MD_SHA384) | MBEDTLS_X509_ID_FLAG(MBEDTLS_MD_SHA512),
    MBEDTLS_X509_ID_FLAG(MBEDTLS_PK_RSA),
    0,
    2048,
};

struct Tls {
    bool ready = false;
    mbedtls_ssl_config conf;
    mbedtls_x509_crt ca;
    mbedtls_entropy_context entropy;
    mbedtls_ctr_drbg_context drbg;
};
Tls g_tls;

std::string tls_err(int rc)
{
    char b[160];
    mbedtls_strerror(rc, b, sizeof(b));
    return strf("%s (-0x%04x)", b, (unsigned)-rc);
}

bool tls_setup(std::string& err)
{
    if (g_tls.ready) return true;
    mbedtls_ssl_config_init(&g_tls.conf);
    mbedtls_x509_crt_init(&g_tls.ca);
    mbedtls_entropy_init(&g_tls.entropy);
    mbedtls_ctr_drbg_init(&g_tls.drbg);
    int rc = mbedtls_ctr_drbg_seed(&g_tls.drbg, mbedtls_entropy_func, &g_tls.entropy, (const unsigned char*)"loupe", 5);
    if (rc != 0) { err = "random generator: " + tls_err(rc); return false; }
    rc = mbedtls_x509_crt_parse(&g_tls.ca, (const unsigned char*)kSonyRootPem, sizeof(kSonyRootPem));
    if (rc != 0) { err = "Sony root certificate: " + tls_err(rc); return false; }
    rc = mbedtls_ssl_config_defaults(&g_tls.conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
    if (rc != 0) { err = "TLS config: " + tls_err(rc); return false; }
    mbedtls_ssl_conf_max_tls_version(&g_tls.conf, MBEDTLS_SSL_VERSION_TLS1_2);
    mbedtls_ssl_conf_min_tls_version(&g_tls.conf, MBEDTLS_SSL_VERSION_TLS1_2);
    mbedtls_ssl_conf_authmode(&g_tls.conf, MBEDTLS_SSL_VERIFY_REQUIRED);
    mbedtls_ssl_conf_cert_profile(&g_tls.conf, &kProfile);
    mbedtls_ssl_conf_ca_chain(&g_tls.conf, &g_tls.ca, nullptr);
    mbedtls_ssl_conf_rng(&g_tls.conf, mbedtls_ctr_drbg_random, &g_tls.drbg);
    g_tls.ready = true;
    return true;
}

uint64_t now_ms()
{
    struct timeval tv;
    gettimeofday(&tv, nullptr);
    return (uint64_t)tv.tv_sec * 1000 + tv.tv_usec / 1000;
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
    size_t colon = hostport.rfind(':');
    if (colon != std::string::npos) { out.port = atoi(hostport.c_str() + colon + 1); hostport = hostport.substr(0, colon); }
    out.host = hostport;
    return !out.host.empty() && out.port > 0;
}

} // namespace

struct UpClient::Impl {
    int fd = -1;
    bool tls = false, ssl_ready = false;
    std::string host;
    int port = 0;
    mbedtls_ssl_context ssl;
    int timeout_ms = 20000;
    const std::function<bool()>* cancel = nullptr;
    std::string pending;   // bytes read past the end of a response

    Impl() { mbedtls_ssl_init(&ssl); }
    ~Impl() { close_all(); }
    void close_all()
    {
        if (ssl_ready) mbedtls_ssl_close_notify(&ssl);
        mbedtls_ssl_free(&ssl);
        mbedtls_ssl_init(&ssl);
        ssl_ready = false;
        if (fd >= 0) { ::close(fd); fd = -1; }
        pending.clear();
    }

    // 1 = ready, 0 = timed out, -1 = cancelled. Polls in slices so a cancel is noticed (no errno on this path: a worker
    // thread's errno is not trustworthy on the console).
    int wait_fd(short ev)
    {
        int left = timeout_ms;
        for (;;) {
            if (cancel && *cancel && (*cancel)()) return -1;
            int slice = left < 200 ? left : 200;
            struct pollfd p = {fd, ev, 0};
            if (poll(&p, 1, slice) > 0) return 1;
            left -= slice;
            if (left <= 0) return 0;
        }
    }

    static int bio_send(void* ctx, const unsigned char* buf, size_t len)
    {
        Impl* c = (Impl*)ctx;
        for (int tries = 0; tries < 3; tries++) {
            int w = c->wait_fd(POLLOUT);
            if (w == 0) return MBEDTLS_ERR_SSL_TIMEOUT;
            if (w < 0) return kBioSendFailed;
            ssize_t n = ::send(c->fd, buf, len, 0);
            if (n >= 0) return (int)n;
        }
        return kBioSendFailed;
    }
    static int bio_recv(void* ctx, unsigned char* buf, size_t len)
    {
        Impl* c = (Impl*)ctx;
        for (int tries = 0; tries < 3; tries++) {
            int w = c->wait_fd(POLLIN);
            if (w == 0) return MBEDTLS_ERR_SSL_TIMEOUT;
            if (w < 0) return kBioRecvFailed;
            ssize_t n = ::recv(c->fd, buf, len, 0);
            if (n > 0) return (int)n;
            if (n == 0) return 0;
        }
        return kBioRecvFailed;
    }

    bool tcp_open(const std::string& h, int p, std::string& err)
    {
        // Host tests can go through the sandbox's CONNECT proxy: LOUPE_PROXY=127.0.0.1:40783
        std::string dial_host = h;
        int dial_port = p;
#ifndef __PS4__
        const char* px = getenv("LOUPE_PROXY");
        if (px && *px) {
            std::string s = px;
            size_t c = s.rfind(':');
            dial_host = s.substr(0, c);
            dial_port = atoi(s.c_str() + c + 1);
        }
#endif
        struct addrinfo hints;
        memset(&hints, 0, sizeof(hints));
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_STREAM;
        struct addrinfo* res = nullptr;
        int rc = getaddrinfo(dial_host.c_str(), strf("%d", dial_port).c_str(), &hints, &res);
        if (rc != 0 || !res) { err = strf("DNS lookup of %s failed (%s)", dial_host.c_str(), rc ? gai_strerror(rc) : "no address"); return false; }
        std::string last = "no address";
        for (struct addrinfo* a = res; a; a = a->ai_next) {
            int f = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
            if (f < 0) { last = "socket() failed"; continue; }
            fcntl(f, F_SETFL, fcntl(f, F_GETFL, 0) | O_NONBLOCK);
            int one = 1;
            if (kSoNoSigPipe) setsockopt(f, kSolSocket, kSoNoSigPipe, &one, sizeof(one));
            if (::connect(f, a->ai_addr, a->ai_addrlen) != 0) {
                fd = f;
                int w = wait_fd(POLLOUT);
                fd = -1;
                if (w < 0) { last = "cancelled"; ::close(f); break; }
                if (w == 0) { last = "connect timed out"; ::close(f); continue; }
                int soerr = 0;
                socklen_t l = sizeof(soerr);
                getsockopt(f, kSolSocket, kSoError, &soerr, &l);
                if (soerr) { last = strf("connect: %s", sys_err(soerr)); ::close(f); continue; }
            }
            fd = f;
            break;
        }
        freeaddrinfo(res);
        if (fd < 0) { err = strf("%s:%d - %s", dial_host.c_str(), dial_port, last.c_str()); return false; }
        int one = 1;
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
#ifndef __PS4__
        if (px && *px) {   // CONNECT tunnel
            std::string req = strf("CONNECT %s:%d HTTP/1.1\r\nHost: %s:%d\r\n\r\n", h.c_str(), p, h.c_str(), p);
            if (::send(fd, req.data(), req.size(), 0) < 0) { err = "proxy: send failed"; return false; }
            std::string resp;
            while (resp.find("\r\n\r\n") == std::string::npos) {
                if (wait_fd(POLLIN) <= 0) { err = "proxy: no answer"; return false; }
                char b[512];
                ssize_t n = ::recv(fd, b, sizeof(b), 0);
                if (n <= 0) { err = "proxy: closed"; return false; }
                resp.append(b, (size_t)n);
            }
            if (resp.find(" 200") == std::string::npos) { err = "proxy refused: " + resp.substr(0, resp.find("\r\n")); return false; }
        }
#endif
        return true;
    }

    int write_all(const uint8_t* d, size_t n, std::string& err)
    {
        size_t done = 0;
        while (done < n) {
            int r;
            if (tls) {
                r = mbedtls_ssl_write(&ssl, d + done, n - done);
                if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
                if (r < 0) { err = "send: " + tls_err(r); return -1; }
            } else {
                int w = wait_fd(POLLOUT);
                if (w <= 0) { err = w < 0 ? "cancelled" : "timed out sending"; return -1; }
                r = (int)::send(fd, d + done, n - done, 0);
                if (r < 0) { err = "send failed"; return -1; }
            }
            done += (size_t)r;
        }
        return 0;
    }

    // bytes read, 0 on clean end, -1 on error
    int read_some(uint8_t* d, size_t n, std::string& err)
    {
        if (!pending.empty()) {
            size_t k = pending.size() < n ? pending.size() : n;
            memcpy(d, pending.data(), k);
            pending.erase(0, k);
            return (int)k;
        }
        for (;;) {
            int r;
            if (tls) {
                r = mbedtls_ssl_read(&ssl, d, n);
                if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
                if (r == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) return 0;
                if (r == MBEDTLS_ERR_SSL_TIMEOUT) { err = "timed out waiting for the server"; return -1; }
                if (r == kBioRecvFailed) { err = "cancelled"; return -1; }
                if (r < 0) { err = "receive: " + tls_err(r); return -1; }
                return r;
            }
            int w = wait_fd(POLLIN);
            if (w < 0) { err = "cancelled"; return -1; }
            if (w == 0) { err = "timed out waiting for the server"; return -1; }
            r = (int)::recv(fd, d, n, 0);
            if (r < 0) { err = "receive failed"; return -1; }
            return r;
        }
    }

    bool open(const Url& u, std::string& err)
    {
        close_all();
        if (!tcp_open(u.host, u.port, err)) return false;
        host = u.host; port = u.port; tls = u.tls;
        if (!u.tls) return true;
        if (!tls_setup(err)) { close_all(); return false; }
        int rc = mbedtls_ssl_setup(&ssl, &g_tls.conf);
        if (rc != 0) { err = "TLS setup: " + tls_err(rc); close_all(); return false; }
        ssl_ready = true;
        mbedtls_ssl_set_hostname(&ssl, u.host.c_str());
        mbedtls_ssl_set_bio(&ssl, this, bio_send, bio_recv, nullptr);
        for (;;) {
            rc = mbedtls_ssl_handshake(&ssl);
            if (rc == 0) break;
            if (rc == MBEDTLS_ERR_SSL_WANT_READ || rc == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
            if (rc == MBEDTLS_ERR_X509_CERT_VERIFY_FAILED) {
                char b[256];
                mbedtls_x509_crt_verify_info(b, sizeof(b), "", mbedtls_ssl_get_verify_result(&ssl));
                err = strf("%s: certificate rejected (%s). Is the console clock right?", u.host.c_str(), trim(b).c_str());
            } else err = strf("%s: TLS handshake failed: %s", u.host.c_str(), tls_err(rc).c_str());
            ssl_ready = false;
            close_all();
            return false;
        }
        return true;
    }

    // One request on the open connection. ok = a response was read; reuse = the connection can take another request.
    bool request(const Url& u, int& status, std::string& body, std::string& err, bool& reuse)
    {
        reuse = false;
        std::string req = strf("GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: Loupe/%s (PlayStation 4)\r\nAccept: application/xml\r\nConnection: keep-alive\r\n\r\n",
                               u.target.c_str(), u.host.c_str(), APP_VERSION);
        if (write_all((const uint8_t*)req.data(), req.size(), err) != 0) return false;
        std::string head;
        uint8_t b[4096];
        size_t head_end = std::string::npos;
        while (head_end == std::string::npos) {
            int r = read_some(b, sizeof(b), err);
            if (r < 0) return false;
            if (r == 0) { err = "the server closed the connection"; return false; }
            head.append((const char*)b, (size_t)r);
            head_end = head.find("\r\n\r\n");
            if (head.size() > 65536) { err = "response header too long"; return false; }
        }
        std::string rest = head.substr(head_end + 4);
        head.resize(head_end);
        if (head.compare(0, 5, "HTTP/") != 0) { err = "not an HTTP response"; return false; }
        size_t sp = head.find(' ');
        status = sp == std::string::npos ? 0 : atoi(head.c_str() + sp + 1);
        std::string lower = head;
        for (auto& ch : lower) ch = (char)tolower((unsigned char)ch);
        bool chunked = lower.find("transfer-encoding: chunked") != std::string::npos;
        bool close_after = lower.find("connection: close") != std::string::npos;
        long long clen = -1;
        size_t cl = lower.find("content-length:");
        if (cl != std::string::npos) clen = atoll(lower.c_str() + cl + 15);
        const size_t kMax = 512 * 1024;
        body.clear();
        if (chunked) {
            std::string buf = rest;
            for (;;) {
                size_t nl;
                while ((nl = buf.find("\r\n")) == std::string::npos) {
                    int r = read_some(b, sizeof(b), err);
                    if (r <= 0) { if (r == 0) err = "the connection ended inside a chunk"; return false; }
                    buf.append((const char*)b, (size_t)r);
                }
                long sz = strtol(buf.c_str(), nullptr, 16);
                buf.erase(0, nl + 2);
                if (sz == 0) break;
                while ((long)buf.size() < sz + 2) {
                    int r = read_some(b, sizeof(b), err);
                    if (r <= 0) { if (r == 0) err = "the connection ended inside a chunk"; return false; }
                    buf.append((const char*)b, (size_t)r);
                }
                body.append(buf, 0, (size_t)sz);
                buf.erase(0, (size_t)sz + 2);
                if (body.size() > kMax) { err = "response too large"; return false; }
            }
            reuse = !close_after;
        } else if (clen >= 0) {
            if ((size_t)clen > kMax) { err = "response too large"; return false; }
            body = rest.substr(0, (size_t)clen);
            while ((long long)body.size() < clen) {
                int r = read_some(b, sizeof(b), err);
                if (r <= 0) { if (r == 0) err = "the connection ended before the whole answer arrived"; return false; }
                size_t take = (size_t)std::min<long long>(r, clen - (long long)body.size());
                body.append((const char*)b, take);
            }
            reuse = !close_after;
        } else {
            body = rest;   // no length: read until the server closes
            for (;;) {
                int r = read_some(b, sizeof(b), err);
                if (r < 0) return false;
                if (r == 0) break;
                body.append((const char*)b, (size_t)r);
                if (body.size() > kMax) { err = "response too large"; return false; }
            }
        }
        return true;
    }
};

UpClient::UpClient() : d(new Impl) {}
UpClient::~UpClient() { delete d; }
void UpClient::close() { d->close_all(); }

bool UpClient::get(const std::string& url, int& status, std::string& body, std::string& err, const std::function<bool()>& cancel)
{
    Url u;
    if (!parse_url(url, u)) { err = "bad address: " + url; return false; }
    d->cancel = &cancel;
    for (int attempt = 0; attempt < 2; attempt++) {
        bool fresh = false;
        if (d->fd < 0 || d->host != u.host || d->port != u.port || d->tls != u.tls) {
            if (!d->open(u, err)) return false;
            fresh = true;
        }
        bool reuse = false;
        if (d->request(u, status, body, err, reuse)) {
            if (!reuse) d->close_all();
            return true;
        }
        d->close_all();
        if (fresh || (!cancel ? false : cancel())) return false;   // a connection we just made failing is a real failure; an old one may just have timed out
        err.clear();
    }
    return false;
}

std::string upnet_check_certificate(const std::string& leaf_pem, const std::string& host)
{
    std::string e;
    if (!tls_setup(e)) return e;
    mbedtls_x509_crt leaf;
    mbedtls_x509_crt_init(&leaf);
    int rc = mbedtls_x509_crt_parse(&leaf, (const unsigned char*)leaf_pem.c_str(), leaf_pem.size() + 1);
    if (rc != 0) { mbedtls_x509_crt_free(&leaf); return "parse: " + tls_err(rc); }
    uint32_t flags = 0;
    rc = mbedtls_x509_crt_verify_with_profile(&leaf, &g_tls.ca, nullptr, &kProfile, host.c_str(), &flags, nullptr, nullptr);
    std::string out;
    if (rc != 0) {
        char b[256];
        mbedtls_x509_crt_verify_info(b, sizeof(b), "", flags);
        out = trim(b);
        if (out.empty()) out = tls_err(rc);
    }
    mbedtls_x509_crt_free(&leaf);
    return out;
}
