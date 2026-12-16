// Longwave - platform layer: threads, clocks, console set-up (PS4) or the Linux test build.
#pragma once

#include "common.h"

#ifdef __PS4__
#include <orbis/libkernel.h>
#else
#include <pthread.h>
#endif

// A mutex. On the console it is the system's own (scePthreadMutex*, like Lumen uses); no condition variables anywhere,
// the worker threads poll with short sleeps instead.
struct Mutex {
#ifdef __PS4__
    OrbisPthreadMutex m;
#else
    pthread_mutex_t m;
#endif
    bool ok = false;
    void init()
    {
        if (ok) return;
#ifdef __PS4__
        scePthreadMutexInit(&m, nullptr, "lw");
#else
        pthread_mutex_init(&m, nullptr);
#endif
        ok = true;
    }
    void lock()
    {
        init();
#ifdef __PS4__
        scePthreadMutexLock(&m);
#else
        pthread_mutex_lock(&m);
#endif
    }
    void unlock()
    {
#ifdef __PS4__
        scePthreadMutexUnlock(&m);
#else
        pthread_mutex_unlock(&m);
#endif
    }
};
struct Guard {
    Mutex& m;
    explicit Guard(Mutex& x) : m(x) { m.lock(); }
    ~Guard() { m.unlock(); }
};

// Starts a detached thread. `boost` raises its priority (the audio thread).
bool thread_start(void* (*fn)(void*), void* arg, size_t stack_bytes, const char* name, bool boost = false);
void sleep_ms(int ms);
// Seconds since the program started, monotonic. (clock_gettime's monotonic clock is wrong on the console.)
double now_s();
// Wall clock: seconds since 1970 (UTC) and the console's offset from UTC in minutes (time zone + summer time).
int64_t wall_time();
int utc_offset_minutes();

// Loads the system modules the network needs (libSceNet, so that host names resolve), finds the user, creates the data folder.
bool platform_init(std::string& err);
int platform_user();
// Writable app folder. "/data/longwave" on the console.
std::string platform_data_dir();
// Read-only assets (fonts, CA certificates). "/app0/assets" on the console.
std::string platform_asset_dir();
// Pop-up notification in the corner of the screen.
void platform_notify(const std::string& msg);
// Hides the splash picture the system shows while the app starts.
void platform_hide_splash();
