// Emberly in-game music: the parts that do not touch the console (queue file, controller chord, ring buffer,
// resampler, volume). Plain C, built into the GoldHEN plugin and into the Linux tests.
#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BGM_RATE 48000
#define BGM_MAX_TRACKS 500
#define BGM_TITLE_MAX 96
#define BGM_URL_MAX 640

// ---- the queue Emberly hands over (/data/Emberly/game-music.txt) ----

typedef enum { BGM_REPEAT_OFF = 0, BGM_REPEAT_ALL = 1, BGM_REPEAT_ONE = 2 } bgm_repeat;

typedef struct {
    int32_t duration_ms;
    char title[BGM_TITLE_MAX];
    char artist[BGM_TITLE_MAX];
    char url[BGM_URL_MAX];  // a stream that the server turns into 48 kHz stereo MP3; always holds a '?'
} bgm_track;

typedef struct {
    uint64_t stamp;  // changes whenever Emberly writes a new queue
    int playing;     // music was playing when Emberly was left
    int volume;      // 0..100
    bgm_repeat repeat;
    int32_t position_ms;  // into the first track
    int needs_signin;  // Emberly has no sign-in for game music (signed in before it had one)
    int count;
    bgm_track* tracks;  // in play order, the current one first (count entries, the caller frees)
} bgm_queue;

// Parses the queue file's text. 0 on success (count may be 0: Emberly stopped its music), -1 when it is not one.
int bgm_parse_queue(const char* text, size_t size, bgm_queue* out);
void bgm_free_queue(bgm_queue* queue);

// ---- where the plugin was (/data/Emberly/game-music-state.txt), so the next game goes on from there ----

typedef struct {
    uint64_t stamp;  // the queue it belongs to
    int index;
    int32_t position_ms;
    int playing;
    int volume;
} bgm_state;

int bgm_parse_state(const char* text, size_t size, bgm_state* out);
// Writes it into buf (at most size bytes, NUL included); returns the length.
int bgm_format_state(const bgm_state* state, char* buf, size_t size);
// The queue as it starts in this game: the state's place when it belongs to the same queue.
void bgm_apply_state(const bgm_queue* queue, const bgm_state* state, int* index, int32_t* position_ms, int* playing,
                     int* volume);

// The track after `index` (-1 at the end). `user`: a skip moves on even with repeat one.
int bgm_next_index(int index, int count, bgm_repeat repeat, int user);
// Previous: -2 when the track should restart instead (after its first 3 s, or at the start).
int bgm_previous_index(int index, int count, bgm_repeat repeat, int32_t position_ms);

// The stream URL starting at position_ms (the server's StartTimeTicks, in 100 ns).
int bgm_stream_url(const char* url, int32_t position_ms, char* out, size_t size);

// ---- the controller chord: hold L3 + R3 ----

#define BGM_PAD_L3 0x00000002u
#define BGM_PAD_R3 0x00000004u
#define BGM_PAD_UP 0x00000010u
#define BGM_PAD_RIGHT 0x00000020u
#define BGM_PAD_DOWN 0x00000040u
#define BGM_PAD_LEFT 0x00000080u

typedef enum {
    BGM_CMD_NONE = 0,
    BGM_CMD_TOGGLE,  // L3 + R3 pressed and let go
    BGM_CMD_NEXT,    // ... + right
    BGM_CMD_PREVIOUS,
    BGM_CMD_VOLUME_UP,
    BGM_CMD_VOLUME_DOWN,
} bgm_command;

typedef struct {
    uint32_t previous;
    int active;  // L3 and R3 held together
    int used;    // a direction was pressed during this chord
} bgm_chord;

// One controller reading: the command it completes, and the buttons the game should see (the chord's hidden).
bgm_command bgm_chord_feed(bgm_chord* chord, uint32_t* buttons);

// ---- PCM ring (one producer, one consumer), interleaved stereo int16 ----

typedef struct {
    int16_t* data;
    uint32_t capacity;       // frames, a power of two
    volatile uint64_t head;  // frames written in total (producer)
    volatile uint64_t tail;  // frames read in total (consumer)
} bgm_ring;

int bgm_ring_init(bgm_ring* ring, uint32_t capacity_frames);
void bgm_ring_free(bgm_ring* ring);
uint32_t bgm_ring_space(const bgm_ring* ring);
uint32_t bgm_ring_used(const bgm_ring* ring);
uint32_t bgm_ring_write(bgm_ring* ring, const int16_t* frames, uint32_t count);
uint32_t bgm_ring_read(bgm_ring* ring, int16_t* frames, uint32_t count);

// ---- resampling to 48 kHz stereo (linear: the server already sends 48 kHz when it can) ----

typedef struct {
    int rate;
    int channels;
    uint32_t phase;  // 16.16 into the input, relative to `last`
    int16_t last[2];
    int primed;
} bgm_resampler;

void bgm_resampler_reset(bgm_resampler* rs, int rate, int channels);
// Converts `frames` input frames; writes at most max_out stereo frames into out, returns how many.
uint32_t bgm_resample(bgm_resampler* rs, const int16_t* in, uint32_t frames, int16_t* out, uint32_t max_out);

// Scales stereo frames by volume 0..100 (100: as they are).
void bgm_apply_volume(int16_t* frames, uint32_t count, int volume);

// ---- the certificates Emberly hands over (/data/Emberly/game-music-ca.pem) ----

// The PEM certificates in text: each one's start and length (its BEGIN and END lines included), at most max.
int bgm_split_pem(const char* text, size_t size, const char** starts, size_t* lengths, int max);
// One PEM certificate as DER bytes; 0 when it is not one or does not fit.
size_t bgm_pem_to_der(const char* pem, size_t length, uint8_t* out, size_t max);

// Skips an ID3v2 tag at the start of a stream: the bytes it takes (0 without one, -1 when more bytes are needed).
long bgm_id3_size(const uint8_t* data, size_t size);

#ifdef __cplusplus
}
#endif
