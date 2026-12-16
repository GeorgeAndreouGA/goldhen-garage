// Tally - platform layer (PS4 console or host test build)
#pragma once

#include "common.h"

// Escapes the app sandbox (GoldHEN kexec) and loads the system modules we use. Returns false and sets err on failure.
bool platform_init(std::string& err);
void platform_shutdown();

// Maps a console path ("/system_data/priv/mms/app.db") to where it really is: the same on a PS4, under TALLY_ROOT in host tests.
std::string platform_path(const std::string& ps4_path);
// Writable app data folder. "/data/tally" on PS4.
std::string platform_data_dir();
// Folders that hold <TITLEID>/icon0.png for installed titles.
std::vector<std::string> platform_appmeta_roots();
// Mounted USB drives that can be written to ("/mnt/usb0" ...). Empty when none.
std::vector<std::string> platform_usb_roots();

// Pop-up notification in the PS4 corner (stdout on host).
void platform_notify(const std::string& msg);

// User that owns the controller.
int platform_initial_user();
// Seconds to add to UTC to get the console's local time (its time zone setting, summer time included).
int platform_utc_offset();
// UTC now, in seconds since 1970. On host builds TALLY_NOW (a number) overrides it so screenshots are reproducible.
int64_t platform_now();
// X (cross) is the confirm button on this console? (false = circle, the Japanese layout)
bool platform_cross_confirms();
