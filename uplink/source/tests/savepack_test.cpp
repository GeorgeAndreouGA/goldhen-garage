// Save backups end to end, through the real upload and download runners with a fake cloud: a title's save folder as the
// console has it goes up as a zip, and comes back onto a "USB stick" the way Apollo Save Tool reads one. Also the zips
// made by Uplink 1.07 and earlier, stick conflicts, damaged zips and other zips. No network.
//   savepack_test <workdir>
#include "../src/download.h"
#include "../src/platform.h"
#include "../src/savepack.h"
#include "../src/zipw.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <map>

static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

static std::string W;

static std::string slurp(const std::string& p)
{
    FILE* f = fopen(p.c_str(), "rb");
    if (!f) return "<missing>";
    std::string s;
    char b[65536];
    size_t n;
    while ((n = fread(b, 1, sizeof(b), f)) > 0) s.append(b, n);
    fclose(f);
    return s;
}
static void spit(const std::string& p, const std::string& d)
{
    local_mkdirs(path_dirname(p));
    FILE* f = fopen(p.c_str(), "wb");
    fwrite(d.data(), 1, d.size(), f);
    fclose(f);
}
static std::string noise(size_t n, int seed)
{
    std::string s(n, 0);
    unsigned x = (unsigned)seed * 2654435761u + 1;
    for (size_t i = 0; i < n; i++) { x ^= x << 13; x ^= x >> 17; x ^= x << 5; s[i] = (char)x; }
    return s;
}
static std::vector<std::string> names(const std::string& dir)
{
    std::vector<LocalEntry> v;
    local_list(dir, v);
    std::vector<std::string> out;
    for (auto& e : v) out.push_back(e.name);
    std::sort(out.begin(), out.end());
    return out;
}
static std::string joined(const std::vector<std::string>& v)
{
    std::string s;
    for (auto& x : v) s += "[" + x + "]";
    return s;
}

// What Apollo does with PS4/SAVEDATA (saves.c, read_usb_encrypted_saves): every <folder>/<tid>/<file> not ending in .bin
// is a save, and its key must be <file>.bin beside it. Returns how many it would list with a key and without.
static void apollo_view(const std::string& stick, int& good, int& keyless)
{
    good = keyless = 0;
    std::string base = stick + "/PS4/SAVEDATA";
    for (auto& a : names(base))
        for (auto& t : names(base + "/" + a))
            for (auto& f : names(base + "/" + a + "/" + t)) {
                if (f.size() >= 4 && f.compare(f.size() - 4, 4, ".bin") == 0) continue;
                if (slurp(base + "/" + a + "/" + t + "/" + f + ".bin").size() == 96) good++;
                else keyless++;
            }
}

// A cloud that is a folder: upload() keeps the file, download() hands it back.
class Folder : public Provider {
public:
    std::string root;
    const char* id() const override { return "fake"; }
    std::string title() const override { return "Fake Cloud"; }
    SignInKind kind() const override { return SignInKind::Password; }
    bool configured(std::string&) const override { return true; }
    bool signed_in() const override { return true; }
    std::string account() const override { return "me"; }
    void sign_out() override {}
    std::string destination() const override { return "nowhere"; }
    bool prepare(UploadControl&, std::string&) override { return true; }
    bool upload(const std::string& path, const std::string& name, UploadControl&, std::string&) override
    {
        spit(root + "/" + name, slurp(path));
        return true;
    }
    bool browse_open(UploadControl&, std::string&) override { return true; }
    bool list(const std::string&, std::vector<CloudEntry>&, UploadControl&, std::string&) override { return false; }
    bool download(const CloudEntry& e, const std::string& path, UploadControl&, std::string&) override
    {
        spit(path, slurp(root + "/" + e.id));
        return true;
    }
    bool same_as_local(const CloudEntry& e, const std::string& path, UploadControl&) override { return slurp(root + "/" + e.id) == slurp(path); }
};

static void receive(Folder& cloud, const std::string& file, const std::string& dest, const std::string& stick, UploadStatus& st)
{
    CloudEntry e;
    e.id = e.name = file;
    e.size = slurp(cloud.root + "/" + file).size();
    download_start(&cloud, {RecvItem{e, file}}, dest, &st, stick);
    while (!st.finished) usleep(10000);
    download_wait();
}

int main(int argc, char** argv)
{
    W = argv[1];
    mkdir(W.c_str(), 0755);
    setenv("UPLINK_ROOT", (W + "/root").c_str(), 1);
    log_init(W + "/log.txt");

    // the save folder as it is on the console's drive; one early save has no sdimg_ prefix
    std::string hdd = W + "/root/user/home/1eb71bbd/savedata/CUSA05571";
    std::map<std::string, std::string> want = {
        {"ManualSave_1", noise(3 << 20, 1)}, {"ManualSave_1.bin", noise(96, 2)},
        {"AutoSave_0", noise(1 << 20, 3)},   {"AutoSave_0.bin", noise(96, 4)},
        {"UserSettings", noise(32768, 5)},   {"UserSettings.bin", noise(96, 6)},
    };
    for (auto& f : want) spit(hdd + "/" + (f.first.find('.') == std::string::npos && f.first != "UserSettings" ? "sdimg_" : "") + f.first, f.second);

    Folder cloud;
    cloud.root = W + "/cloud";
    local_mkdirs(cloud.root);

    // send, the way the Save data screen does it
    std::string newzip = "CUSA05571 The Witcher 3_ Wild Hunt save 2026-12-28.zip";
    {
        SendItem it;
        it.path = hdd;
        it.dir = true;
        it.name = newzip.substr(0, newzip.size() - 4);
        it.save_root = "PS4/SAVEDATA/" + save_account_folder("1eb71bbd") + "/CUSA05571";
        UploadStatus st;
        upload_start(&cloud, {it}, &st);
        while (!st.finished) usleep(10000);
        upload_wait();
        CHECK(st.ok_count == 1 && st.errors.empty(), "upload: %s", st.summary.c_str());
    }
    // unzipped by hand at the root of a stick, it is already right
    {
        std::string stick = W + "/byhand";
        local_mkdirs(stick);
        std::string cmd = "cd '" + stick + "' && unzip -q '" + cloud.root + "/" + newzip + "'";
        CHECK(system(cmd.c_str()) == 0, "unzip refused the new zip");
        int good, keyless;
        apollo_view(stick, good, keyless);
        CHECK(good == 3 && keyless == 0, "new zip unzipped by hand: %d with a key, %d without", good, keyless);
    }
    // a zip from 1.07 and earlier: the folder named after the save, with the console's own file names
    std::string oldzip = "CUSA05571 The Witcher 3_ Wild Hunt save 2026-12-27.zip";
    {
        std::string err;
        CHECK(zip_folder(hdd, cloud.root + "/" + oldzip, oldzip.substr(0, oldzip.size() - 4), nullptr, nullptr, err), "old zip: %s", err.c_str());
        std::string stick = W + "/byhand_old";
        local_mkdirs(stick + "/PS4/SAVEDATA/x");
        std::string cmd = "cd '" + stick + "/PS4/SAVEDATA/x' && unzip -q '" + cloud.root + "/" + oldzip + "'";
        CHECK(system(cmd.c_str()) == 0, "unzip refused the old zip");
        int good, keyless;
        apollo_view(stick, good, keyless);
        // the fault this fixes: the two prefixed images have no key as far as Apollo can tell
        CHECK(good == 1 && keyless == 2, "old zip unzipped by hand: %d with a key, %d without", good, keyless);
    }

    std::string target = "/PS4/SAVEDATA/000000001eb71bbd/CUSA05571";
    for (const std::string& zip : {oldzip, newzip}) {
        std::string stick = W + (zip == oldzip ? "/stick_old" : "/stick_new");
        local_mkdirs(stick);
        UploadStatus st;
        receive(cloud, zip, stick + "/Uplink", stick, st);
        CHECK(st.ok && st.saves_ready == 3 && st.errors.empty(), "%s: ok=%d ready=%d %s", zip.c_str(), st.ok, st.saves_ready, joined(st.errors).c_str());
        // the old zip has no account folder of its own, so it gets the console user's (the host's stand-in user)
        std::string dir = stick + (zip == oldzip ? "/PS4/SAVEDATA/0000000010000000/CUSA05571" : target);
        CHECK(names(dir).size() == want.size(), "files: %s", joined(names(dir)).c_str());
        for (auto& f : want) CHECK(slurp(dir + "/" + f.first) == f.second, "%s differs or is missing", f.first.c_str());
        int good, keyless;
        apollo_view(stick, good, keyless);
        CHECK(good == 3 && keyless == 0, "%d with a key, %d without", good, keyless);
        CHECK(slurp(stick + "/Uplink/" + zip) == slurp(cloud.root + "/" + zip), "the zip itself was not kept");

        // again: nothing to do, nothing doubled
        UploadStatus st2;
        receive(cloud, zip, stick + "/Uplink", stick, st2);
        CHECK(st2.ok && st2.skipped == 1 && st2.saves_ready == 3 && names(stick + "/PS4/SAVEDATA").size() == 1, "second run: ready=%d %s", st2.saves_ready, joined(st2.errors).c_str());

        // a file lost since: put back, the rest untouched
        unlink((dir + "/AutoSave_0").c_str());
        UploadStatus st3;
        receive(cloud, zip, stick + "/Uplink", stick, st3);
        CHECK(st3.ok && slurp(dir + "/AutoSave_0") == want["AutoSave_0"], "a missing save was not put back: %s", joined(st3.errors).c_str());

        // a different save of the same name: nothing is replaced and nothing is added
        std::string other = noise(1000, 9);
        spit(dir + "/ManualSave_1", other);
        unlink((dir + "/AutoSave_0").c_str());
        UploadStatus st4;
        receive(cloud, zip, stick + "/Uplink", stick, st4);
        CHECK(!st4.ok && st4.errors.size() == 1 && st4.saves_ready == 0, "conflict: ok=%d %s", st4.ok, joined(st4.errors).c_str());
        CHECK(slurp(dir + "/ManualSave_1") == other && !local_exists(dir + "/AutoSave_0"), "a conflict changed the stick");
        if (!st4.errors.empty()) printf("  conflict message: %s\n", st4.errors[0].c_str());
    }
    // two backups of a game in one batch: the newer one gets the stick, whichever was listed first
    {
        std::string stick = W + "/stick_two";
        local_mkdirs(stick);
        std::string older = noise(2000, 11);
        std::string alt = W + "/older_hdd";
        spit(alt + "/sdimg_ManualSave_1", older);
        spit(alt + "/ManualSave_1.bin", want["ManualSave_1.bin"]);
        std::string oldname = "CUSA05571 The Witcher 3_ Wild Hunt save 2026-11-02.zip", err;
        CHECK(zip_folder(alt, cloud.root + "/" + oldname, oldname.substr(0, oldname.size() - 4), nullptr, nullptr, err), "%s", err.c_str());
        std::vector<RecvItem> items;
        for (const std::string& n : {oldname, newzip}) {
            CloudEntry e;
            e.id = e.name = n;
            e.size = slurp(cloud.root + "/" + n).size();
            items.push_back(RecvItem{e, n});
        }
        UploadStatus st;
        download_start(&cloud, items, stick + "/Uplink", &st, stick);
        while (!st.finished) usleep(10000);
        download_wait();
        CHECK(slurp(stick + target + "/ManualSave_1") == want["ManualSave_1"], "the older backup took the place");
        CHECK(st.ok_count == 2 && st.saves_ready == 3 && st.errors.size() == 1, "two backups: ok=%d ready=%d %s", st.ok_count, st.saves_ready, joined(st.errors).c_str());
    }
    // the user's own manual rename, in a folder named as the zip was, counts as already there
    {
        std::string stick = W + "/stick_renamed";
        std::string dir = stick + "/PS4/SAVEDATA/x/" + oldzip.substr(0, oldzip.size() - 4);
        for (auto& f : want) spit(dir + "/" + f.first, f.second);
        SaveUnpack u;
        std::string err;
        CHECK(save_unpack(cloud.root + "/" + oldzip, stick, "1", u, nullptr, err) && u.saves == 3, "renamed by hand: %s", err.c_str());
        CHECK(names(stick + "/PS4/SAVEDATA").size() == 1, "saves were doubled: %s", joined(names(stick + "/PS4/SAVEDATA")).c_str());
    }
    // to the console: kept as a zip, and the user is told a stick is needed
    {
        UploadStatus st;
        receive(cloud, newzip, W + "/console/downloads", "", st);
        CHECK(st.ok && st.save_zips_kept == 1 && st.saves_ready == 0, "console: kept=%d", st.save_zips_kept);
    }
    // a zip that is not a save is left alone
    {
        std::string pics = W + "/pics";
        spit(pics + "/a.png", noise(5000, 1));
        spit(pics + "/a.bin", noise(96, 1));
        std::string err;
        CHECK(zip_folder(pics, cloud.root + "/photos.zip", "Holiday", nullptr, nullptr, err), "%s", err.c_str());
        std::string stick = W + "/stick_pics";
        local_mkdirs(stick);
        UploadStatus st;
        receive(cloud, "photos.zip", stick + "/Uplink", stick, st);
        CHECK(st.ok && st.saves_ready == 0 && st.save_zips_kept == 0 && !local_exists(stick + "/PS4"), "a photo zip was taken for a save");
        spit(cloud.root + "/junk.zip", noise(4000, 3));
        UploadStatus st2;
        receive(cloud, "junk.zip", stick + "/Uplink", stick, st2);
        CHECK(st2.ok && !local_exists(stick + "/PS4"), "junk was taken for a save: %s", joined(st2.errors).c_str());
    }
    // damaged on the way: said so, and nothing half-written is left for Apollo to list
    {
        std::string z = slurp(cloud.root + "/" + newzip);
        z[z.size() / 2] ^= 0x55;
        spit(cloud.root + "/bad.zip", z);
        std::string stick = W + "/stick_bad";
        local_mkdirs(stick);
        SaveUnpack u;
        std::string err;
        CHECK(!save_unpack(cloud.root + "/bad.zip", stick, "1", u, nullptr, err) && u.is_save && !err.empty(), "damage not noticed: %s", err.c_str());
        CHECK(names(stick + target).empty(), "left behind: %s", joined(names(stick + target)).c_str());
        // cancelled part way: the same
        int calls = 0;
        CHECK(!save_unpack(cloud.root + "/" + newzip, stick, "1", u, [&] { return ++calls > 4; }, err) && err == "cancelled", "cancel: %s", err.c_str());
        CHECK(names(stick + target).empty(), "left after cancel: %s", joined(names(stick + target)).c_str());
    }

    printf("%s\n", fails ? "SAVEPACK TEST FAILED" : "savepack test passed");
    return fails ? 1 : 0;
}
