// Loupe - platform layer (PS4 console or host test build)
#pragma once

#include "common.h"

// Escapes the app sandbox (GoldHEN kexec) and looks up the console user. Loupe never opens a network connection. Returns false and sets err on failure.
bool platform_init(std::string& err);
void platform_shutdown();

// Maps a console path ("/user/app") to where it really is: the same on a PS4, under LOUPE_ROOT in host tests.
std::string platform_path(const std::string& ps4_path);
// Writable app data folder. "/data/loupe" on PS4.
std::string platform_data_dir();
// Folders that hold <TITLEID>/icon0.png and param.sfo for installed titles.
std::vector<std::string> platform_appmeta_roots();
// Where installed files of one sort ("app", "patch", "addcont") live: the internal drive first, then extended storage.
std::vector<std::string> platform_storage_roots(const char* what);
// Plugged-in USB drives ("/mnt/usb0" ...). With need_write only the ones that can be written to.
std::vector<std::string> platform_usb_roots(bool need_write);

// Pop-up notification in the PS4 corner (stdout on host).
void platform_notify(const std::string& msg);

int platform_initial_user();
// Seconds to add to UTC to get the console's local time.
int platform_utc_offset();
// UTC now, in seconds since 1970. On host builds LOUPE_NOW overrides it so screenshots are reproducible.
int64_t platform_now();
bool platform_cross_confirms();
// The console's system software version in the console's own number (0x09000000 = 9.00), 0 when unknown. Host: LOUPE_FW.
uint32_t platform_firmware();

// Threads. The function must return void*; the thread is detached.
bool thread_start(void* (*fn)(void*), void* arg, size_t stack_bytes, const char* name);
void sleep_ms(int ms);
// Seconds on a clock that only goes forward.
double now_s();
