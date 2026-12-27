// Tally tracker: a GoldHEN plugin that counts how long a game runs.
//
// The PS4 keeps no per-game play time, so Tally times it itself. GoldHEN loads this plugin into every game; it does
// one thing: note which game it is in and, every few seconds, write how long that game has been running to
//   /data/tally/live.txt        TITLE <tab> started (UTC epoch) <tab> seconds played <tab> last update
// When the game ends (or the next game starts and finds the file still there) the line is moved to
//   /data/tally/sessions.tsv    TITLE <tab> started <tab> seconds played
// and the Tally app reads that file. Nothing else: no hooks, no audio, no network, no changes to the game.
//
// Everything runs on a thread of its own, started after a delay, with the lowest priority: plugin_load itself
// returns at once (work done there can stall the game's start). Time is counted from the process clock in small
// steps, so a console in rest mode or a game stalled for a while is not counted as play. When the wall clock shows
// that the console slept, the session is filed and a new one begins, so later play lands on its own day and hour.

#include <stdio.h>
#include <string.h>

#include "Common.h"

#define attr_public __attribute__((visibility("default")))
#define attr_module_hidden __attribute__((weak)) __attribute__((visibility("hidden")))

attr_public const char* g_pluginName = "tally_tracker";
attr_public const char* g_pluginDesc = "Counts play time for the Tally app";
attr_public const char* g_pluginAuth = "Tally";
attr_public uint32_t g_pluginVersion = 0x00000101;  // 1.01

// The defaults are the real ones; the host test (tests/plugin_test.c) overrides them to run a session in a moment.
#ifndef TALLY_DATA_DIR
#define TALLY_DATA_DIR "/data/tally"
#endif
#ifndef TALLY_START_DELAY_S
#define TALLY_START_DELAY_S 10   // the game gets its start-up done first
#endif
#ifndef TALLY_MIN_SECS
#define TALLY_MIN_SECS 60        // a shorter run is a launch that was backed out of, not a session
#endif
#define DIR_PATH TALLY_DATA_DIR
#define LIVE_PATH TALLY_DATA_DIR "/live.txt"
#define LIVE_TMP TALLY_DATA_DIR "/live.tmp"
#define SESSIONS_PATH TALLY_DATA_DIR "/sessions.tsv"
#define TRACKER_TITLE "TALY00001"
#define START_DELAY_S TALLY_START_DELAY_S
#define STEP_MS 1000       // how often the unloading flag is looked at
#define WRITE_EVERY_S 15   // how often the running session is written down
#define MAX_STEP_S 8       // a step longer than this was not play (rest mode, a stall): it counts as one second
#define ASLEEP_S 300       // the wall clock moved this far in one step: the console slept, what follows is a new session

static volatile int unloading = 0;
static void* worker = NULL;
static char title[16];

static void tlog(const char* what) { klog("[tally_tracker] %s %s\n", title, what); }

// seconds since 1970 (UTC), 0 when the console cannot say
static long long epoch_now(void) {
    OrbisKernelTimeval tv;
    memset(&tv, 0, sizeof(tv));
    if (sceKernelGettimeofday(&tv) != 0) {
        return 0;
    }
    return (long long)tv.tv_sec;
}

static long long mono_ms(void) { return (long long)(sceKernelGetProcessTime() / 1000); }

// The live line of an earlier run, if there is one: moved into the sessions file (a game that was closed from the
// console's power menu never got to say goodbye).
static void finish_previous(void) {
    FILE* f = fopen(LIVE_PATH, "rb");
    if (f == NULL) {
        return;
    }
    char line[256];
    line[0] = 0;
    if (fgets(line, sizeof(line), f) == NULL) {
        line[0] = 0;
    }
    fclose(f);
    char id[16];
    long long start = 0, secs = 0, last = 0;
    memset(id, 0, sizeof(id));
    if (sscanf(line, "%15[A-Za-z0-9]\t%lld\t%lld\t%lld", id, &start, &secs, &last) >= 3 && id[0] != 0 && secs >= TALLY_MIN_SECS) {
        FILE* s = fopen(SESSIONS_PATH, "ab");
        if (s != NULL) {
            fprintf(s, "%s\t%lld\t%lld\n", id, start, secs);
            fclose(s);
        }
    }
    remove(LIVE_PATH);
}

static void write_live(long long start, long long secs) {
    FILE* f = fopen(LIVE_TMP, "wb");
    if (f == NULL) {
        return;
    }
    fprintf(f, "%s\t%lld\t%lld\t%lld\n", title, start, secs, epoch_now());
    fclose(f);
    rename(LIVE_TMP, LIVE_PATH);
}

// The game is over: the session goes into the sessions file for good.
static void close_session(long long start, long long secs) {
    if (secs >= TALLY_MIN_SECS) {
        FILE* s = fopen(SESSIONS_PATH, "ab");
        if (s != NULL) {
            fprintf(s, "%s\t%lld\t%lld\n", title, start, secs);
            fclose(s);
        }
    }
    remove(LIVE_PATH);
}

static void* track(void* arg) {
    (void)arg;
    const long long loaded_at = mono_ms();
    for (int waited = 0; waited < START_DELAY_S * 1000 / STEP_MS && !unloading; ++waited) {
        sceKernelUsleep(STEP_MS * 1000);
    }
    if (unloading) {
        return NULL;
    }
    sceKernelMkdir(DIR_PATH, 0777);
    finish_previous();
    long long last = mono_ms();
    long long active_ms = last - loaded_at;         // the delay counts: the game was running
    long long last_wall = epoch_now();
    long long start = last_wall - active_ms / 1000;
    long long since_write = WRITE_EVERY_S * 1000;   // write at once, then every WRITE_EVERY_S
    tlog("counting");
    while (!unloading) {
        sceKernelUsleep(STEP_MS * 1000);
        const long long now = mono_ms();
        long long step = now - last;                // in ms: a busy game makes the sleeps overrun
        last = now;
        if (step < 0) {
            step = 0;
        }
        if (step > MAX_STEP_S * 1000) {
            step = STEP_MS;
        }
        const long long wall = epoch_now();
        if (wall > 0) {
            if (last_wall > 0 && wall - last_wall > ASLEEP_S) {
                close_session(start, active_ms / 1000);
                start = wall;
                active_ms = 0;
                since_write = WRITE_EVERY_S * 1000;
            }
            last_wall = wall;
        }
        active_ms += step;
        since_write += step;
        if (since_write >= WRITE_EVERY_S * 1000) {
            write_live(start, active_ms / 1000);
            since_write = 0;
        }
    }
    close_session(start, active_ms / 1000);
    tlog("closed");
    return NULL;
}

static int is_game(const char* id) {
    // games only (CUSA, PLAS, PCAS ... and their Asian twins): never Tally itself, never another app or the system
    static char prefixes[9][5] = {"CUSA", "PLAS", "PCAS", "PCJS", "PLJS", "PCKS", "PLJM", "PLKS", "PCJM"};
    if (strncmp(id, TRACKER_TITLE, strlen(TRACKER_TITLE)) == 0) {
        return 0;
    }
    for (int i = 0; i < 9; ++i) {
        if (strncmp(id, prefixes[i], 4) == 0) {
            return 1;
        }
    }
    return 0;
}

int32_t attr_public plugin_load(int32_t argc, const char* argv[]) {
    (void)argc;
    (void)argv;
    struct proc_info info;
    memset(&info, 0, sizeof(info));
    if (sys_sdk_proc_info(&info) != 0 || !is_game(info.titleid)) {
        return 0;
    }
    snprintf(title, sizeof(title), "%s", info.titleid);
    OrbisPthread thread;
    OrbisPthreadAttr attr;
    scePthreadAttrInit(&attr);
    scePthreadAttrSetstacksize(&attr, 64 * 1024);
    if (scePthreadCreate(&thread, &attr, (void*)track, NULL, "TallyTracker") == 0) {
        scePthreadSetprio(thread, 767);   // the lowest priority: never ahead of the game
        worker = (void*)thread;
    }
    scePthreadAttrDestroy(&attr);
    return 0;
}

int32_t attr_public plugin_unload(int32_t argc, const char* argv[]) {
    (void)argc;
    (void)argv;
    unloading = 1;
    if (worker != NULL) {
        scePthreadJoin((OrbisPthread)worker, NULL);   // at most one step (a second) plus one small write
        worker = NULL;
    }
    return 0;
}

int32_t attr_module_hidden module_start(int64_t argc, const void* args) {
    (void)argc;
    (void)args;
    return 0;
}

int32_t attr_module_hidden module_stop(int64_t argc, const void* args) {
    (void)argc;
    (void)args;
    return 0;
}
