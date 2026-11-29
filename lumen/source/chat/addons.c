// Lumen 1.20: models from inside the app. See addons.h.
#include "addons.h"

#include <dirent.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "web.h"

void say(const char* fmt, ...);
uint8_t* read_all(const char* path, size_t* size);
uint32_t sceKernelLoadStartModule(const char*, size_t, const void*, uint32_t, void*, void*);
int32_t sceKernelDlsym(int32_t handle, const char* symbol, void** address);

#define TITLE_ID "LUMN00001"
#define HF "https://huggingface.co/json78347/lumen-ps4/resolve/main/models"
#define CATALOG_URL HF "/catalog.json"
#define CATALOG_FILE "/data/lumen/catalog.json"

StoreItem store[STORE_MAX];
int store_n, addons_user;

// ---- the system libraries, loaded when first needed ----
typedef struct { char data[17]; char pad[3]; } EntLabel;   // SceNpUnifiedEntitlementLabel
typedef struct { char data[16]; } MountPoint;              // SceAppContentMountPoint
typedef struct { EntLabel label; uint32_t status; } AddcontInfo;   // status 4 = installed
typedef struct {
    int32_t userId, entitlementType;
    const char *id, *contentUrl, *contentExUrl, *contentName, *iconPath, *skuId;
    int32_t option;
    const char *playgoScenarioId, *releaseDate, *packageType, *packageSubType;
    uint64_t packageSize;   // (the size is the last field; 64 bits covers both layouts)
} BgftParam;
typedef struct {
    uint32_t bits;
    int32_t errorResult;
    uint32_t length, transferred, lengthTotal, transferredTotal, numIndex, numTotal, restSec, restSecTotal;
    int32_t preparingPercent, localCopyPercent;
} BgftProgress;

static int (*ac_init)(const void*, void*);
static int (*ac_list)(uint32_t, AddcontInfo*, uint32_t, uint32_t*);
static int (*ac_mount)(uint32_t, const EntLabel*, MountPoint*);
static int (*ac_unmount)(const MountPoint*);
static int (*bg_init)(void*);
static int (*bg_register)(BgftParam*, int*);
static int (*bg_start)(int);
static int (*bg_start2)(int);
static int (*bg_progress)(int, BgftProgress*);
static int (*bg_find)(const char*, int, int*);
static int (*ai_init)(void);
static int (*ai_uninstall_ac)(const char*, const char*);

static int load_lib(const char* name) {
    static const char* dirs[] = {"/system/common/lib/", "/system/priv/lib/"};
    for (int i = 0; i < 2; i++) {
        char p[96];
        snprintf(p, sizeof(p), "%s%s", dirs[i], name);
        int h = (int)sceKernelLoadStartModule(p, 0, NULL, 0, NULL, NULL);
        if (h >= 0) return h;
    }
    say("addons: %s did not load", name);
    return -1;
}

static void* sym(int h, const char* name) {
    void* a = NULL;
    if (h < 0 || sceKernelDlsym(h, name, &a) < 0) a = NULL;
    if (!a && h >= 0) say("addons: no %s", name);
    return a;
}

static int ac_ready(void) {
    static int state;   // 0 not tried, 1 ok, -1 not available
    if (state) return state > 0;
    int h = load_lib("libSceAppContent.sprx");
    ac_init = sym(h, "sceAppContentInitialize");
    ac_list = sym(h, "sceAppContentGetAddcontInfoList");
    ac_mount = sym(h, "sceAppContentAddcontMount");
    ac_unmount = sym(h, "sceAppContentAddcontUnmount");
    state = -1;
    if (ac_init && ac_list && ac_mount) {
        char init[32] = {0}, boot[40] = {0};
        int r = ac_init(init, boot);
        say("addons: sceAppContentInitialize 0x%08X", r);
        if (r >= 0 || r == (int)0x80D90002) state = 1;   // (already initialised)
    }
    return state > 0;
}

static int bg_ready(void) {
    static int state;
    if (state) return state > 0;
    int h = load_lib("libSceBgft.sprx");
    bg_init = sym(h, "sceBgftServiceIntInit");
    bg_register = sym(h, "sceBgftServiceIntDownloadRegisterTask");
    bg_start = sym(h, "sceBgftServiceIntDownloadStartTask");
    bg_start2 = sym(h, "sceBgftServiceDownloadStartTask");
    bg_progress = sym(h, "sceBgftServiceIntDownloadGetProgress");
    bg_find = sym(h, "sceBgftServiceDownloadFindTaskByContentId");
    state = -1;
    if (bg_init && bg_register && (bg_start || bg_start2)) {
        static struct { void* heap; size_t size; } p;
        p.size = 1 << 20;
        p.heap = malloc(p.size);
        if (p.heap) memset(p.heap, 0, p.size);
        int r = bg_init(&p);
        say("addons: sceBgftServiceIntInit 0x%08X", r);
        if (r >= 0 || r == (int)0x80990001) state = 1;   // (already initialised)
    }
    return state > 0;
}

static int ai_ready(void) {
    static int state;
    if (state) return state > 0;
    int h = load_lib("libSceAppInstUtil.sprx");
    ai_init = sym(h, "sceAppInstUtilInitialize");
    ai_uninstall_ac = sym(h, "sceAppInstUtilAppUnInstallAddcont");
    state = -1;
    if (ai_init && ai_uninstall_ac) {
        int r = ai_init();
        say("addons: sceAppInstUtilInitialize 0x%08X", r);
        state = 1;   // (a second initialise only reports an error)
    }
    return state > 0;
}

const char* model_label(const char* id, char out[17]) {   // as build_model_pkg.py: "LM" + letters and digits
    int n = 0;
    out[n++] = 'L', out[n++] = 'M';
    for (const char* p = id; *p && n < 16; p++) {
        char c = *p >= 'a' && *p <= 'z' ? *p - 32 : *p;
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) out[n++] = c;
    }
    while (n < 16) out[n++] = '0';
    out[16] = 0;
    return out;
}

// ---- installed add-ons ----
static struct { char label[17]; MountPoint mp; } mounted[STORE_MAX];
static int n_mounted;

int addons_mount(char roots[][32], int max) {
    int n = 0;
    for (int i = 0; i < n_mounted && n < max; i++) snprintf(roots[n++], 32, "%s", mounted[i].mp.data);
    if (!ac_ready()) return n;
    AddcontInfo list[STORE_MAX];
    uint32_t hit = 0;
    memset(list, 0, sizeof(list));
    int r = ac_list(0, list, STORE_MAX, &hit);
    if (r < 0) return say("addons: add-on list 0x%08X", r), n;
    for (uint32_t i = 0; i < hit && i < STORE_MAX && n < max; i++) {
        if (strncmp(list[i].label.data, "LM", 2) || list[i].status != 4) continue;
        int known = 0;
        for (int k = 0; k < n_mounted; k++) known |= !strcmp(mounted[k].label, list[i].label.data);
        if (known || n_mounted >= STORE_MAX) continue;
        MountPoint mp;
        memset(&mp, 0, sizeof(mp));
        r = ac_mount(0, &list[i].label, &mp);
        say("addons: mount %.16s -> 0x%08X %.16s", list[i].label.data, r, mp.data);
        if (r < 0) continue;
        snprintf(mounted[n_mounted].label, 17, "%.16s", list[i].label.data);
        mounted[n_mounted++].mp = mp;
        snprintf(roots[n++], 32, "%.16s", mp.data);
    }
    return n;
}

static int rm_tree(const char* dir) {
    DIR* d = opendir(dir);
    if (!d) return unlink(dir);
    struct dirent* e;
    char p[256];
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        snprintf(p, sizeof(p), "%s/%s", dir, e->d_name);
        struct stat st;
        if (!stat(p, &st) && S_ISDIR(st.st_mode)) rm_tree(p);
        else unlink(p);
    }
    closedir(d);
    return rmdir(dir);
}

int model_remove(const ModelCard* c) {
    if (c->in_pkg == 1) return 1;
    if (c->in_pkg == 2) {
        char label[17];
        model_label(c->id, label);
        for (int i = 0; i < n_mounted; i++)
            if (!strcmp(mounted[i].label, label)) {
                if (ac_unmount) say("addons: unmount %s 0x%08X", label, ac_unmount(&mounted[i].mp));
                mounted[i] = mounted[--n_mounted];
                break;
            }
        if (!ai_ready()) return -1;
        int r = ai_uninstall_ac(TITLE_ID, label);
        say("addons: uninstall %s 0x%08X", label, r);
        return r < 0 ? r : 0;
    }
    int r = rm_tree(c->dir);
    say("addons: removed %s (%d)", c->dir, r);
    return r ? -1 : 0;
}

// ---- the catalog ----
// Built in (the models made for 1.20); /data/lumen/catalog.json from Hugging Face adds or replaces entries, so new
// models need no new app. Each JSON object: id, name, family, blurb, params, gpu_mib, bytes, pkg_bytes, files.
static const StoreItem builtin[] = {
#include "catalog.inc"
};

static void json_field(const char* o, const char* e, const char* key, char* out, int max) {
    char k[40];
    snprintf(k, sizeof(k), "\"%s\"", key);
    const char* p = strstr(o, k);
    if (!p || p > e) return;
    p = strchr(p + strlen(k), ':');
    if (!p) return;
    p++;
    while (*p == ' ' || *p == '\n' || *p == '\t') p++;
    int n = 0;
    if (*p == '"') {
        for (p++; *p && *p != '"' && n < max - 1; p++) {
            if (*p == '\\' && p[1]) p++;
            out[n++] = *p;
        }
    } else
        while (*p && *p != ',' && *p != '}' && *p != '\n' && n < max - 1) out[n++] = *p++;
    out[n] = 0;
}

static void parse_catalog(const char* j) {
    const char* o = strchr(j, '[');
    while (o && (o = strchr(o, '{'))) {
        const char* e = strchr(o, '}');
        if (!e) break;
        StoreItem it;
        memset(&it, 0, sizeof(it));
        char num[32];
        json_field(o, e, "id", it.id, sizeof(it.id));
        if (!it.id[0]) {
            o = e;
            continue;
        }
        json_field(o, e, "name", it.name, sizeof(it.name));
        json_field(o, e, "family", it.family, sizeof(it.family));
        json_field(o, e, "blurb", it.blurb, sizeof(it.blurb));
        json_field(o, e, "files", it.files, sizeof(it.files));
        num[0] = 0, json_field(o, e, "params", num, sizeof(num)), it.params_m = atoi(num);
        num[0] = 0, json_field(o, e, "gpu_mib", num, sizeof(num)), it.gpu_mib = atoi(num);
        num[0] = 0, json_field(o, e, "bytes", num, sizeof(num)), it.gb = atof(num) / 1e9;
        num[0] = 0, json_field(o, e, "pkg_bytes", num, sizeof(num)), it.pkg_bytes = strtoull(num, NULL, 10);
        if (!it.name[0]) snprintf(it.name, sizeof(it.name), "%s", it.id);
        int k = 0;
        while (k < store_n && strcmp(store[k].id, it.id)) k++;
        if (k == store_n && store_n < STORE_MAX) store_n++;
        if (k < store_n) {
            it.state = store[k].state, it.task = store[k].task;
            store[k] = it;
        }
        o = e;
    }
}

static volatile int catalog_fresh;
static char* catalog_new;

static void* catalog_thread(void* arg) {
    (void)arg;
    int max = 64 * 1024;
    char* buf = malloc(max);
    if (buf) {
        int n = web_get(CATALOG_URL, buf, max);
        if (n > 0 && strchr(buf, '[')) {
            int f = open(CATALOG_FILE, O_WRONLY | O_CREAT | O_TRUNC, 0666);
            if (f >= 0) write(f, buf, (size_t)n), close(f);
            catalog_new = buf, buf = NULL;
            catalog_fresh = 1;
        }
        free(buf);
    }
    return NULL;
}

void store_load(void) {
    static int loaded;
    if (catalog_fresh == 1) {   // the online copy came in
        parse_catalog(catalog_new);
        catalog_fresh = 2;
    }
    if (loaded) return;
    loaded = 1;
    store_n = 0;
    for (size_t i = 0; i < sizeof(builtin) / sizeof(builtin[0]) && store_n < STORE_MAX; i++) store[store_n++] = builtin[i];
    for (int i = 0; i < store_n; i++) store[i].task = -1;
    size_t sz = 0;
    char* j = (char*)read_all(CATALOG_FILE, &sz);
    if (j) {
        char* z = realloc(j, sz + 1);
        if (z) j = z, j[sz] = 0, parse_catalog(j);
        free(j);
    }
    for (int i = 0; i < store_n; i++) model_label(store[i].id, store[i].label);
    pthread_t t;
    if (!pthread_create(&t, NULL, catalog_thread, NULL)) pthread_detach(t);
}

// ---- getting a model: the system's download queue, else the app downloads the files ----
static struct {
    volatile int busy, stop, done, error;
    volatile unsigned long long base, fgot, total;   // bytes of the finished files, of the current one
    int item;
} dl = {.item = -1};

static void* direct_thread(void* arg) {
    StoreItem* it = &store[(intptr_t)arg];
    char dir[128], tmp[160], url[300], files[384];
    snprintf(dir, sizeof(dir), "/data/lumen/models/%s.part", it->id);
    mkdir("/data/lumen", 0777), mkdir("/data/lumen/models", 0777), mkdir(dir, 0777);
    snprintf(files, sizeof(files), "%s", it->files);
    unsigned long long total = 0, done = 0;
    for (char* f = files; *f;) {   // sizes first, for the bar
        char* c = strchr(f, ':');
        if (c) total += strtoull(c + 1, NULL, 10);
        char* n = strchr(f, ',');
        if (!n) break;
        f = n + 1;
    }
    dl.total = total;
    int err = 0;
    for (char* f = files; *f && !dl.stop && !err;) {
        char* n = strchr(f, ',');
        if (n) *n = 0;
        char* c = strchr(f, ':');
        unsigned long long want = c ? strtoull(c + 1, NULL, 10) : 0;
        if (c) *c = 0;
        snprintf(tmp, sizeof(tmp), "%s/%s", dir, f);
        snprintf(url, sizeof(url), HF "/%s/%s", it->id, f);
        for (int tries = 0; !dl.stop; tries++) {
            int fd = open(tmp, O_WRONLY | O_CREAT, 0666);
            if (fd < 0) {
                err = 1;
                break;
            }
            unsigned long long have = (unsigned long long)lseek(fd, 0, SEEK_END);
            if (want && have >= want) {
                close(fd);
                break;
            }
            dl.base = done, dl.fgot = have;
            int r = web_fetch_to(url, fd, have, &dl.fgot, &dl.stop);
            close(fd);
            if (r == 0 && (!want || dl.fgot >= want)) break;
            if (tries >= 20) {
                err = 1;
                break;
            }
            sleep(tries < 5 ? 2 : 10);   // (a lost connection: try again from where it stopped)
        }
        struct stat st;
        if (!stat(tmp, &st)) done += (unsigned long long)st.st_size;
        dl.base = done, dl.fgot = 0;
        if (!n) break;
        f = n + 1;
    }
    if (!dl.stop && !err) {   // complete: the folder becomes the model
        char final[128];
        snprintf(final, sizeof(final), "/data/lumen/models/%s", it->id);
        rm_tree(final);
        err = rename(dir, final) != 0;
    }
    dl.error = err;
    dl.done = 1;
    dl.busy = 0;
    return NULL;
}

static int start_direct(int i) {
    if (dl.busy) return -1;
    memset((void*)&dl, 0, sizeof(dl));
    dl.item = i, dl.busy = 1;
    pthread_t t;
    if (pthread_create(&t, NULL, direct_thread, (void*)(intptr_t)i)) return dl.busy = 0, -1;
    pthread_detach(t);
    store[i].direct = 1, store[i].state = ST_DOWNLOADING;
    snprintf(store[i].note, sizeof(store[i].note), "%s", "");
    return 0;
}

int store_get(int i) {
    if (i < 0 || i >= store_n) return -1;
    StoreItem* it = &store[i];
    char url[1024], cid[48];
    snprintf(cid, sizeof(cid), "IV0000-" TITLE_ID "_00-%s", it->label);
    if (bg_ready()) {
        char pkg[200];
        snprintf(pkg, sizeof(pkg), HF "/Lumen-model-%s.pkg", it->id);
        web_resolve(pkg, url, sizeof(url));   // (the system downloader gets the CDN address, no redirect)
        BgftParam p;
        memset(&p, 0, sizeof(p));
        p.userId = addons_user, p.entitlementType = 5, p.id = cid, p.contentUrl = url, p.contentName = it->name;
        p.iconPath = "", p.playgoScenarioId = "0", p.option = 0x10000, p.packageType = "PS4AC", p.packageSubType = "";
        p.packageSize = it->pkg_bytes;
        int task = -1, r = bg_register(&p, &task);
        say("addons: register %s 0x%08X task %d", cid, r, task);
        if (r >= 0 && task >= 0) {
            r = bg_start ? bg_start(task) : -1;
            if (r < 0 && bg_start2) r = bg_start2(task);
            say("addons: start task %d 0x%08X", task, r);
            if (r >= 0) {
                it->task = task, it->direct = 0, it->state = ST_QUEUED, it->progress = 0;
                return 0;
            }
        }
    }
    return start_direct(i);   // the system would not take it: download it here
}

void store_cancel(int i) {
    if (dl.busy && dl.item == i) dl.stop = 1;
}

void store_poll(const ModelCard* installed, int n) {
    store_load();
    for (int i = 0; i < store_n; i++) {
        StoreItem* it = &store[i];
        int have = 0;
        for (int k = 0; k < n; k++) have |= !strcmp(installed[k].id, it->id);
        if (it->direct && dl.item == i) {
            if (dl.busy) {
                it->state = ST_DOWNLOADING;
                it->progress = dl.total ? (float)((double)(dl.base + dl.fgot) / dl.total) : 0;
            } else if (dl.done) {
                it->direct = 0, dl.item = -1;
                it->state = dl.error ? ST_FAILED : dl.stop ? ST_GET : ST_INSTALLED;
                if (dl.error) snprintf(it->note, sizeof(it->note), "%s", "download failed");
            }
            continue;
        }
        if (it->task >= 0 && bg_progress) {
            BgftProgress p;
            memset(&p, 0, sizeof(p));
            if (bg_progress(it->task, &p) >= 0) {
                if (p.errorResult) {
                    say("addons: task %d error 0x%08X: downloading it here instead", it->task, p.errorResult);
                    it->task = -1;
                    start_direct(i);
                    continue;
                }
                uint32_t len = p.lengthTotal ? p.lengthTotal : p.length;
                uint32_t got = p.lengthTotal ? p.transferredTotal : p.transferred;
                it->progress = len ? (float)got / len : 0;
                if (it->progress > 1) it->progress = 1;
                it->state = have ? ST_INSTALLED : ST_DOWNLOADING;
                if (have) it->task = -1;
                continue;
            }
        }
        if (have) it->state = ST_INSTALLED;
        else if (it->state == ST_INSTALLED) it->state = ST_GET;
    }
}
