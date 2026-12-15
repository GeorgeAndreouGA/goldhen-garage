// MEGA login proof of work (X-Hashcash header).
#pragma once
#include <stdint.h>
#include <string>
#include <vector>
#include <functional>

uint32_t hashcash_threshold(int easiness);

// token: the 48 raw bytes behind the 64-character base64url token of the header.
// cancel: optional callback polled from one worker thread (must be thread-safe); true aborts. Returns false when cancelled.
// nonce_b64 is what goes after the token in "X-Hashcash: 1:<token>:<nonce_b64>".
bool hashcash_solve(const std::vector<uint8_t>& token, int easiness, int threads, const std::function<bool()>& cancel,
                    std::string& nonce_b64, uint64_t* attempts_out = nullptr);
