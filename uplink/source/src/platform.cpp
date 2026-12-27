#include "platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <arpa/inet.h>

#ifdef __PS4__
#include <sys/statfs.h>
#include <orbis/libkernel.h>
#include <orbis/Sysmodule.h>
#include <orbis/UserService.h>
#include <orbis/NetCtl.h>
#include <orbis/CommonDialog.h>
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
int sceRandomGetRandomNumber(void* buf, size_t size);
int sceNetCtlInit(void);
int sceNetInit(void);
}
#else
#include <ifaddrs.h>
#include <net/if.h>
#include <sys/random.h>
#include <sys/statvfs.h>
#endif

// mbedTLS entropy source (MBEDTLS_ENTROPY_HARDWARE_ALT): the console has no /dev/urandom we can rely on.
extern "C" int mbedtls_hardware_poll(void* data, unsigned char* output, size_t len, size_t* olen)
{
    (void)data;
#ifdef __PS4__
    size_t done = 0;
    while (done < len) {
        size_t chunk = len - done > 64 ? 64 : len - done; // sceRandom accepts at most 64 bytes per call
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

static int g_initial_user = -1;
static int g_net_load_rc = 0, g_net_init_rc = 0;

std::string platform_net_status() { return strf("libSceNet load 0x%x, sceNetInit 0x%x", (unsigned)g_net_load_rc, (unsigned)g_net_init_rc); }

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
    if (!local_is_dir("/user/home")) {
        err = "Jailbreak ran, but /user/home is not visible.";
        return false;
    }

    // 2. System modules
    sceSysmoduleLoadModule(ORBIS_SYSMODULE_RANDOM);
    sceSysmoduleLoadModule(ORBIS_SYSMODULE_IME_DIALOG);
    sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_NETCTL);
    g_net_load_rc = (int)sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_NET);
    sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_COMMON_DIALOG);
    sceCommonDialogInitialize();
    sceNetCtlInit();
    g_net_init_rc = sceNetInit();   // before any lookup or socket use; harmless if the console already did it

    OrbisUserServiceInitializeParams p;
    p.priority = ORBIS_KERNEL_PRIO_FIFO_LOWEST;
    sceUserServiceInitialize(&p);
    sceUserServiceGetInitialUser(&g_initial_user);
    return true;
}

void platform_shutdown() {}

int platform_exit(int code)
{
    sceSystemServiceLoadExec("exit", nullptr);
    for (int i = 0; i < 50; i++) usleep(100000);   // the system takes a moment to close us
    return code;
}

bool platform_net_info(NetInfo& out)
{
    out = NetInfo();   // a failed read must not leave the last answer ("online") standing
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

std::string platform_path(const std::string& p) { return p; }
std::string platform_display_path(const std::string& p) { return p; }
std::string platform_home_root() { return "/user/home"; }
std::vector<std::string> platform_appmeta_roots() { return {"/user/appmeta", "/system_data/priv/appmeta"}; }
std::string platform_data_dir() { return "/data/uplink"; }

// OpenOrbis' statvfs() is a stub: it reports success and never fills in the caller's struct. statfs() is real. It returns
// the number of the descriptor it opened and closed again, so only a negative value means failure.
bool platform_free_space(const std::string& path, uint64_t& out)
{
    struct statfs s;
    memset(&s, 0, sizeof(s));
    if (statfs(path.c_str(), &s) < 0 || s.f_bsize == 0 || s.f_blocks == 0 || s.f_bavail <= 0) return false;
    out = (uint64_t)s.f_bavail * s.f_bsize;
    return true;
}
std::string platform_system_data_root() { return "/system_data"; }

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

static std::string user_name(int id)
{
    char name[32] = {0};
    if (sceUserServiceGetUserName(id, name, 17) == 0 && name[0]) return name;
    return "";
}

#else // ---------------------------------------------------------------- host test build

static std::string host_root()
{
    const char* r = getenv("UPLINK_ROOT");
    return r ? r : "/tmp/uplink-root";
}

bool platform_init(std::string& err) { (void)err; return true; }
void platform_shutdown() {}
int platform_exit(int code) { return code; }
std::string platform_net_status() { return "host build"; }

bool platform_net_info(NetInfo& out)
{
    out = NetInfo();
    struct ifaddrs* ifa = nullptr;
    if (getifaddrs(&ifa) != 0) return false;
    for (struct ifaddrs* i = ifa; i; i = i->ifa_next) {
        if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET || (i->ifa_flags & IFF_LOOPBACK)) continue;
        out.ip = ntohl(((struct sockaddr_in*)i->ifa_addr)->sin_addr.s_addr);
        out.mask = ntohl(((struct sockaddr_in*)i->ifa_netmask)->sin_addr.s_addr);
        break;
    }
    freeifaddrs(ifa);
    if (const char* f = getenv("UPLINK_FAKE_NET")) { // e.g. "127.0.0.1/255.255.255.0"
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

std::string platform_path(const std::string& p) { return host_root() + p; }
std::string platform_display_path(const std::string& p)   // what the console would call it: the test root is cut off
{
    const std::string r = host_root();
    return !r.empty() && p.compare(0, r.size(), r) == 0 ? p.substr(r.size()) : p;
}
std::string platform_home_root() { return host_root() + "/user/home"; }
std::vector<std::string> platform_appmeta_roots() { return {host_root() + "/user/appmeta"}; }
std::string platform_data_dir() { return host_root() + "/data/uplink"; }
bool platform_free_space(const std::string& path, uint64_t& out)
{
    struct statvfs s;
    if (statvfs(path.c_str(), &s) != 0 || s.f_frsize == 0) return false;
    out = (uint64_t)s.f_bavail * s.f_frsize;
    return true;
}
std::string platform_system_data_root() { return host_root() + "/system_data"; }
void platform_notify(const std::string& msg) { printf("[notify] %s\n", msg.c_str()); }
int platform_initial_user() { return 0x10000000; }
static std::string user_name(int) { return ""; }

#endif

std::vector<PsUser> platform_users()
{
    std::vector<PsUser> users;
    std::vector<LocalEntry> ents;
    local_list(platform_home_root(), ents);
    for (auto& e : ents) {
        if (!e.dir || e.name.size() != 8) continue;
        char* end = nullptr;
        unsigned long id = strtoul(e.name.c_str(), &end, 16);
        if (!end || *end) continue;
        PsUser u;
        u.id = (int)id;
        u.hex = e.name;
        u.name = user_name(u.id);
        if (u.name.empty()) u.name = "User " + e.name;
        users.push_back(u);
    }
    return users;
}

