// Platform layer: everything that differs between the PS4 build and the
// desktop test build lives behind these functions.
#pragma once
#include <stdint.h>
#include <stddef.h>

#define SCREEN_W 1920
#define SCREEN_H 1080

// Button bits (our own, mapped from the DS4 in platform_ps4.c)
enum {
    BTN_UP = 1 << 0, BTN_DOWN = 1 << 1, BTN_LEFT = 1 << 2, BTN_RIGHT = 1 << 3,
    BTN_CROSS = 1 << 4, BTN_CIRCLE = 1 << 5, BTN_SQUARE = 1 << 6, BTN_TRIANGLE = 1 << 7,
    BTN_L1 = 1 << 8, BTN_R1 = 1 << 9, BTN_L2 = 1 << 10, BTN_R2 = 1 << 11,
    BTN_OPTIONS = 1 << 12, BTN_TOUCHPAD = 1 << 13,
};

typedef struct {
    int year, month, day;      // month 1..12
    int hour, minute, second;
    int wday;                  // 0 = Sunday
} LocalTime;

int      plat_init(void);
void     plat_present(const uint32_t *canvas);   // canvas is SCREEN_W*SCREEN_H ARGB
uint32_t plat_buttons(void);                      // currently held buttons
void     plat_localtime(LocalTime *t);
double   plat_now(void);                          // monotonic seconds
void     plat_sleep_ms(int ms);
void     plat_keep_awake(void);                   // stop the console dimming / sleeping
int      plat_should_quit(void);
void     plat_log(const char *fmt, ...);

// Audio: 48 kHz, stereo, signed 16-bit. plat_audio_write blocks until the
// hardware wants more; frames is always AUDIO_BLOCK.
#define AUDIO_RATE  48000
#define AUDIO_BLOCK 256
int  plat_audio_open(void);
void plat_audio_write(const int16_t *interleaved);

// HTTP(S) GET. headers is a NULL-terminated list of "Name: value" strings (or NULL).
// Returns the HTTP status (200...) or a negative error. *out is malloc'd.
int plat_http_get(const char *url, const char *const *headers,
                  uint8_t **out, size_t *out_len, size_t max_bytes);

const char *plat_data_dir(void);   // writable: config, cache
const char *plat_app_dir(void);    // read-only assets
