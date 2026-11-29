// Lumen: web search. See web.h.
#include "web.h"

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <orbis/Http.h>
#include <orbis/Net.h>
#include <orbis/Ssl.h>
#include <orbis/Sysmodule.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

void say(const char* fmt, ...);

static int net_state, http_ctx;   // net_state: 0 not tried, 1 up, < 0 the error

int net_up(void) {
    if (net_state) return net_state > 0 ? 0 : net_state;
    int r = sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_NET);
    if (r >= 0) r = sceNetInit();
    net_state = r < 0 ? (r ? r : -1) : 1;
    if (r < 0) say("net: 0x%08X", r);
    return r < 0 ? r : 0;
}

static int http_up(void) {
    static int done;
    if (done) return http_ctx > 0 ? 0 : -1;
    done = 1;
    if (net_up() < 0) return -1;
    if (sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_HTTP) < 0 ||
        sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_SSL) < 0) {
        say("web: the HTTP / SSL modules did not load");
        return -1;
    }
    int pool = sceNetPoolCreate("lumen_web", 16 * 1024, 0);
    int ssl = sceSslInit(SSL_POOLSIZE * 2);
    if (pool < 0 || ssl < 0) {
        say("web: pool 0x%08X, ssl 0x%08X", pool, ssl);
        return -1;
    }
    http_ctx = sceHttpInit(pool, ssl, LIBHTTP_POOLSIZE * 2);
    if (http_ctx < 0) say("web: sceHttpInit 0x%08X", http_ctx);
    return http_ctx > 0 ? 0 : -1;
}

static int32_t trust_any(int32_t ctx, uint32_t err, void* const certs[], int32_t n, void* arg) {
    (void)ctx, (void)err, (void)certs, (void)n, (void)arg;
    return 1;   // (the console's root certificates can be older than the sites')
}

// GET url into buf (NUL-terminated); returns the bytes read or < 0. Redirects are followed by the library.
static int http_get(const char* url, char* buf, int max) {
    if (http_up()) return -1;
    int ret = -1, tpl, conn = -1, req = -1, status = 0;
    tpl = sceHttpCreateTemplate(http_ctx, "Lumen/1.10 (PS4 homebrew; https://github.com/GeorgeAndreouGA/goldhen-garage)",
                                ORBIS_HTTP_VERSION_1_1, 1);
    if (tpl < 0) return say("web: template 0x%08X", tpl), -1;
    sceHttpsSetSslCallback(tpl, trust_any, NULL);
    sceHttpSetConnectTimeOut(tpl, 8 * 1000000);
    sceHttpSetRecvTimeOut(tpl, 10 * 1000000);
    conn = sceHttpCreateConnectionWithURL(tpl, url, 1);
    if (conn < 0) {
        say("web: connection 0x%08X", conn);
        goto done;
    }
    req = sceHttpCreateRequestWithURL(conn, ORBIS_METHOD_GET, url, 0);
    if (req < 0) {
        say("web: request 0x%08X", req);
        goto done;
    }
    sceHttpAddRequestHeader(req, "Accept-Language", "en;q=0.8,*;q=0.5", 0);
    int r = sceHttpSendRequest(req, NULL, 0);
    if (r < 0) {
        say("web: send 0x%08X (%s)", r, url);
        goto done;
    }
    sceHttpGetStatusCode(req, &status);
    int n = 0;
    while (n < max - 1) {
        int got = sceHttpReadData(req, buf + n, (uint32_t)(max - 1 - n));
        if (got <= 0) break;
        n += got;
    }
    buf[n] = 0;
    say("web: %d, %d bytes from %.80s", status, n, url);
    ret = status == 200 ? n : -status;
done:
    if (req >= 0) sceHttpDeleteRequest(req);
    if (conn >= 0) sceHttpDeleteConnection(conn);
    sceHttpDeleteTemplate(tpl);
    return ret;
}

static void url_encode(const char* s, char* out, int max) {
    static const char hex[] = "0123456789ABCDEF";
    int n = 0;
    for (; *s && n < max - 4; s++) {
        unsigned char c = (unsigned char)*s;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || strchr("-_.~", c))
            out[n++] = (char)c;
        else if (c == ' ') out[n++] = '+';
        else out[n++] = '%', out[n++] = hex[c >> 4], out[n++] = hex[c & 15];
    }
    out[n] = 0;
}

static int hexv(int c) { return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; }

static void url_decode(const char* s, int len, char* out, int max) {
    int n = 0;
    for (int i = 0; i < len && n < max - 1; i++) {
        if (s[i] == '%' && i + 2 < len && hexv(s[i + 1]) >= 0 && hexv(s[i + 2]) >= 0)
            out[n++] = (char)(hexv(s[i + 1]) * 16 + hexv(s[i + 2])), i += 2;
        else if (s[i] == '+') out[n++] = ' ';
        else out[n++] = s[i];
    }
    out[n] = 0;
}

// HTML (or JSON with HTML in it) between a and b as plain text: tags dropped, entities and \" \n \uXXXX decoded,
// spaces collapsed.
static void plain(const char* a, const char* b, char* out, int max) {
    int n = 0, space = 0;
    for (const char* p = a; p < b && n < max - 8; p++) {
        if (*p == '<') {
            const char* q = memchr(p, '>', b - p);
            if (!q) break;
            p = q;
            continue;
        }
        char c = *p;
        if (c == '\\' && p + 1 < b) {   // JSON escapes
            p++;
            if (*p == 'n' || *p == 't') c = ' ';
            else if (*p == 'u' && p + 4 < b) {
                unsigned u = 0;
                for (int k = 1; k <= 4; k++) u = u * 16 + (hexv(p[k]) < 0 ? 0 : hexv(p[k]));
                p += 4;
                if (u < 0x80) c = (char)u;
                else {
                    if (space) out[n++] = ' ', space = 0;
                    if (u < 0x800) out[n++] = (char)(0xC0 | u >> 6), out[n++] = (char)(0x80 | (u & 63));
                    else out[n++] = (char)(0xE0 | u >> 12), out[n++] = (char)(0x80 | (u >> 6 & 63)), out[n++] = (char)(0x80 | (u & 63));
                    continue;
                }
            } else c = *p;
        }
        if (c == '&') {
            static const struct { const char* e; char c; } ents[] = {{"&amp;", '&'}, {"&quot;", '"'}, {"&#x27;", '\''},
                                                                     {"&#39;", '\''}, {"&#039;", '\''}, {"&lt;", '<'}, {"&gt;", '>'},
                                                                     {"&nbsp;", ' '}};
            int hit = 0;
            for (int k = 0; k < 8 && !hit; k++) {
                size_t l = strlen(ents[k].e);
                if ((size_t)(b - p) >= l && !strncmp(p, ents[k].e, l)) c = ents[k].c, p += l - 1, hit = 1;
            }
        }
        if (c == ' ' || c == '\n' || c == '\r' || c == '\t') {
            space = n > 0;
            continue;
        }
        if (space) out[n++] = ' ', space = 0;
        out[n++] = c;
    }
    out[n] = 0;
}

static void site_of(const char* url, char* out, int max) {
    const char* p = strstr(url, "://");
    p = p ? p + 3 : url;
    if (!strncmp(p, "www.", 4)) p += 4;
    int n = 0;
    while (p[n] && p[n] != '/' && p[n] != '?' && n < max - 1) out[n] = p[n], n++;
    out[n] = 0;
}

static char page[256 * 1024];

static int add(char* out, int max, int* len, WebSources* src, const char* title, const char* site, const char* text) {
    if (src->n >= WEB_MAX_SOURCES || !text[0]) return 0;
    for (int i = 0; i < src->n; i++)
        if (!strcmp(src->title[i], title)) return 0;
    int k = snprintf(out + *len, max - *len, "[%d] %s (%s): %s\n", src->n + 1, title, site, text);
    if (k <= 0 || *len + k >= max) return 0;
    *len += k;
    snprintf(src->title[src->n], sizeof(src->title[0]), "%s", title);
    snprintf(src->site[src->n], sizeof(src->site[0]), "%s", site);
    src->n++;
    return 1;
}

static void search_ddg(const char* q, char* out, int max, int* len, WebSources* src) {
    char url[700];
    snprintf(url, sizeof(url), "https://html.duckduckgo.com/html/?q=%s", q);
    int n = http_get(url, page, sizeof(page));
    if (n <= 0) return;
    int found = 0;
    for (char* p = page; (p = strstr(p, "class=\"result__a\"")) && found < 4;) {
        char* href = strstr(p, "href=\"");
        char* end_a = strstr(p, "</a>");
        char* gt = strchr(p, '>');
        if (!href || !end_a || !gt) break;
        char link[512] = "", title[160], snip[600] = "", site[64];
        char* hend = strchr(href + 6, '"');
        const char* u = strstr(href, "uddg=");
        if (u && u < hend) {
            const char* ue = u + 5;
            while (ue < hend && *ue != '&') ue++;
            url_decode(u + 5, (int)(ue - u - 5), link, sizeof(link));
        } else if (hend) url_decode(href + 6, (int)(hend - href - 6), link, sizeof(link));
        plain(gt + 1, end_a, title, sizeof(title));
        char* s = strstr(end_a, "class=\"result__snippet\"");
        char* next = strstr(end_a, "class=\"result__a\"");
        if (s && (!next || s < next)) {
            char* sg = strchr(s, '>');
            char* se = sg ? strstr(sg, "</a>") : NULL;
            if (sg && se) plain(sg + 1, se, snip, sizeof(snip));
        }
        p = end_a;
        if (strstr(link, "duckduckgo.com/y.js")) continue;   // (an ad)
        site_of(link, site, sizeof(site));
        found += add(out, max, len, src, title, site, snip);
    }
    if (!found) say("web: DuckDuckGo gave no results (%d bytes; blocked?)", n);
}

static void search_wiki(const char* q, const char* lang, char* out, int max, int* len, WebSources* src) {
    char url[700];
    snprintf(url, sizeof(url), "https://%s.wikipedia.org/w/rest.php/v1/search/page?q=%s&limit=3", lang, q);
    if (http_get(url, page, sizeof(page)) <= 0) return;
    char host[32];
    snprintf(host, sizeof(host), "%s.wikipedia.org", lang);
    for (char* p = page; (p = strstr(p, "\"title\":\""));) {
        char title[160], excerpt[600] = "", desc[200] = "";
        char* te = strstr(p + 9, "\",\"");
        if (!te) break;
        plain(p + 9, te, title, sizeof(title));
        char* ex = strstr(te, "\"excerpt\":\"");
        char* next = strstr(te, "\"title\":\"");
        if (ex && (!next || ex < next)) {
            char* ee = strstr(ex + 11, "\",\"");
            if (ee) plain(ex + 11, ee, excerpt, sizeof(excerpt));
        }
        char* de = strstr(te, "\"description\":\"");
        if (de && (!next || de < next)) {
            char* dee = strstr(de + 15, "\",\"");
            if (dee) plain(de + 15, dee, desc, sizeof(desc));
        }
        if (!src->n || strcmp(src->site[src->n - 1], host)) {   // the first article: its summary, not a snippet
            char* k = strstr(p > page + 8 ? p - 200 > page ? p - 200 : page : page, "\"key\":\"");
            char* ke = k && k < p ? strchr(k + 7, '"') : NULL;
            if (ke && ke - k - 7 < 200) {
                char key[256], kq[400], surl[600];
                memcpy(key, k + 7, ke - k - 7), key[ke - k - 7] = 0;
                url_encode(key, kq, sizeof(kq));
                snprintf(surl, sizeof(surl), "https://%s.wikipedia.org/api/rest_v1/page/summary/%s", lang, kq);
                static char sum[64 * 1024];
                if (http_get(surl, sum, sizeof(sum)) > 0) {
                    char* x = strstr(sum, "\"extract\":\"");
                    char* xe = x ? strstr(x + 11, "\",\"") : NULL;
                    if (xe) plain(x + 11, xe, excerpt, sizeof(excerpt));
                }
            }
        }
        char text[820];
        snprintf(text, sizeof(text), "%s%s%s", desc, desc[0] ? ". " : "", excerpt);
        add(out, max, len, src, title, host, text);
        p = next ? next : te + 1;
        if (!next) break;
    }
}

int web_search(const char* query, const char* lang, char* out, int max, WebSources* src) {
    memset(src, 0, sizeof(*src));
    out[0] = 0;
    if (http_up()) return net_state < 0 ? net_state : -1;
    char q[600];
    url_encode(query, q, sizeof(q));
    int len = 0;
    search_ddg(q, out, max, &len, src);
    search_wiki(q, lang && lang[0] ? lang : "en", out, max, &len, src);
    say("web: %d results for \"%.60s\"", src->n, query);
    return src->n;
}

// ---- Lumen 1.20: downloads for the model add-ons (addons.c) ----
int web_get(const char* url, char* buf, int max) { return http_get(url, buf, max); }

static int dl_request(const char* url, int redirect, uint64_t from, int* tpl_, int* conn_, int* req_) {
    if (http_up()) return -1;
    int tpl = sceHttpCreateTemplate(http_ctx, "Lumen/1.20 (PS4 homebrew; https://github.com/GeorgeAndreouGA/goldhen-garage)",
                                    ORBIS_HTTP_VERSION_1_1, 1);
    if (tpl < 0) return -1;
    sceHttpsSetSslCallback(tpl, trust_any, NULL);
    sceHttpSetConnectTimeOut(tpl, 15 * 1000000);
    sceHttpSetRecvTimeOut(tpl, 30 * 1000000);
    sceHttpSetAutoRedirect(tpl, redirect);
    int conn = sceHttpCreateConnectionWithURL(tpl, url, 1);
    int req = conn >= 0 ? sceHttpCreateRequestWithURL(conn, ORBIS_METHOD_GET, url, 0) : -1;
    *tpl_ = tpl, *conn_ = conn, *req_ = req;
    if (req < 0) return -1;
    if (from) {
        char r[48];
        snprintf(r, sizeof(r), "bytes=%llu-", (unsigned long long)from);
        sceHttpAddRequestHeader(req, "Range", r, 0);
    }
    int s = sceHttpSendRequest(req, NULL, 0);
    if (s < 0) return say("dl: send 0x%08X (%.80s)", s, url), -1;
    int status = 0;
    sceHttpGetStatusCode(req, &status);
    return status;
}

static void dl_close(int tpl, int conn, int req) {
    if (req >= 0) sceHttpDeleteRequest(req);
    if (conn >= 0) sceHttpDeleteConnection(conn);
    if (tpl >= 0) sceHttpDeleteTemplate(tpl);
}

// The address url redirects to (Hugging Face sends files from its CDN), or url itself; 0 = ok.
int web_resolve(const char* url, char* out, int max) {
    int tpl = -1, conn = -1, req = -1, ret = -1;
    int status = dl_request(url, 0, 0, &tpl, &conn, &req);
    snprintf(out, max, "%s", url);
    if (status >= 300 && status < 400) {
        char* h = NULL;
        size_t hs = 0;
        if (sceHttpGetAllResponseHeaders(req, &h, &hs) >= 0 && h) {
            for (size_t i = 0; i + 9 < hs; i++)
                if ((i == 0 || h[i - 1] == '\n') && !strncasecmp(h + i, "location:", 9)) {
                    const char* v = h + i + 9;
                    while (*v == ' ') v++;
                    int n = 0;
                    while (v[n] && v[n] != '\r' && v[n] != '\n' && n < max - 1) n++;
                    if (v[0] == '/') {   // relative: same host
                        const char* p = strstr(url, "://");
                        const char* e = p ? strchr(p + 3, '/') : NULL;
                        int hn = e ? (int)(e - url) : (int)strlen(url);
                        snprintf(out, max, "%.*s%.*s", hn, url, n, v);
                    } else snprintf(out, max, "%.*s", n, v);
                    ret = 0;
                    break;
                }
        }
    } else if (status == 200) ret = 0;
    say("dl: resolve %d -> %.100s", status, out);
    dl_close(tpl, conn, req);
    return ret;
}

// Appends url's bytes from offset from to fd (redirects followed); *got counts them, *stop ends it early.
// Returns 0 when the file is complete, < 0 on error.
int web_fetch_to(const char* url, int fd, unsigned long long from, volatile unsigned long long* got, volatile int* stop) {
    int tpl = -1, conn = -1, req = -1, ret = -1;
    int status = dl_request(url, 1, from, &tpl, &conn, &req);
    if (status == 416) ret = 0;   // (nothing left)
    else if (status == 200 || status == 206) {
        if (status == 200 && from) {   // the server ignored the range: start again
            lseek(fd, 0, SEEK_SET);
            ftruncate(fd, 0);
            *got = 0;
        }
        static char buf[1 << 20];
        for (;;) {
            if (*stop) break;
            int n = sceHttpReadData(req, buf, sizeof(buf));
            if (n < 0) break;
            if (n == 0) {
                ret = 0;
                break;
            }
            if (write(fd, buf, (size_t)n) != n) break;
            *got += (uint64_t)n;
        }
    } else say("dl: HTTP %d for %.80s", status, url);
    dl_close(tpl, conn, req);
    return ret;
}
