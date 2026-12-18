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
#include <orbis/Net.h>
extern "C" int sceRandomGetRandomNumber(void* buf, size_t size);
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

// mbedTLS entropy source (MBEDTLS_ENTROPY_HARDWARE_ALT): the console has no /dev/urandom we can rely on.
extern "C" int mbedtls_hardware_poll(void* data, unsigned char* output, size_t len, size_t* olen)
{
    (void)data;
    size_t done = 0;
    while (done < len) {
        size_t chunk = len - done > 64 ? 64 : len - done;   // sceRandom accepts at most 64 bytes per call
        if (sceRandomGetRandomNumber(output + done, chunk) < 0) break;
        done += chunk;
    }
    *olen = done;
    return done == len ? 0 : -1;
}

static int g_initial_user = -1;

bool platform_init(std::string& err)
{
    // Sandbox escape. Needs a HEN that provides kexec (syscall 11): GoldHEN, Mira, etc.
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
    sceSysmoduleLoadModule(ORBIS_SYSMODULE_RANDOM);
    // musl's resolver asks libSceNet for the DNS servers: without it the first host name lookup kills the app.
    if ((int32_t)sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_NET) < 0 || sceNetInit() < 0)
        logf("network: libSceNet did not load, host names will not resolve");
    OrbisUserServiceInitializeParams p;
    p.priority = ORBIS_KERNEL_PRIO_FIFO_LOWEST;
    sceUserServiceInitialize(&p);
    sceUserServiceGetInitialUser(&g_initial_user);
    return true;
}

void platform_shutdown() {}

std::string platform_path(const std::string& p) { return p; }
std::string platform_data_dir() { return "/data/loupe"; }
std::vector<std::string> platform_appmeta_roots() { return {"/user/appmeta", "/system_data/priv/appmeta"}; }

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
    return scePthreadCreate(&th, &attr, (void*)fn, arg, name) == 0;
}

void sleep_ms(int ms) { sceKernelUsleep((unsigned)ms * 1000u); }
double now_s() { return (double)sceKernelReadTsc() / (double)sceKernelGetTscFrequency(); }

#else // ---------------------------------------------------------------- host test build

#include <pthread.h>
#include <sys/random.h>

extern "C" int mbedtls_hardware_poll(void* data, unsigned char* output, size_t len, size_t* olen)
{
    (void)data;
    ssize_t n = getrandom(output, len, 0);
    if (n < 0) return -1;
    *olen = (size_t)n;
    return 0;
}

static std::string host_root()
{
    const char* r = getenv("LOUPE_ROOT");
    return r ? r : "/tmp/loupe-root";
}

bool platform_init(std::string& err) { (void)err; return true; }
void platform_shutdown() {}
std::string platform_path(const std::string& p) { return host_root() + p; }
std::string platform_data_dir() { return host_root() + "/data/loupe"; }
std::vector<std::string> platform_appmeta_roots() { return {host_root() + "/user/appmeta"}; }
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
bool platform_cross_confirms() { return true; }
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
    return pthread_create(&th, &attr, fn, arg) == 0;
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
