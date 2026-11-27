// Platform layer: everything that differs between the PS4 build and the
// headless desktop test build.
#pragma once
#include <stdint.h>
#include <stddef.h>

#define SCREEN_W 1920
#define SCREEN_H 1080

enum {
    BTN_UP = 1 << 0, BTN_DOWN = 1 << 1, BTN_LEFT = 1 << 2, BTN_RIGHT = 1 << 3,
    BTN_CROSS = 1 << 4, BTN_CIRCLE = 1 << 5, BTN_SQUARE = 1 << 6, BTN_TRIANGLE = 1 << 7,
    BTN_L1 = 1 << 8, BTN_R1 = 1 << 9, BTN_L2 = 1 << 10, BTN_R2 = 1 << 11,
    BTN_OPTIONS = 1 << 12, BTN_TOUCHPAD = 1 << 13,
};

typedef struct { int year, month, day, hour, minute, second; } LocalTime;

int      plat_init(void);
void     plat_present(const uint32_t *canvas);   // SCREEN_W*SCREEN_H ARGB
uint32_t plat_buttons(void);
void     plat_localtime(LocalTime *t);
double   plat_now(void);                          // monotonic seconds, microsecond resolution
void     plat_sleep_ms(int ms);
void     plat_keep_awake(void);
int      plat_should_quit(void);
void     plat_log(const char *fmt, ...);

// Ask GoldHEN for root + sandbox escape. Call after loading files from
// plat_app_dir(): /app0 is a sandbox path and is not reachable afterwards.
void     plat_jailbreak(void);
// 1 if the process got root + sandbox escape (GoldHEN SDK jailbreak), 0 if not.
int      plat_jailbroken(void);
const char *plat_jailbreak_note(void);            // human-readable result of the attempt

const char *plat_data_dir(void);   // writable: logs, reports
const char *plat_app_dir(void);    // read-only assets
