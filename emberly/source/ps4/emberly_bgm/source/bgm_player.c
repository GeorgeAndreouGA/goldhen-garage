#include "bgm_player.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MINIMP3_IMPLEMENTATION
#define MINIMP3_NO_STDIO
#include "minimp3.h"
#include "bgm_pull.h"

#define RING_FRAMES (1u << 17)    // about 2.7 s
#define GRAIN 256                 // frames per audio port output
#define IN_SIZE (16 * 1024)       // compressed bytes held for the decoder
#define OUT_FRAMES 8192           // one MP3 frame resampled (1152 samples of 8 kHz become 6912)
#define CLOSE_AFTER_PAUSE_MS 20000
#define SAVE_EVERY_MS 2000  // Emberly picks up from here when it comes back: kept fresh
#define FOLLOW_EVERY_MS 3000  // how often Emberly's queue file is looked at for something new picked there

#define LOAD(x) __atomic_load_n(&(x), __ATOMIC_ACQUIRE)
#define STORE(x, v) __atomic_store_n(&(x), (v), __ATOMIC_RELEASE)

struct bgm_player {
    const bgm_platform* pf;
    char queue_path[256];
    char state_path[256];
    int start_delay_ms;

    void* decode_thread;
    void* audio_thread;
    int quit;
    int exited;  // threads that have returned

    // commands from the controller hook, counted per kind
    int pending[BGM_CMD_VOLUME_DOWN + 1];

    bgm_queue queue;
    int loaded;
    int playing;  // the audio thread outputs while set
    int volume;

    bgm_ring ring;
    int flush_request;  // decode thread: the ring is to be emptied
    int flush_done;     // audio thread: it was
    uint64_t frames_out;

    // what is heard: the track, where it starts in the ring, its position there
    int index;
    uint64_t start_frame;
    int32_t start_ms;
    // the next track already decoding after the heard one (its first frame in the ring)
    int pending_next;
    int next_index;
    uint64_t next_frame;
    // the queue ended: silence once the ring reaches end_frame
    int ending;
    uint64_t end_frame;

    // the stream being decoded
    void* stream;
    int decode_index;
    int failures;  // tries of this track in a row
    int skipped;   // tracks skipped in a row because they would not open
    int restart;  // reopen decode_index at restart_ms with an empty ring
    int32_t restart_ms;
    int eof;       // the stream ended: what `in` holds is decoded, then the next track
    int id3_left;  // bytes of an ID3 tag still to skip (-1: not known yet)
    mp3dec_t mp3;
    bgm_kind kind;   // what the stream is: told by its first bytes
    bgm_pull* pull;  // its FLAC or WAV decoder
    int16_t pull_pcm[BGM_PULL_FRAMES * 2];
    bgm_resampler rs;
    int rs_rate, rs_channels;
    uint8_t in[IN_SIZE];
    int in_size;
    int16_t pcm[MINIMP3_MAX_SAMPLES_PER_FRAME];
    int16_t out[OUT_FRAMES * 2];
    int16_t grain[GRAIN * 2];

    uint64_t paused_since;
    uint64_t last_save;
    uint64_t last_follow;
    int state_dirty;
};

// ---- helpers ----

static int32_t heard_ms(bgm_player* p) {
    const uint64_t tail = LOAD(p->ring.tail);
    const uint64_t played = tail > p->start_frame ? tail - p->start_frame : 0;
    return p->start_ms + (int32_t)(played * 1000 / BGM_RATE);
}

static void notify_track(bgm_player* p, int index) {
    if (index < 0 || index >= p->queue.count) {
        return;
    }
    const bgm_track* t = &p->queue.tracks[index];
    char text[256];
    if (t->artist[0]) {
        snprintf(text, sizeof(text), "\xE2\x99\xAA %s \xE2\x80\x94 %s", t->title, t->artist);
    } else {
        snprintf(text, sizeof(text), "\xE2\x99\xAA %s", t->title);
    }
    p->pf->notify(text);
}

static void save_state(bgm_player* p) {
    if (!p->loaded || p->queue.count == 0) {
        return;
    }
    bgm_state s;
    s.stamp = p->queue.stamp;
    s.index = p->index;
    s.position_ms = heard_ms(p);
    s.playing = LOAD(p->playing);
    s.volume = LOAD(p->volume);
    char text[160];
    bgm_format_state(&s, text, sizeof(text));
    p->pf->write_file(p->state_path, text);
    p->last_save = p->pf->now_ms();
    p->state_dirty = 0;
}

static void close_stream(bgm_player* p) {
    if (p->stream) {
        p->pf->close(p->stream);
        p->stream = NULL;
    }
    bgm_pull_close(p->pull);
    p->pull = NULL;
    p->eof = 0;
}

// Empties the ring: the audio thread does it (it owns the read side) and says so.
static void flush_ring(bgm_player* p) {
    const int request = LOAD(p->flush_request) + 1;
    STORE(p->flush_request, request);
    for (int waited = 0; LOAD(p->flush_done) != request && waited < 500 && !LOAD(p->quit); waited += 2) {
        p->pf->sleep_ms(2);
    }
}

// Plays `index` from `position_ms` now (what is buffered is dropped).
static void jump_to(bgm_player* p, int index, int32_t position_ms) {
    p->restart = 1;
    p->decode_index = index;
    p->restart_ms = position_ms;
    p->failures = 0;
}

// ---- commands ----

static void handle_commands(bgm_player* p) {
    for (int kind = BGM_CMD_TOGGLE; kind <= BGM_CMD_VOLUME_DOWN; ++kind) {
        int times = __atomic_exchange_n(&p->pending[kind], 0, __ATOMIC_ACQ_REL);
        for (; times > 0; --times) {
            if (!p->loaded) {
                continue;  // still waiting for the game to start: the press is dropped
            }
            if (p->queue.count == 0) {
                p->pf->notify(p->queue.needs_signin
                                  ? "Emberly: sign out and in again in Emberly to turn on game music."
                                  : "Emberly: nothing to play. Start some music in Emberly, then the game.");
                continue;
            }
            switch ((bgm_command)kind) {
            case BGM_CMD_TOGGLE:
                if (LOAD(p->playing)) {
                    STORE(p->playing, 0);
                    p->paused_since = p->pf->now_ms();
                    p->pf->notify("Emberly: paused");
                } else {
                    if (p->stream == NULL && !p->restart && !p->pending_next) {
                        jump_to(p, p->index, p->ending ? 0 : heard_ms(p));
                    }
                    p->ending = 0;
                    STORE(p->playing, 1);
                    notify_track(p, p->index);
                }
                break;
            case BGM_CMD_NEXT: {
                const int next = bgm_next_index(p->index, p->queue.count, p->queue.repeat, 1);
                if (next < 0) {
                    p->pf->notify("Emberly: this is the last track");
                    break;
                }
                jump_to(p, next, 0);
                STORE(p->playing, 1);
                notify_track(p, next);
                break;
            }
            case BGM_CMD_PREVIOUS: {
                const int back = bgm_previous_index(p->index, p->queue.count, p->queue.repeat, heard_ms(p));
                const int target = back == -2 ? p->index : back;
                jump_to(p, target, 0);
                STORE(p->playing, 1);
                notify_track(p, target);
                break;
            }
            case BGM_CMD_VOLUME_UP:
            case BGM_CMD_VOLUME_DOWN: {
                int volume = LOAD(p->volume) + (kind == BGM_CMD_VOLUME_UP ? 10 : -10);
                volume = volume < 0 ? 0 : volume > 100 ? 100 : volume;
                STORE(p->volume, volume);
                char text[64];
                snprintf(text, sizeof(text), "Emberly: volume %d%%", volume);
                p->pf->notify(text);
                break;
            }
            default:
                break;
            }
            p->state_dirty = 1;
            p->skipped = 0;
        }
    }
}

// ---- loading the queue ----

static void load_queue(bgm_player* p) {
    long size = 0;
    char* text = p->pf->read_file(p->queue_path, &size);
    if (text == NULL || bgm_parse_queue(text, (size_t)size, &p->queue) != 0) {
        memset(&p->queue, 0, sizeof(p->queue));
    }
    free(text);
    bgm_state state;
    int have_state = 0;
    text = p->pf->read_file(p->state_path, &size);
    if (text != NULL) {
        have_state = bgm_parse_state(text, (size_t)size, &state) == 0;
        free(text);
    }
    int index = 0, playing = 0, volume = 100;
    int32_t position = 0;
    bgm_apply_state(&p->queue, have_state ? &state : NULL, &index, &position, &playing, &volume);
    p->index = index;
    p->start_ms = position;
    STORE(p->volume, volume);
    STORE(p->loaded, 1);
    if (p->queue.count > 0 && playing) {
        jump_to(p, index, position);
        STORE(p->playing, 1);
        notify_track(p, index);
    }
}

// Emberly is the remote: a queue it wrote since (a song, an album, a place picked there while the game waited in
// the background) is played from where Emberly was, as soon as the game runs again.
static uint64_t stamp_of(const char* text, long size) {
    const char* at = text;
    const char* end = text + size;
    while (at < end) {
        if ((size_t)(end - at) > 6 && memcmp(at, "stamp ", 6) == 0) {
            return strtoull(at + 6, NULL, 10);
        }
        const char* line = memchr(at, '\n', (size_t)(end - at));
        if (line == NULL) {
            break;
        }
        at = line + 1;
    }
    return 0;
}

static void follow_emberly(bgm_player* p) {
    long size = 0;
    char* text = p->pf->read_file(p->queue_path, &size);
    if (text == NULL) {
        return;
    }
    const uint64_t stamp = stamp_of(text, size);
    if (stamp == 0 || stamp == p->queue.stamp) {
        free(text);
        return;
    }
    bgm_queue next;
    memset(&next, 0, sizeof(next));
    const int parsed = bgm_parse_queue(text, (size_t)size, &next);
    free(text);
    if (parsed != 0) {
        return;
    }
    close_stream(p);
    flush_ring(p);
    bgm_free_queue(&p->queue);
    p->queue = next;
    p->pending_next = 0;
    p->ending = 0;
    p->skipped = 0;
    p->failures = 0;
    p->restart = 0;
    STORE(p->volume, next.volume);
    p->index = 0;
    p->decode_index = 0;
    p->start_frame = LOAD(p->ring.head);
    p->start_ms = next.position_ms;
    p->state_dirty = 1;
    if (next.count > 0 && next.playing) {
        jump_to(p, 0, next.position_ms);
        STORE(p->playing, 1);
        notify_track(p, 0);
    } else {
        STORE(p->playing, 0);
    }
}

// ---- decoding ----

static void restart_now(bgm_player* p) {
    close_stream(p);
    flush_ring(p);
    p->index = p->decode_index;
    p->start_frame = LOAD(p->ring.head);
    p->start_ms = p->restart_ms;
    p->pending_next = 0;
    p->ending = 0;
    p->restart = 0;
    p->state_dirty = 1;
}

static int open_stream(bgm_player* p, int32_t position_ms) {
    char url[BGM_URL_MAX + 48];
    bgm_stream_url(p->queue.tracks[p->decode_index].url, position_ms, url, sizeof(url));
    int status = 0;
    p->stream = p->pf->open(url, &status);
    if (p->stream == NULL) {
        return status == 401 || status == 403 || status == BGM_STATUS_NO_TRUST ? status : -1;
    }
    p->skipped = 0;
    mp3dec_init(&p->mp3);
    p->in_size = 0;
    p->eof = 0;
    p->id3_left = -1;
    p->kind = BGM_KIND_UNKNOWN;
    p->rs_rate = 0;
    p->rs_channels = 0;
    return 0;
}

static int pull_source(void* ctx, void* buf, int size) {
    bgm_player* p = (bgm_player*)ctx;
    return p->pf->read(p->stream, buf, size);
}

static void to_ring(bgm_player* p, const int16_t* pcm, uint32_t frames, int rate, int channels) {
    if (rate != p->rs_rate || channels != p->rs_channels) {
        p->rs_rate = rate;
        p->rs_channels = channels;
        bgm_resampler_reset(&p->rs, rate, channels);
    }
    const uint32_t out = bgm_resample(&p->rs, pcm, frames, p->out, OUT_FRAMES);
    bgm_ring_write(&p->ring, p->out, out);
}

// Decodes what `in` holds while the ring has room; keeps a partial frame for the next read.
static void decode_buffer(bgm_player* p, int at_end) {
    int offset = 0;
    if (p->id3_left < 0) {
        const long tag = bgm_id3_size(p->in, (size_t)p->in_size);
        if (tag < 0 && !at_end) {
            return;  // need more bytes to tell
        }
        p->id3_left = tag < 0 ? 0 : (int)tag;
    }
    if (p->id3_left > 0) {
        const int skip = p->id3_left < p->in_size ? p->id3_left : p->in_size;
        offset += skip;
        p->id3_left -= skip;
    }
    if (p->id3_left == 0 && p->kind == BGM_KIND_UNKNOWN) {
        const bgm_kind kind = bgm_pull_kind(p->in + offset, p->in_size - offset);
        if (kind == BGM_KIND_UNKNOWN && !at_end) {
            memmove(p->in, p->in + offset, (size_t)(p->in_size - offset));
            p->in_size -= offset;
            return;  // need more bytes to tell
        }
        p->kind = kind == BGM_KIND_UNKNOWN ? BGM_KIND_MP3 : kind;
        if (p->kind != BGM_KIND_MP3) {
            // the song's own FLAC or WAV file: its decoder reads the stream from here on
            p->pull = bgm_pull_open(p->kind, p->in + offset, p->in_size - offset, pull_source, p);
            p->in_size = 0;
            if (p->pull == NULL) {
                p->eof = 1;  // a file it cannot play: the next track
            }
            return;
        }
    }
    int no_frame = 0;
    // minimp3 checks a frame against the ones after it: give it plenty (a short buffer makes it skip frames)
    while (offset < p->in_size && (at_end || p->in_size - offset >= IN_SIZE / 2) &&
           bgm_ring_space(&p->ring) >= OUT_FRAMES) {
        mp3dec_frame_info_t info;
        const int samples = mp3dec_decode_frame(&p->mp3, p->in + offset, p->in_size - offset, p->pcm, &info);
        if (info.frame_bytes == 0) {
            no_frame = 1;
            if (at_end) {
                offset = p->in_size;  // the rest is no frame
            }
            break;
        }
        offset += info.frame_bytes;
        if (samples <= 0) {
            continue;
        }
        to_ring(p, p->pcm, (uint32_t)samples, info.hz, info.channels);
    }
    if (no_frame && offset == 0 && p->in_size == IN_SIZE) {
        p->in_size = 0;  // a full buffer without one frame: not MP3, drop it
        return;
    }
    if (offset > 0) {
        memmove(p->in, p->in + offset, (size_t)(p->in_size - offset));
        p->in_size -= offset;
    }
}

// The decoded track's stream ended: the next one decodes behind it (the ring plays on without a gap).
static void track_ended(bgm_player* p) {
    close_stream(p);
    const int next = bgm_next_index(p->decode_index, p->queue.count, p->queue.repeat, 0);
    if (next < 0) {
        p->ending = 1;
        p->end_frame = LOAD(p->ring.head);
        return;
    }
    p->pending_next = 1;
    p->next_index = next;
    p->next_frame = LOAD(p->ring.head);
    p->decode_index = next;
    p->failures = 0;
}

static void follow_audio(bgm_player* p) {
    const uint64_t tail = LOAD(p->ring.tail);
    if (p->pending_next && tail >= p->next_frame) {
        p->pending_next = 0;
        p->index = p->next_index;
        p->start_frame = p->next_frame;
        p->start_ms = 0;
        p->state_dirty = 1;
        notify_track(p, p->index);
    }
    if (p->ending && tail >= p->end_frame) {
        p->ending = 0;
        STORE(p->playing, 0);
        p->index = 0;
        p->start_frame = tail;
        p->start_ms = 0;
        p->decode_index = 0;
        p->state_dirty = 1;
        p->pf->notify("Emberly: the queue has ended");
    }
}

static void decode_main(void* arg) {
    bgm_player* p = (bgm_player*)arg;
    for (int waited = 0; waited < p->start_delay_ms && !LOAD(p->quit); waited += 50) {
        p->pf->sleep_ms(50);
    }
    if (LOAD(p->quit)) {
        __atomic_add_fetch(&p->exited, 1, __ATOMIC_ACQ_REL);
        return;
    }
    load_queue(p);
    while (!LOAD(p->quit)) {
        handle_commands(p);
        follow_audio(p);
        const uint64_t now = p->pf->now_ms();
        if (now - p->last_follow > FOLLOW_EVERY_MS) {
            p->last_follow = now;
            follow_emberly(p);
        }
        if (p->state_dirty || (LOAD(p->playing) && now - p->last_save > SAVE_EVERY_MS)) {
            save_state(p);
        }
        if (p->queue.count == 0) {
            p->pf->sleep_ms(50);
            continue;
        }
        if (!LOAD(p->playing)) {
            if (p->stream && now - p->paused_since > CLOSE_AFTER_PAUSE_MS) {
                // the server would drop it anyway: play on from here later
                const int32_t at = heard_ms(p);
                close_stream(p);
                jump_to(p, p->index, at);
            }
            p->pf->sleep_ms(30);
            continue;
        }
        if (p->restart) {
            restart_now(p);
        }
        if (p->ending || (p->stream == NULL && p->pending_next)) {
            p->pf->sleep_ms(20);  // the last track plays out, or the next one waits for the heard one
            continue;
        }
        if (p->stream == NULL) {
            const int32_t from = p->decode_index == p->index ? p->start_ms : 0;
            const int opened = open_stream(p, from);
            if (opened == 401 || opened == 403 || opened == BGM_STATUS_NO_TRUST) {
                // no use trying again: the server refused the plugin's sign-in, or it cannot be checked
                STORE(p->playing, 0);
                p->failures = 0;
                jump_to(p, p->index, heard_ms(p));
                p->pf->notify(opened == BGM_STATUS_NO_TRUST
                                  ? "Emberly: the server's certificate cannot be checked. Play some music in Emberly "
                                    "once, then try again."
                                  : "Emberly: game music was signed out on the server. Sign in again in Emberly.");
                continue;
            }
            if (opened != 0) {
                if (++p->failures >= 3) {  // three tries, then the next track; none of them: give up
                    const int next = bgm_next_index(p->decode_index, p->queue.count, p->queue.repeat, 1);
                    if (next < 0 || ++p->skipped >= p->queue.count) {
                        STORE(p->playing, 0);
                        p->pf->notify("Emberly: the server cannot be reached");
                        p->skipped = 0;
                        jump_to(p, p->index, heard_ms(p));
                    } else {
                        jump_to(p, next, 0);
                    }
                }
                p->pf->sleep_ms(1000);
                continue;
            }
        }
        if (bgm_ring_space(&p->ring) < OUT_FRAMES) {
            p->pf->sleep_ms(10);
            continue;
        }
        if (p->pull != NULL) {
            int rate = 0, channels = 0;
            const int frames = bgm_pull_read(p->pull, p->pull_pcm, &rate, &channels);
            if (frames > 0) {
                to_ring(p, p->pull_pcm, (uint32_t)frames, rate, channels);
                continue;
            }
            if (frames == 0) {
                p->failures = 0;
                track_ended(p);
                continue;
            }
            // the connection dropped: open it again (an own file starts over: the server cannot seek in it)
            const int32_t at = p->decode_index == p->index ? heard_ms(p) : 0;
            close_stream(p);
            if (p->decode_index != p->index) {
                p->pending_next = 0;
            }
            jump_to(p, p->index, at);
            p->pf->sleep_ms(500);
            continue;
        }
        if (p->eof) {
            decode_buffer(p, 1);
            if (p->in_size == 0) {
                p->failures = 0;
                track_ended(p);
            }
            continue;
        }
        const int got = p->pf->read(p->stream, p->in + p->in_size, IN_SIZE - p->in_size);
        if (got < 0) {
            // the connection dropped: open it again where the music is
            const int32_t at = p->decode_index == p->index ? heard_ms(p) : 0;
            close_stream(p);
            if (p->decode_index != p->index) {
                p->pending_next = 0;  // decode the next track again from its start once the heard one ends
            }
            jump_to(p, p->index, at);
            p->pf->sleep_ms(500);
            continue;
        }
        p->in_size += got;
        if (got == 0) {
            p->eof = 1;  // decoded to the end on the next turns
            continue;
        }
        decode_buffer(p, 0);
    }
    close_stream(p);
    save_state(p);
    __atomic_add_fetch(&p->exited, 1, __ATOMIC_ACQ_REL);
}

// ---- audio ----

static void audio_main(void* arg) {
    bgm_player* p = (bgm_player*)arg;
    int port = -1;
    while (!LOAD(p->quit)) {
        const int request = LOAD(p->flush_request);
        if (request != LOAD(p->flush_done)) {
            STORE(p->ring.tail, LOAD(p->ring.head));
            STORE(p->flush_done, request);
        }
        if (!LOAD(p->playing)) {
            p->pf->sleep_ms(10);
            continue;
        }
        if (port < 0) {
            if (bgm_ring_used(&p->ring) < GRAIN) {
                p->pf->sleep_ms(10);  // no port held for silence: only once there is music to play
                continue;
            }
            port = p->pf->audio_open();
            if (port < 0) {
                p->pf->sleep_ms(1000);
                continue;
            }
        }
        const uint32_t got = bgm_ring_read(&p->ring, p->grain, GRAIN);
        if (got < GRAIN) {
            memset(p->grain + got * 2, 0, (GRAIN - got) * 2 * sizeof(int16_t));
        }
        bgm_apply_volume(p->grain, GRAIN, LOAD(p->volume));
        p->pf->audio_output(port, p->grain);
        __atomic_add_fetch(&p->frames_out, got, __ATOMIC_RELAXED);
    }
    if (port >= 0) {
        p->pf->audio_close(port);
    }
    __atomic_add_fetch(&p->exited, 1, __ATOMIC_ACQ_REL);
}

// ---- public ----

bgm_player* bgm_player_start(const bgm_platform* platform, const char* queue_path, const char* state_path,
                             int start_delay_ms) {
    bgm_player* p = (bgm_player*)calloc(1, sizeof(bgm_player));
    if (p == NULL) {
        return NULL;
    }
    if (bgm_ring_init(&p->ring, RING_FRAMES) != 0) {
        free(p);
        return NULL;
    }
    p->pf = platform;
    snprintf(p->queue_path, sizeof(p->queue_path), "%s", queue_path);
    snprintf(p->state_path, sizeof(p->state_path), "%s", state_path);
    p->start_delay_ms = start_delay_ms;
    p->volume = 100;
    p->audio_thread = platform->thread_start(audio_main, p, "EmberlyAudio");
    p->decode_thread = platform->thread_start(decode_main, p, "EmberlyMusic");
    if (p->audio_thread == NULL || p->decode_thread == NULL) {
        bgm_player_stop(p);
        return NULL;
    }
    return p;
}

void bgm_player_detach(bgm_player* p, int wait_ms) {
    if (p == NULL) {
        return;
    }
    STORE(p->quit, 1);
    const int threads = (p->decode_thread != NULL) + (p->audio_thread != NULL);
    for (int waited = 0; LOAD(p->exited) < threads && waited < wait_ms; waited += 10) {
        p->pf->sleep_ms(10);
    }
    if (LOAD(p->exited) >= threads) {
        bgm_player_stop(p);
    }
}

void bgm_player_command(bgm_player* p, bgm_command command) {
    if (p != NULL && command > BGM_CMD_NONE && command <= BGM_CMD_VOLUME_DOWN) {
        __atomic_add_fetch(&p->pending[command], 1, __ATOMIC_ACQ_REL);
    }
}

void bgm_player_stop(bgm_player* p) {
    if (p == NULL) {
        return;
    }
    STORE(p->quit, 1);
    if (p->decode_thread) {
        p->pf->thread_join(p->decode_thread);
    }
    if (p->audio_thread) {
        p->pf->thread_join(p->audio_thread);
    }
    bgm_free_queue(&p->queue);
    bgm_ring_free(&p->ring);
    free(p);
}

void bgm_player_status(bgm_player* p, bgm_status* out) {
    out->loaded = LOAD(p->loaded);
    out->count = p->queue.count;
    out->playing = LOAD(p->playing);
    out->index = p->index;
    out->position_ms = heard_ms(p);
    out->volume = LOAD(p->volume);
    out->frames_out = __atomic_load_n(&p->frames_out, __ATOMIC_RELAXED);
}
