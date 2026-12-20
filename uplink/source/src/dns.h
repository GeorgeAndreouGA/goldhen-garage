// Uplink - host name lookup that works on a real PS4.
//
// The OpenOrbis libc.a getaddrinfo() cannot resolve names on the console: musl's resolver opens its UDP socket with
// socket(AF_INET, SOCK_DGRAM|SOCK_CLOEXEC|SOCK_NONBLOCK, 0) using the Linux flag values, which the FreeBSD-based PS4
// kernel rejects, so every lookup ends in EAI_SYSTEM ("System error"). This module asks the console's DNS servers itself
// over a plain UDP socket and falls back to Sony's own resolver (sceNetResolver). Every step is written to the log.
#pragma once

#include "common.h"
#include <functional>
#include <stdint.h>
#include <vector>

// IPv4 addresses of `host`, in network byte order (the value of in_addr.s_addr), best first. A dotted-quad is returned as is.
// Answers are cached for a few minutes. `cancel` is polled while waiting. On failure err says which step failed and why.
bool dns_resolve(const std::string& host, std::vector<uint32_t>& addrs, std::string& err, const std::function<bool()>* cancel = nullptr);

// Writes the console's DNS servers to the log (once per call); used at start-up and after a failed lookup.
void dns_log_servers();

// "93.184.216.34" for an address from dns_resolve().
std::string dns_addr_text(uint32_t addr_be);

// Host test builds: UPLINK_DNS=<ip>[:<port>] makes the UDP resolver ask that server (tests/mock_dns.py); without it the host's getaddrinfo is used.
// The pure parts, exposed for the tests:
bool dns_build_query(const std::string& host, uint16_t id, std::vector<uint8_t>& out);
// Parses one reply. Returns 1 = answer with addresses (in addrs), 2 = answer with only a CNAME (name in cname),
// -1 = the name does not exist, 0 = the server failed or has no address (err set), 3 = not the answer to our query (ignore it).
int dns_parse_reply(const uint8_t* d, size_t n, uint16_t id, std::vector<uint32_t>& addrs, std::string& cname, std::string& err);
