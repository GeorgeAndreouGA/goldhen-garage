#include "platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <time.h>
#include <sys/time.h>

#ifdef __PS4__
#include <orbis/Sysmodule.h>
#include <orbis/UserService.h>
#include <orbis/SystemService.h>
#include <orbis/Net.h>
#include <orbis/NetCtl.h>
#include <orbis/CommonDialog.h>
extern "C" int sceRandomGetRandomNumber(void* buf, size_t size);
#else
#include <sys/random.h>
#endif

// mbedTLS entropy source (MBEDTLS_ENTROPY_HARDWARE_ALT): the console has no /dev/urandom we can rely on.
extern "C" int mbedtls_hardware_poll(void* data, unsigned char* output, size_t len, size_t* olen)
{
    (void)data;
#ifdef __PS4__
    size_t done = 0;
    while (done < len) {
        size_t chunk = len - done > 64 ? 64 : len - done;   // sceRandom accepts at most 64 bytes per call
        if (sceRandomGetRandomNumber(output + done, chunk) < 0) break;
        done += chunk;
    }
    *olen = done;
    return done == len ? 0 : -1;
#else
    ssize_t n = getrandom(output, len, 0);
    if (n < 0) return -1;
    *olen = (size_t)n;
    return 0;
#endif
}

#ifdef __PS4__

struct ThreadStart { void* (*fn)(void*); void* arg; };

bool thread_start(void* (*fn)(void*), void* arg, size_t stack_bytes, const char* name, bool boost)
{
    OrbisPthread th;
    OrbisPthreadAttr attr;
    scePthreadAttrInit(&attr);
    scePthreadAttrSetstacksize(&attr, stack_bytes);
    scePthreadAttrSetdetachstate(&attr, 1);   // PTHREAD_CREATE_DETACHED
    const bool made = scePthreadCreate(&th, &attr, (void*)fn, arg, name) == 0;
    scePthreadAttrDestroy(&attr);
    if (!made) return false;
    if (boost) scePthreadSetprio(th, 256 + 64);   // above normal: the sound must not stutter while the screen is drawn
    return true;
}

void sleep_ms(int ms) { sceKernelUsleep((unsigned)ms * 1000u); }

double now_s() { return (double)sceKernelReadTsc() / (double)sceKernelGetTscFrequency(); }

int64_t wall_time() { return (int64_t)time(nullptr); }

int utc_offset_minutes()
{
    int32_t zone = 0, summer = 0;
    if (sceSystemServiceParamGetInt(ORBIS_SYSTEM_SERVICE_PARAM_ID_TIME_ZONE, &zone) < 0) zone = 0;
    if (sceSystemServiceParamGetInt(ORBIS_SYSTEM_SERVICE_PARAM_ID_SUMMERTIME, &summer) < 0) summer = 0;
    return zone + (summer != 0 ? 60 : 0);
}

static int g_user = -1;

bool platform_init(std::string& err)
{
    sceSysmoduleLoadModule(ORBIS_SYSMODULE_RANDOM);
    sceSysmoduleLoadModule(ORBIS_SYSMODULE_IME_DIALOG);
    sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_COMMON_DIALOG);
    sceCommonDialogInitialize();
    // musl's resolver asks libSceNet for the DNS servers: without it the first host name lookup kills the app (Emberly, 2026-11).
    // libSceNetCtl tells us the DNS servers and the router (src/dns.cpp).
    if ((int32_t)sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_NET) < 0 || sceNetInit() < 0)
        logf("network: libSceNet did not load, host names will not resolve");
    if ((int32_t)sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_NETCTL) < 0 || sceNetCtlInit() < 0)
        logf("network: libSceNetCtl did not start, the DNS servers will not be read from the console's settings");
    sceUserServiceInitialize(nullptr);
    sceUserServiceGetInitialUser(&g_user);
    if (!local_mkdirs(platform_data_dir())) logf("cannot create %s", platform_data_dir().c_str());
    (void)err;
    return true;
}

int platform_user() { return g_user; }
std::string platform_data_dir() { return "/data/longwave"; }
std::string platform_asset_dir() { return "/app0/assets"; }

void platform_notify(const std::string& msg)
{
    OrbisNotificationRequest req;
    memset(&req, 0, sizeof(req));
    req.type = NotificationRequest;
    req.targetId = -1;
    snprintf(req.message, sizeof(req.message), "%s", msg.c_str());
    sceKernelSendNotificationRequest(0, &req, sizeof(req), 0);
}

void platform_hide_splash() { sceSystemServiceHideSplashScreen(); }

void platform_close_app()
{
    sceSystemServiceLoadExec("exit", nullptr);
    sceKernelSleep(5);   // the close arrives from outside; only if it never does is main() left to return
}

#else // ---------------------------------------------------------------- host test build

#include <pthread.h>

bool thread_start(void* (*fn)(void*), void* arg, size_t stack_bytes, const char* name, bool boost)
{
    (void)name; (void)boost;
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

int64_t wall_time()
{
    if (const char* f = getenv("LONGWAVE_FAKE_TIME")) return atoll(f);   // screenshots with a steady clock
    return (int64_t)time(nullptr);
}
int utc_offset_minutes() { return 0; }

static std::string host_root()
{
    const char* r = getenv("LONGWAVE_ROOT");
    return r ? r : "/tmp/longwave-root";
}

bool platform_init(std::string& err) { (void)err; local_mkdirs(platform_data_dir()); return true; }
int platform_user() { return 0x10000000; }
std::string platform_data_dir() { return host_root() + "/data/longwave"; }
std::string platform_asset_dir()
{
    const char* r = getenv("LONGWAVE_ASSETS");
    return r ? r : "assets";
}
void platform_notify(const std::string& msg) { printf("[notify] %s\n", msg.c_str()); }
void platform_hide_splash() {}
void platform_close_app() {}

#endif
