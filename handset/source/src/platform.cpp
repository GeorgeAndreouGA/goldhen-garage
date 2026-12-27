#include "platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <time.h>
#include <arpa/inet.h>

#ifdef __PS4__
#include <sys/statfs.h>
#include <orbis/libkernel.h>
#include <orbis/Sysmodule.h>
#include <orbis/UserService.h>
#include <orbis/NetCtl.h>
#include <orbis/CommonDialog.h>
#include <orbis/ImeDialog.h>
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
int sceRandomGetRandomNumber(void* buf, size_t size);
int sceNetCtlInit(void);
int sceSystemServiceParamGetInt(int paramId, int* value);
int sceSystemServiceLoadExec(const char* path, const char** argv);

// libSceSystemService. The OpenOrbis header only declares it as void(). Two layouts are in use in PS4 homebrew: this
// 24-byte one (idc/ps4-experiments-405 hostapp_launch) and a 32-byte one with its flags at offset 24 (LightningMods).
// The struct is handed over inside 32 zeroed bytes, so that whichever the system reads, no flag is left to chance.
struct LaunchAppParam {
    unsigned int size;
    int userId;
    int appAttr;
    int enableCrashReport;
    unsigned long checkFlag;
};
int sceSystemServiceLaunchApp(const char* titleId, const char** argv, LaunchAppParam* param);

// libSceBgft / libSceAppInstUtil: the installer behind Debug Settings > Package Installer. Prototypes and struct
// layouts follow LightningMods/PS4-Store (installpkg.h), which installs local PKGs the same way.
struct BgftInitParams { void* heap; size_t heapSize; };
struct BgftDownloadParam {
    int userId;
    int entitlementType;
    const char* id;
    const char* contentUrl;
    const char* contentExUrl;
    const char* contentName;
    const char* iconPath;
    const char* skuId;
    int option;
    const char* playgoScenarioId;
    const char* releaseDate;
    const char* packageType;
    const char* packageSubType;
    unsigned long packageSize;
};
struct BgftDownloadParamEx { BgftDownloadParam param; unsigned int slot; };
int sceBgftServiceInit(BgftInitParams* params);
int sceBgftServiceIntDownloadRegisterTaskByStorageEx(BgftDownloadParamEx* params, int* taskId);
int sceBgftServiceDownloadStartTask(int taskId);
int sceAppInstUtilInitialize(void);
}
#else
#include <sys/statvfs.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <sys/random.h>
#endif

#ifdef __PS4__

static int g_initial_user = -1;

bool platform_init(std::string& err)
{
    // 1. Sandbox escape. Needs a HEN that provides kexec (syscall 11): GoldHEN, Mira, etc.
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
    if (!local_is_dir("/user")) {
        err = "Jailbreak ran, but /user is not visible.";
        return false;
    }

    // 2. System modules
    sceSysmoduleLoadModule(ORBIS_SYSMODULE_RANDOM);
    sceSysmoduleLoadModule(ORBIS_SYSMODULE_IME_DIALOG);
    sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_NETCTL);
    sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_NET);
    sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_COMMON_DIALOG);
    sceCommonDialogInitialize();
    sceNetCtlInit();

    OrbisUserServiceInitializeParams p;
    p.priority = ORBIS_KERNEL_PRIO_FIFO_LOWEST;
    sceUserServiceInitialize(&p);
    sceUserServiceGetInitialUser(&g_initial_user);
    return true;
}

void platform_shutdown() {}
void platform_exit() { sceSystemServiceLoadExec("exit", nullptr); }   // the kernel refuses an app's own _exit

bool platform_net_info(NetInfo& out)
{
    OrbisNetCtlInfo info;
    memset(&info, 0, sizeof(info));
    if (sceNetCtlGetInfo(ORBIS_NET_CTL_INFO_IP_ADDRESS, &info) < 0) return false;
    out.ip_str = info.ip_address;
    memset(&info, 0, sizeof(info));
    if (sceNetCtlGetInfo(ORBIS_NET_CTL_INFO_NETMASK, &info) < 0) return false;
    out.mask_str = info.netmask;
    struct in_addr a, m;
    if (inet_pton(AF_INET, out.ip_str.c_str(), &a) != 1) return false;
    if (inet_pton(AF_INET, out.mask_str.c_str(), &m) != 1) return false;
    out.ip = ntohl(a.s_addr);
    out.mask = ntohl(m.s_addr);
    out.ok = out.ip != 0;
    return out.ok;
}

// The CPU's tick counter. clock_gettime(CLOCK_MONOTONIC) is not usable: the headers say 1, and on this kernel clock 1 is
// the processor time the app has used, which stands almost still while the app waits.
double platform_monotonic() { return (double)sceKernelReadTsc() / (double)sceKernelGetTscFrequency(); }

int platform_utc_offset_minutes()
{
    int zone = 0, summer = 0;
    if (sceSystemServiceParamGetInt(4 /* time zone, minutes */, &zone) != 0 || zone < -24 * 60 || zone > 24 * 60) return 0;
    if (sceSystemServiceParamGetInt(5 /* summer time */, &summer) != 0) summer = 0;
    return zone + (summer ? 60 : 0);
}

std::string platform_path(const std::string& p) { return p; }
std::vector<std::string> platform_appmeta_roots()
{
    // the "external" ones hold the details of games installed on a USB extended storage drive
    return {"/user/appmeta", "/system_data/priv/appmeta", "/user/appmeta/external", "/system_data/priv/appmeta/external"};
}
std::string platform_data_dir() { return "/data/handset"; }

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

bool platform_random(uint8_t* out, size_t n)
{
    size_t done = 0;
    while (done < n) {
        size_t chunk = n - done > 64 ? 64 : n - done;   // sceRandom accepts at most 64 bytes per call
        if (sceRandomGetRandomNumber(out + done, chunk) < 0) return false;
        done += chunk;
    }
    return true;
}

std::string platform_fw_version()
{
    OrbisKernelSwVersion v;
    memset(&v, 0, sizeof(v));
    uint32_t sz = sizeof(v);
    memcpy(v.padding, &sz, 4);   // the first field is the structure size
    if (sceKernelGetSystemSwVersion(&v) != 0 || v.i_version == 0) return "";
    // BCD: 0x09000001 is firmware 9.00
    return strf("%x.%02x", (v.i_version >> 24) & 0xFF, (v.i_version >> 16) & 0xFF);
}

bool platform_launch_app(const std::string& title_id, std::string& err)
{
    const char* argv[] = {nullptr};
    union { LaunchAppParam p; unsigned char room[32]; } u;
    memset(&u, 0, sizeof(u));
    u.p.size = sizeof(u.p);
    u.p.userId = g_initial_user >= 0 ? g_initial_user : -1;   // -1 = the foreground user
    int ret = sceSystemServiceLaunchApp(title_id.c_str(), argv, &u.p);
    if (ret < 0) {
        // 0x80940010 / 11: another game or app is open and has to be closed or suspended first. That app is Handset.
        if ((unsigned)ret == 0x80940010u || (unsigned)ret == 0x80940011u)
            err = "The PS4 will not start it while Handset is open. Press the PS button and start it from the home screen.";
        else
            err = strf("the system refused (0x%08X)", (unsigned)ret);
        logf("launch %s -> 0x%08x", title_id.c_str(), (unsigned)ret);
        return false;
    }
    logf("launch %s -> app id %d", title_id.c_str(), ret);
    return true;
}

// BGFT runs in its own system process with a different filesystem root: our "/data" is "/user/data" to it.
static std::string system_path(const std::string& p)
{
    if (p.compare(0, 6, "/data/") == 0) return "/user" + p;
    return p;
}

bool platform_install_pkg(const std::string& pkg_path, const std::string& name, std::string& err)
{
    // The content id sits at offset 0x40 of the PKG header (magic 7F 'C' 'N' 'T').
    unsigned char hdr[0x64];
    FILE* f = fopen(pkg_path.c_str(), "rb");
    if (!f) { err = "can't open the file"; return false; }
    size_t n = fread(hdr, 1, sizeof(hdr), f);
    fclose(f);
    if (n < sizeof(hdr) || hdr[0] != 0x7F || hdr[1] != 'C' || hdr[2] != 'N' || hdr[3] != 'T') {
        err = "this is not a PS4 package";
        return false;
    }
    static bool ready = false;
    static void* heap = nullptr;
    if (!ready) {
        if (sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_APP_INST_UTIL) != 0 ||
            sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_BGFT) != 0) {
            err = "the system installer can't be loaded";
            return false;
        }
        sceAppInstUtilInitialize();   // "already initialised" on a repeat call is fine
        heap = calloc(1, 1 << 20);
        if (!heap) { err = "out of memory"; return false; }
        BgftInitParams ip;
        ip.heap = heap;
        ip.heapSize = 1 << 20;
        sceBgftServiceInit(&ip);
        ready = true;
    }
    std::string sys = system_path(pkg_path);
    BgftDownloadParamEx p;
    memset(&p, 0, sizeof(p));
    p.slot = 0;
    p.param.entitlementType = 5;
    p.param.id = "";
    p.param.contentUrl = sys.c_str();
    p.param.contentName = name.c_str();
    p.param.option = 0x2;   // INVISIBLE: no separate download popup, the install shows in the normal notification
    p.param.playgoScenarioId = "0";
    int task = -1;
    int ret = sceBgftServiceIntDownloadRegisterTaskByStorageEx(&p, &task);
    if ((unsigned)ret == 0x80990088u || (unsigned)ret == 0x80990015u) { err = "it is already installed"; return false; }
    if (ret != 0) { err = strf("the installer refused it (0x%08X)", (unsigned)ret); return false; }
    ret = sceBgftServiceDownloadStartTask(task);
    if (ret != 0) { err = strf("the install didn't start (0x%08X)", (unsigned)ret); return false; }
    logf("install task %d started for %s", task, sys.c_str());
    return true;
}

static std::vector<uint16_t> to_utf16(const std::string& s)
{
    std::vector<uint16_t> o;
    for (size_t i = 0; i < s.size();) {
        unsigned char c = (unsigned char)s[i++];
        uint32_t cp = c;
        if (c >= 0x80) {
            int extra = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
            cp = c & (0x3F >> extra);
            for (int k = 0; k < extra && i < s.size(); k++) cp = (cp << 6) | ((unsigned char)s[i++] & 0x3F);
        }
        if (cp >= 0x10000) { cp -= 0x10000; o.push_back((uint16_t)(0xD800 + (cp >> 10))); o.push_back((uint16_t)(0xDC00 + (cp & 0x3FF))); }
        else o.push_back((uint16_t)cp);
    }
    o.push_back(0);
    return o;
}

static std::string from_utf16(const uint16_t* s)
{
    std::string o;
    for (; *s; s++) {
        uint32_t cp = *s;
        if (cp >= 0xD800 && cp < 0xDC00 && s[1] >= 0xDC00 && s[1] < 0xE000) { cp = 0x10000 + ((cp - 0xD800) << 10) + (s[1] - 0xDC00); s++; }
        if (cp < 0x80) o += (char)cp;
        else if (cp < 0x800) { o += (char)(0xC0 | (cp >> 6)); o += (char)(0x80 | (cp & 0x3F)); }
        else if (cp < 0x10000) { o += (char)(0xE0 | (cp >> 12)); o += (char)(0x80 | ((cp >> 6) & 0x3F)); o += (char)(0x80 | (cp & 0x3F)); }
        else { o += (char)(0xF0 | (cp >> 18)); o += (char)(0x80 | ((cp >> 12) & 0x3F)); o += (char)(0x80 | ((cp >> 6) & 0x3F)); o += (char)(0x80 | (cp & 0x3F)); }
    }
    return o;
}

bool platform_text_input(const std::string& title, std::string& value, const std::function<void()>& pump)
{
    const int MAXLEN = 255;
    // The PS4 IME works in UTF-16; wchar_t in this toolchain is 32-bit, so use uint16_t buffers.
    static uint16_t buf[MAXLEN + 1];
    std::vector<uint16_t> init = to_utf16(value);
    memset(buf, 0, sizeof(buf));
    for (size_t i = 0; i < init.size() && i < (size_t)MAXLEN; i++) buf[i] = init[i];
    std::vector<uint16_t> t16 = to_utf16(title);

    OrbisImeDialogSetting p;
    memset(&p, 0, sizeof(p));
    p.userId = (uint32_t)platform_initial_user();
    p.type = ORBIS_TYPE_BASIC_LATIN;
    p.maxTextLength = MAXLEN;
    p.inputTextBuffer = (wchar_t*)buf;
    p.title = (const wchar_t*)t16.data();
    p.posx = 1920 / 2;
    p.posy = 1080 / 2;
    p.horizontalAlignment = ORBIS_H_CENTER;
    p.verticalAlignment = ORBIS_V_CENTER;
    p.enterLabel = ORBIS_BUTTON_LABEL_DEFAULT;
    p.option = 0x02 | 0x20;   // no auto-capitalisation, don't learn the text
    int rc = sceImeDialogInit(&p, NULL);
    if (rc < 0) {
        logf("sceImeDialogInit failed: 0x%08x", rc);
        return false;
    }
    bool ok = false;
    for (;;) {
        OrbisDialogStatus st = sceImeDialogGetStatus();
        if (st == ORBIS_DIALOG_STATUS_STOPPED) {
            OrbisDialogResult res;
            memset(&res, 0, sizeof(res));
            sceImeDialogGetResult(&res);
            ok = res.endstatus == ORBIS_DIALOG_OK;
            break;
        }
        if (st == ORBIS_DIALOG_STATUS_NONE) break;
        pump();   // keep presenting so the system keyboard is drawn over our screen
    }
    sceImeDialogTerm();
    if (ok) value = trim(from_utf16(buf));
    return ok;
}

#else // ---------------------------------------------------------------- host test build

static std::string host_root()
{
    const char* r = getenv("HANDSET_ROOT");
    return r ? r : "/tmp/handset-root";
}

bool platform_init(std::string& err) { (void)err; return true; }
void platform_shutdown() {}
void platform_exit() {}

bool platform_net_info(NetInfo& out)
{
    struct ifaddrs* ifa = nullptr;
    if (getifaddrs(&ifa) != 0) return false;
    for (struct ifaddrs* i = ifa; i; i = i->ifa_next) {
        if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET || (i->ifa_flags & IFF_LOOPBACK)) continue;
        out.ip = ntohl(((struct sockaddr_in*)i->ifa_addr)->sin_addr.s_addr);
        out.mask = ntohl(((struct sockaddr_in*)i->ifa_netmask)->sin_addr.s_addr);
        break;
    }
    freeifaddrs(ifa);
    if (const char* f = getenv("HANDSET_FAKE_NET")) { // e.g. "192.168.1.24/255.255.255.0"
        char ip[32], mask[32];
        if (sscanf(f, "%31[^/]/%31s", ip, mask) == 2) {
            struct in_addr a, m;
            inet_pton(AF_INET, ip, &a); inet_pton(AF_INET, mask, &m);
            out.ip = ntohl(a.s_addr); out.mask = ntohl(m.s_addr);
        }
    }
    struct in_addr a; a.s_addr = htonl(out.ip);
    out.ip_str = inet_ntoa(a);
    a.s_addr = htonl(out.mask);
    out.mask_str = inet_ntoa(a);
    out.ok = out.ip != 0;
    return out.ok;
}

double platform_monotonic()
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

int platform_utc_offset_minutes() { return 0; }

std::string platform_path(const std::string& p) { return host_root() + p; }
std::vector<std::string> platform_appmeta_roots() { return {host_root() + "/user/appmeta", host_root() + "/user/appmeta/external"}; }
std::string platform_data_dir() { return host_root() + "/data/handset"; }
void platform_notify(const std::string& msg) { printf("[notify] %s\n", msg.c_str()); }
int platform_initial_user() { return 0x10000000; }

bool platform_random(uint8_t* out, size_t n)
{
    ssize_t r = getrandom(out, n, 0);
    return r == (ssize_t)n;
}

std::string platform_fw_version() { return "host"; }

bool platform_launch_app(const std::string& title_id, std::string& err)
{
    logf("(host) would launch %s", title_id.c_str());
    if (title_id == "CUSA99999") { err = "the system refused (0x80020002)"; return false; }
    return true;
}

bool platform_install_pkg(const std::string& pkg_path, const std::string& name, std::string& err)
{
    unsigned char hdr[4] = {0};
    FILE* f = fopen(pkg_path.c_str(), "rb");
    if (!f) { err = "can't open the file"; return false; }
    size_t n = fread(hdr, 1, 4, f);
    fclose(f);
    if (n < 4 || hdr[0] != 0x7F || hdr[1] != 'C' || hdr[2] != 'N' || hdr[3] != 'T') { err = "this is not a PS4 package"; return false; }
    logf("(host) would install %s (%s)", pkg_path.c_str(), name.c_str());
    return true;
}

bool platform_text_input(const std::string& title, std::string& value, const std::function<void()>& pump)
{
    (void)title; (void)pump;
    const char* t = getenv("HANDSET_FAKE_TEXT");
    if (!t) return false;
    value = t;
    return true;
}

#endif

bool platform_disk_space(const std::string& path, uint64_t& free_b, uint64_t& total_b)
{
#ifdef __PS4__
    // Not statvfs(): OpenOrbis' one returns success and never fills the answer. Its statfs() does fill it, but returns the
    // descriptor it opened (and closed) whether or not the question worked, so only an empty answer tells.
    struct statfs info;
    memset(&info, 0, sizeof(info));
    if (statfs(path.c_str(), &info) < 0 || info.f_bsize == 0 || info.f_blocks == 0) return false;
    free_b = info.f_bavail > 0 ? (uint64_t)info.f_bavail * info.f_bsize : 0;
    total_b = info.f_blocks * info.f_bsize;
    return true;
#else
    struct statvfs sv;
    if (statvfs(path.c_str(), &sv) != 0) return false;
    free_b = (uint64_t)sv.f_bavail * sv.f_frsize;
    total_b = (uint64_t)sv.f_blocks * sv.f_frsize;
    return true;
#endif
}
