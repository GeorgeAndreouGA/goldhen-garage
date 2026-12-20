// MEGA's login proof of work ("X-Hashcash"), ported from the behaviour of meganz/sdk src/hashcash.cpp (BSD-2-Clause).
//
// The server sends easiness + a 48-byte token. The message is a 4-byte big-endian nonce followed by the token
// repeated 262144 times (12 MiB). A nonce is accepted when the first 32 bits of SHA-256(message) are <= a threshold
// derived from the easiness. Every attempt hashes 12 MiB, so this is the one place where raw speed matters:
// the blocks after the first repeat with a period of three, so their message schedules are computed once.
#include "hashcash.h"

#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <pthread.h>
#include <atomic>
#include <vector>

namespace {

const uint32_t K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be,
    0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa,
    0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85,
    0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3,
    0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f,
    0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
const uint32_t H0[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};

#define ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))

inline void expand(const uint8_t* p, uint32_t w[64])
{
    for (int i = 0; i < 16; i++) w[i] = (uint32_t)p[4 * i] << 24 | (uint32_t)p[4 * i + 1] << 16 | (uint32_t)p[4 * i + 2] << 8 | p[4 * i + 3];
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
}

// One SHA-256 compression with a ready message schedule.
inline void rounds(uint32_t s[8], const uint32_t w[64])
{
    uint32_t a = s[0], b = s[1], c = s[2], d = s[3], e = s[4], f = s[5], g = s[6], h = s[7];
    for (int i = 0; i < 64; i++) {
        uint32_t t1 = h + (ROR(e, 6) ^ ROR(e, 11) ^ ROR(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i];
        uint32_t t2 = (ROR(a, 2) ^ ROR(a, 13) ^ ROR(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    s[0] += a; s[1] += b; s[2] += c; s[3] += d; s[4] += e; s[5] += f; s[6] += g; s[7] += h;
}

const size_t kTokenBytes = 48;
const size_t kRepeat = 262144;

struct Shared {
    uint8_t first_tail[60];               // token bytes 0..59 of the repeated stream (follow the 4 nonce bytes in block 0)
    uint32_t w_mid[3][64];                // schedules of blocks 1.. (period 3)
    uint32_t w_tail[2][64];               // schedules of the final padded block(s)
    int tail_blocks = 1;
    size_t mid_blocks = 0;                // number of blocks between block 0 and the tail
    uint32_t threshold = 0;
    std::atomic<bool> stop{false};
    std::atomic<uint32_t> found{0};
    std::atomic<bool> have{false};
    std::atomic<uint64_t> attempts{0};
    int nthreads = 1;
    std::function<bool()> cancel;
};

struct Arg { Shared* sh; uint32_t start; };

void* worker(void* p)
{
    Arg* a = (Arg*)p;
    Shared* sh = a->sh;
    uint8_t blk[64];
    memcpy(blk + 4, sh->first_tail, 60);
    uint32_t w0[64];
    for (uint32_t n = a->start; !sh->stop.load(std::memory_order_relaxed); n += (uint32_t)sh->nthreads) {
        blk[0] = (uint8_t)(n >> 24); blk[1] = (uint8_t)(n >> 16); blk[2] = (uint8_t)(n >> 8); blk[3] = (uint8_t)n;
        uint32_t s[8];
        memcpy(s, H0, sizeof(s));
        expand(blk, w0);
        rounds(s, w0);
        size_t full = sh->mid_blocks / 3;
        for (size_t i = 0; i < full; i++) {
            rounds(s, sh->w_mid[0]);
            rounds(s, sh->w_mid[1]);
            rounds(s, sh->w_mid[2]);
        }
        for (size_t i = 0; i < sh->mid_blocks % 3; i++) rounds(s, sh->w_mid[i]);
        for (int i = 0; i < sh->tail_blocks; i++) rounds(s, sh->w_tail[i]);
        sh->attempts.fetch_add(1, std::memory_order_relaxed);
        if (s[0] <= sh->threshold) {
            if (!sh->have.exchange(true)) sh->found.store(n);
            sh->stop.store(true);
            return nullptr;
        }
        if (a->start == 0 && sh->cancel && sh->cancel()) { sh->stop.store(true); return nullptr; }
    }
    return nullptr;
}

} // namespace

uint32_t hashcash_threshold(int easiness)
{
    int e = easiness & 255;
    return (uint32_t)((((e & 63) << 1) + 1) << ((e >> 6) * 7 + 3));
}

bool hashcash_solve(const std::vector<uint8_t>& token, int easiness, int threads, const std::function<bool()>& cancel,
                    std::string& nonce_b64, uint64_t* attempts_out)
{
    if (token.size() != kTokenBytes) return false;
    if (threads < 1) threads = 1;
    if (threads > 16) threads = 16;

    // Message = nonce(4) + token * kRepeat. Build the repeated stream lazily: stream[i] = token[i % 48].
    const size_t total = 4 + kRepeat * kTokenBytes;               // 12582916
    Shared* sh = new Shared();
    sh->nthreads = threads;
    sh->cancel = cancel;
    sh->threshold = hashcash_threshold(easiness);
    auto stream = [&](size_t idx) -> uint8_t { return token[idx % kTokenBytes]; };
    for (size_t i = 0; i < 60; i++) sh->first_tail[i] = stream(i);

    // Blocks b >= 1 cover message bytes [64b, 64b+64) = stream[64b-4 .. 64b+60). Period three in b.
    size_t full_blocks = total / 64;                              // 196608 complete blocks; 4 bytes left over
    size_t rem = total % 64;
    for (int k = 0; k < 3; k++) {
        uint8_t b[64];
        size_t b_index = (size_t)k + 1;
        for (int i = 0; i < 64; i++) b[i] = stream(64 * b_index - 4 + (size_t)i);
        expand(b, sh->w_mid[k]);
    }
    sh->mid_blocks = full_blocks - 1;                             // block 0 is nonce-specific
    // Tail: remaining bytes + 0x80 + zeros + 64-bit bit length.
    uint8_t tail[128];
    memset(tail, 0, sizeof(tail));
    for (size_t i = 0; i < rem; i++) tail[i] = stream(64 * full_blocks - 4 + i);
    tail[rem] = 0x80;
    sh->tail_blocks = (rem + 1 + 8 <= 64) ? 1 : 2;
    size_t tl = (size_t)sh->tail_blocks * 64;
    uint64_t bits = (uint64_t)total * 8;
    for (int i = 0; i < 8; i++) tail[tl - 1 - i] = (uint8_t)(bits >> (8 * i));
    for (int i = 0; i < sh->tail_blocks; i++) expand(tail + 64 * i, sh->w_tail[i]);

    std::vector<pthread_t> th((size_t)threads);
    std::vector<Arg> args((size_t)threads);
    int started = 0;
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 1024 * 1024);   // the console's default thread stack is small
    for (int i = 0; i < threads; i++) {
        args[(size_t)i] = {sh, (uint32_t)i};
        if (pthread_create(&th[(size_t)i], &at, worker, &args[(size_t)i]) != 0) break;
        started++;
    }
    pthread_attr_destroy(&at);
    if (started == 0) { worker(&args[0]); started = 0; }
    for (int i = 0; i < started; i++) pthread_join(th[(size_t)i], nullptr);

    bool ok = sh->have.load();
    if (attempts_out) *attempts_out = sh->attempts.load();
    if (ok) {
        uint32_t n = sh->found.load();
        uint8_t nb[4] = {(uint8_t)(n >> 24), (uint8_t)(n >> 16), (uint8_t)(n >> 8), (uint8_t)n};
        // base64url without padding is what the SDK sends
        static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
        std::string o;
        o += t[nb[0] >> 2];
        o += t[((nb[0] & 3) << 4) | (nb[1] >> 4)];
        o += t[((nb[1] & 15) << 2) | (nb[2] >> 6)];
        o += t[nb[2] & 63];
        o += t[nb[3] >> 2];
        o += t[(nb[3] & 3) << 4];
        nonce_b64 = o;
    }
    delete sh;
    return ok;
}
