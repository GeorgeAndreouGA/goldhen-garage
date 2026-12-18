// Loupe - SHA-256 and HMAC-SHA-256 (no library: the same code runs on the console and in the tests).
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string>

struct Sha256 {
    uint32_t h[8];
    uint8_t buf[64];
    uint64_t total;
    size_t fill;
    Sha256() { init(); }
    void init();
    void update(const void* data, size_t n);
    void final(uint8_t out[32]);
};

std::string to_hex(const uint8_t* d, size_t n);
// out = HMAC-SHA-256(key, msg)
void hmac_sha256(const uint8_t* key, size_t key_len, const uint8_t* msg, size_t msg_len, uint8_t out[32]);
