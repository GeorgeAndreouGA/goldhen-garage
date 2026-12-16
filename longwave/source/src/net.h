// Longwave - HTTPS client: BSD sockets + mbedTLS, keep-alive, chunked decoding, streamed responses.
#pragma once

#include "common.h"
#include <functional>
#include <map>
#include <utility>

struct HttpResponse;
struct HttpRequest {
    std::string method = "GET";
    std::string url;                                         // https://host[:port]/path?query (http:// works too)
    std::vector<std::pair<std::string, std::string>> headers;
    const uint8_t* body = nullptr;                           // in-memory request body (may be null)
    size_t body_len = 0;
    // Streamed response: when set, the body is passed here in pieces and resp.body stays empty.
    // Return false to abort the transfer.
    std::function<bool(const uint8_t*, size_t)> on_body;
    // Called while the request body is sent: bytes sent so far, total.
    std::function<void(uint64_t, uint64_t)> on_send_progress;
    // Polled while waiting; return true to abort with err = "cancelled".
    std::function<bool()> cancel;
    // Called once the response head has arrived (resp.status and resp.headers are filled in), before the body.
    // Return false to stop: http_do then returns false with err = "aborted" and the head stays in resp.
    std::function<bool(const HttpResponse&)> on_head;
    std::string user_agent;                                  // default "Longwave/1.0 (PlayStation 4)"
    bool keep_alive = true;                                  // false for streams: one connection, closed when done
    bool insecure = false;                                   // no certificate check
    bool relax_on_cert_error = false;                        // retry without the check when the certificate is rejected
    int timeout_ms = 30000;                                  // per read / write
    size_t max_body = 16u << 20;                             // cap for resp.body when on_body is not set
};

struct HttpResponse {
    int status = 0;
    std::map<std::string, std::string> headers;              // lower-case names
    std::string body;
    std::string header(const std::string& lower_name) const {
        auto it = headers.find(lower_name);
        return it == headers.end() ? std::string() : it->second;
    }
};

// Loads the trusted root certificates (PEM text, e.g. cacert.pem). Call once before the first https request.
// Read the file BEFORE the PS4 sandbox escape: /app0 is not visible afterwards.
bool net_load_ca(const std::string& pem, std::string& err);
// Test builds only: do not verify server certificates.
void net_set_insecure(bool on);
// Drops pooled keep-alive connections.
void net_close_all();

// Performs the request. Returns true if a full HTTP response (any status) was received.
bool http_do(HttpRequest& req, HttpResponse& resp, std::string& err);

// Small helpers
std::string url_encode(const std::string& s);
std::string form_encode(const std::vector<std::pair<std::string, std::string>>& kv);
std::string base64url_encode(const uint8_t* d, size_t n);
bool base64url_decode(const std::string& s, std::vector<uint8_t>& out);
std::string base64_std_encode(const uint8_t* d, size_t n);
// Cryptographically secure random bytes (mbedTLS DRBG).
bool net_random(uint8_t* out, size_t n);
