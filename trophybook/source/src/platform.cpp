#include "platform.h"
#include "ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <arpa/inet.h>

#ifdef __PS4__
#include <orbis/libkernel.h>
#include <orbis/Sysmodule.h>
#include <orbis/UserService.h>
#include <orbis/SystemService.h>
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
int sceNetCtlInit(void);
}

static int g_initial_user = -1;
static struct jbc_cred g_own_cred;     // as the app was started: put back before leaving
static bool g_escaped = false;

bool platform_init(std::string& err)
{
    // Sandbox escape. Needs a HEN that provides kexec (syscall 11): GoldHEN, Mira, etc.
    struct jbc_cred cred;
    memset(&cred, 0, sizeof(cred));
    if (jbc_get_cred(&cred) != 0) {
        err = "Could not read process credentials. Is GoldHEN (or another HEN) loaded?";
        return false;
    }
    g_own_cred = cred;
    jbc_jailbreak_cred(&cred);
    g_escaped = true;
    if (jbc_set_cred(&cred) != 0) {
        err = "Sandbox escape failed. Enable GoldHEN and start the app again.";
        return false;
    }
    if (!local_is_dir("/user/home") && !local_is_dir("/system_data")) {
        err = "Jailbreak ran, but the console's folders are not visible.";
        return false;
    }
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

void platform_shutdown()
{
    // An app that returns from main ends in an _exit the console refuses (it shows as a crash): ask the system to close it.
    if (g_escaped) jbc_set_cred(&g_own_cred);
    int rc = sceSystemServiceLoadExec("exit", NULL);
    if (rc == 0) sleep(10);          // the system closes the app meanwhile
    else logf("sceSystemServiceLoadExec failed: 0x%08x", rc);
}

std::string platform_path(const std::string& p) { return p; }
std::string platform_data_dir() { return "/data/trophybook"; }

std::vector<std::string> platform_usb_roots()
{
    std::vector<std::string> r;
    for (int i = 0; i < 8; i++) {
        std::string p = strf("/mnt/usb%d", i);
        if (local_is_dir(p)) {
            std::string probe = p + "/.trophybook-probe";
            FILE* f = fopen(probe.c_str(), "wb");
            if (f) { fclose(f); unlink(probe.c_str()); r.push_back(p); }
        }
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

std::string platform_user_name(int user_id)
{
    char name[64];
    memset(name, 0, sizeof(name));
    if (sceUserServiceGetUserName(user_id, name, sizeof(name)) != 0) return "";
    return name;
}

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
    p.type = ORBIS_TYPE_DEFAULT;      // every alphabet the keyboard has, not only Latin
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
    ui_flush_input();          // what was typed on the keyboard is not meant for the page underneath
    if (ok) value = trim(from_utf16(buf));
    return ok;
}

#else // ---------------------------------------------------------------- host test build

#include <ifaddrs.h>
#include <net/if.h>

static std::string host_root()
{
    const char* r = getenv("TROPHYBOOK_ROOT");
    return r ? r : "/tmp/trophybook-root";
}

bool platform_init(std::string& err) { (void)err; return true; }
void platform_shutdown() {}
std::string platform_path(const std::string& p) { return host_root() + p; }
std::string platform_data_dir() { return host_root() + "/data/trophybook"; }
std::vector<std::string> platform_usb_roots()
{
    std::vector<std::string> r;
    if (local_is_dir(host_root() + "/mnt/usb0")) r.push_back(host_root() + "/mnt/usb0");
    return r;
}
void platform_notify(const std::string& msg) { printf("[notify] %s\n", msg.c_str()); }
int platform_initial_user() { return 0x10000000; }
std::string platform_user_name(int user_id)
{
    if (user_id == 0x10000000) return "Georgia";
    if (user_id == 0x10000001) return "Alex";
    return "";
}
int platform_utc_offset()
{
    if (const char* z = getenv("TROPHYBOOK_TZ")) return atoi(z) * 60;
    return 0;
}
int64_t platform_now()
{
    if (const char* n = getenv("TROPHYBOOK_NOW")) return (int64_t)strtoll(n, nullptr, 10);
    return (int64_t)time(nullptr);
}
bool platform_cross_confirms() { return true; }

bool platform_net_info(NetInfo& out)
{
    struct ifaddrs* ifa = nullptr;
    if (getifaddrs(&ifa) == 0) {
        for (struct ifaddrs* i = ifa; i; i = i->ifa_next) {
            if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET || (i->ifa_flags & IFF_LOOPBACK)) continue;
            out.ip = ntohl(((struct sockaddr_in*)i->ifa_addr)->sin_addr.s_addr);
            out.mask = ntohl(((struct sockaddr_in*)i->ifa_netmask)->sin_addr.s_addr);
            break;
        }
        freeifaddrs(ifa);
    }
    if (const char* f = getenv("TROPHYBOOK_FAKE_NET")) {   // e.g. "192.168.1.24/255.255.255.0"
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

bool platform_text_input(const std::string& title, std::string& value, const std::function<void()>& pump)
{
    (void)title; (void)pump;
    const char* t = getenv("TROPHYBOOK_FAKE_TEXT");
    if (!t) return false;
    value = t;
    return true;
}
#endif
