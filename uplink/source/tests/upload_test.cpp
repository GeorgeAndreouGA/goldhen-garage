// Drives the upload runner (upload.cpp) with a scripted fake provider: retries, skipped items, folders zipped on the way,
// the overall counters, leftover temporary zips, what a zip must not contain. No network.
//   upload_test <workdir>
#include "../src/upload.h"
#include "../src/platform.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <map>

static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

static void make_file(const std::string& path, size_t n)
{
    FILE* f = fopen(path.c_str(), "wb");
    for (size_t i = 0; i < n; i++) fputc((int)(i * 31 + 7) & 255, f);
    fclose(f);
}

// What the fake service does with a file, by remote name.
class Fake : public Provider {
public:
    std::map<std::string, int> calls;
    std::vector<std::string> got;
    const char* id() const override { return "fake"; }
    std::string title() const override { return "Fake Cloud"; }
    SignInKind kind() const override { return SignInKind::Password; }
    bool configured(std::string&) const override { return true; }
    bool signed_in() const override { return true; }
    std::string account() const override { return "me"; }
    void sign_out() override {}
    std::string destination() const override { return "nowhere"; }
    int hiccups = 0, prepared = 0;   // prepare() fails this many times first, as a dropped connection would
    bool prepare(UploadControl&, std::string& err) override
    {
        if (++prepared <= hiccups) { err = "server closed the connection"; return false; }
        return true;
    }
    bool upload(const std::string& path, const std::string& name, UploadControl& uc, std::string& err) override
    {
        int n = ++calls[name];
        struct stat st;
        stat(path.c_str(), &st);
        if (name == "flaky.bin" && n < 3) { err = "timed out waiting for the server"; return false; }
        if (name == "limited.bin" && n < 2) { err = "Dropbox: HTTP 429 - too_many_requests"; return false; }
        if (name == "denied.bin") { err = "Fake: HTTP 403 - forbidden"; return false; }
        if (uc.progress) { uc.progress(st.st_size / 2, st.st_size); uc.progress(st.st_size, st.st_size); }
        got.push_back(name + ":" + std::to_string((long long)st.st_size));
        return true;
    }
};

static void run(Fake& p, const std::vector<SendItem>& items, UploadStatus& st)
{
    upload_start(&p, items, &st);
    while (!st.finished) usleep(20000);
    upload_wait();
}

int main(int argc, char** argv)
{
    std::string w = argv[1];
    mkdir(w.c_str(), 0755);
    setenv("UPLINK_ROOT", (w + "/root").c_str(), 1);
    log_init(w + "/log.txt");

    make_file(w + "/ok.bin", 5000);
    make_file(w + "/flaky.bin", 3000);
    make_file(w + "/limited.bin", 2000);
    make_file(w + "/denied.bin", 1000);
    mkdir((w + "/folder").c_str(), 0755);
    make_file(w + "/folder/a.dat", 40000);
    make_file(w + "/folder/b.dat", 60000);

    auto file = [&](const char* n, size_t sz) { SendItem it; it.path = w + "/" + n; it.name = n; it.size = sz; return it; };
    SendItem dir; dir.path = w + "/folder"; dir.dir = true; dir.name = "My folder"; dir.size = 100000;
    SendItem gone; gone.path = w + "/does-not-exist"; gone.dir = true; gone.name = "Gone folder"; gone.size = 777;

    // leftover zips from a crashed run are removed at start-up, anything else in that folder is left alone
    std::string tmp = platform_data_dir() + "/tmp";
    local_mkdirs(tmp);
    make_file(tmp + "/old save.zip", 1000);
    make_file(tmp + "/keep.txt", 10);
    upload_clean_temp();
    CHECK(!local_exists(tmp + "/old save.zip"), "leftover zip was not removed");
    CHECK(local_exists(tmp + "/keep.txt"), "a file that is not a zip was removed");

    {   // a mixed batch
        Fake p;
        UploadStatus st;
        std::vector<SendItem> items = {file("ok.bin", 5000), file("flaky.bin", 3000), file("limited.bin", 2000), file("denied.bin", 1000), gone, dir};
        run(p, items, st);
        printf("summary: %s\n", st.summary.c_str());
        for (auto& e : st.errors) printf("  error: %s\n", e.c_str());
        for (auto& g : p.got) printf("  got: %s\n", g.c_str());
        CHECK(st.finished && !st.ok, "finished/ok flags");
        CHECK(st.ok_count == 4, "ok_count %d (want 4: ok, flaky, limited, folder)", st.ok_count);
        CHECK(p.calls["flaky.bin"] == 3, "flaky.bin tried %d times (want 3)", p.calls["flaky.bin"]);
        CHECK(p.calls["limited.bin"] == 2, "a 429 should be retried: limited.bin tried %d times (want 2)", p.calls["limited.bin"]);
        CHECK(p.calls["denied.bin"] == 1, "a 403 must not be retried: %d tries", p.calls["denied.bin"]);
        CHECK(st.errors.size() == 2, "%zu errors (want denied + gone folder)", st.errors.size());
        CHECK(p.calls.count("My folder.zip") == 1, "the folder was not sent as a zip");
        CHECK(st.done == st.all, "overall bar ends at %llu of %llu", (unsigned long long)st.done, (unsigned long long)st.all);
        CHECK(!local_exists(tmp + "/My folder.zip"), "temporary zip not deleted");
    }
    {   // everything fine
        Fake p;
        UploadStatus st;
        run(p, {file("ok.bin", 5000), dir}, st);
        CHECK(st.ok && st.ok_count == 2 && st.errors.empty(), "clean batch: ok=%d count=%d errors=%zu", st.ok, st.ok_count, st.errors.size());
        CHECK(st.done == st.all, "clean batch bar %llu of %llu", (unsigned long long)st.done, (unsigned long long)st.all);
    }
    {   // a ticked folder that holds Uplink's own data: the sign-ins must not travel with it
        struct Peek : Fake {
            std::string zip;
            bool upload(const std::string& path, const std::string& name, UploadControl& uc, std::string& err) override
            {
                read_text_file(path, zip);
                return Fake::upload(path, name, uc, err);
            }
        } p;
        std::string data = platform_data_dir();
        local_mkdirs(data);
        write_text_file(data + "/accounts.json", "SECRET-SIGN-IN");
        write_text_file(data + "/clients.json", "SECRET-APP-KEY");
        write_text_file(data + "/mine.txt", "ordinary file");
        SendItem all; all.path = path_dirname(data); all.dir = true; all.name = "data"; all.size = 100;
        UploadStatus st;
        run(p, {all}, st);
        CHECK(st.ok, "zipping the data folder: %s", st.errors.empty() ? "" : st.errors[0].c_str());
        CHECK(p.zip.find("ordinary file") != std::string::npos, "the user's file is missing from the zip");
        CHECK(p.zip.find("SECRET") == std::string::npos, "the zip carries Uplink's sign-ins");
    }
    {   // a folder that cannot be read all the way through must not be sent as if it were whole
        if (geteuid() != 0) { mkdir((w + "/locked").c_str(), 0755); }
        Fake p;
        std::string big = w + "/half";
        mkdir(big.c_str(), 0755);
        make_file(big + "/a.dat", 100);
        symlink("/nonexistent-target", (big + "/broken").c_str());
        SendItem it; it.path = big; it.dir = true; it.name = "Half"; it.size = 100;
        UploadStatus st;
        run(p, {it}, st);
        CHECK(!st.ok && p.calls.empty() && !st.errors.empty(), "a folder with an unreadable entry was sent as if complete");
    }
    {   // a very long folder name still zips
        Fake p;
        std::string longname(120, 'n');
        for (int i = 0; i < 70; i++) longname += "\xC3\xBC";   // 260 bytes: fine on a USB drive's exFAT, too long for the console
        SendItem it; it.path = w + "/folder"; it.dir = true; it.name = longname; it.size = 100000;
        UploadStatus st;
        run(p, {it}, st);
        CHECK(st.ok, "long folder name: %s", st.errors.empty() ? "" : st.errors[0].c_str());
    }
    {   // one dropped connection while getting ready does not sink the whole batch
        Fake p;
        p.hiccups = 1;
        UploadStatus st;
        run(p, {file("ok.bin", 5000)}, st);
        CHECK(st.ok && p.prepared == 2 && st.errors.empty(), "hiccup while connecting: ok=%d prepared=%d", st.ok, p.prepared);
    }
    {   // cancel before the first item
        Fake p;
        UploadStatus st;
        st.cancel = true;
        run(p, {file("ok.bin", 5000), file("flaky.bin", 3000)}, st);
        CHECK(st.finished && !st.ok && st.ok_count == 0, "cancelled batch sent %d", st.ok_count);
        CHECK(st.summary.compare(0, 7, "Stopped") == 0, "cancelled summary: %s", st.summary.c_str());
    }
    {   // a failure that will hit every file stops the batch instead of failing hundreds one by one; identical files are skipped
        struct Full : Fake {
            std::string why;
            bool keeps_folders() const override { return true; }
            std::vector<std::string> folders;
            bool enter_folder(const std::string& rel, UploadControl&, std::string&) override { folders.push_back(rel); return true; }
            bool already_there(const std::string&, const std::string& name, UploadControl&) override { return name.compare(0, 4, "have") == 0; }
            bool upload(const std::string& path, const std::string& name, UploadControl& uc, std::string& err) override
            {
                if (name.compare(0, 4, "full") == 0) { ++calls[name]; err = why; return false; }
                return Fake::upload(path, name, uc, err);
            }
        };
        auto batch = [&](std::initializer_list<const char*> names) {
            std::vector<SendItem> v;
            for (const char* n : names) { SendItem it = file("ok.bin", 5000); it.name = n; it.folder = "A/B"; v.push_back(it); }
            return v;
        };
        Full full;
        full.why = "storage full or transfer quota exceeded";
        UploadStatus a;
        upload_start(&full, batch({"have1", "new1", "full1", "full2", "full3", "full4", "full5"}), &a);
        while (!a.finished) usleep(20000);
        upload_wait();
        printf("summary: %s\n", a.summary.c_str());
        CHECK(a.skipped == 1 && a.ok_count == 1 && !a.ok, "skipped %d sent %d", a.skipped, a.ok_count);
        CHECK(a.errors.size() == 3 && full.calls["full4"] == 0, "gave up after %zu errors", a.errors.size());
        CHECK(a.summary.find("2 not tried") != std::string::npos, "summary: %s", a.summary.c_str());
        CHECK(!full.folders.empty() && full.folders[0] == "A/B", "folder not entered");

        Full lost;
        lost.why = "session expired, sign in again";
        UploadStatus b;
        upload_start(&lost, batch({"full1", "full2", "full3"}), &b);
        while (!b.finished) usleep(20000);
        upload_wait();
        CHECK(b.errors.size() == 1 && b.summary.find("2 not tried") != std::string::npos, "signed out: %s", b.summary.c_str());

        Full odd;   // trouble with single files does not stop the rest
        odd.why = "HTTP 403 - forbidden";
        UploadStatus c;
        upload_start(&odd, batch({"full1", "full2", "full3", "full4", "new1"}), &c);
        while (!c.finished) usleep(20000);
        upload_wait();
        CHECK(c.errors.size() == 4 && c.ok_count == 1, "file errors: %zu errors, %d sent", c.errors.size(), c.ok_count);

        // a console file that cannot be opened says nothing about the next one, whatever its path says
        CHECK(!cloud_error_hits_everything("cannot open /data/blocked/quota.bin"), "local file error counted against the account");
        CHECK(!cloud_error_hits_everything("MEGA: this file is blocked"), "one blocked file counted against the account");
        CHECK(cloud_error_needs_the_user("MEGA: this account is blocked"), "blocked account not noticed");

        Full all;
        UploadStatus d;
        upload_start(&all, batch({"have1", "have2"}), &d);
        while (!d.finished) usleep(20000);
        upload_wait();
        CHECK(d.ok && d.skipped == 2 && d.summary == "Nothing to do: all 2 are already there.", "all there: %s", d.summary.c_str());
    }

    printf(fails ? "UPLOAD TESTS FAILED (%d)\n" : "UPLOAD TESTS OK\n", fails);
    return fails ? 1 : 0;
}
