// Uplink - platform layer (PS4 console or host test build)
#pragma once

#include "common.h"

struct NetInfo {
    bool ok = false;
    uint32_t ip = 0;     // host byte order
    uint32_t mask = 0;   // host byte order
    std::string ip_str, mask_str;
};

struct PsUser {
    int id = 0;               // user id, e.g. 0x1eb71bbd
    std::string hex;          // "1eb71bbd" (folder name under /user/home)
    std::string name;         // PSN online id / local user name
};

// Escapes the app sandbox (GoldHEN kexec), loads system modules. Returns false and sets err on failure.
bool platform_init(std::string& err);
void platform_shutdown();

bool platform_net_info(NetInfo& out);
// One line for the log: did the console's network libraries load and initialise.
std::string platform_net_status();

// All users that have a home folder on this console.
std::vector<PsUser> platform_users();

// Maps a console path ("/user/av_contents/photo") to where it really is: the same on a PS4, under UPLINK_ROOT in host tests.
std::string platform_path(const std::string& ps4_path);
// The way a path from platform_path() should be shown to the user: the console's own name for it (identical on a PS4, the
// stand-in root cut off in host tests).
std::string platform_display_path(const std::string& real_path);
// Root of the per-user folders. "/user/home" on PS4.
std::string platform_home_root();
// Folders that contain <TITLEID>/param.sfo for installed games.
std::vector<std::string> platform_appmeta_roots();
// "/system_data" on PS4 (holds the save database).
std::string platform_system_data_root();
// Writable app data folder. "/data/uplink" on PS4.
std::string platform_data_dir();

// Free bytes on the drive that holds path (a folder that exists). False when the system cannot say.
bool platform_free_space(const std::string& path, uint64_t& out);

// Closes the app. Use instead of returning from main(): the console's kernel refuses a plain exit from an app and shows a
// crash message, so the system is asked to close it. On the host it just returns code.
int platform_exit(int code);

// Pop-up notification in the PS4 corner (stdout on host).
void platform_notify(const std::string& msg);

// User that owns the controller.
int platform_initial_user();
