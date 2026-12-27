#include "platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/time.h>

#ifdef __PS4__
#include <orbis/libkernel.h>
#include <orbis/Sysmodule.h>
#include <orbis/UserService.h>
#include <orbis/SystemService.h>
extern "C" {
// From third_party/libjbc/jailbreak.h (that header brings its own libc typedefs, so it is not included here).
struct jbc_cred {
    uint32_t uid, ruid, svuid, rgid, svgid;
    uintptr_t prison, cdir, rdir, jdir;
    uint64_t sceProcType, sonyCred, sceProcCap;
};
int jbc_get_cred(struct jbc_cred*);
int jbc_jailbreak_cred(struct jbc_cred*);
int jbc_set_cred(const struct jbc_cred*);
}

static int g_initial_user = -1;

bool platform_init(std::string& err)
{
    // Sandbox escape. Needs a HEN that provides kexec (syscall 11): GoldHEN, Mira, etc.
    // The user first: the controller is opened for this user, and the "cannot start" screen needs it too.
    OrbisUserServiceInitializeParams p;
    p.priority = ORBIS_KERNEL_PRIO_FIFO_LOWEST;
    sceUserServiceInitialize(&p);
    sceUserServiceGetInitialUser(&g_initial_user);
    struct jbc_cred cred;
    memset(&cred, 0, sizeof(cred));
    if (jbc_get_cred(&cred) != 0) {
        err = "Could not read process credentials. Is GoldHEN (or another HEN) loaded?";
        return false;
    }
    jbc_jailbreak_cred(&cred);
    if (jbc_set_cred(&cred) != 0) {
        err = "Sandbox escape failed. Enable GoldHEN and start the app again.";
        return false;
    }
    if (!local_is_dir("/system_data") && !local_is_dir("/user/home")) {
        err = "Jailbreak ran, but the console's folders are not visible.";
        return false;
    }
    return true;
}

void platform_shutdown()
{
    // Returning from main() ends in an exit call the console refuses to apps (it shows a crash instead of the home screen),
    // so the system is asked to close us. Should that fail, return after all.
    sceSystemServiceLoadExec("exit", NULL);
    for (int i = 0; i < 100; i++) sceKernelUsleep(100000);
}

std::string platform_path(const std::string& p) { return p; }
std::string platform_data_dir() { return "/data/loupe"; }
std::vector<std::string> platform_appmeta_roots() { return {"/user/appmeta", "/system_data/priv/appmeta", "/user/appmeta/external", "/system_data/priv/appmeta/external"}; }

std::vector<std::string> platform_usb_roots(bool need_write)
{
    std::vector<std::string> r;
    for (int i = 0; i < 8; i++) {
        std::string p = strf("/mnt/usb%d", i);
        if (!local_is_dir(p)) continue;
        if (need_write) {
            std::string probe = p + "/.loupe-probe";
            FILE* f = fopen(probe.c_str(), "wb");
            if (!f) continue;
            fclose(f);
            unlink(probe.c_str());
        }
        r.push_back(p);
    }
    return r;
}

void platform_notify(const std::string& msg)
{
    OrbisNotificationRequest req;
    memset(&req, 0, sizeof(req));
    req.type = NotificationRequest;
    req.targetId = -1;
    snprintf(req.message, sizeof(req.message), "%s", msg.c_str());
    sceKernelSendNotificationRequest(0, &req, sizeof(req), 0);
}

int platform_initial_user() { return g_initial_user; }

int platform_utc_offset()
{
    int tz = 0, dst = 0;
    if (sceSystemServiceParamGetInt(ORBIS_SYSTEM_SERVICE_PARAM_ID_TIME_ZONE, &tz) != 0) tz = 0;
    if (sceSystemServiceParamGetInt(ORBIS_SYSTEM_SERVICE_PARAM_ID_SUMMERTIME, &dst) != 0) dst = 0;
    if (tz < -24 * 60 || tz > 24 * 60) tz = 0;
    return (tz + (dst ? 60 : 0)) * 60;
}

int64_t platform_now() { return (int64_t)time(nullptr); }

bool platform_cross_confirms()
{
    int v = 1;
    if (sceSystemServiceParamGetInt(ORBIS_SYSTEM_SERVICE_PARAM_ID_ENTER_BUTTON_ASSIGN, &v) != 0) return true;
    return v == ORBIS_SYSTEM_PARAM_ENTER_BUTTON_ASSIGN_CROSS;
}

uint32_t platform_firmware()
{
    OrbisKernelSwVersion v;
    memset(&v, 0, sizeof(v));
    uint32_t size = (uint32_t)sizeof(v);
    memcpy(&v, &size, 4);   // the call wants the structure's size in its first four bytes
    if (sceKernelGetSystemSwVersion(&v) != 0) return 0;
    return v.i_version & 0xffff0000u;
}

bool thread_start(void* (*fn)(void*), void* arg, size_t stack_bytes, const char* name)
{
    OrbisPthread th;
    OrbisPthreadAttr attr;
    scePthreadAttrInit(&attr);
    scePthreadAttrSetstacksize(&attr, stack_bytes);
    scePthreadAttrSetdetachstate(&attr, 1);   // PTHREAD_CREATE_DETACHED
    bool ok = scePthreadCreate(&th, &attr, (void*)fn, arg, name) == 0;
    scePthreadAttrDestroy(&attr);   // a proof starts a thread for every part it reads: without this each one is left behind
    return ok;
}

void sleep_ms(int ms) { sceKernelUsleep((unsigned)ms * 1000u); }
double now_s() { return (double)sceKernelReadTsc() / (double)sceKernelGetTscFrequency(); }

#else // ---------------------------------------------------------------- host test build

#include <pthread.h>

static std::string host_root()
{
    const char* r = getenv("LOUPE_ROOT");
    return r ? r : "/tmp/loupe-root";
}

bool platform_init(std::string& err) { (void)err; return true; }
void platform_shutdown() {}
std::string platform_path(const std::string& p) { return host_root() + p; }
std::string platform_data_dir() { return host_root() + "/data/loupe"; }
std::vector<std::string> platform_appmeta_roots() { return {host_root() + "/user/appmeta", host_root() + "/user/appmeta/external", host_root() + "/system_data/priv/appmeta/external"}; }
std::vector<std::string> platform_usb_roots(bool need_write)
{
    (void)need_write;
    std::vector<std::string> r;
    if (local_is_dir(host_root() + "/mnt/usb0")) r.push_back(host_root() + "/mnt/usb0");
    return r;
}
void platform_notify(const std::string& msg) { printf("[notify] %s\n", msg.c_str()); }
int platform_initial_user() { return 0x10000000; }
int platform_utc_offset()
{
    if (const char* z = getenv("LOUPE_TZ")) return atoi(z) * 60;
    return 0;
}
int64_t platform_now()
{
    if (const char* n = getenv("LOUPE_NOW")) return (int64_t)strtoll(n, nullptr, 10);
    return (int64_t)time(nullptr);
}
bool platform_cross_confirms() { return !getenv("LOUPE_CIRCLE"); }
uint32_t platform_firmware()
{
    if (const char* f = getenv("LOUPE_FW")) return (uint32_t)strtoul(f, nullptr, 0);
    return 0x09000000u;
}

bool thread_start(void* (*fn)(void*), void* arg, size_t stack_bytes, const char* name)
{
    (void)name;
    pthread_t th;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, stack_bytes);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    bool ok = pthread_create(&th, &attr, fn, arg) == 0;
    pthread_attr_destroy(&attr);
    return ok;
}
void sleep_ms(int ms) { usleep((useconds_t)ms * 1000u); }
double now_s()
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    static double t0 = ts.tv_sec + ts.tv_nsec / 1e9;
    return ts.tv_sec + ts.tv_nsec / 1e9 - t0;
}
#endif

// Extended storage is a drive the console formats for itself; games installed there live under /mnt/ext0 (some setups /mnt/ext1).
std::vector<std::string> platform_storage_roots(const char* what)
{
    std::vector<std::string> r;
    for (const char* base : {"/user/", "/mnt/ext0/user/", "/mnt/ext1/user/"}) r.push_back(platform_path(std::string(base) + what));
    return r;
}
