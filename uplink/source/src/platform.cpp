#include "platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <arpa/inet.h>

#ifdef __PS4__
#include <orbis/libkernel.h>
#include <orbis/Sysmodule.h>
#include <orbis/UserService.h>
#include <orbis/NetCtl.h>
#include <orbis/CommonDialog.h>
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
}
#else
#include <ifaddrs.h>
#include <net/if.h>
#include <sys/random.h>
#endif

// mbedTLS entropy source (MBEDTLS_ENTROPY_HARDWARE_ALT). libssh2 uses it for SFTP key exchange.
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

std::string platform_home_root() { return "/user/home"; }
std::vector<std::string> platform_appmeta_roots() { return {"/user/appmeta", "/system_data/priv/appmeta"}; }
std::string platform_data_dir() { return "/data/netsave"; }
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

// ---- save image mounting (same mechanism the system and Apollo Save Tool use)
// The sealed key in <DIR>.bin is decrypted by the secure kernel through /dev/sbl_srv, then
// libSceFsInternalForVsh mounts the PFS image with it.
struct FsMountOpt { bool read_only; const char* budget; };
struct FsUmountOpt { bool dummy; };
static int (*p_init_mount)(FsMountOpt*) = nullptr;
static int (*p_mount)(FsMountOpt*, const char*, const char*, uint8_t*) = nullptr;
static int (*p_init_umount)(FsUmountOpt*) = nullptr;
static int (*p_umount)(FsUmountOpt*, const char*, int, bool) = nullptr;

static bool load_fs_lib(std::string& err)
{
    if (p_mount) return true;
    int h = (int)sceKernelLoadStartModule("/system/priv/lib/libSceFsInternalForVsh.sprx", 0, NULL, 0, NULL, NULL);
    if (h < 0) { err = strf("cannot load libSceFsInternalForVsh (0x%08x)", h); return false; }
    sceKernelDlsym(h, "sceFsInitMountSaveDataOpt", (void**)&p_init_mount);
    sceKernelDlsym(h, "sceFsMountSaveData", (void**)&p_mount);
    sceKernelDlsym(h, "sceFsInitUmountSaveDataOpt", (void**)&p_init_umount);
    sceKernelDlsym(h, "sceFsUmountSaveData", (void**)&p_umount);
    if (!p_init_mount || !p_mount || !p_init_umount || !p_umount) { p_mount = nullptr; err = "save mount functions not found"; return false; }
    return true;
}

extern "C" int ioctl(int, unsigned long, ...);

bool platform_save_mount(const std::string& volume, const std::string& key, const std::string& mount_dir, std::string& err)
{
    if (!load_fs_lib(err)) return false;
    uint8_t buf[0x60 + 0x20];
    memset(buf, 0, sizeof(buf));
    int fd = open(key.c_str(), O_RDONLY);
    if (fd < 0) { err = "cannot open " + key; return false; }
    bool got = read(fd, buf, 0x60) == 0x60;
    close(fd);
    if (!got) { err = "sealed key too short: " + key; return false; }
    fd = open("/dev/sbl_srv", O_RDWR);
    if (fd < 0) { err = "cannot open /dev/sbl_srv"; return false; }
    int rc = ioctl(fd, 0xc0845302UL, buf);   // unseal: 0x60 bytes in, 0x20-byte key out after them
    close(fd);
    if (rc < 0) { err = "this console could not unseal the save key (it came from another console or user?)"; return false; }
    local_mkdirs(mount_dir);
    FsMountOpt opt;
    memset(&opt, 0, sizeof(opt));
    p_init_mount(&opt);
    opt.budget = "system";
    rc = p_mount(&opt, volume.c_str(), mount_dir.c_str(), buf + 0x60);
    memset(buf, 0, sizeof(buf));
    if (rc < 0) { err = strf("mount failed (0x%08x)", rc); rmdir(mount_dir.c_str()); return false; }
    return true;
}

void platform_save_umount(const std::string& mount_dir)
{
    if (!p_umount) return;
    FsUmountOpt opt;
    memset(&opt, 0, sizeof(opt));
    p_init_umount(&opt);
    int rc = p_umount(&opt, mount_dir.c_str(), 0, false);
    if (rc < 0) logf("save unmount of %s failed (0x%08x)", mount_dir.c_str(), rc);
    rmdir(mount_dir.c_str());
}

#else // ---------------------------------------------------------------- host test build

static std::string host_root()
{
    const char* r = getenv("NETSAVE_ROOT");
    return r ? r : "/tmp/netsave-root";
}

bool platform_init(std::string& err) { (void)err; return true; }
void platform_shutdown() {}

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
    if (const char* f = getenv("NETSAVE_FAKE_NET")) { // e.g. "127.0.0.1/255.255.255.0"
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

std::string platform_home_root() { return host_root() + "/user/home"; }
std::vector<std::string> platform_appmeta_roots() { return {host_root() + "/user/appmeta"}; }
std::string platform_data_dir() { return host_root() + "/data/netsave"; }
std::string platform_system_data_root() { return host_root() + "/system_data"; }
bool platform_save_mount(const std::string&, const std::string&, const std::string&, std::string& err)
{
    err = "save images can only be mounted on a PS4";
    return false;
}
void platform_save_umount(const std::string&) {}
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

