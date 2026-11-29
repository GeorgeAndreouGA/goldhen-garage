// FLAC and WAV for the in-game player: decoders that pull bytes from the stream (dr_flac, dr_wav), next to the
// MP3 decoder that is fed them. Used when the server sends a song's own file instead of an MP3 of it.
#ifndef BGM_PULL_H
#define BGM_PULL_H

#include <stdint.h>

#define BGM_PULL_FRAMES 1024  // frames per bgm_pull_read: at 8 kHz they become 6144 at 48 kHz

typedef enum { BGM_KIND_UNKNOWN = -1, BGM_KIND_MP3 = 0, BGM_KIND_FLAC = 1, BGM_KIND_WAV = 2 } bgm_kind;

// What the first bytes of a file (after any ID3 tag) are: BGM_KIND_UNKNOWN until there are 4 of them.
bgm_kind bgm_pull_kind(const uint8_t* head, int size);

// more bytes of the stream: the count, 0 at its end, < 0 on an error
typedef int (*bgm_pull_source)(void* ctx, void* buf, int size);

typedef struct bgm_pull bgm_pull;

// A decoder for a FLAC or WAV stream whose first `head_size` bytes were already read. NULL when it is neither or
// its header is broken.
bgm_pull* bgm_pull_open(bgm_kind kind, const uint8_t* head, int head_size, bgm_pull_source source, void* ctx);

// Up to BGM_PULL_FRAMES frames of 16-bit PCM, mono or stereo (more channels: the first two). The frames, 0 at
// the end, < 0 when the stream broke.
int bgm_pull_read(bgm_pull* d, int16_t* out, int* rate, int* channels);

void bgm_pull_close(bgm_pull* d);

#endif
