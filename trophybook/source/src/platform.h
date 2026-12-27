// Trophy Book - platform layer (PS4 console or host test build)
#pragma once

#include "common.h"
#include <functional>

struct NetInfo {
    bool ok = false;
    uint32_t ip = 0;     // host byte order
    uint32_t mask = 0;
    std::string ip_str, mask_str;
};

// Escapes the app sandbox (GoldHEN kexec) and loads the system modules we use. Returns false and sets err on failure.
bool platform_init(std::string& err);
void platform_shutdown();      // on the console this asks the system to close the app and does not come back

// Maps a console path ("/user/home/10000000/trophy/db/trophy_local.db") to where it really is: the same on a PS4,
// under TROPHYBOOK_ROOT in host tests.
std::string platform_path(const std::string& ps4_path);
// Writable app data folder. "/data/trophybook" on PS4.
std::string platform_data_dir();
// Mounted USB drives that can be written to ("/mnt/usb0" ...). Empty when none.
std::vector<std::string> platform_usb_roots();

// Pop-up notification in the PS4 corner (stdout on host).
void platform_notify(const std::string& msg);

// User that owns the controller (-1 if unknown).
int platform_initial_user();
// The console account's name for a local user id ("" when the system does not say).
std::string platform_user_name(int user_id);
// Seconds to add to UTC to get the console's local time (its time zone setting, summer time included).
int platform_utc_offset();
// UTC now, in seconds since 1970. On host builds TROPHYBOOK_NOW (a number) overrides it so screenshots are reproducible.
int64_t platform_now();
// X (cross) is the confirm button on this console? (false = circle, the Japanese layout)
bool platform_cross_confirms();

bool platform_net_info(NetInfo& out);
// System on-screen keyboard. `pump` is called every frame while it is open so the screen keeps being drawn.
bool platform_text_input(const std::string& title, std::string& value, const std::function<void()>& pump);
