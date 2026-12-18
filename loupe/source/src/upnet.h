// Loupe - the one network thing it does: a small HTTPS GET client (BSD sockets + mbedTLS) for the update lookup.
//
// The update server is signed by Sony's own certificate authority, which no public list carries. Loupe trusts exactly that
// authority (sony_root.h) for https:// addresses and nothing else, so a stranger on the network cannot answer for Sony.
#pragma once

#include <functional>

#include "common.h"

struct UpClient {
    UpClient();
    ~UpClient();
    // GET https://host[:port]/target (or http:// in tests). Keeps the connection for the next call. Returns true when a full
    // response arrived (any status); false with err set otherwise.
    bool get(const std::string& url, int& status, std::string& body, std::string& err, const std::function<bool()>& cancel);
    void close();

private:
    struct Impl;
    Impl* d;
};

// For the tests: do the certificate check against the given leaf (PEM) as the server would present it. Returns "" when the
// certificate chains to Sony's root and carries host, otherwise the reason.
std::string upnet_check_certificate(const std::string& leaf_pem, const std::string& host);
