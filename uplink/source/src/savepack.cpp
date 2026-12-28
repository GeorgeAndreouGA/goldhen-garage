#include "savepack.h"
#include "platform.h"
#include "zipw.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <errno.h>
#include <map>

namespace {

const uint64_t kKeySize = 96;          // a sealed save key is always 0x60 bytes
const size_t kMaxEntries = 4096;       // a save folder holds tens of files, not thousands
const char kPart[] = ".uplink-part";

struct Entry {
    std::string name;
    uint64_t size = 0, offset = 0;
    uint32_t crc = 0;
    uint16_t method = 0;
};

struct Save {
    std::string folder, tid, name;     // PS4/SAVEDATA/<folder>/<tid>/<name>
    Entry image, key;
};

uint16_t get16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
uint32_t get32(const uint8_t* p) { return (uint32_t)get16(p) | ((uint32_t)get16(p + 2) << 16); }
uint64_t get64(const uint8_t* p) { return (uint64_t)get32(p) | ((uint64_t)get32(p + 4) << 32); }

bool read_at(FILE* f, uint64_t pos, void* buf, size_t n)
{
    return fseeko(f, (off_t)pos, SEEK_SET) == 0 && fread(buf, 1, n, f) == n;
}

// The central directory. False for anything that is not a zip of a sensible size for a save.
bool read_directory(FILE* f, std::vector<Entry>& out)
{
    if (fseeko(f, 0, SEEK_END) != 0) return false;
    long long end = (long long)ftello(f);
    if (end < 22) return false;
    size_t tail = (uint64_t)end < 65557 ? (size_t)end : 65557;
    std::vector<uint8_t> t(tail);
    if (!read_at(f, (uint64_t)end - tail, t.data(), tail)) return false;
    size_t at = tail - 22;
    while (get32(&t[at]) != 0x06054b50u) {
        if (at == 0) return false;
        at--;
    }
    uint64_t count = get16(&t[at + 10]), cd_size = get32(&t[at + 12]), cd_off = get32(&t[at + 16]);
    if (count == 0xFFFF || cd_size == 0xFFFFFFFFu || cd_off == 0xFFFFFFFFu) {
        uint64_t eocd = (uint64_t)end - tail + at;
        uint8_t loc[20], rec[56];
        if (eocd < 20 || !read_at(f, eocd - 20, loc, 20) || get32(loc) != 0x07064b50u) return false;
        if (!read_at(f, get64(loc + 8), rec, 56) || get32(rec) != 0x06064b50u) return false;
        count = get64(rec + 32);
        cd_size = get64(rec + 40);
        cd_off = get64(rec + 48);
    }
    if (count == 0 || count > kMaxEntries || cd_size > (4u << 20) || cd_off > (uint64_t)end || cd_size > (uint64_t)end - cd_off) return false;
    std::vector<uint8_t> cd((size_t)cd_size);
    if (!read_at(f, cd_off, cd.data(), cd.size())) return false;
    size_t p = 0;
    for (uint64_t i = 0; i < count; i++) {
        if (p + 46 > cd.size() || get32(&cd[p]) != 0x02014b50u) return false;
        Entry e;
        e.method = get16(&cd[p + 10]);
        e.crc = get32(&cd[p + 16]);
        uint64_t csize = get32(&cd[p + 20]);
        e.size = get32(&cd[p + 24]);
        size_t nlen = get16(&cd[p + 28]), xlen = get16(&cd[p + 30]), clen = get16(&cd[p + 32]);
        e.offset = get32(&cd[p + 42]);
        if (p + 46 + nlen + xlen + clen > cd.size()) return false;
        e.name.assign((const char*)&cd[p + 46], nlen);
        // ZIP64: the values that did not fit follow in this order
        for (size_t x = p + 46 + nlen; x + 4 <= p + 46 + nlen + xlen;) {
            uint16_t id = get16(&cd[x]), len = get16(&cd[x + 2]);
            if (x + 4 + len > p + 46 + nlen + xlen) return false;
            if (id == 1) {
                size_t q = x + 4, qe = x + 4 + len;
                auto take = [&](uint64_t& v) { if (v == 0xFFFFFFFFu && q + 8 <= qe) { v = get64(&cd[q]); q += 8; } };
                take(e.size);
                take(csize);
                take(e.offset);
            }
            x += 4 + len;
        }
        if (e.method == 0 && csize != e.size) return false;
        out.push_back(e);
        p += 46 + nlen + xlen + clen;
    }
    return true;
}

bool is_title_id(const std::string& s)
{
    if (s.size() != 9) return false;
    for (int i = 0; i < 4; i++) if (s[i] < 'A' || s[i] > 'Z') return false;
    for (int i = 4; i < 9; i++) if (s[i] < '0' || s[i] > '9') return false;
    return true;
}

bool is_hex_name(const std::string& s)
{
    if (s.empty() || s.size() > 16) return false;
    return s.find_first_not_of("0123456789abcdefABCDEF") == std::string::npos;
}

bool plain_name(const std::string& s)
{
    return !s.empty() && s.size() <= 64 && s != "." && s != ".." && s.find_first_of("/\\") == std::string::npos && s.find('\0') == std::string::npos;
}

// The saves a zip holds; empty when it is not a save backup. Two layouts: PS4/SAVEDATA/<folder>/<tid>/<file>, and the older
// "<tid> Game save <date>/<file>" with the console's own file names.
std::vector<Save> find_saves(const std::vector<Entry>& entries, const std::string& account_folder)
{
    std::map<std::pair<std::string, std::string>, std::map<std::string, Entry>> dirs;
    int old_layout = -1;
    for (const Entry& e : entries) {
        if (!e.name.empty() && e.name.back() == '/') continue;
        if (e.method != 0) return {};   // Uplink only stores
        std::vector<std::string> parts;
        size_t from = 0;
        for (;;) {
            size_t slash = e.name.find('/', from);
            parts.push_back(e.name.substr(from, slash - from));
            if (slash == std::string::npos) break;
            from = slash + 1;
        }
        std::string folder, tid;
        int old = 0;
        if (parts.size() == 5 && parts[0] == "PS4" && parts[1] == "SAVEDATA" && is_hex_name(parts[2]) && is_title_id(parts[3])) {
            folder = parts[2];
            tid = parts[3];
        } else if (parts.size() == 2 && parts[0].size() >= 9 && is_title_id(parts[0].substr(0, 9)) && (parts[0].size() == 9 || parts[0][9] == ' ')) {
            folder = account_folder;
            tid = parts[0].substr(0, 9);
            old = 1;
        } else {
            return {};
        }
        if (old_layout >= 0 && old != old_layout) return {};
        old_layout = old;
        dirs[{folder, tid}][parts.back()] = e;
    }
    std::vector<Save> out;
    for (auto& d : dirs) {
        for (auto& f : d.second) {
            const std::string& n = f.first;
            if (n.size() <= 4 || n.compare(n.size() - 4, 4, ".bin") != 0 || f.second.size != kKeySize) continue;
            std::string base = n.substr(0, n.size() - 4);
            auto img = d.second.find("sdimg_" + base);
            if (img == d.second.end()) img = d.second.find(base);
            if (img == d.second.end() || !plain_name(base) || img->second.size == 0) continue;
            Save s;
            s.folder = d.first.first;
            s.tid = d.first.second;
            s.name = base;
            s.image = img->second;
            s.key = f.second;
            out.push_back(s);
        }
    }
    return out;
}

bool same_file(const std::string& path, const Entry& e, const std::function<bool()>& cancel)
{
    struct stat st;
    if (stat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode) || (uint64_t)st.st_size != e.size) return false;
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    std::vector<uint8_t> buf(1 << 20);
    uint32_t crc = 0;
    size_t got;
    uint64_t total = 0;
    while ((got = fread(buf.data(), 1, buf.size(), f)) > 0 && !(cancel && cancel())) {
        crc = zip_crc32(crc, buf.data(), got);
        total += got;
    }
    fclose(f);
    return total == e.size && crc == e.crc;
}

bool extract(FILE* zip, const Entry& e, const std::string& path, const std::function<bool()>& cancel, std::string& err)
{
    uint8_t h[30];
    if (!read_at(zip, e.offset, h, 30) || get32(h) != 0x04034b50u ||
        fseeko(zip, (off_t)(e.offset + 30 + get16(h + 26) + get16(h + 28)), SEEK_SET) != 0) {
        err = "the zip is damaged";
        return false;
    }
    FILE* out = fopen(path.c_str(), "wb");
    if (!out) { err = strf("cannot write to the stick: %s", sys_err(errno)); return false; }
    std::vector<uint8_t> buf(1 << 20);
    uint32_t crc = 0;
    uint64_t left = e.size;
    while (left > 0 && err.empty()) {
        if (cancel && cancel()) { err = "cancelled"; break; }
        size_t want = left < buf.size() ? (size_t)left : buf.size();
        if (fread(buf.data(), 1, want, zip) != want) err = "the zip is damaged";
        else if (fwrite(buf.data(), 1, want, out) != want) err = "write error (is the stick full?)";
        else { crc = zip_crc32(crc, buf.data(), want); left -= want; }
    }
    if (fclose(out) != 0 && err.empty()) err = "write error (is the stick full?)";
    if (err.empty() && crc != e.crc) err = "the zip is damaged (a save does not match its checksum)";
    if (!err.empty()) unlink(path.c_str());
    return err.empty();
}

} // namespace

std::string save_account_folder(const std::string& user_hex)
{
    return user_hex.size() < 16 ? std::string(16 - user_hex.size(), '0') + user_hex : user_hex;
}

bool save_zip_probe(const std::string& zip_path)
{
    FILE* f = fopen(zip_path.c_str(), "rb");
    if (!f) return false;
    std::vector<Entry> entries;
    bool yes = read_directory(f, entries) && !find_saves(entries, "0").empty();
    fclose(f);
    return yes;
}

bool save_unpack(const std::string& zip_path, const std::string& usb_root, const std::string& account_folder, SaveUnpack& out,
                 const std::function<bool()>& cancel, std::string& err)
{
    out = SaveUnpack();
    err.clear();
    FILE* zip = fopen(zip_path.c_str(), "rb");
    if (!zip) return true;
    std::vector<Entry> entries;
    std::vector<Save> saves;
    if (read_directory(zip, entries)) saves = find_saves(entries, account_folder);
    if (saves.empty()) { fclose(zip); return true; }
    out.is_save = true;
    auto fail = [&](const std::string& m) { err = m; fclose(zip); return false; };

    std::string base = path_join(usb_root, "PS4/SAVEDATA");
    struct Write { const Entry* e; std::string path; };
    std::vector<Write> keys, images;
    uint64_t need = 0;
    for (const Save& s : saves) {
        if (cancel && cancel()) return fail("cancelled");
        std::string target = path_join(path_join(base, s.folder), s.tid);
        // is this save on the stick already, anywhere Apollo would list it for this game?
        bool there = false;
        std::vector<LocalEntry> accounts;
        local_list(base, accounts);
        for (const LocalEntry& a : accounts) {
            std::vector<LocalEntry> titles;
            if (a.dir) local_list(path_join(base, a.name), titles);
            for (const LocalEntry& t : titles) {
                if (!t.dir || t.name.compare(0, 9, s.tid) != 0) continue;
                std::string dir = path_join(path_join(base, a.name), t.name);
                std::string image = path_join(dir, s.name);
                if (!local_exists(image)) continue;
                if (same_file(image, s.image, cancel) && same_file(image + ".bin", s.key, cancel)) there = true;
                else if (!(cancel && cancel()))
                    return fail("the stick already has a different copy of these saves in PS4/SAVEDATA/" + a.name + "/" + t.name +
                                ". Move that folder somewhere else, then receive this one again.");
            }
        }
        out.folder = "PS4/SAVEDATA/" + s.folder + "/" + s.tid;
        if (there) continue;
        std::string image = path_join(target, s.name), key = image + ".bin";
        if (!local_exists(key)) { keys.push_back({&s.key, key}); need += s.key.size; }
        else if (!same_file(key, s.key, cancel)) return fail("the stick already has a different " + s.name + ".bin in " + out.folder + ". Move that folder somewhere else, then receive this one again.");
        images.push_back({&s.image, image});
        need += s.image.size;
        if (!local_mkdirs(target)) return fail(strf("cannot make %s on the stick (%s)", out.folder.c_str(), sys_err(errno)));
    }

    uint64_t freeb = 0;
    if (need && platform_free_space(usb_root, freeb) && freeb < need + (16u << 20))
        return fail(strf("not enough free space on the stick to unpack the saves (%s needed, %s free)", human_size(need).c_str(), human_size(freeb).c_str()));

    // every file under a temporary name first, then all moved into place: keys first, since Apollo lists the images
    std::vector<Write> all = keys;
    all.insert(all.end(), images.begin(), images.end());
    size_t done = 0;
    for (; done < all.size() && err.empty(); done++) {
        std::string part = all[done].path + kPart;
        unlink(part.c_str());   // left by a run that was cut off
        extract(zip, *all[done].e, part, cancel, err);
    }
    size_t moved = 0;
    for (; err.empty() && moved < all.size(); moved++)
        if (rename((all[moved].path + kPart).c_str(), all[moved].path.c_str()) != 0)
            err = strf("cannot move a save into place (%s)", sys_err(errno));
    if (!err.empty()) {
        for (size_t i = 0; i < all.size(); i++) {
            unlink((all[i].path + kPart).c_str());
            if (i + 1 < moved) unlink(all[i].path.c_str());   // only what this run put there
        }
        return fail(err);
    }
    fclose(zip);
    out.saves = (int)saves.size();
    return true;
}
