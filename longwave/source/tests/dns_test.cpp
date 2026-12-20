// Host name lookup test (desktop build only), against tests/mock_dns.py:
//   dns_test NAME [NAME...]   looks each name up in turn, prints "NAME OK a.b.c.d,..." or "NAME FAIL why" (LONGWAVE_DNS=127.0.0.1:PORT)
//   dns_test --fuzz           feeds the answer parser every truncation and a lot of damaged copies of real answers: it must not crash
#include "../src/dns.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fuzz()
{
    // a real-looking answer: question, CNAME (pointer), two A records (pointer)
    std::vector<uint8_t> q;
    dns_build_query("www.example.com", 0x1234, q);
    std::vector<uint8_t> a = q;
    a[2] = 0x81; a[3] = 0x80;              // response, recursion available
    a[7] = 3;                              // three answers
    auto rr = [&](int type, std::vector<uint8_t> data) {
        a.push_back(0xC0); a.push_back(0x0C);
        a.push_back(0); a.push_back((uint8_t)type); a.push_back(0); a.push_back(1);
        a.push_back(0); a.push_back(0); a.push_back(1); a.push_back(0x2C);
        a.push_back(0); a.push_back((uint8_t)data.size());
        a.insert(a.end(), data.begin(), data.end());
    };
    rr(5, {3, 'c', 'd', 'n', 0xC0, 0x10});
    rr(1, {93, 184, 216, 34});
    rr(1, {93, 184, 216, 35});
    std::vector<uint32_t> out;
    int rc = 0;
    if (dns_parse_reply(a.data(), a.size(), 0x1234, out, rc) != 0 || out.size() != 2 || dns_ip_str(out[1]) != "93.184.216.35") {
        printf("FAIL the whole answer did not parse (%zu addresses)\n", out.size());
        return 1;
    }
    if (dns_parse_reply(a.data(), a.size(), 0x4321, out, rc) == 0) { printf("FAIL an answer to another question was accepted\n"); return 1; }
    long parsed = 0, refused = 0;
    for (size_t n = 0; n <= a.size(); n++) {                    // every truncation
        std::vector<uint8_t> t(a.begin(), a.begin() + n);
        int r = dns_parse_reply(t.data(), t.size(), 0x1234, out, rc);
        r == 0 ? parsed++ : refused++;
    }
    srand(7);
    for (int i = 0; i < 200000; i++) {                          // damaged copies
        std::vector<uint8_t> t = a;
        int flips = 1 + rand() % 6;
        for (int f = 0; f < flips; f++) t[rand() % t.size()] = (uint8_t)rand();
        if (rand() % 4 == 0) t.resize(rand() % (t.size() + 1));
        int r = dns_parse_reply(t.data(), t.size(), 0x1234, out, rc);
        r == 0 ? parsed++ : refused++;
    }
    for (int i = 0; i < 100000; i++) {                          // pure noise
        std::vector<uint8_t> t(rand() % 80);
        for (auto& b : t) b = (uint8_t)rand();
        if (t.size() > 3) { t[0] = 0x12; t[1] = 0x34; t[2] |= 0x80; }
        dns_parse_reply(t.data(), t.size(), 0x1234, out, rc);
    }
    printf("fuzz OK (%ld parsed, %ld refused)\n", parsed, refused);
    // names that cannot be asked
    std::vector<uint8_t> x;
    bool bad = dns_build_query("", 1, x) || dns_build_query("a..b", 1, x) || dns_build_query(std::string(64, 'a') + ".com", 1, x) ||
               dns_build_query("sp ace.com", 1, x) || dns_build_query(std::string(300, 'a'), 1, x);
    if (bad) { printf("FAIL a bad host name was accepted\n"); return 1; }
    if (!dns_build_query("example.com.", 1, x)) { printf("FAIL a name with a trailing dot was refused\n"); return 1; }
    printf("names OK\n");
    return 0;
}

int main(int argc, char** argv)
{
    if (argc >= 2 && !strcmp(argv[1], "--fuzz")) return fuzz();
    int bad = 0;
    for (int i = 1; i < argc; i++) {
        std::vector<uint32_t> a;
        std::string err;
        if (dns_lookup(argv[i], a, err, nullptr)) {
            std::string s;
            for (size_t k = 0; k < a.size(); k++) s += (k ? "," : "") + dns_ip_str(a[k]);
            printf("%s OK %s\n", argv[i], s.c_str());
        } else {
            printf("%s FAIL %s\n", argv[i], err.c_str());
            bad++;
        }
    }
    return bad ? 1 : 0;
}
