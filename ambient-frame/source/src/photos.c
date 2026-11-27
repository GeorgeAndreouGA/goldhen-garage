// Photo sources + background fetch/decode thread.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <dirent.h>
#include <sys/stat.h>
#include "photos.h"
#include "platform.h"
#include "config.h"
#include "util.h"
#include "../third_party/cJSON.h"

#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STBI_MAX_DIMENSIONS 12000
#define STB_IMAGE_IMPLEMENTATION
#include "../third_party/stb_image.h"

#define MAX_IMG_BYTES (24u * 1024 * 1024)
#define UA "AmbientFrame/1.0 (PS4 homebrew photo frame)"

typedef struct {
    char url[1024];
    char credit[256];
    char ping[600];      // Unsplash download_location to hit when used
} PhotoRef;

#define QCAP 128
typedef struct { PhotoRef r[QCAP]; int n; } Queue;

static pthread_mutex_t g_mx = PTHREAD_MUTEX_INITIALIZER;
static Queue  g_q[SRC_COUNT];
static Image *g_ready;
static char   g_ready_credit[256];
static char   g_status[160];
static int    g_reset;
static int    g_mix_pos;

// Big lists for NAS / local folders
typedef struct { char **items; int n, cap; double built_at; } List;
static List g_local;

static void set_status(const char *s) {
    pthread_mutex_lock(&g_mx);
    snprintf(g_status, sizeof g_status, "%s", s);
    pthread_mutex_unlock(&g_mx);
}

void photos_status(char *out, int sz) {
    pthread_mutex_lock(&g_mx);
    snprintf(out, sz, "%s", g_status);
    pthread_mutex_unlock(&g_mx);
}

void photos_reset(void) {
    pthread_mutex_lock(&g_mx);
    g_reset = 1;
    if (g_ready) { image_free(g_ready); g_ready = NULL; }
    g_status[0] = 0;
    pthread_mutex_unlock(&g_mx);
}

int photos_take(Image **img, char *credit, int credit_sz) {
    int ok = 0;
    pthread_mutex_lock(&g_mx);
    if (g_ready) {
        *img = g_ready; g_ready = NULL;
        snprintf(credit, credit_sz, "%s", g_ready_credit);
        ok = 1;
    }
    pthread_mutex_unlock(&g_mx);
    return ok;
}

static void q_push(Queue *q, const char *url, const char *credit, const char *ping) {
    if (q->n >= QCAP) return;
    PhotoRef *r = &q->r[q->n++];
    snprintf(r->url, sizeof r->url, "%s", url);
    snprintf(r->credit, sizeof r->credit, "%s", credit ? credit : "");
    snprintf(r->ping, sizeof r->ping, "%s", ping ? ping : "");
}

static void q_shuffle(Queue *q) {
    for (int i = q->n - 1; i > 0; i--) {
        int j = rng_u32() % (i + 1);
        PhotoRef t = q->r[i]; q->r[i] = q->r[j]; q->r[j] = t;
    }
}

static cJSON *get_json(const char *url, const char *const *hdr) {
    uint8_t *buf; size_t len;
    int st = plat_http_get(url, hdr, &buf, &len, 4u * 1024 * 1024);
    if (st != 200) {
        plat_log("GET %s -> %d", url, st);
        if (st > 0) free(buf);
        return NULL;
    }
    cJSON *j = cJSON_ParseWithLength((const char *)buf, len);
    free(buf);
    return j;
}

static const char *jstr(cJSON *o, const char *k) {
    cJSON *v = cJSON_GetObjectItemCaseSensitive(o, k);
    return cJSON_IsString(v) ? v->valuestring : NULL;
}

/* ---------------- sources ---------------- */

static int refill_picsum(Queue *q) {
    char url[256];
    snprintf(url, sizeof url, "https://picsum.photos/v2/list?page=%u&limit=100", 1 + rng_u32() % 10);
    static const char *hdr[] = { "User-Agent: " UA, NULL };
    cJSON *j = get_json(url, hdr);
    if (!cJSON_IsArray(j)) { cJSON_Delete(j); return 0; }
    cJSON *it;
    cJSON_ArrayForEach(it, j) {
        const char *id = jstr(it, "id"), *author = jstr(it, "author");
        if (!id) continue;
        char u[256], c[256];
        snprintf(u, sizeof u, "https://picsum.photos/id/%s/1920/1080.jpg", id);
        snprintf(c, sizeof c, "Photo: %s / Unsplash", author ? author : "Unknown");
        q_push(q, u, c, NULL);
    }
    cJSON_Delete(j);
    q_shuffle(q);
    return q->n;
}

// Wikimedia Commons Picture of the Day for random days since 2010.
static int refill_wikimedia(Queue *q) {
    static const char *hdr[] = { "User-Agent: " UA, NULL };
    LocalTime now; plat_localtime(&now);
    long today = days_from_civil(now.year, now.month, now.day);
    long first = days_from_civil(2010, 1, 1);
    for (int tries = 0; tries < 10 && q->n < 4; tries++) {
        int y, m, d;
        civil_from_days(first + rng_u32() % (today - first), &y, &m, &d);
        char url[1024], tmpl[64], enc[256];
        snprintf(tmpl, sizeof tmpl, "{{Potd/%04d-%02d-%02d}}", y, m, d);
        url_encode(tmpl, enc, sizeof enc);
        snprintf(url, sizeof url, "https://commons.wikimedia.org/w/api.php?action=expandtemplates"
                 "&format=json&formatversion=2&prop=wikitext&text=%s", enc);
        cJSON *j = get_json(url, hdr);
        const char *file = j ? jstr(cJSON_GetObjectItem(j, "expandtemplates"), "wikitext") : NULL;
        if (!file || !*file || strchr(file, '{') || strchr(file, '\n')) { cJSON_Delete(j); continue; }
        char title[512], tenc[1024];
        snprintf(title, sizeof title, "File:%s", file);
        cJSON_Delete(j);
        url_encode(title, tenc, sizeof tenc);
        snprintf(url, sizeof url, "https://commons.wikimedia.org/w/api.php?action=query&format=json"
                 "&formatversion=2&prop=imageinfo&iiprop=url%%7Cmime%%7Csize%%7Cextmetadata&iiurlwidth=1920"
                 "&iiextmetadatafilter=Artist%%7CLicenseShortName%%7CObjectName&titles=%s", tenc);
        j = get_json(url, hdr);
        cJSON *pages = j ? cJSON_GetObjectItem(cJSON_GetObjectItem(j, "query"), "pages") : NULL;
        cJSON *info = cJSON_GetArrayItem(cJSON_GetObjectItem(cJSON_GetArrayItem(pages, 0), "imageinfo"), 0);
        const char *thumb = jstr(info, "thumburl"), *mime = jstr(info, "mime");
        cJSON *jw = cJSON_GetObjectItem(info, "width"), *jh = cJSON_GetObjectItem(info, "height");
        double ow = cJSON_IsNumber(jw) ? jw->valuedouble : 0, oh = cJSON_IsNumber(jh) ? jh->valuedouble : 1;
        int good_shape = ow >= 1600 && ow / oh >= 1.3 && ow / oh <= 2.4;   // big landscape pictures only
        if (thumb && mime && good_shape && (!strcmp(mime, "image/jpeg") || !strcmp(mime, "image/png") || !strcmp(mime, "image/tiff"))) {
            cJSON *meta = cJSON_GetObjectItem(info, "extmetadata");
            const char *artist = jstr(cJSON_GetObjectItem(meta, "Artist"), "value");
            const char *lic = jstr(cJSON_GetObjectItem(meta, "LicenseShortName"), "value");
            const char *name = jstr(cJSON_GetObjectItem(meta, "ObjectName"), "value");
            char a[160] = "", n[160] = "", c[256];
            if (artist) html_to_text(artist, a, sizeof a);
            if (name) html_to_text(name, n, sizeof n);
            snprintf(c, sizeof c, "%s%s%s / %s / Wikimedia Commons", n, *n ? " - " : "", *a ? a : "Unknown author", lic ? lic : "see Commons");
            q_push(q, thumb, c, NULL);
        }
        cJSON_Delete(j);
    }
    return q->n;
}

static int refill_nasa(Queue *q) {
    static const char *hdr[] = { "User-Agent: " UA, NULL };
    char url[256];
    snprintf(url, sizeof url, "https://api.nasa.gov/planetary/apod?api_key=%s&count=15", g_cfg.nasa_key[0] ? g_cfg.nasa_key : "DEMO_KEY");
    cJSON *j = get_json(url, hdr);
    if (!cJSON_IsArray(j)) { cJSON_Delete(j); set_status("NASA is busy \xC2\xB7 try again later"); return 0; }
    cJSON *it;
    cJSON_ArrayForEach(it, j) {
        const char *mt = jstr(it, "media_type"), *u = jstr(it, "hdurl"), *title = jstr(it, "title"), *cr = jstr(it, "copyright");
        if (!u) u = jstr(it, "url");
        if (!mt || strcmp(mt, "image") || !u || !has_image_ext(u)) continue;
        if (cr && g_cfg.nasa_public_domain_only) continue;
        char c[256], crs[128] = "";
        if (cr) html_to_text(cr, crs, sizeof crs);
        snprintf(c, sizeof c, "%s / %s / NASA APOD", title ? title : "", cr ? crs : "Public domain");
        q_push(q, u, c, NULL);
    }
    cJSON_Delete(j);
    return q->n;
}

static int refill_unsplash(Queue *q) {
    if (!g_cfg.unsplash_key[0]) { set_status("Unsplash needs a key in config.ini"); return 0; }
    char auth[200], url[512], qe[256];
    snprintf(auth, sizeof auth, "Authorization: Client-ID %s", g_cfg.unsplash_key);
    const char *hdr[] = { "User-Agent: " UA, "Accept-Version: v1", auth, NULL };
    url_encode(g_cfg.unsplash_query, qe, sizeof qe);
    snprintf(url, sizeof url, "https://api.unsplash.com/photos/random?count=20&orientation=landscape&content_filter=high%s%s",
             qe[0] ? "&query=" : "", qe);
    cJSON *j = get_json(url, hdr);
    if (!cJSON_IsArray(j)) { cJSON_Delete(j); set_status("Unsplash didn't answer \xC2\xB7 check the key"); return 0; }
    cJSON *it;
    cJSON_ArrayForEach(it, j) {
        const char *raw = jstr(cJSON_GetObjectItem(it, "urls"), "raw");
        const char *name = jstr(cJSON_GetObjectItem(it, "user"), "name");
        const char *dl = jstr(cJSON_GetObjectItem(it, "links"), "download_location");
        if (!raw) continue;
        char u[1024], c[256];
        snprintf(u, sizeof u, "%s%sw=1920&h=1080&fit=crop&q=80&fm=jpg", raw, strchr(raw, '?') ? "&" : "?");
        snprintf(c, sizeof c, "Photo by %s on Unsplash", name ? name : "Unknown");
        q_push(q, u, c, dl);
    }
    cJSON_Delete(j);
    return q->n;
}

static int refill_pexels(Queue *q) {
    if (!g_cfg.pexels_key[0]) { set_status("Pexels needs a key in config.ini"); return 0; }
    char auth[200], url[512], qe[256];
    snprintf(auth, sizeof auth, "Authorization: %s", g_cfg.pexels_key);
    const char *hdr[] = { "User-Agent: " UA, auth, NULL };
    url_encode(g_cfg.pexels_query[0] ? g_cfg.pexels_query : "nature", qe, sizeof qe);
    snprintf(url, sizeof url, "https://api.pexels.com/v1/search?query=%s&orientation=landscape&size=large&per_page=40&page=%u",
             qe, 1 + rng_u32() % 15);
    cJSON *j = get_json(url, hdr);
    cJSON *arr = j ? cJSON_GetObjectItem(j, "photos") : NULL;
    if (!cJSON_IsArray(arr)) { cJSON_Delete(j); set_status("Pexels didn't answer \xC2\xB7 check the key"); return 0; }
    cJSON *it;
    cJSON_ArrayForEach(it, arr) {
        const char *orig = jstr(cJSON_GetObjectItem(it, "src"), "original");
        const char *name = jstr(it, "photographer");
        if (!orig) continue;
        char u[1024], c[256];
        snprintf(u, sizeof u, "%s?auto=compress&cs=tinysrgb&fit=crop&w=1920&h=1080", orig);
        snprintf(c, sizeof c, "Photo by %s on Pexels", name ? name : "Unknown");
        q_push(q, u, c, NULL);
    }
    cJSON_Delete(j);
    q_shuffle(q);
    return q->n;
}

static void list_add(List *l, const char *s) {
    if (l->n >= 20000) return;
    if (l->n == l->cap) {
        l->cap = l->cap ? l->cap * 2 : 256;
        l->items = (char **)realloc(l->items, l->cap * sizeof(char *));
    }
    l->items[l->n++] = strdup(s);
}

static void list_clear(List *l) {
    for (int i = 0; i < l->n; i++) free(l->items[i]);
    l->n = 0;
}

static int refill_list(Queue *q, List *l) {
    for (int i = 0; i < 40 && l->n; i++) {
        const char *s = l->items[rng_u32() % l->n];
        const char *name = strrchr(s, '/');
        (void)name;
        q_push(q, s, "", NULL);   // the user's own pictures: no credit line
    }
    return q->n;
}

static void local_scan(const char *dir, int depth) {
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (e->d_name[0] == '.') continue;
        char path[1024];
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        struct stat st;
        if (stat(path, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) { if (depth < 4) local_scan(path, depth + 1); }
        else if (has_image_ext(e->d_name)) list_add(&g_local, path);
    }
    closedir(d);
}

static int refill_local(Queue *q) {
    if (!g_local.n || plat_now() - g_local.built_at > 600) {
        list_clear(&g_local);
        char p[512];
        snprintf(p, sizeof p, "%s/photos", plat_data_dir());
        local_scan(p, 0);
        // Capture Gallery screenshots (guess: needs the app to be allowed outside its sandbox), then USB
        static const char *more[] = { "/user/av_contents/photo", "/mnt/usb0/photos", "/mnt/usb1/photos",
                                      "/mnt/usb0/PhotoFrame", "/mnt/usb1/PhotoFrame" };
        for (int i = 0; i < 5; i++) local_scan(more[i], 0);
        g_local.built_at = plat_now();
        plat_log("PS4 pictures: %d", g_local.n);
        if (!g_local.n) { set_status("No pictures yet \xC2\xB7 add some to USB:/photos"); return 0; }
    }
    return refill_list(q, &g_local);
}

static int refill(int src) {
    Queue *q = &g_q[src];
    switch (src) {
    case SRC_PICSUM:    return refill_picsum(q);
    case SRC_WIKIMEDIA: return refill_wikimedia(q);
    case SRC_NASA:      return refill_nasa(q);
    case SRC_UNSPLASH:  return refill_unsplash(q);
    case SRC_PEXELS:    return refill_pexels(q);
    case SRC_LOCAL:     return refill_local(q);
    }
    return 0;
}

static int mix_pick(void) {
    static const struct { const char *id; int src; } ids[] = {
        { "wikimedia", SRC_WIKIMEDIA }, { "nasa", SRC_NASA }, { "picsum", SRC_PICSUM },
        { "unsplash", SRC_UNSPLASH }, { "pexels", SRC_PEXELS }, { "local", SRC_LOCAL },
    };
    int list[32], n = 0;
    char buf[128];
    snprintf(buf, sizeof buf, "%s", g_cfg.mix_sources);
    for (char *tok = strtok(buf, ", "); tok && n < 32; tok = strtok(NULL, ", ")) {
        for (int i = 0; i < 6; i++) if (!strcmp(tok, ids[i].id)) {
            int src = ids[i].src;
            if (src == SRC_UNSPLASH && !g_cfg.unsplash_key[0]) break;   // skip sources without a key
            if (src == SRC_PEXELS && !g_cfg.pexels_key[0]) break;
            list[n++] = src;
        }
    }
    if (!n) return SRC_WIKIMEDIA;
    return list[(g_mix_pos++) % n];
}

/* ---------------- disk cache (for offline use) ---------------- */

static void cache_path(int slot, const char *ext, char *out, size_t sz) {
    snprintf(out, sz, "%s/cache/p%04d.%s", plat_data_dir(), slot, ext);
}

static void cache_store(const uint8_t *data, size_t len, const char *credit) {
    char p[512], idx[512];
    snprintf(idx, sizeof idx, "%s/cache/next.txt", plat_data_dir());
    int slot = 0;
    FILE *f = fopen(idx, "r");
    if (f) { if (fscanf(f, "%d", &slot) != 1) slot = 0; fclose(f); }
    if (slot < 0 || slot >= g_cfg.cache_max) slot = 0;
    cache_path(slot, "img", p, sizeof p);
    write_file(p, data, len);
    cache_path(slot, "txt", p, sizeof p);
    write_file(p, credit, strlen(credit));
    f = fopen(idx, "w");
    if (f) { fprintf(f, "%d\n", (slot + 1) % g_cfg.cache_max); fclose(f); }
}

static int cache_random(uint8_t **data, size_t *len, char *credit, size_t csz) {
    int start = rng_u32() % g_cfg.cache_max;
    for (int i = 0; i < g_cfg.cache_max; i++) {
        int slot = (start + i) % g_cfg.cache_max;
        char p[512];
        cache_path(slot, "img", p, sizeof p);
        if (read_file(p, data, len, MAX_IMG_BYTES) == 0) {
            uint8_t *c; size_t cl;
            cache_path(slot, "txt", p, sizeof p);
            credit[0] = 0;
            if (read_file(p, &c, &cl, 1024) == 0) { snprintf(credit, csz, "%s", (char *)c); free(c); }
            return 0;
        }
    }
    return -1;
}

/* ---------------- worker ---------------- */

static Image *prepare_min(const uint8_t *data, size_t len, int min_w) {
    int w, h, ch;
    uint8_t *rgb = stbi_load_from_memory(data, (int)len, &w, &h, &ch, 3);
    if (!rgb) { plat_log("decode failed: %s", stbi_failure_reason()); return NULL; }
    if (w < min_w) { plat_log("skipping small photo %dx%d", w, h); stbi_image_free(rgb); return NULL; }
    Image *im = image_new(SCREEN_W, SCREEN_H);
    if (im) slide_from_rgb(im, rgb, w, h);
    stbi_image_free(rgb);
    return im;
}

static Image *prepare(const uint8_t *data, size_t len) { return prepare_min(data, len, 0); }

static void *worker(void *arg) {
    (void)arg;
    int fails = 0;
    for (;;) {
        pthread_mutex_lock(&g_mx);
        int busy = g_ready != NULL, reset = g_reset;
        g_reset = 0;
        pthread_mutex_unlock(&g_mx);
        if (reset) { for (int i = 0; i < SRC_COUNT; i++) g_q[i].n = 0; list_clear(&g_local); g_local.built_at = 0; }
        if (busy) { plat_sleep_ms(200); continue; }

        int src = g_cfg.source == SRC_MIX ? mix_pick() : g_cfg.source;
        uint8_t *data = NULL; size_t len = 0;
        char credit[256] = "";
        int from_net = 0;

        if (g_q[src].n == 0) refill(src);
        if (g_q[src].n > 0) {
            PhotoRef r = g_q[src].r[--g_q[src].n];
            const char *hdr[4] = { "User-Agent: " UA, NULL, NULL, NULL };
            if (src == SRC_LOCAL) {
                if (read_file(r.url, &data, &len, MAX_IMG_BYTES) != 0) data = NULL;
            } else {
                int st = plat_http_get(r.url, hdr, &data, &len, MAX_IMG_BYTES);
                if (st != 200) { plat_log("image %s -> %d", r.url, st); if (st > 0) free(data); data = NULL; }
                else from_net = 1;
                if (data && r.ping[0]) {   // Unsplash API guideline: report the use
                    char pa[200], pu[700];
                    snprintf(pa, sizeof pa, "Authorization: Client-ID %s", g_cfg.unsplash_key);
                    const char *ph[] = { "User-Agent: " UA, pa, NULL };
                    uint8_t *tmp; size_t tl;
                    snprintf(pu, sizeof pu, "%s", r.ping);
                    if (plat_http_get(pu, ph, &tmp, &tl, 65536) > 0) free(tmp);
                }
            }
            snprintf(credit, sizeof credit, "%s", r.credit);
        }

        Image *im = NULL;
        int direct = 0;
        if (data) {
            im = prepare_min(data, len, from_net ? 1200 : 0);   // internet photos must be sharp on a TV
            if (im && from_net) cache_store(data, len, credit);
            if (im) direct = 1;
            free(data); data = NULL;
        }
        if (!im && src != SRC_LOCAL) {
            // Offline or failing source: fall back to what the user chose,
            // and to the other option if that has nothing.
            for (int pass = 0; pass < 2 && !im; pass++) {
                int use_ps4 = pass == 0 ? g_cfg.offline_ps4 : !g_cfg.offline_ps4;
                if (use_ps4) {
                    if (!g_q[SRC_LOCAL].n) refill_local(&g_q[SRC_LOCAL]);
                    if (g_q[SRC_LOCAL].n) {
                        PhotoRef r = g_q[SRC_LOCAL].r[--g_q[SRC_LOCAL].n];
                        if (read_file(r.url, &data, &len, MAX_IMG_BYTES) == 0) {
                            im = prepare(data, len);
                            free(data);
                            snprintf(credit, sizeof credit, "%s", r.credit);
                        }
                    }
                    if (im) set_status("Offline \xC2\xB7 your PS4 pictures");
                } else if (cache_random(&data, &len, credit, sizeof credit) == 0) {
                    im = prepare(data, len);
                    free(data);
                    if (im) set_status("Offline \xC2\xB7 saved photos");
                }
            }
        }
        if (im) {
            fails = 0;
            if (direct) set_status("");
            pthread_mutex_lock(&g_mx);
            if (g_reset) image_free(im);
            else { g_ready = im; snprintf(g_ready_credit, sizeof g_ready_credit, "%s", credit); }
            pthread_mutex_unlock(&g_mx);
        } else {
            fails++;
            char st[160];
            photos_status(st, sizeof st);
            if (!st[0]) set_status(fails > 2 ? "Can't reach the internet" : "Finding photos");
            plat_sleep_ms(fails > 5 ? 30000 : 3000);
        }
    }
    return NULL;
}

void photos_start(void) {
    char p[512];
    snprintf(p, sizeof p, "%s/cache", plat_data_dir());
    make_dirs(p);
    snprintf(p, sizeof p, "%s/photos", plat_data_dir());
    make_dirs(p);
    set_status("Finding photos");
    pthread_t t;
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, 512 * 1024);
    pthread_create(&t, &a, worker, NULL);
}
