#include "zipw.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <algorithm>
#include <set>
#include <time.h>
#include <sys/stat.h>

namespace {

uint32_t g_crc_table[256];
bool g_crc_ready = false;

void crc_init()
{
    if (g_crc_ready) return;
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i;
        for (int k = 0; k < 8; k++) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        g_crc_table[i] = c;
    }
    g_crc_ready = true;
}

struct Item {
    std::string rel;       // path inside the zip
    std::string full;
    bool dir = false;
    uint64_t size = 0;
    time_t mtime = 0;
};

struct Done {
    std::string name;
    uint32_t crc = 0;
    uint64_t size = 0, offset = 0;
    uint16_t dtime = 0, ddate = 0;
    bool dir = false, z64 = false;
};

bool ends_with(const std::string& s, const char* tail)
{
    size_t n = strlen(tail);
    return s.size() >= n && s.compare(s.size() - n, n, tail) == 0;
}

// Uplink's saved sign-ins and app keys never go into a zip, however the folder that holds them was reached (/data and
// /user/data are the same place on the console).
bool is_private(const std::string& full)
{
    for (const char* f : {"/data/uplink/accounts.json", "/data/uplink/accounts.json.tmp", "/data/uplink/clients.json", "/data/uplink/clients.json.tmp"})
        if (ends_with(full, f)) return true;
    return false;
}

// bad (may be null) gets the first thing that could not be read: a zip that quietly leaves files out looks like a whole copy.
void collect(const std::string& full, const std::string& rel, std::vector<Item>& out, uint64_t& total, std::string* bad)
{
    std::vector<LocalEntry> ents;
    std::string unreadable;
    bool opened = local_list(full, ents, &unreadable);
    if (bad && bad->empty()) {
        if (!opened) *bad = full;
        else if (!unreadable.empty()) *bad = path_join(full, unreadable);
    }
    if (!opened) return;
    std::sort(ents.begin(), ents.end(), [](const LocalEntry& a, const LocalEntry& b) { return a.name < b.name; });
    if (ents.empty()) {
        Item d;
        d.rel = rel + "/";
        d.full = full;
        d.dir = true;
        out.push_back(d);
        return;
    }
    for (auto& e : ents) {
        std::string f = path_join(full, e.name), r = rel + "/" + e.name;
        if (e.dir) { collect(f, r, out, total, bad); continue; }
        if (is_private(f)) continue;
        struct stat st;
        if (stat(f.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) continue;
        Item it;
        it.rel = r;
        it.full = f;
        it.size = (uint64_t)st.st_size;
        it.mtime = st.st_mtime;
        total += it.size;
        out.push_back(it);
    }
}

void dos_time(time_t t, uint16_t& dt, uint16_t& dd)
{
    struct tm tmv;
    time_t tt = t;
    gmtime_r(&tt, &tmv);
    int y = tmv.tm_year + 1900;
    if (y < 1980) { y = 1980; tmv.tm_mon = 0; tmv.tm_mday = 1; tmv.tm_hour = tmv.tm_min = tmv.tm_sec = 0; }
    dd = (uint16_t)(((y - 1980) << 9) | ((tmv.tm_mon + 1) << 5) | tmv.tm_mday);
    dt = (uint16_t)((tmv.tm_hour << 11) | (tmv.tm_min << 5) | (tmv.tm_sec / 2));
}

void put16(std::string& s, uint16_t v) { s += (char)(v & 255); s += (char)(v >> 8); }
void put32(std::string& s, uint32_t v) { for (int i = 0; i < 4; i++) s += (char)((v >> (8 * i)) & 255); }
void put64(std::string& s, uint64_t v) { for (int i = 0; i < 8; i++) s += (char)((v >> (8 * i)) & 255); }

} // namespace

uint32_t zip_crc32(uint32_t crc, const uint8_t* d, size_t n)
{
    crc_init();
    crc = ~crc;
    for (size_t i = 0; i < n; i++) crc = g_crc_table[(crc ^ d[i]) & 255] ^ (crc >> 8);
    return ~crc;
}

uint64_t dir_size(const std::string& dir, uint64_t* file_count)
{
    std::vector<Item> items;
    uint64_t total = 0;
    collect(dir, "x", items, total, nullptr);
    if (file_count) {
        uint64_t n = 0;
        for (auto& i : items) if (!i.dir) n++;
        *file_count = n;
    }
    return total;
}

bool folder_files(const std::string& dir, const std::string& root_name, std::vector<FolderFile>& out, std::string& err)
{
    if (!local_is_dir(dir)) { err = "the folder is not there any more"; return false; }
    std::vector<Item> items;
    uint64_t total = 0;
    std::string bad;
    collect(dir, root_name, items, total, &bad);
    if (!bad.empty()) { err = "cannot read " + bad + ", so the folder was not sent"; return false; }
    for (const Item& it : items) {
        if (it.dir) continue;   // an empty folder has nothing to send
        FolderFile f;
        f.path = it.full;
        f.folder = path_dirname(it.rel);
        f.name = path_basename(it.rel);
        f.size = it.size;
        out.push_back(f);
    }
    return true;
}

bool zip_folder(const std::string& dir, const std::string& zip_path, const std::string& root_name,
                const std::function<void(uint64_t, uint64_t)>& progress, const std::function<bool()>& cancel, std::string& err,
                bool ps4_save)
{
    if (!local_is_dir(dir)) { err = "the folder is not there any more"; return false; }
    std::vector<Item> items;
    uint64_t total = 0;
    std::string bad;
    collect(dir, root_name, items, total, &bad);
    if (!bad.empty()) { err = "cannot read " + bad + ", so the folder was not zipped"; return false; }
    if (items.empty()) { err = "the folder has nothing in it that can be sent"; return false; }
    if (ps4_save) {
        std::set<std::string> taken;
        for (const Item& it : items) taken.insert(it.rel);
        std::string prefix = root_name + "/sdimg_";
        for (Item& it : items) {
            if (it.dir || it.rel.compare(0, prefix.size(), prefix) != 0) continue;
            std::string plain = root_name + "/" + it.rel.substr(prefix.size());
            if (!taken.count(plain)) it.rel = plain;
        }
    }
    // a root several folders deep gets an entry for each, for unzippers that do not make parents themselves
    std::vector<Item> parents;
    for (size_t at = root_name.find('/'); at != std::string::npos; at = root_name.find('/', at + 1)) {
        Item d;
        d.rel = root_name.substr(0, at + 1);
        d.dir = true;
        parents.push_back(d);
    }
    if (!parents.empty()) {
        Item d;
        d.rel = root_name + "/";
        d.dir = true;
        parents.push_back(d);
        items.insert(items.begin(), parents.begin(), parents.end());
    }

    local_mkdirs(path_dirname(zip_path));
    FILE* out = fopen(zip_path.c_str(), "wb+");
    if (!out) { err = strf("cannot create %s: %s", zip_path.c_str(), sys_err(errno)); return false; }
    std::vector<Done> done;
    uint64_t copied = 0;
    std::vector<uint8_t> buf(1 << 20);
    auto fail = [&](const std::string& m) { err = m; fclose(out); unlink(zip_path.c_str()); return false; };

    for (auto& it : items) {
        if (cancel && cancel()) return fail("cancelled");
        Done d;
        d.name = it.rel;
        d.dir = it.dir;
        d.size = it.size;
        d.offset = (uint64_t)ftello(out);
        d.z64 = it.size >= 0xFFFFFFFFull;
        dos_time(it.dir ? time(nullptr) : it.mtime, d.dtime, d.ddate);
        // local header with placeholders for crc/sizes, patched afterwards
        std::string h;
        put32(h, 0x04034b50);
        put16(h, d.z64 ? 45 : 20);
        put16(h, 0x0800);                 // UTF-8 names
        put16(h, 0);                      // stored
        put16(h, d.dtime); put16(h, d.ddate);
        put32(h, 0);                      // crc (patched)
        put32(h, d.z64 ? 0xFFFFFFFFu : 0);
        put32(h, d.z64 ? 0xFFFFFFFFu : 0);
        put16(h, (uint16_t)d.name.size());
        put16(h, d.z64 ? 20 : 0);
        h += d.name;
        uint64_t extra_pos = 0;
        if (d.z64) { put16(h, 1); put16(h, 16); extra_pos = h.size(); put64(h, 0); put64(h, 0); }
        if (fwrite(h.data(), 1, h.size(), out) != h.size()) return fail("write error (is the disk full?)");
        if (!it.dir) {
            FILE* in = fopen(it.full.c_str(), "rb");
            if (!in) return fail(strf("cannot read %s: %s", it.full.c_str(), sys_err(errno)));
            uint32_t crc = 0;
            uint64_t left = it.size;
            while (left > 0) {
                if (cancel && cancel()) { fclose(in); return fail("cancelled"); }
                size_t want = left < buf.size() ? (size_t)left : buf.size();
                size_t got = fread(buf.data(), 1, want, in);
                if (got == 0) { fclose(in); return fail(strf("%s changed while zipping", it.full.c_str())); }
                crc = zip_crc32(crc, buf.data(), got);
                if (fwrite(buf.data(), 1, got, out) != got) { fclose(in); return fail("write error (is the disk full?)"); }
                left -= got;
                copied += got;
                if (progress) progress(copied, total);
            }
            fclose(in);
            d.crc = crc;
        }
        // patch the header
        long long end = (long long)ftello(out);
        if (fseeko(out, (off_t)d.offset + 14, SEEK_SET) != 0) return fail("write error (is the disk full?)");
        std::string p;
        put32(p, d.crc);
        if (!d.z64) { put32(p, (uint32_t)d.size); put32(p, (uint32_t)d.size); }
        fwrite(p.data(), 1, p.size(), out);
        if (d.z64) {
            fseeko(out, (off_t)(d.offset + extra_pos), SEEK_SET);
            std::string z;
            put64(z, d.size); put64(z, d.size);
            fwrite(z.data(), 1, z.size(), out);
        }
        if (fseeko(out, (off_t)end, SEEK_SET) != 0 || ferror(out)) return fail("write error (is the disk full?)");
        done.push_back(d);
    }

    // central directory
    uint64_t cd_start = (uint64_t)ftello(out);
    for (auto& d : done) {
        bool big_off = d.offset >= 0xFFFFFFFFull;
        bool z = d.z64 || big_off;
        std::string c;
        put32(c, 0x02014b50);
        put16(c, z ? 45 : 20); put16(c, z ? 45 : 20);
        put16(c, 0x0800); put16(c, 0);
        put16(c, d.dtime); put16(c, d.ddate);
        put32(c, d.crc);
        put32(c, d.z64 ? 0xFFFFFFFFu : (uint32_t)d.size);
        put32(c, d.z64 ? 0xFFFFFFFFu : (uint32_t)d.size);
        put16(c, (uint16_t)d.name.size());
        uint16_t extra_len = z ? (uint16_t)(4 + (d.z64 ? 16 : 0) + (big_off ? 8 : 0)) : 0;
        put16(c, extra_len);
        put16(c, 0); put16(c, 0); put16(c, 0);
        put32(c, d.dir ? 0x10u : 0);                       // external attributes (MS-DOS directory bit)
        put32(c, big_off ? 0xFFFFFFFFu : (uint32_t)d.offset);
        c += d.name;
        if (z) {
            put16(c, 1); put16(c, (uint16_t)(extra_len - 4));
            if (d.z64) { put64(c, d.size); put64(c, d.size); }
            if (big_off) put64(c, d.offset);
        }
        if (fwrite(c.data(), 1, c.size(), out) != c.size()) return fail("write error (is the disk full?)");
    }
    uint64_t cd_end = (uint64_t)ftello(out);
    uint64_t cd_size = cd_end - cd_start;
    bool z64_end = done.size() >= 0xFFFF || cd_start >= 0xFFFFFFFFull || cd_size >= 0xFFFFFFFFull;
    std::string e;
    if (z64_end) {
        put32(e, 0x06064b50); put64(e, 44); put16(e, 45); put16(e, 45); put32(e, 0); put32(e, 0);
        put64(e, done.size()); put64(e, done.size()); put64(e, cd_size); put64(e, cd_start);
        put32(e, 0x07064b50); put32(e, 0); put64(e, cd_end); put32(e, 1);
    }
    put32(e, 0x06054b50);
    put16(e, 0); put16(e, 0);
    put16(e, z64_end ? 0xFFFF : (uint16_t)done.size()); put16(e, z64_end ? 0xFFFF : (uint16_t)done.size());
    put32(e, z64_end ? 0xFFFFFFFFu : (uint32_t)cd_size);
    put32(e, z64_end ? 0xFFFFFFFFu : (uint32_t)cd_start);
    put16(e, 0);
    if (fwrite(e.data(), 1, e.size(), out) != e.size()) return fail("write error (is the disk full?)");
    if (fclose(out) != 0) { unlink(zip_path.c_str()); err = "write error (is the disk full?)"; return false; }
    return true;
}
