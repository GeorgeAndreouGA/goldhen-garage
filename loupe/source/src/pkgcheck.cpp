#include "pkgcheck.h"
#include "platform.h"
#include "sfo.h"
#include "sha256.h"

#include <atomic>
#include <string.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>

namespace {

uint32_t be32(const uint8_t* p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }
uint64_t be64(const uint8_t* p) { return ((uint64_t)be32(p) << 32) | be32(p + 4); }

const size_t kChunk = 2u << 20;      // read size
const int kSlots = 4;                // read-ahead slots

// Reads [off, off+len) of fd and hands it to consume() in pieces. A second thread reads ahead while the first one hashes, so the
// drive and the processor work at the same time (the console's drive and its processor are about equally fast). Returns:
//   0 = all delivered, 1 = file ended early (got < len), 2 = read error, 3 = cancelled / consumer stopped
struct Stream {
    int fd = -1;
    uint64_t off = 0, len = 0;
    std::vector<uint8_t> buf[kSlots];
    size_t sz[kSlots] = {0};
    std::atomic<int> state[kSlots];   // 0 free, 1 full, 2 end of data, 3 error
    std::atomic<bool> stop{false};
    std::atomic<bool> finished{false};
    uint64_t got = 0, err_at = 0;

    Stream() { for (int i = 0; i < kSlots; i++) state[i] = 0; }

    static void* reader_main(void* a)
    {
        Stream* s = (Stream*)a;
        uint64_t pos = s->off, left = s->len;
        int slot = 0;
        for (;;) {
            while (s->state[slot].load() != 0) {
                if (s->stop.load()) { s->finished = true; return nullptr; }
                sleep_ms(1);
            }
            if (s->stop.load()) break;
            if (left == 0) { s->sz[slot] = 0; s->state[slot] = 2; break; }
            size_t want = left < kChunk ? (size_t)left : kChunk;
            if (s->buf[slot].size() < want) s->buf[slot].resize(kChunk);
            size_t have = 0;
            bool bad = false;
            while (have < want) {
                ssize_t n = pread(s->fd, s->buf[slot].data() + have, want - have, (off_t)(pos + have));
                if (n < 0) { if (errno == EINTR) continue; bad = true; break; }
                if (n == 0) break;
                have += (size_t)n;
            }
            s->sz[slot] = have;
            if (bad) { s->err_at = pos + have; s->state[slot] = 3; break; }
            if (have < want) { s->state[slot] = have ? 1 : 2; if (have) { slot = (slot + 1) % kSlots; while (s->state[slot].load() != 0 && !s->stop.load()) sleep_ms(1); s->sz[slot] = 0; s->state[slot] = 2; } break; }
            s->state[slot] = 1;
            pos += have; left -= have;
            slot = (slot + 1) % kSlots;
        }
        s->finished = true;
        return nullptr;
    }

    int run(int fd_, uint64_t off_, uint64_t len_, const std::function<bool(const uint8_t*, size_t)>& consume)
    {
        fd = fd_; off = off_; len = len_; got = 0;
        for (int i = 0; i < kSlots; i++) { buf[i].assign(kChunk, 0); state[i] = 0; sz[i] = 0; }
        stop = false; finished = false;
        bool threaded = thread_start(reader_main, this, 256 * 1024, "loupe-read");
        int result = 0;
        if (!threaded) {   // no second thread: read and hash one after the other
            std::vector<uint8_t>& b = buf[0];
            uint64_t pos = off, left = len;
            while (left) {
                size_t want = left < kChunk ? (size_t)left : kChunk, have = 0;
                while (have < want) {
                    ssize_t n = pread(fd, b.data() + have, want - have, (off_t)(pos + have));
                    if (n < 0) { if (errno == EINTR) continue; err_at = pos + have; return 2; }
                    if (n == 0) break;
                    have += (size_t)n;
                }
                if (have && !consume(b.data(), have)) return 3;
                got += have; pos += have; left -= have;
                if (have < want) return 1;
            }
            return 0;
        }
        int slot = 0;
        for (;;) {
            int st;
            while ((st = state[slot].load()) == 0) sleep_ms(1);
            if (st == 2) { result = got < len ? 1 : 0; break; }
            if (st == 3) { result = 2; break; }
            if (!consume(buf[slot].data(), sz[slot])) { result = 3; break; }
            got += sz[slot];
            state[slot] = 0;
            slot = (slot + 1) % kSlots;
        }
        stop = true;
        while (!finished.load()) sleep_ms(1);
        return result;
    }
};

struct Ctx {
    int fd = -1;
    uint64_t size = 0;
    const ProofCtl* ctl = nullptr;
    FileProof* out = nullptr;
    uint64_t total = 0, done = 0;       // progress, in bytes, over everything this proof will read
    double last_report = 0;

    bool cancelled() { return ctl && ctl->cancel && ctl->cancel(); }
    double slow_t0 = -1;
    void report(bool force = false)
    {
#ifndef __PS4__
        // Desktop test builds only: LOUPE_SLOW_MBS=20 reads at about 20 MB a second, so a screenshot can catch a proof half way.
        if (const char* sl = getenv("LOUPE_SLOW_MBS")) {
            double mbs = atof(sl);
            if (mbs > 0) {
                if (slow_t0 < 0) slow_t0 = now_s();
                double due = (double)done / (mbs * 1e6);
                while (now_s() - slow_t0 < due) sleep_ms(2);
            }
        }
#endif
        if (!ctl || !ctl->progress) return;
        double t = now_s();
        if (!force && t - last_report < 0.08) return;
        last_report = t;
        ctl->progress(done, total);
    }
    void add(Verdict v, const std::string& name, const std::string& detail) { out->checks.push_back({v, name, detail}); }
};

// Small read (headers, entries). Returns false when the file does not have those bytes or the drive refuses.
bool read_at(int fd, uint64_t off, void* dst, size_t n)
{
    uint8_t* p = (uint8_t*)dst;
    size_t have = 0;
    while (have < n) {
        ssize_t r = pread(fd, p + have, n - have, (off_t)(off + have));
        if (r < 0) { if (errno == EINTR) continue; return false; }
        if (r == 0) return false;
        have += (size_t)r;
    }
    return true;
}

// Hashes a range. status: 0 ok, 1 file ended early, 2 read error, 3 cancelled. The digest is valid only for 0.
int hash_range(Ctx& c, uint64_t off, uint64_t len, uint8_t out[32], Sha256* also_first = nullptr, uint64_t also_len = 0, uint8_t* also_out = nullptr)
{
    Sha256 h, h2;
    uint64_t seen = 0;
    bool have2 = also_first != nullptr;
    (void)have2;
    Stream s;
    int rc = s.run(c.fd, off, len, [&](const uint8_t* p, size_t n) {
        h.update(p, n);
        if (also_out && seen < also_len) {
            size_t take = (size_t)(also_len - seen < n ? also_len - seen : n);
            h2.update(p, take);
            if (seen + take == also_len) h2.final(also_out);
        }
        seen += n;
        c.done += n;
        c.out->bytes_read += n;
        c.report();
        return !c.cancelled();
    });
    if (rc == 0) h.final(out);
    if (rc == 2) c.out->checks.push_back({V_FLAW, "Drive", strf("the drive returned an error reading near offset %llu", (unsigned long long)s.err_at)});
    return rc;
}

std::string pct(uint64_t a, uint64_t b) { return b ? strf("%.1f%%", 100.0 * (double)a / (double)b) : "0%"; }

struct Entry { uint32_t id, flags1, flags2, off, size; };

} // namespace

std::string pkg_entry_name(uint32_t id)
{
    switch (id) {
    case 0x1: return "DIGESTS";
    case 0x10: return "ENTRY_KEYS";
    case 0x20: return "IMAGE_KEY";
    case 0x80: return "GENERAL_DIGESTS";
    case 0x100: return "METAS";
    case 0x200: return "ENTRY_NAMES";
    case 0x400: return "LICENSE_DAT";
    case 0x401: return "LICENSE_INFO";
    case 0x402: return "NPTITLE_SIG";
    case 0x403: return "NPBIND_DAT";
    case 0x409: return "PSRESERVED_DAT";
    case 0x1000: return "PARAM_SFO";
    case 0x1001: return "PLAYGO_CHUNK_DAT";
    case 0x1002: return "PLAYGO_CHUNK_SHA";
    case 0x1003: return "PLAYGO_MANIFEST_XML";
    case 0x1004: return "PRONUNCIATION_XML";
    case 0x1005: return "PRONUNCIATION_SIG";
    case 0x1006: return "PIC1_PNG";
    case 0x1007: return "PUBTOOLINFO";
    case 0x100b: return "SHAREPARAM_JSON";
    case 0x1200: return "ICON0_PNG";
    case 0x1220: return "PIC0_PNG";
    case 0x1240: return "SND0_AT9";
    default: return strf("entry 0x%x", id);
    }
}

std::string pkg_type_name(uint32_t t)
{
    switch (t) {
    case 0x1A: return "game";
    case 0x1B: return "game, remaster";
    case 0x1C: return "update";
    case 0x1D: return "add-on";
    case 0x1E: return "add-on";
    case 0x1F: return "game";
    case 0x20: return "add-on";
    case 0x21: return "add-on";
    case 0x22: return "add-on";
    case 0x23: return "add-on";
    case 0x24: return "add-on";
    case 0x25: return "add-on";
    default: return t ? strf("type 0x%x", t) : "";
    }
}

const char* verdict_word(Verdict v, bool quick)
{
    switch (v) {
    case V_SOUND: return quick ? "LOOKS FINE" : "SOUND";
    case V_UNSURE: return "UNSURE";
    case V_FLAW: return "FLAWED";
    default: return "NOT CHECKED";
    }
}

static void conclude(FileProof& o)
{
    Verdict worst = V_SOUND;
    const Check* first_flaw = nullptr;
    const Check* first_unsure = nullptr;
    int flaws = 0;
    bool only_pfs = true;
    for (const Check& c : o.checks) {
        if (c.v == V_FLAW) {
            flaws++;
            if (!first_flaw) first_flaw = &c;
            if (c.name != "PFS image" && c.name != "PFS start") only_pfs = false;
        }
        if (c.v == V_UNSURE && !first_unsure) first_unsure = &c;
        if (c.v > worst) worst = c.v;
    }
    if (o.cancelled) { o.verdict = V_NONE; o.headline = "Stopped before it finished."; return; }
    o.verdict = worst;
    o.pfs_only = flaws > 0 && only_pfs;
    if (first_flaw) {
        o.headline = first_flaw->name + ": " + first_flaw->detail;
        if (first_flaw->name == "Size" || first_flaw->name == "Entries" || first_flaw->name == "Tables" || first_flaw->name == "Header")
            o.advice = "It is incomplete. Copy it over again from the original, or download it again. If it came from a USB drive, check that drive as well.";
        else if (first_flaw->name == "Drive")
            o.advice = "The drive could not read this part of the file. Copy off what you can; the drive may be failing.";
        else if (o.pfs_only)
            o.advice = "The game data no longer matches the fingerprint stored in the package: a bad copy or a failing drive. Replace it with a fresh copy. If every package says this, the console may rewrite its installed copies and the fingerprint no longer applies.";
        else
            o.advice = "The package no longer matches its own header, so it was damaged after it was made. Replace it with a fresh copy.";
    } else if (first_unsure) {
        o.headline = first_unsure->name + ": " + first_unsure->detail;
    } else if (o.checks.empty()) {
        o.headline = "Nothing to check.";
    } else if (o.is_pkg) {
        o.headline = o.depth == D_PROOF ? "Every fingerprint in the package matches." : "The package is all there and its header is intact. A full proof compares the game data too.";
    } else {
        o.headline = o.depth == D_PROOF ? "Reads cleanly from end to end." : "Present and readable.";
    }
}

void proof_file(const std::string& path, Depth depth, const ProofCtl& ctl, FileProof& o, bool want_icon)
{
    double t0 = now_s();
    o = FileProof();
    o.path = path;
    o.depth = depth;
    Ctx c;
    c.ctl = &ctl;
    c.out = &o;

    int fd = open(path.c_str(), O_RDONLY);
    if (fd < 0) {
        int e = errno;
        o.checks.push_back({V_FLAW, "Opens", strf("cannot be opened (%s)", e == ENOENT ? "it is gone" : sys_err(e))});
        o.verdict = V_FLAW; o.headline = o.checks[0].name + ": " + o.checks[0].detail; o.advice = "The file is missing or unreadable.";
        o.seconds = now_s() - t0;
        return;
    }
    c.fd = fd;
    struct stat st;
    if (fstat(fd, &st) != 0) {
        o.checks.push_back({V_FLAW, "Opens", "its size cannot be read"});
        conclude(o); close(fd); o.seconds = now_s() - t0;
        return;
    }
    o.size = (uint64_t)st.st_size;
    o.mtime = (int64_t)st.st_mtime;
    c.size = o.size;

    if (o.size == 0) {
        // an empty package is broken; an empty marker or lock file beside one is just empty
        std::string n = path_basename(path);
        for (auto& ch : n) ch = (char)tolower((unsigned char)ch);
        if (n.size() > 4 && n.compare(n.size() - 4, 4, ".pkg") == 0) o.checks.push_back({V_FLAW, "Size", "the file is empty"});
        else o.checks.push_back({V_SOUND, "Readable", "an empty file"});
        conclude(o); close(fd); o.seconds = now_s() - t0;
        return;
    }

    uint8_t hdr[0x1000];
    memset(hdr, 0, sizeof(hdr));
    size_t hdr_len = o.size < sizeof(hdr) ? (size_t)o.size : sizeof(hdr);
    if (!read_at(fd, 0, hdr, hdr_len)) {
        o.checks.push_back({V_FLAW, "Drive", "the first bytes cannot be read"});
        conclude(o); close(fd); o.seconds = now_s() - t0;
        return;
    }
    bool is_pkg = hdr_len >= 4 && be32(hdr) == 0x7F434E54u;
    if (is_pkg && hdr_len < 0x1000) {
        o.is_pkg = true;
        o.checks.push_back({V_FLAW, "Size", strf("cut short: only %s, less than a package's 4 KB header", human_size(o.size).c_str())});
        conclude(o); close(fd); o.seconds = now_s() - t0;
        return;
    }

    // ---- not a PS4 package: all we can say is whether it reads through
    if (!is_pkg) {
        std::string what = "a file";
        if (hdr_len >= 4 && !memcmp(hdr, "\x7f""FIH", 4)) what = "a PS5 package";
        else if (hdr_len >= 4 && !memcmp(hdr, "\x7f""PKG", 4)) what = "an older PlayStation package";
        else if (hdr_len >= 4 && !memcmp(hdr, "\0PSF", 4)) what = "a param.sfo";
        std::string lname = path_basename(path);
        for (auto& ch : lname) ch = (char)tolower((unsigned char)ch);
        bool named_pkg = lname.size() > 4 && lname.compare(lname.size() - 4, 4, ".pkg") == 0;
        if (named_pkg && what == "a file") {
            bool zeros = true;
            for (size_t i = 0; i < hdr_len; i++) if (hdr[i]) { zeros = false; break; }
            o.checks.push_back({V_FLAW, "Header", zeros ? "the file starts with nothing but zeros: a download or copy that never finished"
                                                         : "it is called a .pkg but does not start like a PS4 package: its first bytes are damaged, or it is something else"});
        } else if (what == "a PS5 package" || what == "an older PlayStation package") {
            o.checks.push_back({V_UNSURE, "Header", what + ": Loupe checks PS4 packages only"});
        }
        if (depth == D_LOOK) {
            // the end of the file must read too: a truncated copy often still starts well
            uint8_t tail[64];
            size_t tn = o.size < sizeof(tail) ? (size_t)o.size : sizeof(tail);
            if (!read_at(fd, o.size - tn, tail, tn)) o.checks.push_back({V_FLAW, "Drive", "the end of the file cannot be read"});
            else o.checks.push_back({V_SOUND, "Readable", strf("%s, %s; start and end read fine", what.c_str(), human_size(o.size).c_str())});
        } else {
            c.total = o.size;
            uint8_t dig[32];
            int rc = hash_range(c, 0, o.size, dig);
            if (rc == 0) { o.pfs_hex = to_hex(dig, 32); o.checks.push_back({V_SOUND, "Readable", strf("%s, read from end to end (%s)", what.c_str(), human_size(o.size).c_str())}); }
            else if (rc == 1) o.checks.push_back({V_FLAW, "Size", "the file ended earlier than the drive says"});
            else if (rc == 3) o.cancelled = true;
        }
        c.report(true);
        conclude(o);
        close(fd);
        o.seconds = now_s() - t0;
        return;
    }

    // ---- a PS4 package
    o.is_pkg = true;
    PkgFacts& k = o.pkg;
    k.valid = true;
    k.content_id.assign((const char*)hdr + 0x40, strnlen((const char*)hdr + 0x40, 0x24));
    uint32_t entry_count = be32(hdr + 0x10), table_off = be32(hdr + 0x18);
    k.body_off = be64(hdr + 0x20);
    k.body_size = be64(hdr + 0x28);
    k.drm_type = be32(hdr + 0x70);
    k.content_type = be32(hdr + 0x74);
    k.pfs_off = be64(hdr + 0x410);
    k.pfs_size = be64(hdr + 0x418);
    k.pkg_size = be64(hdr + 0x430);
    k.entries = (int)entry_count;

    // The header comes first: if its own digest fails nothing else in it can be trusted, but the rest is still worth saying.
    {
        Sha256 h;
        h.update(hdr, 0xFE0);
        uint8_t d[32];
        h.final(d);
        if (!memcmp(d, hdr + 0xFE0, 32)) o.checks.push_back({V_SOUND, "Header digest", "matches"});
        else o.checks.push_back({V_FLAW, "Header digest", "does not match: the first 4 KB of the package changed after it was made"});
    }

    if (o.size < k.pkg_size) {
        o.checks.push_back({V_FLAW, "Size", strf("cut short: the file holds %s of the %s the package says it is (%s)", human_size(o.size).c_str(),
                                                  human_size(k.pkg_size).c_str(), pct(o.size, k.pkg_size).c_str())});
    } else {
        o.checks.push_back({V_SOUND, "Size", o.size == k.pkg_size ? strf("%s, as the package says", human_size(o.size).c_str())
                                                                 : strf("%s (the package says %s; the rest is padding)", human_size(o.size).c_str(), human_size(k.pkg_size).c_str())});
    }

    // Tables and regions must lie inside the file.
    bool table_ok = entry_count > 0 && entry_count <= 8192 && (uint64_t)table_off + 32ull * entry_count <= o.size;
    std::vector<Entry> entries;
    if (!table_ok) {
        o.checks.push_back({V_FLAW, "Tables", entry_count == 0 || entry_count > 8192 ? "the entry table is missing or nonsense" : "the entry table lies beyond the end of the file"});
    } else {
        std::vector<uint8_t> t(32ull * entry_count);
        if (!read_at(fd, table_off, t.data(), t.size())) o.checks.push_back({V_FLAW, "Drive", "the entry table cannot be read"});
        else {
            for (uint32_t i = 0; i < entry_count; i++) {
                const uint8_t* e = &t[32ull * i];
                entries.push_back({be32(e), be32(e + 8), be32(e + 12), be32(e + 16), be32(e + 20)});
            }
        }
    }
    bool body_in = k.body_off + k.body_size <= o.size && k.body_off + k.body_size >= k.body_off;
    bool pfs_in = k.pfs_off + k.pfs_size <= o.size && k.pfs_off + k.pfs_size >= k.pfs_off;

    // param.sfo and the icon: what the package calls itself
    const Entry* digests_entry = nullptr;
    for (const Entry& e : entries) {
        if (e.id == 0x1) digests_entry = &e;
        if ((uint64_t)e.off + e.size > o.size) continue;
        if (e.id == 0x1000 && e.size > 0 && e.size <= (1u << 20)) {
            std::string sfo(e.size, '\0');
            if (read_at(fd, e.off, &sfo[0], e.size)) {
                sfo_string(sfo, "TITLE", k.title);
                sfo_string(sfo, "TITLE_ID", k.title_id);
                sfo_string(sfo, "CATEGORY", k.category);
                sfo_string(sfo, "APP_VER", k.app_ver);
                sfo_string(sfo, "VERSION", k.version);
                sfo_uint(sfo, "SYSTEM_VER", k.sys_ver);
                for (auto& ch : k.title) if (ch == '\n' || ch == '\r') ch = ' ';
            }
        }
        if (want_icon && e.id == 0x1200 && e.size > 0 && e.size <= (4u << 20)) {
            k.icon_png.assign(e.size, '\0');
            if (!read_at(fd, e.off, &k.icon_png[0], e.size)) k.icon_png.clear();
        }
    }

    if (depth == D_LOOK) {
        // the last bytes of the file, and the first of the game data: a cut-off or unreadable copy usually fails here
        uint8_t probe[4096];
        bool ok = true;
        uint64_t at = o.size > sizeof(probe) ? o.size - sizeof(probe) : 0;
        if (!read_at(fd, at, probe, (size_t)(o.size - at))) ok = false;
        if (ok && pfs_in && k.pfs_size >= sizeof(probe) && !read_at(fd, k.pfs_off, probe, sizeof(probe))) ok = false;
        if (!ok) o.checks.push_back({V_FLAW, "Drive", "the start of the game data or the end of the file cannot be read"});
        else o.checks.push_back({V_SOUND, "Readable", "start of the game data and end of the file read fine"});
        c.report(true);
        conclude(o);
        close(fd);
        o.seconds = now_s() - t0;
        return;
    }

    // ---- full proof
    // Everything this will read, for the progress bar.
    uint64_t ent_bytes = 0;
    for (size_t i = 1; i < entries.size(); i++) if ((uint64_t)entries[i].off + entries[i].size <= o.size) ent_bytes += entries[i].size;   // the first is the digest table itself
    c.total = ent_bytes + (body_in ? k.body_size : 0) + (pfs_in ? k.pfs_size : 0);
    c.report(true);

    // Entry digests
    std::string dig_tab;
    if (digests_entry && (uint64_t)digests_entry->off + digests_entry->size <= o.size && digests_entry->size >= 32 && digests_entry->size <= (4u << 20)) {
        dig_tab.assign(digests_entry->size, '\0');
        if (!read_at(fd, digests_entry->off, &dig_tab[0], digests_entry->size)) dig_tab.clear();
    }
    if (dig_tab.empty()) {
        o.checks.push_back({V_UNSURE, "Entries", digests_entry ? "the digest table cannot be read" : "this package has no digest table"});
    } else {
        int ok = 0, bad = 0;
        std::string bad_names;
        for (size_t i = 1; i < entries.size(); i++) {
            const Entry& e = entries[i];
            if (c.cancelled()) { o.cancelled = true; break; }
            if (e.size == 0 || (i + 1) * 32 > dig_tab.size()) continue;
            if ((uint64_t)e.off + e.size > o.size) { bad++; bad_names += (bad_names.empty() ? "" : ", ") + pkg_entry_name(e.id) + " (beyond the end)"; continue; }
            uint8_t d[32];
            int rc = hash_range(c, e.off, e.size, d);
            if (rc == 3) { o.cancelled = true; break; }
            if (rc != 0 || memcmp(d, dig_tab.data() + i * 32, 32) != 0) { bad++; bad_names += (bad_names.empty() ? "" : ", ") + pkg_entry_name(e.id); }
            else ok++;
        }
        if (!o.cancelled) {
            if (bad) o.checks.push_back({V_FLAW, "Entries", strf("%d of %d parts of the package do not match their digest: %s", bad, ok + bad, bad_names.c_str())});
            else o.checks.push_back({V_SOUND, "Entries", strf("all %d parts match their digests", ok)});
        }
        // the table is itself fingerprinted in the header
        if (!o.cancelled) {
            Sha256 h;
            h.update(dig_tab.data(), dig_tab.size());
            uint8_t d[32];
            h.final(d);
            if (!memcmp(d, hdr + 0x140, 32)) o.checks.push_back({V_SOUND, "Digest table", "matches"});
            else o.checks.push_back({V_FLAW, "Digest table", "does not match the header"});
        }
    }

    if (!o.cancelled) {
        if (!body_in) o.checks.push_back({V_FLAW, "Body", "the package body lies beyond the end of the file"});
        else {
            uint8_t d[32];
            int rc = hash_range(c, k.body_off, k.body_size, d);
            if (rc == 3) o.cancelled = true;
            else if (rc == 0) {
                if (!memcmp(d, hdr + 0x160, 32)) o.checks.push_back({V_SOUND, "Body", "matches"});
                else o.checks.push_back({V_FLAW, "Body", "does not match its digest: the package's own file table was changed"});
            }
        }
    }

    if (!o.cancelled) {
        if (k.pfs_size == 0) o.checks.push_back({V_UNSURE, "PFS image", "the package carries no game data image"});
        else if (!pfs_in) {
            o.checks.push_back({V_FLAW, "PFS image", strf("the game data runs to byte %s but the file ends at %s",
                                                           human_size(k.pfs_off + k.pfs_size).c_str(), human_size(o.size).c_str())});
        } else {
            uint8_t d_all[32], d_first[32];
            uint64_t first = k.pfs_size < 0x10000 ? k.pfs_size : 0x10000;
            int rc = hash_range(c, k.pfs_off, k.pfs_size, d_all, nullptr, first, d_first);
            if (rc == 3) o.cancelled = true;
            else if (rc == 0) {
                o.pfs_hex = to_hex(d_all, 32);
                if (!memcmp(d_first, hdr + 0x460, 32)) o.checks.push_back({V_SOUND, "PFS start", "the first 64 KB of the game data match"});
                else o.checks.push_back({V_FLAW, "PFS start", "the first 64 KB of the game data do not match their digest"});
                if (!memcmp(d_all, hdr + 0x440, 32)) o.checks.push_back({V_SOUND, "PFS image", strf("all %s of game data match", human_size(k.pfs_size).c_str())});
                else o.checks.push_back({V_FLAW, "PFS image", strf("%s of game data do not match their digest", human_size(k.pfs_size).c_str())});
            } else if (rc == 1) {
                o.checks.push_back({V_FLAW, "PFS image", "the game data ends earlier than the package says"});
            }
        }
    }

    c.report(true);
    conclude(o);
    close(fd);
    o.seconds = now_s() - t0;
}
