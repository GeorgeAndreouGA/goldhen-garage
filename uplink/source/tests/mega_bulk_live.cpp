// Live test of bulk transfers against real MEGA with a throwaway anonymous account: many files in folders, sent and
// received through the provider and the runners the app uses, then both run again (nothing may move twice).
//   mega_bulk_live <cacert.pem> <workdir> [files]
#include "../src/mega.h"
#include "../src/net.h"
#include "../src/cloud.h"
#include "../src/store.h"
#include "../src/upload.h"
#include "../src/download.h"
#include "../src/zipw.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>

static int fails = 0;
#define CHECK(x) do { if (x) printf("ok   %s\n", #x); else { printf("FAIL %s (line %d) %s\n", #x, __LINE__, err.c_str()); fails++; } fflush(stdout); } while (0)

static void make_file(const std::string& path, size_t n, unsigned seed)
{
    FILE* f = fopen(path.c_str(), "wb");
    unsigned x = seed * 2654435761u + 12345;
    for (size_t i = 0; i < n; i++) { x = x * 1103515245u + 12345u; fputc((x >> 16) & 255, f); }
    fclose(f);
}

static std::string slurp(const std::string& p)
{
    std::string s;
    read_text_file(p, s);
    return s;
}

static void report(const UploadStatus& st, time_t t0)
{
    printf("     %s (%ld s)\n", st.summary.c_str(), (long)(time(nullptr) - t0));
    for (auto& e : st.errors) printf("     ! %s\n", e.c_str());
}

int main(int argc, char** argv)
{
    if (argc < 3) { fprintf(stderr, "usage: mega_bulk_live cacert.pem workdir [files]\n"); return 2; }
    std::string work = argv[2];
    const int count = argc > 3 ? atoi(argv[3]) : 150;
    mkdir(work.c_str(), 0755);
    setenv("UPLINK_ROOT", (work + "/root").c_str(), 1);
    log_init(work + "/log.txt");
    std::string pem, err;
    if (!read_text_file(argv[1], pem) || !net_load_ca(pem, err)) { fprintf(stderr, "CA: %s\n", err.c_str()); return 2; }

    // the files: folders in folders, odd names, sizes from nothing to a few megabytes
    const std::string src = work + "/Bulk";
    mkdir(src.c_str(), 0755);
    const char* dirs[] = {"", "/one", "/one/two", "/one/two/three", "/Ελληνικά", "/spaces in the name"};
    for (const char* d : dirs) mkdir((src + d).c_str(), 0755);
    for (int i = 0; i < count; i++) {
        size_t n = i == 0 ? 0 : i == 1 ? 5000000 : i == 2 ? 1048576 : (size_t)(i * 977 % 40000);
        make_file(src + dirs[i % 6] + strf("/file %03d.bin", i), n, (unsigned)i + 1);
    }

    Mega m;
    CHECK(m.create_anonymous(err));
    store_open(work + "/accounts.json");
    store_set("mega.email", "throwaway");
    store_set("mega.sid", m.session().sid);
    store_set("mega.master", base64url_encode(m.session().master.data(), 16));
    Provider* p = cloud_provider("mega");

    std::vector<FolderFile> files;
    CHECK(folder_files(src, "Bulk", files, err));
    CHECK((int)files.size() == count);
    std::vector<SendItem> items;
    for (auto& f : files) { SendItem s; s.path = f.path; s.name = f.name; s.folder = f.folder; s.size = f.size; items.push_back(s); }

    auto send = [&](UploadStatus& st) {
        time_t t0 = time(nullptr);
        upload_start(p, items, &st);
        while (!st.finished) usleep(100000);
        upload_wait();
        report(st, t0);
    };
    { UploadStatus st; send(st); CHECK(st.ok && st.ok_count == count && st.skipped == 0); }
    { UploadStatus st; send(st); CHECK(st.ok && st.ok_count == 0 && st.skipped == count); }

    UploadControl uc;
    std::vector<CloudEntry> top, picked;
    CHECK(p->browse_open(uc, err));
    CHECK(p->list("", top, uc, err));
    for (auto& e : top) if (e.name == "PS4 Uplink") CHECK(p->list(e.id, picked, uc, err));
    CHECK(picked.size() == 1 && picked[0].name == "Bulk" && picked[0].dir);
    std::vector<RecvItem> want;
    std::string note;
    CHECK(download_expand(p, picked, want, note, uc, err));
    CHECK((int)want.size() == count && note.empty());

    const std::string dest = work + "/got";
    auto receive = [&](UploadStatus& st) {
        time_t t0 = time(nullptr);
        download_start(p, want, dest, &st);
        while (!st.finished) usleep(100000);
        download_wait();
        report(st, t0);
    };
    { UploadStatus st; receive(st); CHECK(st.ok && st.ok_count == count); }
    int same = 0;
    for (auto& f : files) if (slurp(f.path) == slurp(dest + "/" + f.folder + "/" + f.name) && local_exists(dest + "/" + f.folder + "/" + f.name)) same++;
    printf("     %d of %d identical\n", same, count);
    CHECK(same == count);
    { UploadStatus st; receive(st); CHECK(st.ok && st.ok_count == 0 && st.skipped == count); }

    printf(fails ? "%d FAILED\n" : "MEGA BULK LIVE OK\n", fails);
    return fails ? 1 : 0;
}
