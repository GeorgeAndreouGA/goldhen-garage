// Lumen: web search (web.c). DuckDuckGo's HTML results and Wikipedia's search, over the PS4's own HTTPS library
// (libSceHttp + libSceSsl); no account or key. The results go into the prompt; only the question is shown.
#pragma once

int net_up(void);   // the network library, once (also for the API); < 0 = error code

#define WEB_MAX_SOURCES 6
typedef struct {
    char title[WEB_MAX_SOURCES][96];
    char site[WEB_MAX_SOURCES][64];
    int n;
} WebSources;

// Searches for query (lang "es", "en", "pt" or "ru" picks Wikipedia's language) and writes a numbered list of
// results into out ("[1] title (site): snippet"). Returns how many results, 0 = none, < 0 = no network (error code).
int web_search(const char* query, const char* lang, char* out, int max, WebSources* src);

// Lumen 1.20 (addons.c): plain GET into buf (< 0 = error or -HTTP status), the address a link redirects to, and a
// download appended to an open file from a byte offset (Range), which *stop ends early; 0 = complete.
int web_get(const char* url, char* buf, int max);
int web_resolve(const char* url, char* out, int max);
int web_fetch_to(const char* url, int fd, unsigned long long from, volatile unsigned long long* got, volatile int* stop);
