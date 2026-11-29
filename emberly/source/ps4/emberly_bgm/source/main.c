// Emberly in-game music: a GoldHEN plugin that goes on playing Emberly's music queue inside games.
//
// Emberly writes its queue to /data/Emberly/game-music.txt (the tracks as streams the server turns into MP3).
// GoldHEN loads this plugin into the game; it streams those tracks over the console's own HTTP library, decodes
// them (minimp3) and plays them on a background-music audio port. Hold L3 + R3:
//   let go          play / pause
//   + right / left  next / previous track
//   + up / down     volume
// Where it stopped goes to /data/Emberly/game-music-state.txt, so the next game goes on from there.
//
// Every system function is looked up at run time (sys_dynlib_load_prx + dlsym): the plugin links against no
// module a game may not have loaded, and a missing one turns the plugin off instead of the game.

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "Common.h"
#include "bgm_player.h"

#define attr_public __attribute__((visibility("default")))
#define attr_module_hidden __attribute__((weak)) __attribute__((visibility("hidden")))

attr_public const char* g_pluginName = "emberly_bgm";
attr_public const char* g_pluginDesc = "Emberly's music in your games (hold L3 + R3)";
attr_public const char* g_pluginAuth = "Emberly";
attr_public uint32_t g_pluginVersion = 0x00000108;  // 1.08

#define QUEUE_PATH "/data/Emberly/game-music.txt"
#define STATE_PATH "/data/Emberly/game-music-state.txt"
#define CA_PATH "/data/Emberly/game-music-ca.pem"
#define MAX_CERTS 400
#define EMBERLY_TITLE "EMBR00001"
#define START_DELAY_MS 8000  // the game starts its own audio and network first
#define PAD_DATA_SIZE 0x78   // ScePadData; buttons are its first 32 bits

#define LOG_PATH "/data/Emberly/game-music-log.txt"

// to the kernel log and to LOG_PATH (readable over FTP, for when it goes wrong on a console)
static void bgm_logf(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
#define bgm_log(fmt, ...) bgm_logf("[emberly_bgm] " fmt "\n", ##__VA_ARGS__)

static void bgm_logf(const char* fmt, ...) {
    char line[512];
    va_list args;
    va_start(args, fmt);
    vsnprintf(line, sizeof(line), fmt, args);
    va_end(args);
    klog("%s", line);
    FILE* f = fopen(LOG_PATH, "a");
    if (f != NULL) {
        fprintf(f, "%llu %s", (unsigned long long)(sceKernelGetProcessTime() / 1000), line);
        fclose(f);
    }
}

// ---- system functions, found at run time ----

static int (*p_sceNetInit)(void);
static int (*p_sceNetPoolCreate)(const char*, int, int);
static int (*p_sceSslInit)(size_t);
static int (*p_sceHttpInit)(int, int, size_t);
static int (*p_sceHttpCreateTemplate)(int, const char*, int, int);
static int (*p_sceHttpDeleteTemplate)(int);
static int (*p_sceHttpCreateConnectionWithURL)(int, const char*, int);
static int (*p_sceHttpDeleteConnection)(int);
static int (*p_sceHttpCreateRequestWithURL)(int, int, const char*, uint64_t);
static int (*p_sceHttpDeleteRequest)(int);
static int (*p_sceHttpSendRequest)(int, const void*, size_t);
static int (*p_sceHttpGetStatusCode)(int, int*);
static int (*p_sceHttpReadData)(int, void*, unsigned int);
static int (*p_sceHttpsLoadCert)(int, int, const void**, const void*, const void*);
static int (*p_sceHttpSetConnectTimeOut)(int, unsigned int);
static int (*p_sceHttpSetRecvTimeOut)(int, unsigned int);
static int (*p_sceHttpAddRequestHeader)(int, const char*, const char*, unsigned int);
static int (*p_sceAudioOutOpen)(int, int, int, unsigned int, unsigned int, unsigned int);
static int (*p_sceAudioOutOutput)(int, const void*);
static int (*p_sceAudioOutClose)(int);

// the hooked ones: HOOK32 needs these names
int (*scePadRead)(int, void*, int);
int (*scePadReadState)(int, void*);
HOOK_INIT(scePadRead);
HOOK_INIT(scePadReadState);
int scePadRead_hook(int handle, void* data, int count);
int scePadReadState_hook(int handle, void* data);

// The modules already looked up: one load each.
typedef struct {
    char path[96];
    int handle;
} loaded_module;
static loaded_module modules[8];

// A system module by its started handle. sceKernelLoadStartModule hands back the game's own copy when the game has
// it, and loads *and starts* it when not: sys_dynlib_load_prx alone leaves a module the game never loaded
// unstarted, and an unstarted libSceSsl refuses everything (1.03: sceSslInit 0x8095F001, "before init").
static int module_handle(const char* path) {
    for (size_t i = 0; i < sizeof(modules) / sizeof(modules[0]); ++i) {
        if (modules[i].path[0] != 0 && strcmp(modules[i].path, path) == 0) {
            return modules[i].handle;
        }
    }
    int handle = (int)sceKernelLoadStartModule(path, 0, NULL, 0, NULL, NULL);
    if (handle < 0) {
        bgm_log("start %s: %x", path, handle);
        int loaded = 0;
        if (sys_dynlib_load_prx(path, &loaded) < 0 && loaded == 0) {
            return -1;
        }
        handle = loaded;
    }
    for (size_t i = 0; i < sizeof(modules) / sizeof(modules[0]); ++i) {
        if (modules[i].path[0] == 0) {
            snprintf(modules[i].path, sizeof(modules[i].path), "%s", path);
            modules[i].handle = handle;
            break;
        }
    }
    return handle;
}

static void sandbox_path(char* out, size_t size, const char* module) {
    if (strchr(module, '/') == NULL) {  // a system module: from the game's sandbox, as GoldHEN's plugins do
        snprintf(out, size, "/%s/common/lib/%s", sceKernelGetFsSandboxRandomWord(), module);
    } else {
        snprintf(out, size, "%s", module);
    }
}

// A module the game has already loaded, by its file name: its handle, or -1. Never loads it: a system module
// loaded by the plugin before the game would be there unstarted, and the game's own load of it then finds it so
// (1.00 to 1.07 loaded libScePad that way: games that load it themselves never got past their loading screen).
static int game_module(const char* name) {
    OrbisKernelModule list[256];
    size_t count = 0;
    if (sceKernelGetModuleList(list, sizeof(list) / sizeof(list[0]), &count) != 0) {
        return -1;
    }
    for (size_t i = 0; i < count && i < sizeof(list) / sizeof(list[0]); ++i) {
        OrbisKernelModuleInfo info;
        memset(&info, 0, sizeof(info));
        info.size = sizeof(info);
        if (sceKernelGetModuleInfo(list[i], &info) == 0 && strncmp(info.name, name, strlen(name)) == 0) {
            return (int)list[i];
        }
    }
    return -1;
}

static int hooked = 0;

// The controller hooks, once the game has libScePad: 1 when they are in.
static int hook_pad(void) {
    if (hooked) {
        return 1;
    }
    const int handle = game_module("libScePad.");  // libScePad.sprx, never libScePadTracker
    if (handle < 0) {
        return 0;
    }
    scePadRead = NULL;
    scePadReadState = NULL;
    sys_dynlib_dlsym(handle, "scePadRead", &scePadRead);
    sys_dynlib_dlsym(handle, "scePadReadState", &scePadReadState);
    if (scePadRead == NULL || scePadReadState == NULL) {
        bgm_log("libScePad has no scePadRead");
        return -1;
    }
    HOOK32(scePadRead);
    HOOK32(scePadReadState);
    hooked = 1;
    bgm_log("controller hooked");
    return 1;
}

static int find(const char* module, const char* name, void* destination) {
    char path[256];
    sandbox_path(path, sizeof(path), module);
    const int handle = module_handle(path);
    if (handle < 0) {
        bgm_log("cannot load %s", path);
        return -1;
    }
    *(void**)destination = NULL;
    if (sceKernelDlsym(handle, name, (void**)destination) < 0 || *(void**)destination == NULL) {
        sys_dynlib_dlsym(handle, name, destination);
    }
    if (*(void**)destination == NULL) {
        bgm_log("%s has no %s", path, name);
        return -1;
    }
    return 0;
}

static int find_all(void) {
    int bad = 0;
    bad |= find("libSceNet.sprx", "sceNetInit", &p_sceNetInit);
    bad |= find("libSceNet.sprx", "sceNetPoolCreate", &p_sceNetPoolCreate);
    bad |= find("libSceSsl.sprx", "sceSslInit", &p_sceSslInit);
    bad |= find("libSceHttp.sprx", "sceHttpInit", &p_sceHttpInit);
    bad |= find("libSceHttp.sprx", "sceHttpCreateTemplate", &p_sceHttpCreateTemplate);
    bad |= find("libSceHttp.sprx", "sceHttpDeleteTemplate", &p_sceHttpDeleteTemplate);
    bad |= find("libSceHttp.sprx", "sceHttpCreateConnectionWithURL", &p_sceHttpCreateConnectionWithURL);
    bad |= find("libSceHttp.sprx", "sceHttpDeleteConnection", &p_sceHttpDeleteConnection);
    bad |= find("libSceHttp.sprx", "sceHttpCreateRequestWithURL", &p_sceHttpCreateRequestWithURL);
    bad |= find("libSceHttp.sprx", "sceHttpDeleteRequest", &p_sceHttpDeleteRequest);
    bad |= find("libSceHttp.sprx", "sceHttpSendRequest", &p_sceHttpSendRequest);
    bad |= find("libSceHttp.sprx", "sceHttpGetStatusCode", &p_sceHttpGetStatusCode);
    bad |= find("libSceHttp.sprx", "sceHttpReadData", &p_sceHttpReadData);
    bad |= find("libSceHttp.sprx", "sceHttpsLoadCert", &p_sceHttpsLoadCert);
    bad |= find("libSceHttp.sprx", "sceHttpSetConnectTimeOut", &p_sceHttpSetConnectTimeOut);
    bad |= find("libSceHttp.sprx", "sceHttpSetRecvTimeOut", &p_sceHttpSetRecvTimeOut);
    bad |= find("libSceHttp.sprx", "sceHttpAddRequestHeader", &p_sceHttpAddRequestHeader);
    bad |= find("libSceAudioOut.sprx", "sceAudioOutOpen", &p_sceAudioOutOpen);
    bad |= find("libSceAudioOut.sprx", "sceAudioOutOutput", &p_sceAudioOutOutput);
    bad |= find("libSceAudioOut.sprx", "sceAudioOutClose", &p_sceAudioOutClose);
    return bad ? -1 : 0;
}

// ---- HTTP ----

static int http_ctx = -1;
static int trust_loaded = 0;  // the certificates Emberly handed over are in the HTTP library

static char* c_read_file(const char* path, long* size);

typedef struct {
    const void* ptr;
    size_t size;
} ssl_data;  // SceSslData

// The server's own certificates and the authorities Emberly trusts (game-music-ca.pem): HTTPS checks the server
// against them, with the console's checks all on (its own list is too old for today's certificates).
static void load_trust(void) {
    long size = 0;
    char* text = c_read_file(CA_PATH, &size);
    if (text == NULL) {
        bgm_log("no %s", CA_PATH);
        return;
    }
    const char** starts = (const char**)calloc(MAX_CERTS, sizeof(char*));
    size_t* lengths = (size_t*)calloc(MAX_CERTS, sizeof(size_t));
    ssl_data* data = (ssl_data*)calloc(MAX_CERTS, sizeof(ssl_data));
    const void** list = (const void**)calloc(MAX_CERTS, sizeof(void*));
    uint8_t* der = (uint8_t*)malloc((size_t)size);
    if (starts && lengths && data && list && der) {
        const int count = bgm_split_pem(text, (size_t)size, starts, lengths, MAX_CERTS);
        for (int i = 0; i < count; ++i) {
            data[i].ptr = starts[i];
            data[i].size = lengths[i];
            list[i] = &data[i];
        }
        int ret = count > 0 ? p_sceHttpsLoadCert(http_ctx, count, list, NULL, NULL) : -1;
        if (ret < 0 && count > 0) {
            // the same certificates as DER, in case this firmware wants them so
            size_t used = 0;
            for (int i = 0; i < count; ++i) {
                const size_t n = bgm_pem_to_der(starts[i], lengths[i], der + used, (size_t)size - used);
                data[i].ptr = der + used;
                data[i].size = n;
                used += n;
            }
            ret = p_sceHttpsLoadCert(http_ctx, count, list, NULL, NULL);
        }
        bgm_log("%d certificates: %x", count, ret);
        trust_loaded = ret >= 0;
    }
    // the HTTP library keeps its own copy once loaded
    free(starts);
    free(lengths);
    free(data);
    free(list);
    free(der);
    free(text);
}

static int net_pool = -1;
static int ssl_ctx = -1;
static uint64_t http_failed_at = 0;  // after a failure: one more try a minute, never a loop
static uint64_t c_now(void);

// The game's own network stays untouched: a pool and an SSL context of the plugin's own, made once.
static int http_ready(void) {
    if (http_ctx >= 0) {
        return 0;
    }
    const uint64_t now = c_now();
    if (http_failed_at != 0 && now - http_failed_at < 60 * 1000) {
        return -1;
    }
    if (net_pool < 0) {
        net_pool = p_sceNetPoolCreate("EmberlyNet", 64 * 1024, 0);
        if (net_pool < 0) {
            p_sceNetInit();  // only when the game has not: games without a network
            net_pool = p_sceNetPoolCreate("EmberlyNet", 64 * 1024, 0);
        }
    }
    if (net_pool >= 0 && ssl_ctx < 0) {
        ssl_ctx = p_sceSslInit(256 * 1024);
    }
    if (net_pool < 0 || ssl_ctx < 0) {
        bgm_log("net pool %x, ssl %x", net_pool, ssl_ctx);
        if (net_pool < 0) net_pool = -1;
        if (ssl_ctx < 0) ssl_ctx = -1;
        http_failed_at = now;
        return -1;
    }
    http_ctx = p_sceHttpInit(net_pool, ssl_ctx, 256 * 1024);
    if (http_ctx < 0) {
        bgm_log("http init %x", http_ctx);
        http_ctx = -1;
        http_failed_at = now;
        return -1;
    }
    bgm_log("network ready");
    load_trust();
    return 0;
}

typedef struct {
    int tmpl, conn, req;
} http_stream;

static void http_free(http_stream* s) {
    if (s->req >= 0) p_sceHttpDeleteRequest(s->req);
    if (s->conn >= 0) p_sceHttpDeleteConnection(s->conn);
    if (s->tmpl >= 0) p_sceHttpDeleteTemplate(s->tmpl);
    free(s);
}

static void* open_once(const char* url, int* status) {
    *status = 0;
    if (http_ready() != 0) {
        return NULL;
    }
    if (strncmp(url, "https://", 8) == 0 && !trust_loaded) {
        *status = BGM_STATUS_NO_TRUST;  // never a connection that is not checked
        return NULL;
    }
    http_stream* s = (http_stream*)malloc(sizeof(http_stream));
    if (s == NULL) {
        return NULL;
    }
    s->tmpl = s->conn = s->req = -1;
    s->tmpl = p_sceHttpCreateTemplate(http_ctx, "Emberly/1.0 (PlayStation 4; game music)", 2 /* HTTP/1.1 */, 1);
    if (s->tmpl < 0) {
        http_free(s);
        return NULL;
    }
    p_sceHttpSetConnectTimeOut(s->tmpl, 10 * 1000 * 1000);
    p_sceHttpSetRecvTimeOut(s->tmpl, 15 * 1000 * 1000);
    s->conn = p_sceHttpCreateConnectionWithURL(s->tmpl, url, 1);
    if (s->conn >= 0) {
        s->req = p_sceHttpCreateRequestWithURL(s->conn, 0 /* GET */, url, 0);
    }
    if (s->req < 0) {
        bgm_log("request %x", s->req);
        http_free(s);
        return NULL;
    }
    const int sent = p_sceHttpSendRequest(s->req, NULL, 0);
    int code = 0;
    if (sent < 0 || p_sceHttpGetStatusCode(s->req, &code) < 0 || (code != 200 && code != 206)) {
        bgm_log("send %x status %d", sent, code);
        if (sent >= 0 && code >= 400) {
            // what the server says about it (its error text: never the address, which holds the sign-in)
            char body[161];
            const int got = p_sceHttpReadData(s->req, body, sizeof(body) - 1);
            if (got > 0) {
                body[got] = 0;
                for (int i = 0; i < got; ++i) {
                    if (body[i] < 32 || body[i] > 126) body[i] = ' ';
                }
                bgm_log("server: %s", body);
            }
        }
        // a failed certificate check (0x8095F0xx: the HTTPS errors) is reported as such
        *status = sent < 0 && ((unsigned)sent & 0xFFFFFF00u) == 0x8095F000u ? BGM_STATUS_NO_TRUST : code;
        http_free(s);
        return NULL;
    }
    *status = code;
    return s;
}

// Emby wants to know which file of the track to turn into MP3 (MediaSourceId; its id for a song), and some servers
// refuse to convert at all (400). Then the file itself is asked for (static=true), which plays when it is an MP3.
static int use_file = 0;  // the server sent 400 for a converted stream: ask for the files from now on

static void with_param(const char* url, const char* from, const char* to, char* out, size_t size) {
    const char* at = strstr(url, from);
    if (at == NULL) {
        snprintf(out, size, "%s", url);
        return;
    }
    snprintf(out, size, "%.*s%s%s", (int)(at - url), url, to, at + strlen(from));
}

static void* c_open(const char* url, int* status) {
    char full[BGM_URL_MAX + 128];
    snprintf(full, sizeof(full), "%s", url);
    const char* id = strstr(url, "/Audio/");
    if (id != NULL && strstr(url, "MediaSourceId=") == NULL) {
        id += 7;
        const size_t n = strcspn(id, "/?");
        if (n > 0 && n < 64) {
            snprintf(full, sizeof(full), "%s&MediaSourceId=%.*s", url, (int)n, id);
        }
    }
    char file[sizeof(full)];
    with_param(full, "static=false", "static=true", file, sizeof(file));
    if (!use_file) {
        void* s = open_once(full, status);
        if (s != NULL || *status != 400 || strcmp(file, full) == 0) {
            return s;
        }
        bgm_log("the server will not convert: asking for the files");
        use_file = 1;
    }
    return open_once(file, status);
}

static int c_read(void* stream, void* buf, int size) {
    return p_sceHttpReadData(((http_stream*)stream)->req, buf, (unsigned int)size);
}

static void c_close(void* stream) { http_free((http_stream*)stream); }

// ---- audio ----

static int c_audio_open(void) {
    // A main port of the plugin's own. Never the background-music port: there is one, and a game that wants it for
    // its own music cannot start without it (1.03 took it, and a game stuck on its loading screen). Never
    // sceAudioOutInit either: that is the game's to call, and a second call from it would then fail.
    int port = p_sceAudioOutOpen(0xFF, 0 /* MAIN */, 0, 256, BGM_RATE, 1 /* S16 stereo */);
    if (port < 0) {
        bgm_log("no audio port: %x", port);
    }
    return port;
}

static int c_audio_output(int port, const int16_t* frames) { return p_sceAudioOutOutput(port, frames); }
static void c_audio_close(int port) { p_sceAudioOutClose(port); }

// ---- the rest ----

static void c_sleep(int ms) { sceKernelUsleep((unsigned int)ms * 1000); }
static uint64_t c_now(void) { return sceKernelGetProcessTime() / 1000; }

static void c_notify(const char* text) {
    OrbisNotificationRequest request;
    memset(&request, 0, sizeof(request));
    request.type = NotificationRequest;
    request.targetId = -1;
    request.useIconImageUri = 1;
    snprintf(request.message, sizeof(request.message), "%s", text);
    snprintf(request.iconUri, sizeof(request.iconUri), "%s", "cxml://psnotification/tex_icon_system");
    sceKernelSendNotificationRequest(0, &request, sizeof(request), 0);
}

static char* c_read_file(const char* path, long* size) {
    FILE* f = fopen(path, "rb");
    if (f == NULL) {
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    long length = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (length < 0 || length > 4 * 1024 * 1024) {
        fclose(f);
        return NULL;
    }
    char* text = (char*)malloc((size_t)length + 1);
    if (text == NULL) {
        fclose(f);
        return NULL;
    }
    length = (long)fread(text, 1, (size_t)length, f);
    fclose(f);
    text[length] = '\0';
    *size = length;
    return text;
}

static int c_write_file(const char* path, const char* text) {
    char part[300];
    snprintf(part, sizeof(part), "%s.part", path);
    FILE* f = fopen(part, "wb");
    if (f == NULL) {
        return -1;
    }
    const size_t length = strlen(text);
    const int ok = fwrite(text, 1, length, f) == length;
    fclose(f);
    if (!ok) {
        return -1;
    }
    return sceKernelRename(part, path) < 0 ? -1 : 0;
}

typedef struct {
    void (*main)(void*);
    void* arg;
    OrbisPthread thread;
} c_thread;

static void* c_thread_entry(void* arg) {
    c_thread* t = (c_thread*)arg;
    t->main(t->arg);
    return NULL;
}

static void* c_thread_start(void (*main)(void*), void* arg, const char* name) {
    c_thread* t = (c_thread*)calloc(1, sizeof(c_thread));
    if (t == NULL) {
        return NULL;
    }
    t->main = main;
    t->arg = arg;
    OrbisPthreadAttr attr;
    scePthreadAttrInit(&attr);
    scePthreadAttrSetstacksize(&attr, 256 * 1024);  // minimp3 decodes on the stack
    const int err = scePthreadCreate(&t->thread, &attr, (void*)c_thread_entry, t, name);
    scePthreadAttrDestroy(&attr);
    if (err != 0) {
        bgm_log("thread %s: %x", name, err);
        free(t);
        return NULL;
    }
    // Never ahead of the game: a thread made on the game's main thread would otherwise run at its priority. The
    // lowest one (767) for everything but the sound output, which runs at the system's default (700).
    const int prio = strcmp(name, "EmberlyAudio") == 0 ? 700 : 767;
    const int set = scePthreadSetprio(t->thread, prio);
    if (set != 0) {
        bgm_log("priority %s: %x", name, set);
    }
    return t;
}

static void c_thread_join(void* thread) {
    c_thread* t = (c_thread*)thread;
    scePthreadJoin(t->thread, NULL);
    free(t);
}

// Not const: a const table of pointers lands in .data.rel.ro, a segment GoldHEN's own plugins never have and that
// the console's loader seems unable to relocate (1.00 and 1.01 hung games and crashed apps at load). Writable data
// (.data) is relocated like every other plugin's.
static bgm_platform console = {
    c_open,  c_read,  c_close,  c_audio_open, c_audio_output, c_audio_close,  c_sleep,
    c_now,   c_notify, c_read_file, c_write_file, c_thread_start, c_thread_join,
};

// ---- the controller ----

static bgm_player* player = NULL;

typedef struct {
    int handle;
    bgm_chord chord;
} pad_chord;
static pad_chord chords[8];

static void on_pad(int handle, uint32_t* buttons) {
    pad_chord* slot = NULL;
    for (int i = 0; i < 8; ++i) {
        if (chords[i].handle == handle + 1) {
            slot = &chords[i];
            break;
        }
        if (slot == NULL && chords[i].handle == 0) {
            slot = &chords[i];
        }
    }
    if (slot == NULL) {
        return;
    }
    if (slot->handle == 0) {
        slot->handle = handle + 1;  // 0: a free slot
    }
    const bgm_command command = bgm_chord_feed(&slot->chord, buttons);
    if (command != BGM_CMD_NONE) {
        bgm_player_command(player, command);
    }
}

static volatile uint32_t pad_reads = 0;  // the game's controller reads: it is alive while they go up

int scePadReadState_hook(int handle, void* data) {
    __atomic_add_fetch(&pad_reads, 1, __ATOMIC_RELAXED);
    const int ret = HOOK_CONTINUE(scePadReadState, int (*)(int, void*), handle, data);
    if (ret == 0 && data != NULL && player != NULL) {
        on_pad(handle, (uint32_t*)data);
    }
    return ret;
}

int scePadRead_hook(int handle, void* data, int count) {
    __atomic_add_fetch(&pad_reads, 1, __ATOMIC_RELAXED);
    const int ret = HOOK_CONTINUE(scePadRead, int (*)(int, void*, int), handle, data, count);
    if (ret > 0 && data != NULL && player != NULL) {
        for (int i = 0; i < ret && i < count; ++i) {
            on_pad(handle, (uint32_t*)((char*)data + (size_t)i * PAD_DATA_SIZE));
        }
    }
    return ret;
}

// ---- GoldHEN ----

static int is_game(const char* title) {
    static const char* prefixes[] = {"CUSA", "PLAS", "PCAS", "PCJS", "PLJS", "PCKS", "PLJM", "PLKS", "PCJM"};
    if (strncmp(title, EMBERLY_TITLE, strlen(EMBERLY_TITLE)) == 0) {
        return 0;
    }
    for (size_t i = 0; i < sizeof(prefixes) / sizeof(prefixes[0]); ++i) {
        if (strncmp(title, prefixes[i], 4) == 0) {
            return 1;
        }
    }
    return 0;
}
static volatile int unloading = 0;
static void* starter = NULL;

// Everything that loads system modules, starts the player or patches the game waits here, on a thread of its
// own, until the game is up: done inside plugin_load (while the game is still being loaded) it can hang the
// game's start.
static void start_main(void* arg) {
    (void)arg;
    for (int waited = 0; waited < START_DELAY_MS && !unloading; waited += 100) {
        sceKernelUsleep(100 * 1000);
        if (waited % 500 == 0) {
            hook_pad();
        }
    }
    if (unloading) {
        return;
    }
    bgm_log("starting");
    if (find_all() != 0) {
        bgm_log("a system function is missing: off");
        return;
    }
    bgm_player* started = bgm_player_start(&console, QUEUE_PATH, STATE_PATH, 0);
    if (started == NULL) {
        bgm_log("cannot start");
        return;
    }
    player = started;  // the controller hooks act from now on
    bgm_log("ready: hold L3 + R3");
    // for the log: is the game still running (reading its controller) while the music plays? For three minutes.
    // (and the controller hooks go in once the game has loaded its controller library)
    for (int second = 1; (second <= 180 || !hooked) && !unloading; ++second) {
        for (int step = 0; step < 10 && !unloading; ++step) {
            sceKernelUsleep(100 * 1000);
        }
        hook_pad();
        if (second % 15 == 0 && second <= 180) {
            bgm_log("%d s: the game read its controller %u times", second, (unsigned)pad_reads);
        }
    }
}

int32_t attr_public plugin_load(int32_t argc, const char* argv[]) {
    (void)argc;
    (void)argv;
    struct proc_info info;
    memset(&info, 0, sizeof(info));
    // games only (CUSA, PLAS, PCAS... and their Asian/Japanese twins): never Emberly or another app
    if (sys_sdk_proc_info(&info) != 0 || !is_game(info.titleid)) {
        return 0;
    }
    bgm_log("v1.08 in %s (%s)", info.titleid, info.name);
    // the controller: hooked now when the game already has libScePad, else as soon as it loads it (never loaded
    // by the plugin)
    if (hook_pad() == 0) {
        bgm_log("the game has no controller library yet: hooked once it loads it");
    }
    starter = c_thread_start(start_main, NULL, "EmberlyStart");
    return 0;
}

int32_t attr_public plugin_unload(int32_t argc, const char* argv[]) {
    (void)argc;
    (void)argv;
    unloading = 1;
    if (starter != NULL) {
        c_thread_join(starter);  // at most a tenth of a second while it waits, more while it starts
        starter = NULL;
    }
    if (hooked) {
        UNHOOK(scePadRead);
        UNHOOK(scePadReadState);
        hooked = 0;
    }
    bgm_player* p = player;
    player = NULL;
    // the game is closing: a second at most (a stalled server must not hold it up)
    bgm_player_detach(p, 1000);
    return 0;
}

int32_t attr_module_hidden module_start(int64_t argc, const void* args) {
    (void)argc;
    (void)args;
    return 0;
}

int32_t attr_module_hidden module_stop(int64_t argc, const void* args) {
    (void)argc;
    (void)args;
    return 0;
}
