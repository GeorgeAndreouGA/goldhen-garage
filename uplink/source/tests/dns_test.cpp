// Tests dns.cpp: the wire format (builder + parser, including hostile packets) and the UDP resolver against tests/mock_dns.py.
//   dns_test <mock-dns-port>
#include "../src/dns.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>

static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

static uint64_t ms()
{
    struct timeval tv;
    gettimeofday(&tv, nullptr);
    return (uint64_t)tv.tv_sec * 1000 + tv.tv_usec / 1000;
}

static std::string first(const std::vector<uint32_t>& v) { return v.empty() ? "-" : dns_addr_text(v[0]); }

int main(int argc, char** argv)
{
    // ---- query builder
    std::vector<uint8_t> q;
    CHECK(dns_build_query("g.api.mega.co.nz", 0xBEEF, q), "build");
    const uint8_t want[] = {0xBE, 0xEF, 0x01, 0x00, 0, 1, 0, 0, 0, 0, 0, 0, 1, 'g', 3, 'a', 'p', 'i', 4, 'm', 'e', 'g', 'a', 2, 'c', 'o', 2, 'n', 'z', 0, 0, 1, 0, 1};
    CHECK(q.size() == sizeof(want) && memcmp(q.data(), want, sizeof(want)) == 0, "query bytes (%zu)", q.size());
    CHECK(dns_build_query("example.com.", 1, q) && q.size() == 12 + 1 + 7 + 1 + 3 + 1 + 4, "trailing dot is dropped");
    CHECK(!dns_build_query("", 1, q), "empty name refused");
    CHECK(!dns_build_query("a..b", 1, q), "empty label refused");
    CHECK(!dns_build_query(std::string(64, 'x') + ".com", 1, q), "63+ byte label refused");
    CHECK(!dns_build_query(std::string(300, 'x'), 1, q), "long name refused");

    // ---- parser: hostile input must never crash or read outside the packet
    std::vector<uint32_t> addrs;
    std::string cn, err;
    uint8_t junk[600];
    srand(7);
    for (int round = 0; round < 20000; round++) {
        size_t n = (size_t)(rand() % 200);
        for (size_t i = 0; i < n; i++) junk[i] = (uint8_t)rand();
        if (n > 4 && round % 2) { junk[0] = 0x12; junk[1] = 0x34; junk[2] = 0x81; junk[3] = 0x80; }   // looks like a reply: gets deeper
        if (n > 8 && round % 4 == 1) { junk[4] = 0; junk[5] = 1; junk[6] = 0; junk[7] = (uint8_t)(rand() % 4); }
        dns_parse_reply(junk, n, 0x1234, addrs, cn, err);
    }
    // a compression pointer loop in the answer name and in a CNAME
    {
        uint8_t loop[] = {0x12, 0x34, 0x81, 0x80, 0, 1, 0, 1, 0, 0, 0, 0, 0, 0, 1, 0, 1, 0xC0, 12, 0, 5, 0, 1, 0, 0, 0, 60, 0, 2, 0xC0, 12};
        int r = dns_parse_reply(loop, sizeof(loop), 0x1234, addrs, cn, err);
        CHECK(r == 0, "pointer loop is refused (got %d)", r);
    }

    // ---- the resolver against the mock server
    if (argc < 2) { printf("no mock port: parser tests only\n"); return fails ? 1 : 0; }
    std::string server = std::string("127.0.0.1:") + argv[1];
    setenv("UPLINK_DNS", server.c_str(), 1);

    CHECK(dns_resolve("plain.test", addrs, err) && first(addrs) == "192.0.2.10", "plain: %s (%s)", first(addrs).c_str(), err.c_str());
    CHECK(dns_resolve("PLAIN.test.", addrs, err) && first(addrs) == "192.0.2.10", "case and trailing dot");
    CHECK(dns_resolve("multi.test", addrs, err) && addrs.size() == 3 && first(addrs) == "192.0.2.21", "multi: %zu", addrs.size());
    CHECK(dns_resolve("chain.test", addrs, err) && first(addrs) == "192.0.2.11", "cname + a with compression: %s (%s)", first(addrs).c_str(), err.c_str());
    CHECK(dns_resolve("cnameonly.test", addrs, err) && first(addrs) == "192.0.2.12", "cname followed: %s (%s)", first(addrs).c_str(), err.c_str());
    CHECK(dns_resolve("stray.test", addrs, err) && first(addrs) == "192.0.2.14", "a packet with the wrong id is ignored: %s", first(addrs).c_str());
    CHECK(dns_resolve("10.1.2.3", addrs, err) && first(addrs) == "10.1.2.3", "a dotted quad needs no server");
    CHECK(!dns_resolve("300.1.2.3", addrs, err) || first(addrs) != "300.1.2.3", "300.x is not an address");

    CHECK(!dns_resolve("missing.test", addrs, err) && err.find("does not exist") != std::string::npos, "NXDOMAIN: %s", err.c_str());
    CHECK(!dns_resolve("broken.test", addrs, err) && err.find("server failure") != std::string::npos, "SERVFAIL: %s", err.c_str());
    CHECK(!dns_resolve("nodata.test", addrs, err), "no records");

    uint64_t t = ms();
    bool ok = dns_resolve("flaky.test", addrs, err);
    uint64_t took = ms() - t;
    CHECK(ok && first(addrs) == "192.0.2.13", "a dropped first query is sent again: %s (%s)", first(addrs).c_str(), err.c_str());
    CHECK(took > 2000 && took < 4500, "the retry waits one 2.5 s slice (took %llu ms)", (unsigned long long)took);

    // a cached answer is served without asking again (the mock would have said NXDOMAIN... flaky answers only twice)
    t = ms();
    CHECK(dns_resolve("flaky.test", addrs, err) && ms() - t < 100, "cache");

    // cancelling stops the wait at once
    bool stop = false;
    uint64_t t0 = ms();
    std::function<bool()> cancel = [&]() { return ms() - t0 > 300; };
    t = ms();
    ok = dns_resolve("dead.test", addrs, err, &cancel);
    took = ms() - t;
    (void)stop;
    CHECK(!ok && err == "cancelled" && took < 1000, "cancel: ok=%d err=%s took=%llu", ok, err.c_str(), (unsigned long long)took);

    // nobody listening: a prompt, readable failure
    setenv("UPLINK_DNS", "127.0.0.1:1", 1);
    t = ms();
    ok = dns_resolve("nobody.test", addrs, err);
    took = ms() - t;
    CHECK(!ok && err.find("nobody.test") != std::string::npos && took < 8000, "no server: %s (%llu ms)", err.c_str(), (unsigned long long)took);

    printf(fails ? "dns_test: %d FAILED\n" : "dns_test: all passed\n", fails);
    return fails ? 1 : 0;
}
