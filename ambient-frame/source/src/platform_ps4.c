// PS4 platform layer (OpenOrbis toolchain, runs under GoldHEN / any HEN).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <stdbool.h>
#include <time.h>
#include <unistd.h>
#include <pthread.h>
#include <sys/stat.h>

#include <orbis/libkernel.h>
#include <orbis/VideoOut.h>
#include <orbis/AudioOut.h>
#include <orbis/Pad.h>
#include <orbis/UserService.h>
#include <orbis/Sysmodule.h>
#include <orbis/SystemService.h>
#include <orbis/Net.h>
#include <orbis/Ssl.h>
#include <orbis/Http.h>


#include "platform.h"
#include "config.h"
#include "util.h"

/* ---------------- logging ---------------- */

static FILE *g_logf;
static pthread_mutex_t g_log_mx = PTHREAD_MUTEX_INITIALIZER;

void plat_log(const char *fmt, ...) {
    char buf[1024];
    va_list ap; va_start(ap, fmt);
    vsnprintf(buf, sizeof buf - 2, fmt, ap);
    va_end(ap);
    strcat(buf, "\n");
    sceKernelDebugOutText(0, buf);
    pthread_mutex_lock(&g_log_mx);
    if (g_logf) { fputs(buf, g_logf); fflush(g_logf); }
    pthread_mutex_unlock(&g_log_mx);
}

/* ---------------- video ---------------- */

static int g_video = -1;
static OrbisKernelEqueue g_flipq;
static void *g_fb[2];
static int g_fb_idx;
static int64_t g_frame;

static int video_init(void) {
    g_video = sceVideoOutOpen(ORBIS_VIDEO_USER_MAIN, ORBIS_VIDEO_OUT_BUS_MAIN, 0, 0);
    if (g_video < 0) { plat_log("sceVideoOutOpen failed %x", g_video); return -1; }
    if (sceKernelCreateEqueue(&g_flipq, "pf flip") < 0) return -1;
    sceVideoOutAddFlipEvent(g_flipq, g_video, 0);

    size_t fbsize = (size_t)SCREEN_W * SCREEN_H * 4;
    size_t align = 0x200000;
    size_t total = (fbsize * 2 + align - 1) / align * align;
    off_t off = 0;
    void *mem = NULL;
    int rc = sceKernelAllocateDirectMemory(0, sceKernelGetDirectMemorySize(), total, align, 3, &off);
    if (rc < 0) { plat_log("AllocateDirectMemory failed %x", rc); return -1; }
    rc = sceKernelMapDirectMemory(&mem, total, 0x33, 0, off, align);
    if (rc < 0) { plat_log("MapDirectMemory failed %x", rc); return -1; }
    g_fb[0] = mem;
    g_fb[1] = (char *)mem + fbsize;
    memset(mem, 0, fbsize * 2);

    OrbisVideoOutBufferAttribute attr;
    sceVideoOutSetBufferAttribute(&attr, 0x80000000 /* A8R8G8B8 sRGB */, 1 /* linear */, 0, SCREEN_W, SCREEN_H, SCREEN_W);
    rc = sceVideoOutRegisterBuffers(g_video, 0, g_fb, 2, &attr);
    if (rc != 0) { plat_log("RegisterBuffers failed %x", rc); return -1; }
    sceVideoOutSetFlipRate(g_video, 0);
    return 0;
}

static void wait_flip(int64_t arg) {
    for (int guard = 0; guard < 10; guard++) {
        OrbisVideoOutFlipStatus st;
        sceVideoOutGetFlipStatus(g_video, &st);
        if (st.flipArg >= arg) return;
        OrbisKernelEvent ev; int n;
        OrbisKernelUseconds timeout = 100000;
        sceKernelWaitEqueue(g_flipq, &ev, 1, &n, &timeout);
    }
}

void plat_present(const uint32_t *canvas) {
    if (g_video < 0) return;
    wait_flip(g_frame);                          // previous flip done: back buffer is free
    memcpy(g_fb[g_fb_idx], canvas, (size_t)SCREEN_W * SCREEN_H * 4);
    g_frame++;
    sceVideoOutSubmitFlip(g_video, g_fb_idx, ORBIS_VIDEO_OUT_FLIP_VSYNC, g_frame);
    g_fb_idx ^= 1;
}

/* ---------------- input ---------------- */

static int g_pad = -1;

uint32_t plat_buttons(void) {
    if (g_pad < 0) return 0;
    OrbisPadData d;
    memset(&d, 0, sizeof d);
    if (scePadReadState(g_pad, &d) != 0 || !d.connected) return 0;
    static const struct { uint32_t pad, ours; } map[] = {
        { ORBIS_PAD_BUTTON_UP, BTN_UP }, { ORBIS_PAD_BUTTON_DOWN, BTN_DOWN },
        { ORBIS_PAD_BUTTON_LEFT, BTN_LEFT }, { ORBIS_PAD_BUTTON_RIGHT, BTN_RIGHT },
        { ORBIS_PAD_BUTTON_CROSS, BTN_CROSS }, { ORBIS_PAD_BUTTON_CIRCLE, BTN_CIRCLE },
        { ORBIS_PAD_BUTTON_SQUARE, BTN_SQUARE }, { ORBIS_PAD_BUTTON_TRIANGLE, BTN_TRIANGLE },
        { ORBIS_PAD_BUTTON_L1, BTN_L1 }, { ORBIS_PAD_BUTTON_R1, BTN_R1 },
        { ORBIS_PAD_BUTTON_L2, BTN_L2 }, { ORBIS_PAD_BUTTON_R2, BTN_R2 },
        { ORBIS_PAD_BUTTON_OPTIONS, BTN_OPTIONS }, { ORBIS_PAD_BUTTON_TOUCH_PAD, BTN_TOUCHPAD },
    };
    uint32_t b = 0;
    for (size_t i = 0; i < sizeof map / sizeof map[0]; i++) if (d.buttons & map[i].pad) b |= map[i].ours;
    // left stick works as a d-pad too
    if (d.leftStick.x < 40) b |= BTN_LEFT;
    if (d.leftStick.x > 215) b |= BTN_RIGHT;
    if (d.leftStick.y < 40) b |= BTN_UP;
    if (d.leftStick.y > 215) b |= BTN_DOWN;
    return b;
}

/* ---------------- time ---------------- */

typedef struct { uint16_t year, month, day, hour, minute, second; uint32_t microsecond; } RtcDateTime;
int sceRtcGetCurrentClockLocalTime(RtcDateTime *t);

void plat_localtime(LocalTime *t) {
    RtcDateTime dt;
    memset(&dt, 0, sizeof dt);
    if (sceRtcGetCurrentClockLocalTime(&dt) == 0 && dt.year >= 2000 && g_cfg.utc_offset_min == 9999) {
        t->year = dt.year; t->month = dt.month; t->day = dt.day;
        t->hour = dt.hour; t->minute = dt.minute; t->second = dt.second;
    } else {
        // fall back to UTC + configured offset
        time_t now = time(NULL) + (g_cfg.utc_offset_min == 9999 ? 0 : g_cfg.utc_offset_min * 60);
        long days = (long)(now / 86400);
        long rem = (long)(now % 86400);
        civil_from_days(days, &t->year, &t->month, &t->day);
        t->hour = (int)(rem / 3600); t->minute = (int)(rem / 60 % 60); t->second = (int)(rem % 60);
    }
    long z = days_from_civil(t->year, t->month, t->day);
    t->wday = (int)(((z % 7) + 11) % 7);   // 1970-01-01 was a Thursday
}

double plat_now(void) {
    return sceKernelGetProcessTime() / 1e6;
}

void plat_sleep_ms(int ms) { sceKernelUsleep((unsigned)ms * 1000); }
void plat_keep_awake(void) { sceSystemServicePowerTick(); }
int plat_should_quit(void) { return 0; }   // the PS button closes the app

/* ---------------- audio ---------------- */

static int g_audio = -1;

int plat_audio_open(void) {
    int rc = sceAudioOutInit();
    if (rc != 0 && rc != (int)0x8026000E /* already initialised */) plat_log("sceAudioOutInit %x", rc);
    g_audio = sceAudioOutOpen(ORBIS_USER_SERVICE_USER_ID_SYSTEM, ORBIS_AUDIO_OUT_PORT_TYPE_MAIN, 0,
                              AUDIO_BLOCK, AUDIO_RATE, ORBIS_AUDIO_OUT_PARAM_FORMAT_S16_STEREO);
    if (g_audio <= 0) { plat_log("sceAudioOutOpen failed %x", g_audio); return -1; }
    return 0;
}

void plat_audio_write(const int16_t *s) {
    if (g_audio > 0) sceAudioOutOutput(g_audio, s);
}

/* ---------------- HTTP ---------------- */

static int g_http_ctx = -1, g_http_tpl = -1;
static pthread_mutex_t g_http_mx = PTHREAD_MUTEX_INITIALIZER;

static int ssl_accept_all(int ctx, unsigned int err, void *const certs[], int n, void *arg) {
    (void)ctx; (void)err; (void)certs; (void)n; (void)arg;
    return 0;
}

static int http_init(void) {
    sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_NET);
    sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_NETCTL);
    sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_SSL);
    sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_HTTP);
    sceNetInit();
    int pool = sceNetPoolCreate("pf_net", 256 * 1024, 0);
    if (pool < 0) { plat_log("sceNetPoolCreate %x", pool); return -1; }
    int ssl = sceSslInit(1024 * 1024);
    if (ssl < 0) { plat_log("sceSslInit %x", ssl); return -1; }
    g_http_ctx = sceHttpInit(pool, ssl, 1024 * 1024);
    if (g_http_ctx < 0) { plat_log("sceHttpInit %x", g_http_ctx); return -1; }
    return 0;
}

static int http_template(void) {
    pthread_mutex_lock(&g_http_mx);
    if (g_http_tpl < 0 && g_http_ctx >= 0) {
        g_http_tpl = sceHttpCreateTemplate(g_http_ctx, "AmbientFrame/1.0 (PS4)", ORBIS_HTTP_VERSION_1_1, 1);
        if (g_http_tpl >= 0) {
            sceHttpSetConnectTimeOut(g_http_tpl, 15 * 1000000);
            sceHttpSetResolveTimeOut(g_http_tpl, 10 * 1000000);
            sceHttpSetSendTimeOut(g_http_tpl, 20 * 1000000);
            sceHttpSetRecvTimeOut(g_http_tpl, 30 * 1000000);
            sceHttpSetAutoRedirect(g_http_tpl, 1);
            if (!g_cfg.verify_tls) {
                // Older firmwares ship old root certificates; photos aren't secret, so accept any cert.
                sceHttpsDisableOption(g_http_tpl, 0x01 /* SERVER_VERIFY */);
                sceHttpsSetSslCallback(g_http_tpl, ssl_accept_all, NULL);
            }
        } else plat_log("sceHttpCreateTemplate %x", g_http_tpl);
    }
    int t = g_http_tpl;
    pthread_mutex_unlock(&g_http_mx);
    return t;
}

int plat_http_get(const char *url, const char *const *headers, uint8_t **out, size_t *out_len, size_t max_bytes) {
    *out = NULL; *out_len = 0;
    int tpl = http_template();
    if (tpl < 0) return -1;
    int conn = sceHttpCreateConnectionWithURL(tpl, url, true);
    if (conn < 0) { plat_log("http conn %x %s", conn, url); return -2; }
    int req = sceHttpCreateRequestWithURL(conn, ORBIS_METHOD_GET, url, 0);
    if (req < 0) { sceHttpDeleteConnection(conn); plat_log("http req %x", req); return -3; }
    for (int i = 0; headers && headers[i]; i++) {
        char name[128];
        const char *colon = strchr(headers[i], ':');
        if (!colon || colon - headers[i] >= (int)sizeof name) continue;
        memcpy(name, headers[i], colon - headers[i]);
        name[colon - headers[i]] = 0;
        const char *val = colon + 1;
        while (*val == ' ') val++;
        sceHttpAddRequestHeader(req, name, val, 0 /* overwrite */);
    }
    int rc = sceHttpSendRequest(req, NULL, 0);
    int status = -4;
    if (rc < 0) { plat_log("http send %x %s", rc, url); goto done; }
    if (sceHttpGetStatusCode(req, &status) < 0) { status = -5; goto done; }
    {
        int lt = 0; size_t clen = 0;
        size_t cap = 256 * 1024;
        if (sceHttpGetResponseContentLength(req, &lt, &clen) == 0 && lt == 0 && clen > 0) {
            if (clen > max_bytes) { status = -6; goto done; }
            cap = clen + 1;
        }
        uint8_t *buf = (uint8_t *)malloc(cap);
        size_t len = 0;
        for (;;) {
            if (len + 65536 + 1 > cap) {
                cap *= 2;
                if (cap > max_bytes + 65536 + 1) cap = max_bytes + 65536 + 1;
                uint8_t *nb = (uint8_t *)realloc(buf, cap);
                if (!nb) { free(buf); status = -7; goto done; }
                buf = nb;
            }
            size_t room = cap - len - 1;
            if (room > 65536) room = 65536;
            int n = sceHttpReadData(req, buf + len, (unsigned)room);
            if (n < 0) { plat_log("http read %x", n); free(buf); status = -8; goto done; }
            if (n == 0) break;
            len += n;
            if (len > max_bytes) { free(buf); status = -6; goto done; }
        }
        buf[len] = 0;
        *out = buf; *out_len = len;
    }
done:
    sceHttpDeleteRequest(req);
    sceHttpDeleteConnection(conn);
    return status;
}

/* ---------------- init ---------------- */

const char *plat_data_dir(void) { return "/data/photoframe"; }
const char *plat_app_dir(void) { return "/app0"; }

int plat_init(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    make_dirs("/data/photoframe");
    g_logf = fopen("/data/photoframe/log.txt", "w");
    plat_log("Ambient Frame starting");

    sceUserServiceInitialize(NULL);
    if (video_init() != 0) return -1;

    if (scePadInit() == 0) {
        int user = ORBIS_USER_SERVICE_USER_ID_SYSTEM;
        sceUserServiceGetInitialUser(&user);
        g_pad = scePadOpen(user, 0, 0, NULL);
        if (g_pad < 0) plat_log("scePadOpen %x", g_pad);
    }
    if (http_init() != 0) plat_log("network init failed; running offline");
    sceSystemServiceHideSplashScreen();
    return 0;
}
