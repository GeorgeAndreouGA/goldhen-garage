#include "updates.h"
#include "platform.h"
#include "sfo.h"
#include "sha256.h"
#include "upnet.h"

#include <stdlib.h>
#include <string.h>
#include <string.h>

static const uint8_t kKey[32] = {0xAD, 0x62, 0xE3, 0x7F, 0x90, 0x5E, 0x06, 0xBC, 0x19, 0x59, 0x31, 0x42, 0x28, 0x1C, 0x11, 0x2C,
                                 0xEC, 0x0E, 0x7E, 0xC3, 0xE9, 0x7E, 0xFD, 0xCA, 0xEF, 0xCD, 0xBA, 0xAF, 0xA6, 0x37, 0x8D, 0x84};

std::string updates_url(const std::string& id, const std::string& base_in)
{
    std::string msg = "np_" + id;
    uint8_t mac[32];
    hmac_sha256(kKey, sizeof(kKey), (const uint8_t*)msg.data(), msg.size(), mac);
    std::string base = base_in.empty() ? "https://gs-sec.ww.np.dl.playstation.net/plo/np" : base_in;
    return base + "/" + id + "/" + to_hex(mac, 32) + "/" + id + "-ver.xml";
}

bool updates_eligible(const std::string& id)
{
    if (id.size() != 9) return false;
    static const char* pre[] = {"CUSA", "PCAS", "PCJS", "PLAS", "PLJS", "PCKS", "PLKS", "PCAB", "PCAD", "PCED", "PCES", "PCEA", "PCEB", "PCEC", "PCEE", "PCEF", "PCEG", "PCJM", "PLJM"};
    for (const char* p : pre)
        if (id.compare(0, 4, p) == 0) {
            for (int i = 4; i < 9; i++) if (id[i] < '0' || id[i] > '9') return false;
            return true;
        }
    return false;
}

static std::string attr(const std::string& tag, const char* name)
{
    std::string key = std::string(" ") + name + "=\"";
    size_t p = tag.find(key);
    if (p == std::string::npos) return "";
    p += key.size();
    size_t e = tag.find('"', p);
    return e == std::string::npos ? "" : tag.substr(p, e - p);
}

bool updates_parse(const std::string& xml, Edition& out)
{
    int best = -1;
    size_t pos = 0;
    bool any = false;
    while ((pos = xml.find("<package ", pos)) != std::string::npos) {
        size_t end = xml.find('>', pos);
        if (end == std::string::npos) break;
        std::string tag = xml.substr(pos, end - pos);
        pos = end;
        std::string v = attr(tag, "version");
        int n = version_num(v);
        if (n < 0) continue;
        any = true;
        if (n >= best) {   // later entries win a tie: the server lists the newest last
            best = n;
            out.latest = v;
            out.size = (uint64_t)strtoull(attr(tag, "size").c_str(), nullptr, 10);
            out.sys_ver = (uint32_t)strtoul(attr(tag, "system_ver").c_str(), nullptr, 10);
            out.kind = attr(tag, "type");
        }
    }
    out.found = any;
    return any;
}

int updates_compare(const std::string& installed, const std::string& latest)
{
    int a = version_num(installed), b = version_num(latest);
    if (a < 0 || b < 0) return 2;
    return a < b ? -1 : a == b ? 0 : 1;
}

bool updates_fetch(const std::string& id, Edition& out, const std::function<bool()>& cancel)
{
    static UpClient client;
    std::string base;
#ifndef __PS4__
    if (const char* b = getenv("LOUPE_UPDATE_BASE")) base = b;
#endif
    std::string url = updates_url(id, base);
    int status = 0;
    std::string body, err;
    Edition e;
    e.when = platform_now();
    e.looked = true;
    if (!client.get(url, status, body, err, cancel)) {
        e.err = err;
        e.looked = false;
        out = e;
        return false;
    }
    if (status == 404 || status == 403) {   // the server has no file for a title that never had an update
        e.found = false;
        out = e;
        return true;
    }
    if (status != 200) {
        e.looked = false;
        e.err = strf("the update server answered %d", status);
        out = e;
        return false;
    }
    if (!updates_parse(body, e)) e.found = false;   // 200 but no packages: nothing published
    out = e;
    return true;
}

void updates_load(const std::string& path, std::vector<std::pair<std::string, Edition>>& out)
{
    out.clear();
    std::string t;
    if (!read_text_file(path, t)) return;
    size_t p = 0;
    while (p < t.size()) {
        size_t e = t.find('\n', p);
        if (e == std::string::npos) e = t.size();
        std::string line = t.substr(p, e - p);
        p = e + 1;
        std::vector<std::string> f;
        size_t s = 0;
        for (;;) {
            size_t tab = line.find('\t', s);
            f.push_back(line.substr(s, tab == std::string::npos ? std::string::npos : tab - s));
            if (tab == std::string::npos) break;
            s = tab + 1;
        }
        if (f.size() < 7 || f[0].empty()) continue;
        Edition ed;
        ed.looked = true;
        ed.when = atoll(f[1].c_str());
        ed.found = f[2] == "1";
        ed.latest = f[3];
        ed.sys_ver = (uint32_t)strtoul(f[4].c_str(), nullptr, 10);
        ed.size = (uint64_t)strtoull(f[5].c_str(), nullptr, 10);
        ed.kind = f[6];
        out.push_back({f[0], ed});
    }
}

void updates_save(const std::string& path, const std::vector<std::pair<std::string, Edition>>& in)
{
    std::string t;
    for (auto& kv : in) {
        const Edition& e = kv.second;
        if (!e.looked) continue;
        t += strf("%s\t%lld\t%d\t%s\t%u\t%llu\t%s\n", kv.first.c_str(), (long long)e.when, e.found ? 1 : 0, e.latest.c_str(), e.sys_ver, (unsigned long long)e.size, e.kind.c_str());
    }
    write_text_file(path, t);
}
