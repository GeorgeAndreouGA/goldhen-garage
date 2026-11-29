#include "bgm_pull.h"

#include <stdlib.h>
#include <string.h>

#define DRFLAC_ASSERT(x) ((void)0)
#define DRWAV_ASSERT(x) ((void)0)
#define DR_FLAC_NO_STDIO
#define DR_FLAC_NO_OGG
#define DR_WAV_NO_STDIO
#define DR_FLAC_IMPLEMENTATION
#include "dr_flac.h"
#define DR_WAV_IMPLEMENTATION
#include "dr_wav.h"

struct bgm_pull {
    bgm_kind kind;
    drflac* flac;
    drwav wav;
    int wav_open;
    bgm_pull_source source;
    void* ctx;
    uint8_t* head;  // the bytes read before the decoder existed: handed out first
    int head_size, head_used;
    int64_t cursor;  // bytes handed to the decoder
    int broken;
    int16_t pcm[BGM_PULL_FRAMES * 8];  // up to eight channels
};

bgm_kind bgm_pull_kind(const uint8_t* head, int size) {
    if (size < 4) {
        return BGM_KIND_UNKNOWN;
    }
    if (memcmp(head, "fLaC", 4) == 0) {
        return BGM_KIND_FLAC;
    }
    if (memcmp(head, "RIFF", 4) == 0 || memcmp(head, "RF64", 4) == 0 || memcmp(head, "riff", 4) == 0 ||
        memcmp(head, "BW64", 4) == 0) {
        return BGM_KIND_WAV;
    }
    return BGM_KIND_MP3;
}

static size_t pull(void* user, void* out, size_t size) {
    bgm_pull* d = (bgm_pull*)user;
    size_t done = 0;
    if (d->head_used < d->head_size) {
        size_t n = (size_t)(d->head_size - d->head_used);
        n = n < size ? n : size;
        memcpy(out, d->head + d->head_used, n);
        d->head_used += (int)n;
        done = n;
    }
    while (done < size && !d->broken) {
        const size_t want = size - done > 65536 ? 65536 : size - done;
        const int got = d->source(d->ctx, (uint8_t*)out + done, (int)want);
        if (got < 0) {
            d->broken = 1;
            break;
        }
        if (got == 0) {
            break;
        }
        done += (size_t)got;
    }
    d->cursor += (int64_t)done;
    return done;
}

// A stream goes only forward: a seek ahead reads and drops the bytes, one back fails.
static int skip_to(bgm_pull* d, int64_t target) {
    uint8_t junk[1024];
    while (d->cursor < target) {
        const int64_t left = target - d->cursor;
        const size_t n = left < (int64_t)sizeof(junk) ? (size_t)left : sizeof(junk);
        if (pull(d, junk, n) != n) {
            return 0;
        }
    }
    return d->cursor == target;
}

static drflac_bool32 flac_seek(void* user, int offset, drflac_seek_origin origin) {
    bgm_pull* d = (bgm_pull*)user;
    if (origin == DRFLAC_SEEK_SET) return skip_to(d, offset);
    if (origin == DRFLAC_SEEK_CUR) return skip_to(d, d->cursor + offset);
    return DRFLAC_FALSE;
}
static drflac_bool32 flac_tell(void* user, drflac_int64* at) {
    *at = ((bgm_pull*)user)->cursor;
    return DRFLAC_TRUE;
}
static drwav_bool32 wav_seek(void* user, int offset, drwav_seek_origin origin) {
    bgm_pull* d = (bgm_pull*)user;
    if (origin == DRWAV_SEEK_SET) return skip_to(d, offset);
    if (origin == DRWAV_SEEK_CUR) return skip_to(d, d->cursor + offset);
    return DRWAV_FALSE;
}
static drwav_bool32 wav_tell(void* user, drwav_int64* at) {
    *at = ((bgm_pull*)user)->cursor;
    return DRWAV_TRUE;
}

bgm_pull* bgm_pull_open(bgm_kind kind, const uint8_t* head, int head_size, bgm_pull_source source, void* ctx) {
    if (kind != BGM_KIND_FLAC && kind != BGM_KIND_WAV) {
        return NULL;
    }
    bgm_pull* d = (bgm_pull*)calloc(1, sizeof(bgm_pull));
    if (d == NULL) {
        return NULL;
    }
    d->kind = kind;
    d->source = source;
    d->ctx = ctx;
    if (head_size > 0) {
        d->head = (uint8_t*)malloc((size_t)head_size);
        if (d->head == NULL) {
            free(d);
            return NULL;
        }
        memcpy(d->head, head, (size_t)head_size);
        d->head_size = head_size;
    }
    if (kind == BGM_KIND_FLAC) {
        d->flac = drflac_open(pull, flac_seek, flac_tell, d, NULL);
        if (d->flac == NULL || d->flac->channels == 0 || d->flac->channels > 8 || d->flac->sampleRate == 0) {
            bgm_pull_close(d);
            return NULL;
        }
    } else {
        // no seeking back for chunks after the audio: a sequential read of the header is enough to play
        if (!drwav_init_ex(&d->wav, pull, wav_seek, wav_tell, NULL, d, NULL, DRWAV_SEQUENTIAL, NULL)) {
            bgm_pull_close(d);
            return NULL;
        }
        d->wav_open = 1;
        if (d->wav.channels == 0 || d->wav.channels > 8 || d->wav.sampleRate == 0) {
            bgm_pull_close(d);
            return NULL;
        }
    }
    return d;
}

int bgm_pull_read(bgm_pull* d, int16_t* out, int* rate, int* channels) {
    unsigned ch;
    drflac_uint64 got;
    if (d->kind == BGM_KIND_FLAC) {
        ch = d->flac->channels;
        *rate = (int)d->flac->sampleRate;
        got = drflac_read_pcm_frames_s16(d->flac, BGM_PULL_FRAMES, d->pcm);
    } else {
        ch = d->wav.channels;
        *rate = (int)d->wav.sampleRate;
        got = drwav_read_pcm_frames_s16(&d->wav, BGM_PULL_FRAMES, d->pcm);
    }
    if (got == 0) {
        return d->broken ? -1 : 0;
    }
    *channels = ch == 1 ? 1 : 2;
    for (drflac_uint64 i = 0; i < got; ++i) {
        out[i * (unsigned)*channels] = d->pcm[i * ch];
        if (ch > 1) {
            out[i * 2 + 1] = d->pcm[i * ch + 1];
        }
    }
    return (int)got;
}

void bgm_pull_close(bgm_pull* d) {
    if (d == NULL) {
        return;
    }
    if (d->flac) drflac_close(d->flac);
    if (d->wav_open) drwav_uninit(&d->wav);
    free(d->head);
    free(d);
}
