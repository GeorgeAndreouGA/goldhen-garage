// Lumen: the model folders. A model is a folder holding model.idx (and mtp.idx for speculative decoding), its weight
// files and model.json (pc/convert_qwen35_any.py writes it): {"name": ..., "blurb": ..., "bytes": ..., "params": ...,
// "spec": true}. Folders are looked for in the package (/app0/models/<id>) and in /data/lumen/models/<id> (copied
// over FTP); a folder in /data with the same id as one in the package wins.
#include "models.h"
#include "addons.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

uint8_t* read_all(const char* path, size_t* size);

static const char* json_str(const char* j, const char* key, char* out, int max) {
    char pat[64];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char* p = strstr(j, pat);
    out[0] = 0;
    if (!p) return NULL;
    p = strchr(p + strlen(pat), ':');
    if (!p) return NULL;
    while (*++p == ' ' || *p == '\n' || *p == '\t') {}
    if (*p != '"') return NULL;
    int n = 0;
    for (p++; *p && *p != '"' && n < max - 1; p++) {
        if (*p == '\\' && p[1]) p++;
        out[n++] = *p;
    }
    out[n] = 0;
    return out;
}

static double json_num(const char* j, const char* key, double def) {
    char pat[64];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char* p = strstr(j, pat);
    if (!p || !(p = strchr(p + strlen(pat), ':'))) return def;
    while (*++p == ' ') {}
    if (!strncmp(p, "true", 4)) return 1;
    if (!strncmp(p, "false", 5)) return 0;
    return atof(p);
}

static int scan_dir(const char* root, int in_pkg, ModelCard* cards, int n, int max) {
    DIR* d = opendir(root);
    if (!d) return n;
    struct dirent* e;
    while ((e = readdir(d)) && n < max) {
        size_t nl = strlen(e->d_name);
        if (e->d_name[0] == '.' || nl >= sizeof(cards[0].id)) continue;
        if (nl > 5 && !strcmp(e->d_name + nl - 5, ".part")) continue;   // (a download not finished yet)
        ModelCard c;
        memset(&c, 0, sizeof(c));
        snprintf(c.id, sizeof(c.id), "%s", e->d_name);
        snprintf(c.dir, sizeof(c.dir), "%s/%s", root, e->d_name);
        char p[200];
        snprintf(p, sizeof(p), "%s/model.idx", c.dir);
        struct stat st;
        if (stat(p, &st)) continue;
        snprintf(p, sizeof(p), "%s/model.json", c.dir);
        size_t sz = 0;
        char* j = (char*)read_all(p, &sz);
        if (j) {
            char* z = realloc(j, sz + 1);
            if (z) j = z, j[sz] = 0;
            json_str(j, "name", c.name, sizeof(c.name));
            json_str(j, "blurb", c.blurb, sizeof(c.blurb));
            c.gb = json_num(j, "bytes", 0) / 1e9;
            c.params_m = (int)json_num(j, "params", 0);
            c.spec = (int)json_num(j, "spec", 0);
            c.think = (int)json_num(j, "think", 0);
            json_str(j, "template", c.tmpl, sizeof(c.tmpl));
            json_str(j, "family", c.family, sizeof(c.family));
            free(j);
        }
        if (!c.name[0]) snprintf(c.name, sizeof(c.name), "%s", c.id);
        c.in_pkg = in_pkg;
        int dup = -1;
        for (int i = 0; i < n; i++)
            if (!strcmp(cards[i].id, c.id)) dup = i;
        if (dup >= 0) cards[dup] = c;   // a /data or add-on copy replaces the package's
        else cards[n++] = c;
    }
    closedir(d);
    return n;
}

int models_scan(ModelCard* cards, int max) {
    int n = scan_dir("/app0/models", 1, cards, 0, max);
    char roots[STORE_MAX][32];   // Lumen 1.20: installed add-ons (models/<id> inside each)
    int nr = addons_mount(roots, STORE_MAX);
    for (int i = 0; i < nr; i++) {
        char p[48];
        snprintf(p, sizeof(p), "%s/models", roots[i]);
        n = scan_dir(p, 2, cards, n, max);
    }
    n = scan_dir("/data/lumen/models", 0, cards, n, max);
    for (int i = 1; i < n; i++)   // by size, smallest first
        for (int k = i; k > 0 && cards[k].gb < cards[k - 1].gb; k--) {
            ModelCard t = cards[k];
            cards[k] = cards[k - 1];
            cards[k - 1] = t;
        }
    return n;
}
