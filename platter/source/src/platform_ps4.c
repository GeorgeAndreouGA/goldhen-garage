// PS4 platform layer (OpenOrbis toolchain, GoldHEN).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <signal.h>
#include <pthread.h>
#include <sys/stat.h>

#include <orbis/libkernel.h>
#include <orbis/VideoOut.h>
#include <orbis/Pad.h>
#include <orbis/UserService.h>
#include <orbis/SystemService.h>

#include "platform.h"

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

/* ---------------- GoldHEN SDK jailbreak ---------------- */
// GoldHEN exposes its SDK on syscall 500 (see GoldHEN_Plugins_SDK).
// Command 0 = version, 2 = jailbreak (root, leave the sandbox, full caps).

struct jailbreak_backup {
    uint32_t cr_uid, cr_ruid, cr_rgid, cr_groups;
    uint64_t cr_paid;
    uint64_t cr_caps[2];
    void *cr_prison;
    void *fd_cdir, *fd_jdir, *fd_rdir;
};

static long sys500(long cmd, void *data) {
    long ret;
    unsigned char cf;
    __asm__ volatile("syscall; setc %1" : "=a"(ret), "=r"(cf) : "a"(500L), "D"(cmd), "S"(data) : "rcx", "r11", "rdx", "memory", "cc");
    return cf ? -ret : ret;
}

static int g_jb;
static char g_jb_note[128] = "not attempted";
static struct jailbreak_backup g_jb_backup;

void plat_jailbreak(void) {
    if (g_jb) return;
    // A missing syscall must not kill us. FreeBSD numbers SIGSYS as 12; the
    // toolchain headers use Linux numbering (31), so the number is spelled out.
    signal(12, SIG_IGN);
    long ver = sys500(0, NULL);
    if (ver < 0) {
        snprintf(g_jb_note, sizeof g_jb_note, "GoldHEN SDK not found (error %ld). Running in limited mode.", -ver);
        return;
    }
    long rc = sys500(2, &g_jb_backup);
    if (rc < 0) {
        snprintf(g_jb_note, sizeof g_jb_note, "GoldHEN SDK %lx refused the jailbreak (error %ld).", ver, -rc);
        return;
    }
    g_jb = 1;
    snprintf(g_jb_note, sizeof g_jb_note, "GoldHEN SDK %lx: full access", ver);
    plat_log("%s", g_jb_note);
}

int plat_jailbroken(void) { return g_jb; }
const char *plat_jailbreak_note(void) { return g_jb_note; }

/* ---------------- video ---------------- */

static int g_video = -1;
static OrbisKernelEqueue g_flipq;
static void *g_fb[2];
static int g_fb_idx;
static int64_t g_frame;

static int video_init(void) {
    g_video = sceVideoOutOpen(ORBIS_VIDEO_USER_MAIN, ORBIS_VIDEO_OUT_BUS_MAIN, 0, 0);
    if (g_video < 0) { plat_log("sceVideoOutOpen failed %x", g_video); return -1; }
    if (sceKernelCreateEqueue(&g_flipq, "plt flip") < 0) return -1;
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
    sceVideoOutSetFlipRate(g_video, 1);   // 30 fps is plenty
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
    wait_flip(g_frame);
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
    memset(t, 0, sizeof *t);
    if (sceRtcGetCurrentClockLocalTime(&dt) == 0) {
        t->year = dt.year; t->month = dt.month; t->day = dt.day;
        t->hour = dt.hour; t->minute = dt.minute; t->second = dt.second;
    }
}

double plat_now(void) { return sceKernelGetProcessTime() / 1e6; }
void plat_sleep_ms(int ms) { sceKernelUsleep((unsigned)ms * 1000); }
void plat_keep_awake(void) { sceSystemServicePowerTick(); }
int plat_should_quit(void) { return 0; }   // the PS button closes the app

/* ---------------- init ---------------- */

const char *plat_data_dir(void) { return "/data/platter"; }
const char *plat_app_dir(void) { return "/app0"; }

int plat_init(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    mkdir("/data", 0777);
    mkdir("/data/platter", 0777);
    g_logf = fopen("/data/platter/log.txt", "w");
    plat_log("Platter starting");

    sceUserServiceInitialize(NULL);
    if (video_init() != 0) return -1;
    if (scePadInit() == 0) {
        int user = ORBIS_USER_SERVICE_USER_ID_SYSTEM;
        sceUserServiceGetInitialUser(&user);
        g_pad = scePadOpen(user, 0, 0, NULL);
        if (g_pad < 0) plat_log("scePadOpen %x", g_pad);
    }
    sceSystemServiceHideSplashScreen();
    return 0;
}
