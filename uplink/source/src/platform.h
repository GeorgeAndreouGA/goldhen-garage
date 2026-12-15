// PS4 NetSave - platform layer (PS4 console or host test build)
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

// All users that have a home folder on this console.
std::vector<PsUser> platform_users();

// Root of the per-user folders. "/user/home" on PS4.
std::string platform_home_root();
// Folders that contain <TITLEID>/param.sfo for installed games.
std::vector<std::string> platform_appmeta_roots();
// "/system_data" on PS4 (holds the save database).
std::string platform_system_data_root();
// Writable app data folder. "/data/netsave" on PS4.
std::string platform_data_dir();

// Mount an encrypted save image (sdimg_* + its sealed key .bin) read/write at mount_dir, the way the system
// does, so its sce_sys/param.sfo and icon can be read. PS4 only (needs the sandbox escape); false on host.
bool platform_save_mount(const std::string& volume, const std::string& key, const std::string& mount_dir, std::string& err);
void platform_save_umount(const std::string& mount_dir);

// Pop-up notification in the PS4 corner (stdout on host).
void platform_notify(const std::string& msg);

// User that owns the controller.
int platform_initial_user();
