// Drives the Drive / OneDrive / Dropbox providers against tests/mock_cloud.py.
//   cloud_test <cacert.pem> <port> <workdir> [resume | recv | noscope | nowrite | trashed]
//   (default: sign in and upload; resume: upload again after a restart; recv: browse and download everything the mock
//   serves from $MOCK_LIB into <workdir>/recv; noscope: Dropbox answers missing_scope; nowrite: Dropbox refuses uploads;
//   trashed: the user has put the Drive folder in the trash since the last upload)
#include "../src/cloud.h"
#include "../src/net.h"
#include "../src/store.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>

static void make_file(const std::string& path, size_t n, unsigned seed)
{
    FILE* f = fopen(path.c_str(), "wb");
    unsigned x = seed * 2654435761u + 99;
    for (size_t i = 0; i < n; i++) { x = x * 1103515245u + 12345u; fputc((x >> 16) & 255, f); }
    fclose(f);
}

static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

static std::string lc(std::string s) { for (auto& c : s) if (c >= 'A' && c <= 'Z') c = (char)(c + 32); return s; }

// Lists a folder and everything under it, downloads every file into dest (same layout) and checks sizes and ordering.
static void walk(Provider* p, const char* pid, const std::string& folder, const std::string& dest, UploadControl& uc, int depth)
{
    std::vector<CloudEntry> v;
    std::string err;
    mkdir(dest.c_str(), 0755);
    CHECK(p->list(folder, v, uc, err), "%s list: %s", pid, err.c_str());
    for (size_t i = 1; i < v.size(); i++) {
        const CloudEntry &a = v[i - 1], &b = v[i];
        bool ordered = a.dir != b.dir ? a.dir : lc(a.name) <= lc(b.name);
        CHECK(ordered, "%s listing out of order: %s before %s", pid, a.name.c_str(), b.name.c_str());
    }
    for (const CloudEntry& e : v) {
        CHECK(strcmp(pid, "gdrive") != 0 || e.name.find(".gdoc") == std::string::npos, "%s listed a Google Doc (%s)", pid, e.name.c_str());
        std::string local = dest + "/" + safe_local_name(e.name);
        if (e.dir) { if (depth < 6) walk(p, pid, e.id, local, uc, depth + 1); continue; }
        uint64_t last = 0, total = 0;
        uc.progress = [&](uint64_t d, uint64_t t) { last = d; total = t; };
        bool ok = p->download(e, local, uc, err);
        struct stat st;
        bool there = stat(local.c_str(), &st) == 0;
        if (e.name == "badhash.bin") {
            CHECK(!ok && err.find("checksum") != std::string::npos, "%s: a wrong checksum was accepted (%s)", pid, err.c_str());
            CHECK(!there, "%s: a file that failed its checksum was left behind", pid);
            continue;
        }
        CHECK(ok, "%s download %s: %s", pid, e.name.c_str(), err.c_str());
        CHECK(there && (uint64_t)st.st_size == e.size, "%s: %s is %lld bytes, listing said %llu", pid, e.name.c_str(), there ? (long long)st.st_size : -1LL, (unsigned long long)e.size);
        CHECK(last == e.size && total == e.size, "%s progress %llu/%llu for %llu", pid, (unsigned long long)last, (unsigned long long)total, (unsigned long long)e.size);
        printf("%s: received %s (%llu bytes)\n", pid, local.c_str(), (unsigned long long)e.size);
    }
}

int main(int argc, char** argv)
{
    std::string pem, err;
    read_text_file(argv[1], pem);
    net_load_ca(pem, err);
    std::string port = argv[2], work = argv[3];
    std::string mode = argc > 4 ? argv[4] : "";
    bool resume = mode == "resume", recv = mode == "recv", noscope = mode == "noscope";
    bool nowrite = mode == "nowrite", trashed = mode == "trashed";
    mkdir(work.c_str(), 0755);
    log_init(work + "/log.txt");
    write_text_file(work + "/clients.json", "{\"google.client_id\":\"cid\",\"google.client_secret\":\"sec\",\"microsoft.client_id\":\"mid\",\"dropbox.app_key\":\"dkey\"}");
    clients_open(work + "/clients.json");
    store_open(work + "/store.json");
    std::string base = "http://127.0.0.1:" + port;
    CloudEndpoints& e = cloud_endpoints();
    e.google_device = base + "/google/device/code"; e.google_token = base + "/google/token"; e.google_api = base + "/google";
    e.ms_oauth = base + "/ms/common/oauth2/v2.0"; e.ms_graph = base + "/ms/v1.0";
    e.dropbox_authorize = base + "/dbx/authorize"; e.dropbox_api = base + "/dbx"; e.dropbox_content = base + "/dbx-content";

    struct T { const char* name; size_t size; };
    T tests[] = {{"empty.bin", 0}, {"small ünï.bin", 123456}, {"mid.bin", 5 * 1048576 + 7}, {"big.bin", 20 * 1048576 + 1}};
    for (auto& t : tests) make_file(work + "/" + t.name, t.size, (unsigned)t.size);

    if (recv || noscope) {
        CHECK(safe_local_name("../../etc/passwd").find('/') == std::string::npos, "slashes survive safe_local_name");
        CHECK(safe_local_name("..") == "file" && safe_local_name("").size() > 0, "safe_local_name of .. or empty");
        std::string longname(400, 'a'), u8;
        for (int i = 0; i < 120; i++) u8 += "\xC3\xBC";   // 240 bytes of ü
        std::string cut = safe_local_name(u8 + ".zip");
        CHECK(longname.size() > safe_local_name(longname).size() && safe_local_name(longname).size() <= 150, "long names are not shortened");
        CHECK(cut.size() <= 150 && cut.size() > 4 && cut.substr(cut.size() - 4) == ".zip" && (cut.size() - 4) % 2 == 0, "a long UTF-8 name was cut inside a character (%zu bytes)", cut.size());
        mkdir((work + "/recv").c_str(), 0755);
        UploadControl uc;
        uc.status = [](const std::string& s) { printf("   [%s]\n", s.c_str()); };
        for (const char* id : {"gdrive", "onedrive", "dropbox"}) {
            Provider* p = cloud_provider(id);
            if (noscope && strcmp(id, "dropbox") != 0) continue;
            CHECK(p->signed_in(), "%s lost its sign-in", id);
            bool opened = p->browse_open(uc, err);
            CHECK(opened, "%s browse_open: %s", id, err.c_str());
            if (noscope) {
                std::vector<CloudEntry> v;
                CHECK(!p->list("", v, uc, err) && err.find("files.metadata.read") != std::string::npos, "dropbox without read permission: %s", err.c_str());
                CloudEntry fake; fake.id = "id:xx"; fake.name = "x";
                CHECK(!p->download(fake, work + "/recv/noscope.bin", uc, err) && err.find("files.content.read") != std::string::npos, "dropbox download without permission: %s", err.c_str());
                printf("dropbox: no read permission -> \"%s\"\n", err.c_str());
                continue;
            }
            CHECK(!p->receive_root().empty(), "%s has no receive root label", id);
            std::vector<CloudEntry> top;
            CHECK(p->list("", top, uc, err), "%s top list: %s", id, err.c_str());
            CHECK(top.size() >= 4, "%s top level has only %zu entries (paging broken?)", id, top.size());
            walk(p, id, "", work + "/recv/" + id, uc, 0);
        }
        printf(fails ? "FAILED (%d)\n" : "RECEIVE OK\n", fails);
        return fails ? 1 : 0;
    }

    if (nowrite) {
        // an app without files.content.write: every upload has to end, with advice, not go round for ever
        Provider* p = cloud_provider("dropbox");
        UploadControl uc;
        CHECK(p->prepare(uc, err), "dropbox prepare: %s", err.c_str());
        for (const char* n : {"small ünï.bin", "big.bin"}) {
            make_file(work + "/" + n, strcmp(n, "big.bin") ? 123456 : 20 * 1048576 + 1, 7);
            bool ok = p->upload(work + "/" + n, n, uc, err);
            CHECK(!ok && err.find("files.content.write") != std::string::npos, "dropbox upload of %s without write permission: ok=%d %s", n, ok, err.c_str());
            printf("dropbox: no write permission, %s -> \"%s\"\n", n, err.c_str());
        }
        printf(fails ? "FAILED (%d)\n" : "NOWRITE OK\n", fails);
        return fails ? 1 : 0;
    }
    if (trashed) {
        Provider* p = cloud_provider("gdrive");
        UploadControl uc;
        CHECK(p->prepare(uc, err), "gdrive prepare: %s", err.c_str());
        make_file(work + "/after-trash.bin", 5000, 3);
        CHECK(p->upload(work + "/after-trash.bin", "after-trash.bin", uc, err), "gdrive upload: %s", err.c_str());
        printf(fails ? "FAILED (%d)\n" : "TRASHED DONE\n", fails);
        return fails ? 1 : 0;
    }

    for (const char* id : {"gdrive", "onedrive", "dropbox"}) {
        Provider* p = cloud_provider(id);
        std::string why;
        CHECK(p->configured(why), "%s not configured: %s", id, why.c_str());
        if (!resume) {
            CHECK(!p->signed_in(), "%s signed in before sign-in", id);
            DevicePrompt dp;
            if (p->kind() == SignInKind::DeviceCode) {
                CHECK(p->begin_device(dp, err), "%s begin_device: %s", id, err.c_str());
                printf("%s: show code %s at %s\n", id, dp.code.c_str(), dp.url.c_str());
                Provider::Poll r = Provider::Poll::Pending;
                for (int i = 0; i < 20 && (r == Provider::Poll::Pending || r == Provider::Poll::SlowDown); i++) { sleep(1); r = p->poll_device(err); }
                CHECK(r == Provider::Poll::Done, "%s sign-in did not finish: %s", id, err.c_str());
            } else {
                CHECK(p->begin_paste(dp, err), "%s begin_paste: %s", id, err.c_str());
                printf("%s: open %s\n", id, dp.url.c_str());
                CHECK(dp.url.find("code_challenge=") != std::string::npos && dp.url.find("token_access_type=offline") != std::string::npos, "dropbox url");
                CHECK(!p->finish_paste("WRONG", err), "wrong code accepted");
                CHECK(p->finish_paste("DBXCODE", err), "%s finish_paste: %s", id, err.c_str());
            }
            CHECK(p->signed_in(), "%s not signed in afterwards", id);
            printf("%s: signed in as %s\n", id, p->account().c_str());
        } else {
            CHECK(p->signed_in(), "%s lost its sign-in between runs", id);
        }
        UploadControl uc;
        uc.status = [](const std::string& s) { printf("   [%s]\n", s.c_str()); };
        CHECK(p->prepare(uc, err), "%s prepare: %s", id, err.c_str());
        for (auto& t : tests) {
            if (resume && t.size != 123456) continue;
            uint64_t last = 0, total = 0;
            uc.progress = [&](uint64_t d, uint64_t t2) { last = d; total = t2; };
            std::string name = std::string(resume ? "again-" : "") + t.name;
            bool ok = p->upload(work + "/" + t.name, name, uc, err);
            CHECK(ok, "%s upload %s: %s", id, name.c_str(), err.c_str());
            CHECK(last == t.size && total == t.size, "%s progress %llu/%llu for %zu", id, (unsigned long long)last, (unsigned long long)total, t.size);
            printf("%s: uploaded %s (%zu bytes)\n", id, name.c_str(), t.size);
        }
    }
    printf(fails ? "FAILED (%d)\n" : "ALL OK\n", fails);
    return fails ? 1 : 0;
}
