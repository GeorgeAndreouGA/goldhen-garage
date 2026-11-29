// Linux tests of the in-game music plugin: the queue file, the controller chord, the ring, the resampler, and the
// player end to end over MP3 files (file:// "streams", an audio port that collects what it is given).
//   make -C ps4/emberly_bgm test
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "bgm_player.h"

static int failures = 0;
#define CHECK(cond)                                                    \
    do {                                                               \
        if (!(cond)) {                                                 \
            fprintf(stderr, "%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                \
        }                                                              \
    } while (0)

// ---- unit ----

static void test_queue(void) {
    const char* text =
        "emberly-game-music 1\r\n"
        "stamp 1732700000123\n"
        "playing 1\n"
        "volume 70\n"
        "repeat all\n"
        "position_ms 61000\n"
        "track 215000\tSong \xCE\xB1\tArtist\thttps://h.example:8443/emby/Audio/1/stream.mp3?api_key=t\n"
        "track 1000\tNo url\tA\t\n"
        "track 5000\tBad\tA\thttps://no-query\n"
        "track 3000\tTwo\t\thttps://h/Audio/2/stream.mp3?a=b\tstill url\n"
        "unknown line\n";
    bgm_queue q;
    CHECK(bgm_parse_queue(text, strlen(text), &q) == 0);
    CHECK(q.stamp == 1732700000123ULL);
    CHECK(q.playing == 1);
    CHECK(q.volume == 70);
    CHECK(q.repeat == BGM_REPEAT_ALL);
    CHECK(q.position_ms == 61000);
    CHECK(q.count == 2);
    CHECK(strcmp(q.tracks[0].title, "Song \xCE\xB1") == 0);
    CHECK(strcmp(q.tracks[0].url, "https://h.example:8443/emby/Audio/1/stream.mp3?api_key=t") == 0);
    CHECK(q.tracks[0].duration_ms == 215000);
    CHECK(strcmp(q.tracks[1].artist, "") == 0);
    CHECK(strcmp(q.tracks[1].url, "https://h/Audio/2/stream.mp3?a=b\tstill url") == 0);
    bgm_free_queue(&q);

    CHECK(bgm_parse_queue("nope\n", 5, &q) == -1);
    const char* empty = "emberly-game-music 1\nstamp 5\nplaying 0\n";
    CHECK(bgm_parse_queue(empty, strlen(empty), &q) == 0);
    CHECK(q.count == 0 && q.stamp == 5);
    bgm_free_queue(&q);

    // a position past the first track's end starts it over
    const char* past = "emberly-game-music 1\nposition_ms 9000\ntrack 3000\tA\tB\thttp://x/a?b\n";
    CHECK(bgm_parse_queue(past, strlen(past), &q) == 0);
    CHECK(q.position_ms == 0);
    bgm_free_queue(&q);
}

static void test_state(void) {
    bgm_state s = {42, 3, 12345, 1, 60};
    char text[128];
    bgm_format_state(&s, text, sizeof(text));
    bgm_state r;
    CHECK(bgm_parse_state(text, strlen(text), &r) == 0);
    CHECK(r.stamp == 42 && r.index == 3 && r.position_ms == 12345 && r.playing == 1 && r.volume == 60);

    bgm_track tracks[4];
    memset(tracks, 0, sizeof(tracks));
    for (int i = 0; i < 4; ++i) {
        tracks[i].duration_ms = 100000;
    }
    bgm_queue q;
    memset(&q, 0, sizeof(q));
    q.stamp = 42;
    q.count = 4;
    q.tracks = tracks;
    q.playing = 0;
    q.volume = 90;
    q.position_ms = 7;
    int index, playing, volume;
    int32_t pos;
    bgm_apply_state(&q, &r, &index, &pos, &playing, &volume);
    CHECK(index == 3 && pos == 12345 && playing == 1 && volume == 60);
    r.stamp = 41;  // another queue: Emberly's place
    bgm_apply_state(&q, &r, &index, &pos, &playing, &volume);
    CHECK(index == 0 && pos == 7 && playing == 0 && volume == 90);
    bgm_apply_state(&q, NULL, &index, &pos, &playing, &volume);
    CHECK(index == 0 && pos == 7);
}

static void test_order(void) {
    CHECK(bgm_next_index(0, 3, BGM_REPEAT_OFF, 0) == 1);
    CHECK(bgm_next_index(2, 3, BGM_REPEAT_OFF, 0) == -1);
    CHECK(bgm_next_index(2, 3, BGM_REPEAT_ALL, 0) == 0);
    CHECK(bgm_next_index(1, 3, BGM_REPEAT_ONE, 0) == 1);
    CHECK(bgm_next_index(1, 3, BGM_REPEAT_ONE, 1) == 2);
    CHECK(bgm_next_index(0, 0, BGM_REPEAT_ALL, 1) == -1);
    CHECK(bgm_previous_index(2, 3, BGM_REPEAT_OFF, 1000) == 1);
    CHECK(bgm_previous_index(2, 3, BGM_REPEAT_OFF, 5000) == -2);
    CHECK(bgm_previous_index(0, 3, BGM_REPEAT_OFF, 0) == -2);
    CHECK(bgm_previous_index(0, 3, BGM_REPEAT_ALL, 0) == 2);

    char url[128];
    bgm_stream_url("http://h/a?x=1", 0, url, sizeof(url));
    CHECK(strcmp(url, "http://h/a?x=1") == 0);
    bgm_stream_url("http://h/a?x=1", 61500, url, sizeof(url));
    CHECK(strcmp(url, "http://h/a?x=1&StartTimeTicks=615000000") == 0);
}

static bgm_command feed(bgm_chord* c, uint32_t buttons, uint32_t* seen) {
    *seen = buttons;
    return bgm_chord_feed(c, seen);
}

static void test_chord(void) {
    bgm_chord c;
    memset(&c, 0, sizeof(c));
    uint32_t seen;
    const uint32_t L3 = BGM_PAD_L3, R3 = BGM_PAD_R3, X = 0x4000;
    // L3 alone (sprint) reaches the game
    CHECK(feed(&c, L3, &seen) == BGM_CMD_NONE && seen == L3);
    CHECK(feed(&c, 0, &seen) == BGM_CMD_NONE && seen == 0);
    // L3 + R3 and let go: play/pause; the game sees neither, other buttons pass
    CHECK(feed(&c, L3 | R3 | X, &seen) == BGM_CMD_NONE && seen == X);
    CHECK(feed(&c, R3, &seen) == BGM_CMD_NONE && seen == 0);
    CHECK(feed(&c, 0, &seen) == BGM_CMD_TOGGLE && seen == 0);
    // with right: next (once per press), no toggle afterwards
    CHECK(feed(&c, L3 | R3, &seen) == BGM_CMD_NONE);
    CHECK(feed(&c, L3 | R3 | BGM_PAD_RIGHT, &seen) == BGM_CMD_NEXT && seen == 0);
    CHECK(feed(&c, L3 | R3 | BGM_PAD_RIGHT, &seen) == BGM_CMD_NONE);
    CHECK(feed(&c, L3 | R3 | BGM_PAD_UP, &seen) == BGM_CMD_VOLUME_UP);
    CHECK(feed(&c, L3 | R3 | BGM_PAD_DOWN, &seen) == BGM_CMD_VOLUME_DOWN);
    CHECK(feed(&c, L3 | R3 | BGM_PAD_LEFT, &seen) == BGM_CMD_PREVIOUS);
    CHECK(feed(&c, 0, &seen) == BGM_CMD_NONE);
    // the pad is the game's again
    CHECK(feed(&c, BGM_PAD_RIGHT, &seen) == BGM_CMD_NONE && seen == BGM_PAD_RIGHT);
}

static void test_ring(void) {
    bgm_ring r;
    CHECK(bgm_ring_init(&r, 1000) == 0);
    CHECK(r.capacity == 1024);
    int16_t in[600 * 2], out[600 * 2];
    for (int i = 0; i < 1200; ++i) {
        in[i] = (int16_t)i;
    }
    for (int round = 0; round < 5; ++round) {  // wraps around
        CHECK(bgm_ring_write(&r, in, 600) == 600);
        CHECK(bgm_ring_write(&r, in, 600) == 424);
        CHECK(bgm_ring_space(&r) == 0);
        CHECK(bgm_ring_read(&r, out, 600) == 600);
        CHECK(memcmp(in, out, sizeof(out)) == 0);
        CHECK(bgm_ring_read(&r, out, 600) == 424);
        CHECK(bgm_ring_used(&r) == 0);
    }
    bgm_ring_free(&r);
}

static void test_resample(void) {
    bgm_resampler rs;
    // 44.1 kHz mono: 44100 frames become 48000 stereo ones, in pieces
    bgm_resampler_reset(&rs, 44100, 1);
    static int16_t in[1152], out[4096 * 2];
    uint32_t total = 0;
    int monotonic = 1;
    int16_t last = -32768;
    for (int block = 0; block < 44100 / 1050; ++block) {
        for (int i = 0; i < 1050; ++i) {
            in[i] = (int16_t)((block * 1050 + i) / 2);  // a ramp
        }
        const uint32_t n = bgm_resample(&rs, in, 1050, out, 4096);
        for (uint32_t i = 0; i < n; ++i) {
            monotonic &= out[i * 2] >= last && out[i * 2] == out[i * 2 + 1];
            last = out[i * 2];
        }
        total += n;
    }
    CHECK(monotonic);
    CHECK(total > 47990 && total <= 48001);
    // 48 kHz stereo passes as it is
    bgm_resampler_reset(&rs, 48000, 2);
    int16_t st[4] = {1, 2, 3, 4};
    CHECK(bgm_resample(&rs, st, 2, out, 10) == 2 && out[0] == 1 && out[3] == 4);

    int16_t v[4] = {10000, -10000, 32767, -32768};
    bgm_apply_volume(v, 2, 100);
    CHECK(v[0] == 10000);
    bgm_apply_volume(v, 2, 50);
    CHECK(v[0] == 2500 && v[1] == -2500);
    bgm_apply_volume(v, 2, 0);
    CHECK(v[0] == 0 && v[3] == 0);

    const uint8_t id3[10] = {'I', 'D', '3', 4, 0, 0, 0, 0, 0x02, 0x01};
    CHECK(bgm_id3_size(id3, 10) == 10 + 257);
    CHECK(bgm_id3_size(id3, 5) == -1);
    const uint8_t mp3[4] = {0xFF, 0xFB, 0x90, 0};
    CHECK(bgm_id3_size(mp3, 4) == 0);
}

static void test_pem(void) {
    const char* text =
        "# emberly game music: https://h\n"
        "-----BEGIN CERTIFICATE-----\nTWFu\nTWE=\n-----END CERTIFICATE-----\n"
        "junk\r\n"
        "-----BEGIN CERTIFICATE-----\r\nAAEC\r\n-----END CERTIFICATE-----\r\n"
        "-----BEGIN CERTIFICATE-----\nunfinished\n";
    const char* starts[4];
    size_t lengths[4];
    CHECK(bgm_split_pem(text, strlen(text), starts, lengths, 4) == 2);
    CHECK(strncmp(starts[0], "-----BEGIN", 10) == 0);
    CHECK(starts[0][lengths[0] - 1] == '\n');
    uint8_t der[16];
    CHECK(bgm_pem_to_der(starts[0], lengths[0], der, sizeof(der)) == 5);
    CHECK(memcmp(der, "ManMa", 5) == 0);
    CHECK(bgm_pem_to_der(starts[1], lengths[1], der, sizeof(der)) == 3);
    CHECK(der[0] == 0 && der[1] == 1 && der[2] == 2);
    CHECK(bgm_pem_to_der(starts[0], lengths[0], der, 2) == 0);  // does not fit
    CHECK(bgm_split_pem(text, strlen(text), starts, lengths, 1) == 1);
}

// ---- the player over files ----

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static int16_t* heard = NULL;  // every frame given to the port
static size_t heard_frames = 0, heard_capacity = 0;
static char last_notice[256];
static int notices = 0;
static char opened[8][512];
static int opens = 0;
static int fail_opens = 0;  // the next ones fail (no server)
static int fail_status = 0;  // their status

static void* f_open(const char* url, int* status) {
    pthread_mutex_lock(&lock);
    if (opens < 8) {
        snprintf(opened[opens], sizeof(opened[0]), "%s", url);
    }
    ++opens;
    const int fail = fail_opens > 0;
    if (fail) {
        --fail_opens;
    }
    pthread_mutex_unlock(&lock);
    if (fail || strncmp(url, "file://", 7) != 0) {
        *status = fail ? fail_status : 0;
        return NULL;
    }
    char path[512];
    snprintf(path, sizeof(path), "%s", url + 7);
    char* query = strchr(path, '?');
    long skip = 0;
    if (query) {
        const char* ticks = strstr(query, "StartTimeTicks=");
        if (ticks) {
            skip = atol(ticks + 15) / 10000 * 24;  // a 192 kb/s file: 24 bytes per ms
        }
        *query = '\0';
    }
    FILE* f = fopen(path, "rb");
    *status = f ? 200 : 404;
    if (f && skip) {
        fseek(f, skip, SEEK_SET);
    }
    return f;
}
static int f_read(void* s, void* buf, int size) {
    if (size > 4000) {
        size = 4000;  // a network gives pieces
    }
    return (int)fread(buf, 1, (size_t)size, (FILE*)s);
}
static void f_close(void* s) { fclose((FILE*)s); }
static int f_audio_open(void) { return 7; }
static int f_audio_output(int port, const int16_t* frames) {
    (void)port;
    pthread_mutex_lock(&lock);
    if (heard_frames + 256 > heard_capacity) {
        heard_capacity = heard_capacity ? heard_capacity * 2 : 48000;
        heard = (int16_t*)realloc(heard, heard_capacity * 4);
    }
    memcpy(heard + heard_frames * 2, frames, 256 * 4);
    heard_frames += 256;
    pthread_mutex_unlock(&lock);
    usleep(600);  // about 9x faster than real time
    return 0;
}
static void f_audio_close(int port) { (void)port; }
static void f_sleep(int ms) { usleep((useconds_t)ms * 1000 / 4); }
static uint64_t f_now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000 * 4 + (uint64_t)t.tv_nsec / 250000;  // the same speed-up as f_sleep
}
static void f_notify(const char* text) {
    pthread_mutex_lock(&lock);
    snprintf(last_notice, sizeof(last_notice), "%s", text);
    ++notices;
    pthread_mutex_unlock(&lock);
}
static char* f_read_file(const char* path, long* size) {
    FILE* f = fopen(path, "rb");
    if (!f) {
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    *size = ftell(f);
    fseek(f, 0, SEEK_SET);
    char* text = (char*)malloc((size_t)*size + 1);
    *size = (long)fread(text, 1, (size_t)*size, f);
    text[*size] = '\0';
    fclose(f);
    return text;
}
static int f_write_file(const char* path, const char* text) {
    FILE* f = fopen(path, "wb");
    if (!f) {
        return -1;
    }
    fputs(text, f);
    fclose(f);
    return 0;
}
typedef struct {
    void (*main)(void*);
    void* arg;
} thread_start_t;
static void* trampoline(void* a) {
    thread_start_t s = *(thread_start_t*)a;
    free(a);
    s.main(s.arg);
    return NULL;
}
static void* f_thread_start(void (*main)(void*), void* arg, const char* name) {
    (void)name;
    pthread_t* t = (pthread_t*)malloc(sizeof(pthread_t));
    thread_start_t* s = (thread_start_t*)malloc(sizeof(*s));
    s->main = main;
    s->arg = arg;
    pthread_create(t, NULL, trampoline, s);
    return t;
}
static void f_thread_join(void* t) {
    pthread_join(*(pthread_t*)t, NULL);
    free(t);
}

static const bgm_platform files = {f_open,  f_read,   f_close,     f_audio_open, f_audio_output, f_audio_close,
                                   f_sleep, f_now,    f_notify,    f_read_file,  f_write_file,   f_thread_start,
                                   f_thread_join};

static size_t heard_now(void) {
    pthread_mutex_lock(&lock);
    const size_t n = heard_frames;
    pthread_mutex_unlock(&lock);
    return n;
}

// waits (real time) until cond or the timeout
#define WAIT_FOR(cond, ms)                                         \
    do {                                                           \
        for (int waited = 0; !(cond) && waited < (ms); waited += 5) { \
            usleep(5000);                                          \
        }                                                          \
    } while (0)

// the loudest sample of frames [from, to)
static int peak(size_t from, size_t to) {
    int top = 0;
    pthread_mutex_lock(&lock);
    for (size_t i = from * 2; i < to * 2 && i < heard_frames * 2; ++i) {
        const int v = heard[i] < 0 ? -heard[i] : heard[i];
        top = v > top ? v : top;
    }
    pthread_mutex_unlock(&lock);
    return top;
}

static void test_player(const char* dir) {
    char queue_path[512], state_path[512], text[4096];
    snprintf(queue_path, sizeof(queue_path), "%s/game-music.txt", dir);
    snprintf(state_path, sizeof(state_path), "%s/game-music-state.txt", dir);
    unlink(state_path);
    // a.mp3: 3 s of 440 Hz at 48 kHz; b.mp3: 2 s of 660 Hz at 44.1 kHz (resampled); c.mp3: 2 s, mono 22.05 kHz
    snprintf(text, sizeof(text),
             "emberly-game-music 1\nstamp 77\nplaying 1\nvolume 100\nrepeat off\nposition_ms 0\n"
             "track 3000\tAlpha\tArt\tfile://%s/a.mp3?api_key=x\n"
             "track 2000\tBeta\t\tfile://%s/b.mp3?api_key=x\n"
             "track 2000\tGamma\tArt\tfile://%s/c.mp3?api_key=x\n",
             dir, dir, dir);
    f_write_file(queue_path, text);

    bgm_player* p = bgm_player_start(&files, queue_path, state_path, 100);
    CHECK(p != NULL);
    bgm_status st;
    WAIT_FOR((bgm_player_status(p, &st), st.loaded), 2000);
    CHECK(st.count == 3 && st.playing == 1);
    CHECK(strstr(last_notice, "Alpha") != NULL);

    // the whole queue plays through, then stops
    WAIT_FOR((bgm_player_status(p, &st), !st.playing), 8000);
    CHECK(!st.playing);
    const size_t total = heard_now();
    // 7 s of music (MP3 adds a little padding) plus silent grains while the first bytes load
    fprintf(stderr, "  queue heard: %zu frames (%.2f s)\n", total, total / 48000.0);
    CHECK(total >= 7 * 48000 && total < 7 * 48000 + 48000);
    CHECK(peak(48000, 96000) > 2000);  // music, not silence
    CHECK(strstr(last_notice, "ended") != NULL);
    CHECK(opens == 3);

    // play again from the top; next skips to Beta; previous within 3 s goes back to Alpha
    bgm_player_command(p, BGM_CMD_TOGGLE);
    WAIT_FOR((bgm_player_status(p, &st), st.playing && st.position_ms > 500), 3000);
    CHECK(st.index == 0);
    bgm_player_command(p, BGM_CMD_NEXT);
    WAIT_FOR((bgm_player_status(p, &st), st.index == 1 && st.position_ms > 200), 3000);
    CHECK(st.index == 1);
    CHECK(strstr(last_notice, "Beta") != NULL);
    bgm_player_command(p, BGM_CMD_PREVIOUS);
    WAIT_FOR((bgm_player_status(p, &st), st.index == 0), 3000);
    CHECK(st.index == 0);

    // pause: nothing reaches the port; play: it goes on
    bgm_player_command(p, BGM_CMD_TOGGLE);
    WAIT_FOR((bgm_player_status(p, &st), !st.playing), 2000);
    usleep(100000);
    const size_t paused_at = heard_now();
    usleep(200000);
    CHECK(heard_now() == paused_at);
    CHECK(strstr(last_notice, "paused") != NULL);

    // volume down twice: the music gets quieter
    bgm_player_command(p, BGM_CMD_VOLUME_DOWN);
    bgm_player_command(p, BGM_CMD_VOLUME_DOWN);
    WAIT_FOR((bgm_player_status(p, &st), st.volume == 80), 2000);
    CHECK(st.volume == 80);
    bgm_player_command(p, BGM_CMD_TOGGLE);
    WAIT_FOR(heard_now() > paused_at + 24000, 2000);
    CHECK(heard_now() > paused_at + 24000);

    // where it is goes to the state file when it stops
    bgm_player_status(p, &st);
    const int32_t at = st.position_ms;
    const int index = st.index;
    bgm_player_stop(p);
    long size;
    char* saved = f_read_file(state_path, &size);
    CHECK(saved != NULL);
    bgm_state state;
    CHECK(saved && bgm_parse_state(saved, (size_t)size, &state) == 0);
    CHECK(state.stamp == 77 && state.index == index && state.volume == 80 && state.playing == 1);
    CHECK(state.position_ms >= at - 50 && state.position_ms <= at + 1500);
    free(saved);

    // the next game goes on from there: the stream asks the server to start at that point
    opens = 0;
    p = bgm_player_start(&files, queue_path, state_path, 50);
    WAIT_FOR((bgm_player_status(p, &st), st.loaded && opens > 0), 2000);
    CHECK(st.volume == 80);
    CHECK(state.position_ms <= 0 || strstr(opened[0], "&StartTimeTicks=") != NULL);
    bgm_player_stop(p);

    // no server: three tries, then the next track, then it gives up
    unlink(state_path);
    opens = 0;
    fail_opens = 1000;
    notices = 0;
    p = bgm_player_start(&files, queue_path, state_path, 10);
    WAIT_FOR((bgm_player_status(p, &st), st.loaded && !st.playing && opens >= 9), 20000);
    CHECK(!st.playing);
    CHECK(opens == 9);
    CHECK(strstr(last_notice, "cannot be reached") != NULL);
    bgm_player_stop(p);
    fail_opens = 0;

    // the server refuses the plugin's sign-in (revoked): it stops at once and says why
    for (int round = 0; round < 2; ++round) {
        unlink(state_path);
        opens = 0;
        fail_opens = 1000;
        fail_status = round == 0 ? 401 : BGM_STATUS_NO_TRUST;
        p = bgm_player_start(&files, queue_path, state_path, 10);
        WAIT_FOR((bgm_player_status(p, &st), st.loaded && !st.playing && opens >= 1), 5000);
        usleep(300000);
        CHECK(!st.playing);
        CHECK(opens == 1);
        CHECK(strstr(last_notice, round == 0 ? "signed out" : "certificate") != NULL);
        bgm_player_stop(p);
    }
    fail_opens = 0;
    fail_status = 0;

    // signed in before game music had its own sign-in: the chord says what to do
    f_write_file(queue_path, "emberly-game-music 1\nstamp 9\nplaying 0\nneeds_signin 1\n");
    p = bgm_player_start(&files, queue_path, state_path, 10);
    WAIT_FOR((bgm_player_status(p, &st), st.loaded), 2000);
    bgm_player_command(p, BGM_CMD_TOGGLE);
    WAIT_FOR(strstr(last_notice, "sign out and in") != NULL, 2000);
    CHECK(strstr(last_notice, "sign out and in") != NULL);
    bgm_player_stop(p);

    // no queue file: the chord says so
    unlink(queue_path);
    p = bgm_player_start(&files, queue_path, state_path, 10);
    WAIT_FOR((bgm_player_status(p, &st), st.loaded), 2000);
    bgm_player_command(p, BGM_CMD_TOGGLE);
    WAIT_FOR(strstr(last_notice, "nothing to play") != NULL, 2000);
    CHECK(strstr(last_notice, "nothing to play") != NULL);
    bgm_player_stop(p);
}

// the songs' own files: FLAC (24-bit, 44.1 kHz), WAV (mono, 96 kHz) and a 5.1 FLAC, each 2 s
static void test_files(const char* dir) {
    char queue_path[512], state_path[512], text[4096];
    snprintf(queue_path, sizeof(queue_path), "%s/game-music-files.txt", dir);
    snprintf(state_path, sizeof(state_path), "%s/game-music-files-state.txt", dir);
    unlink(state_path);
    snprintf(text, sizeof(text),
             "emberly-game-music 1\nstamp 78\nplaying 1\nvolume 100\nrepeat off\nposition_ms 0\n"
             "track 2000\tFlac\t\tfile://%s/d.flac?api_key=x\n"
             "track 2000\tWav\t\tfile://%s/e.wav?api_key=x\n"
             "track 2000\tSurround\t\tfile://%s/f.flac?api_key=x\n",
             dir, dir, dir);
    f_write_file(queue_path, text);
    const size_t before = heard_now();
    opens = 0;
    bgm_player* p = bgm_player_start(&files, queue_path, state_path, 50);
    CHECK(p != NULL);
    bgm_status st;
    WAIT_FOR((bgm_player_status(p, &st), st.loaded && st.playing), 2000);
    WAIT_FOR((bgm_player_status(p, &st), !st.playing), 8000);
    const size_t total = heard_now() - before;
    fprintf(stderr, "  files heard: %zu frames (%.2f s)\n", total, total / 48000.0);
    CHECK(total >= 6 * 48000 && total < 6 * 48000 + 48000);
    CHECK(peak(before + 24000, before + 72000) > 2000);                     // FLAC
    CHECK(peak(before + 2 * 48000 + 24000, before + 3 * 48000 + 24000) > 2000);  // WAV
    CHECK(peak(before + 4 * 48000 + 24000, before + 5 * 48000 + 24000) > 2000);  // 5.1 FLAC
    CHECK(opens == 3);
    bgm_player_stop(p);
}

// Emberly is the remote: a new queue written while the game plays is followed, from Emberly's place
static void test_follow(const char* dir) {
    char queue_path[512], state_path[512], text[4096];
    snprintf(queue_path, sizeof(queue_path), "%s/game-music-follow.txt", dir);
    snprintf(state_path, sizeof(state_path), "%s/game-music-follow-state.txt", dir);
    unlink(state_path);
    snprintf(text, sizeof(text),
             "emberly-game-music 1\nstamp 90\nplaying 1\nvolume 100\nrepeat off\nposition_ms 0\n"
             "track 3000\tAlpha\tArt\tfile://%s/a.mp3?api_key=x\n"
             "track 2000\tBeta\t\tfile://%s/b.mp3?api_key=x\n",
             dir, dir);
    f_write_file(queue_path, text);
    bgm_player* p = bgm_player_start(&files, queue_path, state_path, 50);
    CHECK(p != NULL);
    bgm_status st;
    WAIT_FOR((bgm_player_status(p, &st), st.loaded && st.playing && st.position_ms > 300), 3000);
    CHECK(strstr(last_notice, "Alpha") != NULL);
    // picked in Emberly: Gamma, 1 s in, at volume 60
    snprintf(text, sizeof(text),
             "emberly-game-music 1\nstamp 91\nplaying 1\nvolume 60\nrepeat off\nposition_ms 1000\n"
             "track 2000\tGamma\tArt\tfile://%s/c.mp3?api_key=x\n",
             dir);
    f_write_file(queue_path, text);
    WAIT_FOR(strstr(last_notice, "Gamma") != NULL, 3000);
    CHECK(strstr(last_notice, "Gamma") != NULL);
    WAIT_FOR((bgm_player_status(p, &st), st.count == 1 && st.position_ms >= 1000), 3000);
    CHECK(st.count == 1);
    CHECK(st.volume == 60);
    CHECK(st.position_ms >= 1000);
    // the same queue again (Emberly wrote nothing new): nothing changes
    bgm_player_stop(p);
}

int main(int argc, char** argv) {
    test_queue();
    test_state();
    test_order();
    test_chord();
    test_ring();
    test_resample();
    test_pem();
    if (argc > 1) {
        test_player(argv[1]);
        test_files(argv[1]);
        test_follow(argv[1]);
    }
    free(heard);
    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    printf("bgm tests passed\n");
    return 0;
}
