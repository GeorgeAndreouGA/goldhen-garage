// Emberly in-game music: the player (a network and decoding thread, an audio thread) over what the platform gives
// it. The GoldHEN plugin passes the console's HTTP, audio port and notifications; the Linux tests pass files.
#pragma once

#include <stdint.h>

#include "bgm_core.h"

#ifdef __cplusplus
extern "C" {
#endif

#define BGM_STATUS_NO_TRUST (-2)

typedef struct {
    // A stream: NULL when it cannot be opened (*status: the HTTP status, 0 without an answer, BGM_STATUS_NO_TRUST
    // when the server's certificate cannot be checked).
    void* (*open)(const char* url, int* status);
    int (*read)(void* stream, void* buf, int size);  // bytes, 0 at the end, < 0 on an error
    void (*close)(void* stream);
    int (*audio_open)(void);                               // a 48 kHz stereo port of 256 frames, < 0 on failure
    int (*audio_output)(int port, const int16_t* frames);  // 256 frames; blocks until the port takes them
    void (*audio_close)(int port);
    void (*sleep_ms)(int ms);
    uint64_t (*now_ms)(void);
    void (*notify)(const char* text);
    // The file's text (NUL ended, the caller frees with free()), NULL when there is none.
    char* (*read_file)(const char* path, long* size);
    int (*write_file)(const char* path, const char* text);
    void* (*thread_start)(void (*main)(void*), void* arg, const char* name);
    void (*thread_join)(void* thread);
} bgm_platform;

typedef struct bgm_player bgm_player;

// Reads the queue after start_delay_ms (the game gets going first), then plays it when it was playing.
bgm_player* bgm_player_start(const bgm_platform* platform, const char* queue_path, const char* state_path,
                             int start_delay_ms);
// Any thread (the controller hook): queued, carried out by the player's thread.
void bgm_player_command(bgm_player* player, bgm_command command);
// Saves where it is and ends both threads.
void bgm_player_stop(bgm_player* player);
// The same, waiting at most wait_ms: a thread still blocked then (a stalled server) keeps the player's memory.
void bgm_player_detach(bgm_player* player, int wait_ms);

// For tests: what it is doing now.
typedef struct {
    int loaded;  // the queue was read
    int count;
    int playing;
    int index;  // the track heard
    int32_t position_ms;
    int volume;
    uint64_t frames_out;  // frames given to the audio port
} bgm_status;
void bgm_player_status(bgm_player* player, bgm_status* out);

#ifdef __cplusplus
}
#endif
