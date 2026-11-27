// Desktop test build: headless. Runs a script of timed button presses and
// writes screenshots to PNG, so the UI can be checked without a PS4.
//   PF_SCRIPT=file   lines: "<sec> press <BUTTON>" | "<sec> shot <file.png>" | "<sec> quit"
//   PF_TIME="2026-11-27 14:07"  fake wall clock (optional)
//   PF_DATA=dir PF_APP=dir
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <time.h>
#include <unistd.h>
#include "platform.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "../third_party/stb_image_write.h"

static double t0;
typedef struct { double t; char cmd[16]; char arg[256]; int done; } Ev;
static Ev evs[256];
static int nev;
static uint32_t held;
static double held_until;
static char shot_pending[256];
static int quit;
static const uint32_t *last_canvas;
static void write_shot(const uint32_t *canvas);

static double mono(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec + ts.tv_nsec * 1e-9; }

int plat_init(void) {
    t0 = mono();
    const char *sp = getenv("PF_SCRIPT");
    if (sp) {
        FILE *f = fopen(sp, "r");
        char line[300];
        while (f && fgets(line, sizeof line, f) && nev < 256) {
            Ev *e = &evs[nev];
            if (sscanf(line, "%lf %15s %255s", &e->t, e->cmd, e->arg) >= 2) nev++;
        }
        if (f) fclose(f);
    }
    return 0;
}

static uint32_t btn(const char *n) {
    static const struct { const char *n; uint32_t b; } m[] = {
        {"UP", BTN_UP}, {"DOWN", BTN_DOWN}, {"LEFT", BTN_LEFT}, {"RIGHT", BTN_RIGHT}, {"CROSS", BTN_CROSS},
        {"CIRCLE", BTN_CIRCLE}, {"SQUARE", BTN_SQUARE}, {"TRIANGLE", BTN_TRIANGLE}, {"L1", BTN_L1}, {"R1", BTN_R1},
        {"R2", BTN_R2}, {"OPTIONS", BTN_OPTIONS},
    };
    for (size_t i = 0; i < sizeof m / sizeof m[0]; i++) if (!strcmp(n, m[i].n)) return m[i].b;
    return 0;
}

static void run_script(void) {
    double now = plat_now();
    if (now > held_until) held = 0;
    for (int i = 0; i < nev; i++) {
        Ev *e = &evs[i];
        if (e->done || now < e->t) continue;
        e->done = 1;
        if (!strcmp(e->cmd, "press")) { held = btn(e->arg); held_until = now + 0.1; }
        else if (!strcmp(e->cmd, "shot")) { snprintf(shot_pending, sizeof shot_pending, "%s", e->arg); if (last_canvas) write_shot(last_canvas); }
        else if (!strcmp(e->cmd, "quit")) quit = 1;
        break;   // one event per frame
    }
}

void plat_present(const uint32_t *canvas) {
    last_canvas = canvas;
    write_shot(canvas);
    usleep(16000);
}

static void write_shot(const uint32_t *canvas) {
    if (shot_pending[0]) {
        uint8_t *rgb = malloc(SCREEN_W * SCREEN_H * 3);
        for (int i = 0; i < SCREEN_W * SCREEN_H; i++) {
            rgb[i * 3] = canvas[i] >> 16; rgb[i * 3 + 1] = canvas[i] >> 8; rgb[i * 3 + 2] = canvas[i];
        }
        stbi_write_png(shot_pending, SCREEN_W, SCREEN_H, 3, rgb, SCREEN_W * 3);
        free(rgb);
        plat_log("shot %s", shot_pending);
        shot_pending[0] = 0;
    }
}

uint32_t plat_buttons(void) { run_script(); return held; }
int plat_should_quit(void) { run_script(); return quit; }

void plat_localtime(LocalTime *t) {
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    const char *ft = getenv("PF_TIME");
    if (ft) {
        int y, mo, d, h, mi;
        if (sscanf(ft, "%d-%d-%d %d:%d", &y, &mo, &d, &h, &mi) == 5) {
            memset(&tm, 0, sizeof tm);
            tm.tm_year = y - 1900; tm.tm_mon = mo - 1; tm.tm_mday = d; tm.tm_hour = h; tm.tm_min = mi;
            tm.tm_isdst = -1;
            time_t tt = mktime(&tm);
            localtime_r(&tt, &tm);
        }
    }
    t->year = tm.tm_year + 1900; t->month = tm.tm_mon + 1; t->day = tm.tm_mday;
    t->hour = tm.tm_hour; t->minute = tm.tm_min; t->second = tm.tm_sec; t->wday = tm.tm_wday;
}

double plat_now(void) { return mono() - t0; }
void plat_sleep_ms(int ms) { usleep(ms * 1000); }
void plat_keep_awake(void) {}

void plat_log(const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    fprintf(stderr, "[pf] "); vfprintf(stderr, fmt, ap); fprintf(stderr, "\n");
    va_end(ap);
}

int plat_audio_open(void) { return -1; }    // no sound in the headless build
void plat_audio_write(const int16_t *s) { (void)s; usleep(5000); }

int plat_http_get(const char *url, const char *const *headers, uint8_t **out, size_t *out_len, size_t max_bytes) {
    char tmpl[] = "/tmp/pfhttpXXXXXX";
    int fd = mkstemp(tmpl);
    if (fd < 0) return -1;
    close(fd);
    char cmd[4096];
    int n = snprintf(cmd, sizeof cmd, "curl -s -L -m 30 -o '%s' -w '%%{http_code}'", tmpl);
    for (int i = 0; headers && headers[i]; i++) n += snprintf(cmd + n, sizeof cmd - n, " -H '%s'", headers[i]);
    snprintf(cmd + n, sizeof cmd - n, " '%s'", url);
    FILE *p = popen(cmd, "r");
    int code = -1;
    if (p) { if (fscanf(p, "%d", &code) != 1) code = -1; pclose(p); }
    if (code <= 0) { unlink(tmpl); return -1; }
    FILE *f = fopen(tmpl, "rb");
    fseek(f, 0, SEEK_END); long len = ftell(f); fseek(f, 0, SEEK_SET);
    if ((size_t)len > max_bytes) { fclose(f); unlink(tmpl); return -2; }
    *out = malloc(len + 1);
    if (fread(*out, 1, len, f) != (size_t)len) len = 0;
    (*out)[len] = 0;
    *out_len = len;
    fclose(f);
    unlink(tmpl);
    return code;
}

const char *plat_data_dir(void) { const char *d = getenv("PF_DATA"); return d ? d : "/tmp/pfdata"; }
const char *plat_app_dir(void) { const char *d = getenv("PF_APP"); return d ? d : "."; }
