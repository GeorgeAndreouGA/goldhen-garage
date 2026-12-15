// Drives the Drive / OneDrive / Dropbox providers against tests/mock_cloud.py.
//   cloud_test <cacert.pem> <port> <workdir> [resume]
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

int main(int argc, char** argv)
{
    std::string pem, err;
    read_text_file(argv[1], pem);
    net_load_ca(pem, err);
    std::string port = argv[2], work = argv[3];
    bool resume = argc > 4;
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
