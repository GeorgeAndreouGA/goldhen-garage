// Handset - platform layer (PS4 console or host test build)
#pragma once

#include "common.h"
#include <functional>

struct NetInfo {
    bool ok = false;
    uint32_t ip = 0;     // host byte order
    uint32_t mask = 0;
    std::string ip_str, mask_str;
};

// Escapes the app sandbox (GoldHEN kexec), loads system modules. Returns false and sets err on failure.
bool platform_init(std::string& err);
void platform_shutdown();

bool platform_net_info(NetInfo& out);

// Maps a console path ("/data/pkg") to where it really is: the same on a PS4, under HANDSET_ROOT in host tests.
std::string platform_path(const std::string& ps4_path);
// Folders that contain <TITLEID>/param.sfo (and icon0.png) for installed titles.
std::vector<std::string> platform_appmeta_roots();
// Writable app data folder. "/data/handset" on PS4.
std::string platform_data_dir();

// Ends the app the way the console expects. A PS4 app that returns from main() can end in a crash message.
void platform_exit();

// Seconds on a clock that only runs forward, waiting included. For timeouts and ages, not the time of day.
double platform_monotonic();
// The console's own time zone (summer time included), so the TV shows local time before any phone has signed in.
int platform_utc_offset_minutes();

// Pop-up notification in the PS4 corner (stdout on host).
void platform_notify(const std::string& msg);

// User that owns the controller (-1 if unknown).
int platform_initial_user();
bool platform_random(uint8_t* out, size_t n);
std::string platform_fw_version();   // "9.00", or "host"
// Free and total bytes of the volume that holds `path`.
bool platform_disk_space(const std::string& path, uint64_t& free_b, uint64_t& total_b);

// Starts an installed title. The system closes this app when the game opens. Returns false and sets err on failure.
bool platform_launch_app(const std::string& title_id, std::string& err);
// Registers a .pkg that already sits on the console with the system installer (the one behind Debug Settings >
// Package Installer). The install runs in the background and shows its own progress notification.
bool platform_install_pkg(const std::string& pkg_path, const std::string& name, std::string& err);
// System on-screen keyboard. `pump` is called every frame while it is open so the screen keeps being drawn.
bool platform_text_input(const std::string& title, std::string& value, const std::function<void()>& pump);
