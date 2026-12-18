#include "sfo.h"

#include <string.h>
#include <stdlib.h>

static uint32_t rd32(const unsigned char* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }
static uint16_t rd16(const unsigned char* p) { return (uint16_t)(p[0] | (p[1] << 8)); }

bool sfo_string(const std::string& d, const char* key, std::string& out)
{
    if (d.size() < 20) return false;
    const unsigned char* b = (const unsigned char*)d.data();
    if (memcmp(b, "\0PSF", 4) != 0) return false;
    uint32_t keys = rd32(b + 8), data = rd32(b + 12), n = rd32(b + 16);
    for (uint32_t i = 0; i < n && i < 512; i++) {
        size_t e = 20 + (size_t)i * 16;
        if (e + 16 > d.size()) return false;
        uint16_t koff = rd16(b + e);
        uint32_t len = rd32(b + e + 4), doff = rd32(b + e + 12);
        size_t kp = (size_t)keys + koff;
        if (kp >= d.size()) return false;
        if (memchr(b + kp, 0, d.size() - kp) == nullptr) return false;   // key not terminated inside the file
        if (strcmp((const char*)b + kp, key) != 0) continue;
        size_t dp = (size_t)data + doff;
        if (dp + len > d.size()) return false;
        out.assign((const char*)b + dp, len);
        while (!out.empty() && out.back() == 0) out.pop_back();
        return true;
    }
    return false;
}

bool sfo_uint(const std::string& d, const char* key, uint32_t& out)
{
    if (d.size() < 20) return false;
    const unsigned char* b = (const unsigned char*)d.data();
    if (memcmp(b, "\0PSF", 4) != 0) return false;
    uint32_t keys = rd32(b + 8), data = rd32(b + 12), n = rd32(b + 16);
    for (uint32_t i = 0; i < n && i < 512; i++) {
        size_t e = 20 + (size_t)i * 16;
        if (e + 16 > d.size()) return false;
        uint16_t koff = rd16(b + e), fmt = rd16(b + e + 2);
        uint32_t len = rd32(b + e + 4), doff = rd32(b + e + 12);
        size_t kp = (size_t)keys + koff;
        if (kp >= d.size()) return false;
        if (strcmp((const char*)b + kp, key) != 0) continue;
        size_t dp = (size_t)data + doff;
        if (fmt != 0x0404 || len != 4 || dp + 4 > d.size()) return false;
        out = rd32(b + dp);
        return true;
    }
    return false;
}

std::string fw_text(uint32_t v)
{
    if (!v) return "";
    unsigned major = (v >> 24) & 0xff, minor = (v >> 16) & 0xff;
    // BCD: 0x09 0x00 = 9.00. A byte that is not valid BCD is shown as plain hex digits.
    auto bcd = [](unsigned b) { return ((b >> 4) & 15) * 10 + (b & 15); };
    return strf("%u.%02u", bcd(major), bcd(minor));
}

int version_num(const std::string& v)
{
    if (v.empty()) return -1;
    char* end = nullptr;
    long a = strtol(v.c_str(), &end, 10);
    if (end == v.c_str()) return -1;
    long b = 0;
    if (*end == '.') b = strtol(end + 1, nullptr, 10);
    if (a < 0 || a > 999 || b < 0 || b > 99) return -1;
    return (int)(a * 100 + b);
}
