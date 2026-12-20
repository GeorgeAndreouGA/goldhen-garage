// Longwave - host name lookup.
//
// The C library's getaddrinfo() fails on the console ("System error"): its resolver opens its sockets with Linux flag values the
// PlayStation kernel refuses (see socketfix.cpp). So the lookup is done here, in steps that do not depend on each other, and every
// step is written to the log so a failure says which one broke.
#pragma once

#include "common.h"
#include <functional>
#include <vector>

// IPv4 addresses of `host`, in network byte order, best first. Steps, on the console:
//   1. a dotted address needs no lookup, and a name looked up in the last ten minutes comes from memory;
//   2. our own DNS question (UDP, port 53) to the DNS servers the console is set up with;
//   3. libSceNet's resolver, the one the system's own apps use;
//   4. the C library's getaddrinfo();
//   5. the same question to the router, then to public DNS servers (only reached when the console's own servers stay silent).
// `cancel` is polled while waiting. On failure err says what happened, short enough to show on screen.
bool dns_lookup(const std::string& host, std::vector<uint32_t>& addrs, std::string& err, const std::function<bool()>* cancel);

// "192.168.1.1" for log lines.
std::string dns_ip_str(uint32_t addr_net_order);

// Exposed for the tests: builds the question for an A record and reads an answer.
bool dns_build_query(const std::string& host, uint16_t id, std::vector<uint8_t>& out);
// 0 = parsed (addrs may be empty), -1 = malformed or not the answer to `id`. rcode is the server's result code (3 = no such name).
int dns_parse_reply(const uint8_t* p, size_t n, uint16_t id, std::vector<uint32_t>& addrs, int& rcode);
