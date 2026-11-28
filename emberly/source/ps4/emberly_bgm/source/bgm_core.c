#include "bgm_core.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// ---- text helpers ----

typedef struct {
    const char* at;
    size_t size;
} span;

// The next line of text (without its "\r\n"); 0 at the end.
static int next_line(const char** cursor, const char* end, span* line) {
    if (*cursor >= end) {
        return 0;
    }
    const char* start = *cursor;
    const char* stop = start;
    while (stop < end && *stop != '\n') {
        ++stop;
    }
    *cursor = stop < end ? stop + 1 : end;
    size_t size = (size_t)(stop - start);
    if (size > 0 && start[size - 1] == '\r') {
        --size;
    }
    line->at = start;
    line->size = size;
    return 1;
}

// "key value": the value when the line starts with key and a space
static int value_of(const span* line, const char* key, span* value) {
    const size_t length = strlen(key);
    if (line->size <= length || memcmp(line->at, key, length) != 0 || line->at[length] != ' ') {
        return 0;
    }
    value->at = line->at + length + 1;
    value->size = line->size - length - 1;
    return 1;
}

static uint64_t to_u64(const span* value) {
    uint64_t out = 0;
    for (size_t i = 0; i < value->size; ++i) {
        const char c = value->at[i];
        if (c < '0' || c > '9') {
            break;
        }
        out = out * 10 + (uint64_t)(c - '0');
    }
    return out;
}

static int32_t to_i32(const span* value, int32_t max) {
    const uint64_t raw = to_u64(value);
    return raw > (uint64_t)max ? max : (int32_t)raw;
}

static void copy_field(char* out, size_t size, const char* from, size_t length) {
    if (length >= size) {
        length = size - 1;
        // do not cut a UTF-8 sequence in two
        while (length > 0 && ((unsigned char)from[length] & 0xC0) == 0x80) {
            --length;
        }
    }
    memcpy(out, from, length);
    out[length] = '\0';
}

static int clamp_volume(int32_t volume) { return volume < 0 ? 0 : volume > 100 ? 100 : volume; }

// ---- queue ----

static const char kMagic[] = "emberly-game-music 1";

int bgm_parse_queue(const char* text, size_t size, bgm_queue* out) {
    memset(out, 0, sizeof(*out));
    out->volume = 100;
    const char* end = text + size;
    const char* cursor = text;
    span line;
    if (!next_line(&cursor, end, &line) || line.size != sizeof(kMagic) - 1 || memcmp(line.at, kMagic, line.size)) {
        return -1;
    }
    int tracks = 0;
    for (const char* scan = cursor; next_line(&scan, end, &line);) {
        span value;
        if (value_of(&line, "track", &value)) {
            ++tracks;
        }
    }
    if (tracks > BGM_MAX_TRACKS) {
        tracks = BGM_MAX_TRACKS;
    }
    if (tracks > 0) {
        out->tracks = (bgm_track*)calloc((size_t)tracks, sizeof(bgm_track));
        if (out->tracks == NULL) {
            return -1;
        }
    }
    while (next_line(&cursor, end, &line)) {
        span value;
        if (value_of(&line, "stamp", &value)) {
            out->stamp = to_u64(&value);
        } else if (value_of(&line, "playing", &value)) {
            out->playing = to_u64(&value) != 0;
        } else if (value_of(&line, "needs_signin", &value)) {
            out->needs_signin = to_u64(&value) != 0;
        } else if (value_of(&line, "volume", &value)) {
            out->volume = clamp_volume(to_i32(&value, 100));
        } else if (value_of(&line, "position_ms", &value)) {
            out->position_ms = to_i32(&value, 0x7FFFFFFF);
        } else if (value_of(&line, "repeat", &value)) {
            if (value.size == 3 && memcmp(value.at, "all", 3) == 0) {
                out->repeat = BGM_REPEAT_ALL;
            } else if (value.size == 3 && memcmp(value.at, "one", 3) == 0) {
                out->repeat = BGM_REPEAT_ONE;
            } else {
                out->repeat = BGM_REPEAT_OFF;
            }
        } else if (value_of(&line, "track", &value) && out->count < tracks) {
            // duration \t title \t artist \t url
            const char* fields[4];
            size_t lengths[4];
            int n = 0;
            const char* field = value.at;
            const char* stop = value.at + value.size;
            for (const char* p = value.at; n < 4; ++p) {
                if (p == stop || (*p == '\t' && n < 3)) {
                    fields[n] = field;
                    lengths[n] = (size_t)(p - field);
                    ++n;
                    field = p + 1;
                    if (p == stop) {
                        break;
                    }
                }
            }
            if (n != 4 || lengths[3] == 0 || lengths[3] >= BGM_URL_MAX || memchr(fields[3], '?', lengths[3]) == NULL) {
                continue;  // not a track this plugin can play
            }
            bgm_track* track = &out->tracks[out->count++];
            span duration = {fields[0], lengths[0]};
            track->duration_ms = to_i32(&duration, 0x7FFFFFFF);
            copy_field(track->title, sizeof(track->title), fields[1], lengths[1]);
            copy_field(track->artist, sizeof(track->artist), fields[2], lengths[2]);
            copy_field(track->url, sizeof(track->url), fields[3], lengths[3]);
        }
    }
    if (out->count > 0 && out->tracks != NULL && out->position_ms >= out->tracks[0].duration_ms &&
        out->tracks[0].duration_ms > 0) {
        out->position_ms = 0;
    }
    return 0;
}

void bgm_free_queue(bgm_queue* queue) {
    free(queue->tracks);
    queue->tracks = NULL;
    queue->count = 0;
}

// ---- state ----

int bgm_parse_state(const char* text, size_t size, bgm_state* out) {
    memset(out, 0, sizeof(*out));
    out->volume = -1;
    const char* end = text + size;
    const char* cursor = text;
    span line;
    int seen = 0;
    while (next_line(&cursor, end, &line)) {
        span value;
        if (value_of(&line, "stamp", &value)) {
            out->stamp = to_u64(&value);
            seen = 1;
        } else if (value_of(&line, "index", &value)) {
            out->index = to_i32(&value, BGM_MAX_TRACKS);
        } else if (value_of(&line, "position_ms", &value)) {
            out->position_ms = to_i32(&value, 0x7FFFFFFF);
        } else if (value_of(&line, "playing", &value)) {
            out->playing = to_u64(&value) != 0;
        } else if (value_of(&line, "volume", &value)) {
            out->volume = clamp_volume(to_i32(&value, 100));
        }
    }
    return seen ? 0 : -1;
}

int bgm_format_state(const bgm_state* state, char* buf, size_t size) {
    return snprintf(buf, size, "stamp %llu\nindex %d\nposition_ms %d\nplaying %d\nvolume %d\n",
                    (unsigned long long)state->stamp, state->index, (int)state->position_ms, state->playing ? 1 : 0,
                    state->volume);
}

void bgm_apply_state(const bgm_queue* queue, const bgm_state* state, int* index, int32_t* position_ms, int* playing,
                     int* volume) {
    *index = 0;
    *position_ms = queue->position_ms;
    *playing = queue->playing;
    *volume = queue->volume;
    if (state == NULL || state->stamp != queue->stamp || queue->count == 0) {
        return;
    }
    if (state->index >= 0 && state->index < queue->count) {
        *index = state->index;
        *position_ms = state->position_ms;
        const int32_t duration = queue->tracks[state->index].duration_ms;
        if (duration > 0 && *position_ms >= duration) {
            *position_ms = 0;
        }
    }
    *playing = state->playing;
    if (state->volume >= 0) {
        *volume = state->volume;
    }
}

int bgm_next_index(int index, int count, bgm_repeat repeat, int user) {
    if (count <= 0) {
        return -1;
    }
    if (repeat == BGM_REPEAT_ONE && !user) {
        return index;
    }
    if (index + 1 < count) {
        return index + 1;
    }
    // the last one: Emberly's list wraps for repeat all (and a skip under repeat one)
    return repeat != BGM_REPEAT_OFF ? 0 : -1;
}

int bgm_previous_index(int index, int count, bgm_repeat repeat, int32_t position_ms) {
    if (position_ms > 3000 || count <= 0) {
        return -2;
    }
    if (index > 0) {
        return index - 1;
    }
    return repeat == BGM_REPEAT_ALL && count > 1 ? count - 1 : -2;
}

int bgm_stream_url(const char* url, int32_t position_ms, char* out, size_t size) {
    if (position_ms <= 0) {
        return snprintf(out, size, "%s", url);
    }
    const unsigned long long ticks = (unsigned long long)position_ms * 10000ULL;
    return snprintf(out, size, "%s&StartTimeTicks=%llu", url, ticks);
}

// ---- controller chord ----

bgm_command bgm_chord_feed(bgm_chord* chord, uint32_t* buttons) {
    const uint32_t b = *buttons;
    const uint32_t pressed = b & ~chord->previous;
    chord->previous = b;
    const uint32_t sticks = BGM_PAD_L3 | BGM_PAD_R3;
    const uint32_t pad = BGM_PAD_UP | BGM_PAD_DOWN | BGM_PAD_LEFT | BGM_PAD_RIGHT;
    bgm_command command = BGM_CMD_NONE;
    if ((b & sticks) == sticks) {
        if (!chord->active) {
            chord->active = 1;
            chord->used = 0;
        }
        if (pressed & BGM_PAD_RIGHT) {
            command = BGM_CMD_NEXT;
        } else if (pressed & BGM_PAD_LEFT) {
            command = BGM_CMD_PREVIOUS;
        } else if (pressed & BGM_PAD_UP) {
            command = BGM_CMD_VOLUME_UP;
        } else if (pressed & BGM_PAD_DOWN) {
            command = BGM_CMD_VOLUME_DOWN;
        }
        if (command != BGM_CMD_NONE) {
            chord->used = 1;
        }
        *buttons = b & ~(sticks | pad);
        return command;
    }
    if (chord->active) {
        // the game sees neither stick press nor the pad until both sticks are let go
        *buttons = b & ~(sticks | pad);
        if ((b & sticks) == 0) {
            chord->active = 0;
            if (!chord->used) {
                command = BGM_CMD_TOGGLE;
            }
        }
    }
    return command;
}

// ---- ring ----

int bgm_ring_init(bgm_ring* ring, uint32_t capacity_frames) {
    uint32_t capacity = 1;
    while (capacity < capacity_frames) {
        capacity <<= 1;
    }
    ring->data = (int16_t*)malloc((size_t)capacity * 2 * sizeof(int16_t));
    ring->capacity = ring->data ? capacity : 0;
    ring->head = 0;
    ring->tail = 0;
    return ring->data ? 0 : -1;
}

void bgm_ring_free(bgm_ring* ring) {
    free(ring->data);
    ring->data = NULL;
    ring->capacity = 0;
}

uint32_t bgm_ring_used(const bgm_ring* ring) {
    const uint64_t head = __atomic_load_n(&ring->head, __ATOMIC_ACQUIRE);
    const uint64_t tail = __atomic_load_n(&ring->tail, __ATOMIC_ACQUIRE);
    return (uint32_t)(head - tail);
}

uint32_t bgm_ring_space(const bgm_ring* ring) { return ring->capacity - bgm_ring_used(ring); }

uint32_t bgm_ring_write(bgm_ring* ring, const int16_t* frames, uint32_t count) {
    const uint32_t space = bgm_ring_space(ring);
    if (count > space) {
        count = space;
    }
    const uint64_t head = ring->head;
    for (uint32_t done = 0; done < count;) {
        const uint32_t at = (uint32_t)((head + done) & (ring->capacity - 1));
        uint32_t run = ring->capacity - at;
        if (run > count - done) {
            run = count - done;
        }
        memcpy(ring->data + (size_t)at * 2, frames + (size_t)done * 2, (size_t)run * 2 * sizeof(int16_t));
        done += run;
    }
    __atomic_store_n(&ring->head, head + count, __ATOMIC_RELEASE);
    return count;
}

uint32_t bgm_ring_read(bgm_ring* ring, int16_t* frames, uint32_t count) {
    const uint32_t used = bgm_ring_used(ring);
    if (count > used) {
        count = used;
    }
    const uint64_t tail = ring->tail;
    for (uint32_t done = 0; done < count;) {
        const uint32_t at = (uint32_t)((tail + done) & (ring->capacity - 1));
        uint32_t run = ring->capacity - at;
        if (run > count - done) {
            run = count - done;
        }
        memcpy(frames + (size_t)done * 2, ring->data + (size_t)at * 2, (size_t)run * 2 * sizeof(int16_t));
        done += run;
    }
    __atomic_store_n(&ring->tail, tail + count, __ATOMIC_RELEASE);
    return count;
}

// ---- resampler ----

void bgm_resampler_reset(bgm_resampler* rs, int rate, int channels) {
    memset(rs, 0, sizeof(*rs));
    rs->rate = rate > 0 ? rate : BGM_RATE;
    rs->channels = channels == 1 ? 1 : 2;
}

static void frame_at(const bgm_resampler* rs, const int16_t* in, uint32_t i, int16_t* l, int16_t* r) {
    if (rs->channels == 1) {
        *l = *r = in[i];
    } else {
        *l = in[(size_t)i * 2];
        *r = in[(size_t)i * 2 + 1];
    }
}

uint32_t bgm_resample(bgm_resampler* rs, const int16_t* in, uint32_t frames, int16_t* out, uint32_t max_out) {
    uint32_t written = 0;
    if (frames == 0) {
        return 0;
    }
    if (rs->rate == BGM_RATE) {
        for (uint32_t i = 0; i < frames && written < max_out; ++i, ++written) {
            frame_at(rs, in, i, &out[(size_t)written * 2], &out[(size_t)written * 2 + 1]);
        }
        return written;
    }
    // positions are in 16.16 input frames; index -1 is the previous call's last frame
    const uint32_t step = (uint32_t)(((uint64_t)rs->rate << 16) / BGM_RATE);
    if (!rs->primed) {
        frame_at(rs, in, 0, &rs->last[0], &rs->last[1]);
        rs->primed = 1;
        rs->phase = 1u << 16;  // starts on the first frame itself
    }
    while (written < max_out) {
        const uint32_t whole = rs->phase >> 16;  // 0: between last and in[0]; k: between in[k-1] and in[k]
        if (whole >= frames) {
            break;
        }
        const int32_t frac = (int32_t)(rs->phase & 0xFFFF);
        int16_t al, ar, bl, br;
        if (whole == 0) {
            al = rs->last[0];
            ar = rs->last[1];
        } else {
            frame_at(rs, in, whole - 1, &al, &ar);
        }
        frame_at(rs, in, whole, &bl, &br);
        out[(size_t)written * 2] = (int16_t)(al + (((int32_t)bl - al) * frac >> 16));
        out[(size_t)written * 2 + 1] = (int16_t)(ar + (((int32_t)br - ar) * frac >> 16));
        ++written;
        rs->phase += step;
    }
    frame_at(rs, in, frames - 1, &rs->last[0], &rs->last[1]);
    rs->phase -= frames << 16;
    return written;
}

void bgm_apply_volume(int16_t* frames, uint32_t count, int volume) {
    if (volume >= 100) {
        return;
    }
    if (volume < 0) {
        volume = 0;
    }
    // a curve that sounds even: (v/100)^2
    const int32_t gain = volume * volume * 65536 / 10000;
    for (uint32_t i = 0; i < count * 2; ++i) {
        frames[i] = (int16_t)(((int32_t)frames[i] * gain) >> 16);
    }
}

// ---- PEM ----

static const char kBegin[] = "-----BEGIN CERTIFICATE-----";
static const char kEnd[] = "-----END CERTIFICATE-----";

static const char* find_text(const char* at, const char* end, const char* what) {
    const size_t length = strlen(what);
    for (; at + length <= end; ++at) {
        if (memcmp(at, what, length) == 0) {
            return at;
        }
    }
    return NULL;
}

int bgm_split_pem(const char* text, size_t size, const char** starts, size_t* lengths, int max) {
    const char* end = text + size;
    int count = 0;
    for (const char* at = text; count < max;) {
        const char* begin = find_text(at, end, kBegin);
        if (begin == NULL) {
            break;
        }
        const char* stop = find_text(begin, end, kEnd);
        if (stop == NULL) {
            break;
        }
        stop += sizeof(kEnd) - 1;
        if (stop < end && *stop == '\r') {
            ++stop;
        }
        if (stop < end && *stop == '\n') {
            ++stop;
        }
        starts[count] = begin;
        lengths[count] = (size_t)(stop - begin);
        ++count;
        at = stop;
    }
    return count;
}

static int base64_value(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

size_t bgm_pem_to_der(const char* pem, size_t length, uint8_t* out, size_t max) {
    const char* end = pem + length;
    const char* body = find_text(pem, end, kBegin);
    const char* stop = body ? find_text(body, end, kEnd) : NULL;
    if (body == NULL || stop == NULL) {
        return 0;
    }
    body += sizeof(kBegin) - 1;
    uint32_t bits = 0;
    int have = 0;
    size_t written = 0;
    for (const char* p = body; p < stop; ++p) {
        if (*p == '=') {
            break;
        }
        const int v = base64_value(*p);
        if (v < 0) {
            continue;  // line breaks
        }
        bits = (bits << 6) | (uint32_t)v;
        have += 6;
        if (have >= 8) {
            have -= 8;
            if (written >= max) {
                return 0;
            }
            out[written++] = (uint8_t)(bits >> have);
        }
    }
    return written;
}

long bgm_id3_size(const uint8_t* data, size_t size) {
    if (size < 3) {
        return -1;
    }
    if (data[0] != 'I' || data[1] != 'D' || data[2] != '3') {
        return 0;
    }
    if (size < 10) {
        return -1;
    }
    const long body = ((long)(data[6] & 0x7F) << 21) | ((long)(data[7] & 0x7F) << 14) | ((long)(data[8] & 0x7F) << 7) |
                      (long)(data[9] & 0x7F);
    const long footer = (data[5] & 0x10) ? 10 : 0;
    return 10 + body + footer;
}
