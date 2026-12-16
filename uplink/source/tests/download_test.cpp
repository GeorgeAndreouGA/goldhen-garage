// Drives the Receive runner (download.cpp) with a scripted fake provider: folder expansion, safe names, retries, files that
// already exist, no room, cancelling, no .part files left behind. No network.
//   download_test <workdir>
#include "../src/download.h"
#include "../src/platform.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <map>

static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

static uint64_t size_of(const std::string& p) { struct stat st; return stat(p.c_str(), &st) == 0 ? (uint64_t)st.st_size : (uint64_t)-1; }

static CloudEntry F(const char* id, const char* name, uint64_t size) { CloudEntry e; e.id = id; e.name = name; e.size = size; return e; }
static CloudEntry D(const char* id, const char* name) { CloudEntry e; e.id = id; e.name = name; e.dir = true; return e; }

class Fake : public Provider {
public:
    std::map<std::string, int> calls;
    std::map<std::string, std::vector<CloudEntry>> tree;
    const char* id() const override { return "fake"; }
    std::string title() const override { return "Fake Cloud"; }
    SignInKind kind() const override { return SignInKind::Password; }
    bool configured(std::string&) const override { return true; }
    bool signed_in() const override { return true; }
    std::string account() const override { return "me"; }
    void sign_out() override {}
    std::string destination() const override { return "nowhere"; }
    bool prepare(UploadControl&, std::string&) override { return true; }
    bool upload(const std::string&, const std::string&, UploadControl&, std::string&) override { return false; }
    bool browse_open(UploadControl&, std::string&) override { return true; }
    bool list(const std::string& folder, std::vector<CloudEntry>& out, UploadControl&, std::string& err) override
    {
        if (!tree.count(folder)) { err = "no such folder"; return false; }
        out = tree[folder];
        return true;
    }
    bool download(const CloudEntry& e, const std::string& path, UploadControl& uc, std::string& err) override
    {
        int n = ++calls[e.name];
        FILE* f = fopen(path.c_str(), "wb");
        if (!f) { err = "cannot open"; return false; }
        for (uint64_t i = 0; i < e.size && i < (1u << 20); i++) fputc((int)(i * 7 + 1) & 255, f);
        fclose(f);
        if (e.name == "flaky.bin" && n < 3) { err = "connection closed before the whole response arrived"; return false; }
        if (e.name == "denied.bin") { err = "Fake: HTTP 403 - forbidden"; return false; }
        if (uc.progress) { uc.progress(e.size / 2, e.size); uc.progress(e.size, e.size); }
        return true;
    }
};

static void run(Fake& p, const std::vector<RecvItem>& items, const std::string& dest, UploadStatus& st)
{
    download_start(&p, items, dest, &st);
    while (!st.finished) usleep(20000);
    download_wait();
}

static bool has_part(const std::string& dir)
{
    std::vector<LocalEntry> v;
    local_list(dir, v);
    for (auto& e : v) {
        if (e.dir ? has_part(path_join(dir, e.name)) : (e.name.size() > 5 && e.name.compare(e.name.size() - 5, 5, ".part") == 0)) return true;
    }
    return false;
}

int main(int argc, char** argv)
{
    std::string w = argv[1];
    mkdir(w.c_str(), 0755);
    setenv("UPLINK_ROOT", (w + "/root").c_str(), 1);
    log_init(w + "/log.txt");

    Fake p;
    p.tree["d1"] = {F("a", "a.png", 1000), F("b", "b.png", 2000), D("d2", "Trip")};
    p.tree["d2"] = {F("c", "c.jpg", 30000)};
    // a chain of 12 folders, a file in each
    for (int i = 0; i < 12; i++) p.tree[strf("deep%d", i)] = {F(strf("df%d", i).c_str(), "f.txt", 10), D(strf("deep%d", i + 1).c_str(), "level")};
    p.tree["deep12"] = {};

    UploadControl uc;
    std::string err, note;

    {   // expansion
        std::vector<RecvItem> items;
        std::vector<CloudEntry> picked = {D("d1", "Photos"), F("r", "readme.txt", 5), F("x", "../evil.txt", 7), F("y", "a:b?.txt", 3)};
        CHECK(download_expand(&p, picked, items, note, uc, err), "expand: %s", err.c_str());
        std::vector<std::string> rels;
        for (auto& i : items) rels.push_back(i.rel);
        for (auto& r : rels) printf("  %s\n", r.c_str());
        CHECK(items.size() == 6, "%zu files (want 6)", items.size());
        CHECK(rels.size() == 6 && rels[0] == "Photos/a.png" && rels[1] == "Photos/b.png" && rels[2] == "Photos/Trip/c.jpg" && rels[3] == "readme.txt", "paths");
        for (auto& r : rels) {   // every part is a plain name: nothing climbs out of the destination
            CHECK(r[0] != '/' && ("/" + r + "/").find("/../") == std::string::npos && ("/" + r + "/").find("/./") == std::string::npos, "path climbs out: %s", r.c_str());
            CHECK(r.find(':') == std::string::npos && r.find('?') == std::string::npos, "unsafe character in %s", r.c_str());
        }
        CHECK(note.empty(), "unexpected note %s", note.c_str());
        std::vector<RecvItem> deep;
        CHECK(download_expand(&p, {D("deep0", "Deep")}, deep, note, uc, err), "expand deep: %s", err.c_str());
        CHECK(deep.size() == 7 && !note.empty(), "deep tree: %zu files, note '%s'", deep.size(), note.c_str());
        std::vector<RecvItem> bad;
        CHECK(!download_expand(&p, {D("nope", "Missing")}, bad, note, uc, err) && err == "no such folder", "a folder that cannot be listed must fail the expansion");
    }

    std::string dest = w + "/dest";
    {   // a mixed batch
        local_mkdirs(dest);
        write_text_file(dest + "/existing.txt", "keep me");
        std::vector<RecvItem> items = {{F("1", "ok.bin", 5000), "ok.bin"}, {F("2", "flaky.bin", 3000), "Sub/flaky.bin"}, {F("3", "denied.bin", 100), "denied.bin"},
                                       {F("4", "existing.txt", 77), "existing.txt"}, {F("5", "existing.txt", 78), "existing.txt"},
                                       {F("6", "huge.bin", 1ULL << 60), "huge.bin"}, {F("7", "empty.bin", 0), "empty.bin"}};
        UploadStatus st;
        run(p, items, dest, st);
        printf("summary: %s\n", st.summary.c_str());
        for (auto& e : st.errors) printf("  error: %s\n", e.c_str());
        CHECK(st.finished && !st.ok, "flags");
        CHECK(st.ok_count == 5, "ok_count %d (want 5)", st.ok_count);
        CHECK(p.calls["flaky.bin"] == 3, "flaky.bin tried %d times (want 3)", p.calls["flaky.bin"]);
        CHECK(p.calls["denied.bin"] == 1, "a 403 must not be retried: %d", p.calls["denied.bin"]);
        CHECK(p.calls["huge.bin"] == 0, "a file that cannot fit was still tried");
        CHECK(st.errors.size() == 2, "%zu errors (want denied + huge)", st.errors.size());
        CHECK(size_of(dest + "/ok.bin") == 5000, "ok.bin");
        CHECK(size_of(dest + "/Sub/flaky.bin") == 3000, "flaky.bin after retries");
        CHECK(size_of(dest + "/empty.bin") == 0, "empty.bin");
        std::string old;
        read_text_file(dest + "/existing.txt", old);
        CHECK(old == "keep me", "an existing file was overwritten");
        CHECK(size_of(dest + "/existing (2).txt") == 77 && size_of(dest + "/existing (3).txt") == 78, "numbered copies: %lld %lld", (long long)size_of(dest + "/existing (2).txt"), (long long)size_of(dest + "/existing (3).txt"));
        CHECK(!local_exists(dest + "/denied.bin"), "a failed download left a file");
        CHECK(!has_part(dest), "a .part file was left behind");
        CHECK(st.done == st.all, "overall bar ends at %llu of %llu", (unsigned long long)st.done, (unsigned long long)st.all);
    }
    {   // a stale .part from an earlier run is replaced, not trusted
        std::string d2 = w + "/dest2";
        local_mkdirs(d2);
        write_text_file(d2 + "/ok.bin.part", "stale stale stale");
        UploadStatus st;
        run(p, {{F("1", "ok.bin", 5000), "ok.bin"}}, d2, st);
        CHECK(st.ok && size_of(d2 + "/ok.bin") == 5000 && !has_part(d2), "stale part: ok=%d size=%lld", st.ok, (long long)size_of(d2 + "/ok.bin"));
        write_text_file(d2 + "/orphan.part", "x");
        download_clean_partials(d2);
        CHECK(!local_exists(d2 + "/orphan.part"), "orphan .part not removed");
    }
    {   // cancel before the first item
        UploadStatus st;
        st.cancel = true;
        std::string d3 = w + "/dest3";
        run(p, {{F("1", "ok.bin", 5000), "ok.bin"}}, d3, st);
        CHECK(st.finished && !st.ok && st.ok_count == 0 && st.summary.compare(0, 7, "Stopped") == 0, "cancelled: %s", st.summary.c_str());
    }
    printf(fails ? "DOWNLOAD TESTS FAILED (%d)\n" : "DOWNLOAD TESTS OK\n", fails);
    return fails ? 1 : 0;
}
