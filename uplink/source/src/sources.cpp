#include "sources.h"

#include <string.h>
#include <algorithm>
#include <map>

static uint32_t rd32(const unsigned char* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }
static uint16_t rd16(const unsigned char* p) { return (uint16_t)(p[0] | (p[1] << 8)); }

bool parse_sfo_string(const std::string& sfo_path, const char* key, std::string& out)
{
    std::string d;
    if (!read_text_file(sfo_path, d) || d.size() < 20) return false;
    const unsigned char* b = (const unsigned char*)d.data();
    if (memcmp(b, "\0PSF", 4) != 0) return false;
    uint32_t keys = rd32(b + 8), data = rd32(b + 12), n = rd32(b + 16);
    for (uint32_t i = 0; i < n; i++) {
        size_t e = 20 + (size_t)i * 16;
        if (e + 16 > d.size()) return false;
        uint16_t koff = rd16(b + e);
        uint32_t len = rd32(b + e + 4), doff = rd32(b + e + 12);
        size_t kp = (size_t)keys + koff;
        if (kp >= d.size()) return false;
        if (strcmp((const char*)b + kp, key) != 0) continue;
        size_t dp = (size_t)data + doff;
        if (dp + len > d.size()) return false;
        out.assign((const char*)b + dp, len);
        while (!out.empty() && out.back() == 0) out.pop_back();
        return true;
    }
    return false;
}

std::string game_name(const std::string& title_id)
{
    static std::map<std::string, std::string> cache;
    auto it = cache.find(title_id);
    if (it != cache.end()) return it->second;
    std::string name;
    for (auto& root : platform_appmeta_roots()) {
        if (parse_sfo_string(path_join(path_join(root, title_id), "param.sfo"), "TITLE", name) && !name.empty()) break;
        name.clear();
    }
    for (auto& c : name) if (c == '\n' || c == '\r') c = ' ';
    cache[title_id] = name;
    return name;
}

std::vector<Source> sources_list()
{
    std::vector<Source> out;
    auto add = [&](const char* label, const char* hint, const std::string& ps4, bool newest) {
        std::string real = platform_path(ps4);
        if (!local_is_dir(real)) return;
        Source s;
        s.label = label; s.hint = hint; s.path = real; s.newest_first = newest;
        out.push_back(s);
    };
    add("Screenshots", "pictures you took with the share button", "/user/av_contents/photo", true);
    add("Video clips", "saved gameplay clips", "/user/av_contents/video", true);
    for (int i = 0; i < 8; i++) {
        std::string p = strf("/mnt/usb%d", i);
        add(strf("USB drive %d", i).c_str(), "a drive plugged into the console", p, false);
    }
    add("Console storage", "the app data folder and /data", "/data", false);
    return out;
}

static void dir_totals(const std::string& dir, uint64_t& bytes, int& files)
{
    std::vector<LocalEntry> ents;
    if (!local_list(dir, ents)) return;
    for (auto& e : ents) {
        if (e.dir) dir_totals(path_join(dir, e.name), bytes, files);
        else { bytes += e.size; files++; }
    }
}

std::vector<SaveEntry> saves_for_user(const PsUser& u)
{
    std::vector<SaveEntry> out;
    std::string root = path_join(path_join(platform_home_root(), u.hex), "savedata");
    std::vector<LocalEntry> ents;
    local_list(root, ents);
    for (auto& e : ents) {
        if (!e.dir) continue;
        SaveEntry t;
        t.title_id = e.name;
        t.dir = path_join(root, e.name);
        dir_totals(t.dir, t.bytes, t.files);
        if (t.files == 0) continue;
        t.name = game_name(t.title_id);
        if (t.name.empty()) t.name = t.title_id;
        out.push_back(t);
    }
    std::sort(out.begin(), out.end(), [](const SaveEntry& a, const SaveEntry& b) { return a.name < b.name; });
    return out;
}
