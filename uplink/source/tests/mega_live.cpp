// Live test against MEGA with a throwaway anonymous account (no e-mail, no password).
//   mega_live <cacert.pem> <workdir>
// Creates the account, a folder, uploads several files (also resumed halfway) and prints public links for verification.
// Then reads everything back: through Mega directly, and through the provider interface and the download runner that the
// app uses.
#include "../src/mega.h"
#include "../src/net.h"
#include "../src/cloud.h"
#include "../src/store.h"
#include "../src/download.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>

static void make_file(const std::string& path, size_t n, unsigned seed)
{
    FILE* f = fopen(path.c_str(), "wb");
    unsigned x = seed * 2654435761u + 12345;
    for (size_t i = 0; i < n; i++) { x = x * 1103515245u + 12345u; fputc((x >> 16) & 255, f); }
    fclose(f);
}

int main(int argc, char** argv)
{
    if (argc < 3) { fprintf(stderr, "usage: mega_live cacert.pem workdir\n"); return 2; }
    log_init("/tmp/mega_live.log");
    std::string pem;
    if (!read_text_file(argv[1], pem)) { fprintf(stderr, "cannot read CA file\n"); return 2; }
    std::string err;
    if (!net_load_ca(pem, err)) { fprintf(stderr, "CA: %s\n", err.c_str()); return 2; }
    std::string work = argv[2];
    mkdir(work.c_str(), 0755);

    Mega m;
    m.pow_threads = 4;
    m.on_status = [](const std::string& s) { printf("  [status] %s\n", s.c_str()); fflush(stdout); };
    printf("creating anonymous account...\n");
    if (!m.create_anonymous(err)) { printf("FAILED: %s\n", err.c_str()); return 1; }
    printf("ok, session %.8s...\n", m.session().sid.c_str());
    printf("SESSION %s\n", m.session().sid.c_str());

    // session persistence round trip
    MegaSession saved = m.session();
    Mega m2;
    m2.on_status = m.on_status;
    if (!m2.resume(saved, err)) { printf("resume FAILED: %s\n", err.c_str()); return 1; }
    printf("resume ok\n");

    uint64_t used = 0, total = 0;
    if (m2.quota(used, total, err)) printf("quota %llu / %llu\n", (unsigned long long)used, (unsigned long long)total);
    else printf("quota: %s\n", err.c_str());

    std::string folder;
    if (!m2.find_or_create_folder("Uplink test", folder, err)) { printf("folder FAILED: %s\n", err.c_str()); return 1; }
    printf("folder handle %s\n", folder.c_str());
    std::string again;
    if (!m2.find_or_create_folder("Uplink test", again, err) || again != folder) { printf("folder lookup FAILED (%s vs %s): %s\n", again.c_str(), folder.c_str(), err.c_str()); return 1; }
    printf("folder found again ok\n");

    struct T { const char* name; size_t size; };
    T tests[] = {{"empty.bin", 0}, {"one.bin", 1}, {"small.bin", 100000}, {"exact128k.bin", 131072}, {"mid.bin", 1500000}, {"big.bin", 9437189}};
    for (auto& t : tests) {
        std::string p = work + "/" + t.name;
        make_file(p, t.size, (unsigned)t.size);
        MegaUploadResult res;
        uint64_t last = 0;
        bool ok = m2.upload_file(p, folder, t.name, [&](uint64_t d, uint64_t) { last = d; }, nullptr, nullptr, &res, err);
        if (!ok) { printf("upload %s FAILED: %s\n", t.name, err.c_str()); return 1; }
        printf("UPLOADED %s %zu %s %s\n", t.name, t.size, res.handle.c_str(), base64url_encode(res.node_key.data(), res.node_key.size()).c_str());
        fflush(stdout);
    }

    // resume: upload with a state checkpoint, drop the connection by cancelling after the first request, then continue
    {
        std::string p = work + "/resume.bin";
        make_file(p, 12000000, 77);
        MegaUploadState st;
        int posts = 0;
        bool stop = false;
        m2.cancel = [&]() { return stop; };
        bool ok = m2.upload_file(p, folder, "resume.bin", nullptr, &st, [&](const MegaUploadState&) { if (++posts == 1) stop = true; }, nullptr, err);
        m2.cancel = nullptr;
        printf("first part: ok=%d (%s) offset=%llu\n", ok, err.c_str(), (unsigned long long)st.offset);
        if (ok || st.offset == 0) { printf("resume test setup FAILED\n"); return 1; }
        MegaUploadResult res;
        ok = m2.upload_file(p, folder, "resume.bin", nullptr, &st, nullptr, &res, err);
        if (!ok) { printf("resumed upload FAILED: %s\n", err.c_str()); return 1; }
        printf("UPLOADED resume.bin 12000000 %s %s\n", res.handle.c_str(), base64url_encode(res.node_key.data(), res.node_key.size()).c_str());
    }
    // ---- Receive: read the tree back, list the folder, download everything and compare with what was uploaded
    {
        Mega m3;   // a fresh object, as the app has after a restart
        m3.on_status = m.on_status;
        if (!m3.resume(saved, err)) { printf("resume (receive) FAILED: %s\n", err.c_str()); return 1; }
        if (!m3.load_tree(err)) { printf("load_tree FAILED: %s\n", err.c_str()); return 1; }
        std::vector<MegaNodeInfo> top, inside;
        if (!m3.list_children("", top, err)) { printf("list root FAILED: %s\n", err.c_str()); return 1; }
        printf("root has %zu entries:", top.size());
        for (auto& n : top) printf(" [%s%s]", n.name.c_str(), n.dir ? "/" : "");
        printf("\n");
        std::string fh;
        for (auto& n : top) if (n.dir && n.name == "Uplink test") fh = n.handle;
        if (fh != folder) { printf("FAILED: folder 'Uplink test' not found in the root listing\n"); return 1; }
        if (!m3.list_children(fh, inside, err)) { printf("list folder FAILED: %s\n", err.c_str()); return 1; }
        printf("folder has %zu entries\n", inside.size());
        std::string names[] = {"empty.bin", "one.bin", "small.bin", "exact128k.bin", "mid.bin", "big.bin", "resume.bin"};
        size_t sizes[] = {0, 1, 100000, 131072, 1500000, 9437189, 12000000};
        if (inside.size() != 7) { printf("FAILED: expected 7 files in the folder\n"); return 1; }
        for (int i = 0; i < 7; i++) {
            const MegaNodeInfo* hit = nullptr;
            for (auto& n : inside) if (n.name == names[i]) hit = &n;
            if (!hit || hit->dir || hit->size != sizes[i]) { printf("FAILED: listing entry %s wrong (size %llu)\n", names[i].c_str(), hit ? (unsigned long long)hit->size : 0ull); return 1; }
            std::string dl = work + "/dl-" + names[i];
            uint64_t last = 0;
            if (!m3.download_file(hit->handle, dl, [&](uint64_t d, uint64_t) { last = d; }, err)) { printf("download %s FAILED: %s\n", names[i].c_str(), err.c_str()); return 1; }
            std::string a, b;
            read_text_file(dl, a);
            read_text_file(work + "/" + names[i], b);
            if (a != b || last != sizes[i]) { printf("FAILED: downloaded %s differs from the original (%zu vs %zu bytes, progress %llu)\n", names[i].c_str(), a.size(), b.size(), (unsigned long long)last); return 1; }
            printf("DOWNLOADED %s %zu bytes, identical\n", names[i].c_str(), sizes[i]);
            fflush(stdout);
        }
        printf("RECEIVE OK\n");
    }
    {   // the same way the app does it: the provider (sign-in kept in the store), then the download runner
        store_open(work + "/store.json");
        store_remove_prefix("mega.");
        store_set("mega.email", m.session().email);
        store_set("mega.sid", m.session().sid);
        store_set("mega.master", base64url_encode(m.session().master.data(), m.session().master.size()));
        Provider* p = cloud_provider("mega");
        UploadControl uc;
        uc.status = [](const std::string& s) { printf("  [status] %s\n", s.c_str()); fflush(stdout); };
        if (!p->signed_in()) { printf("FAILED: provider does not see the session\n"); return 1; }
        make_file(work + "/via.bin", 700001, 77);
        if (!p->prepare(uc, err) || !p->upload(work + "/via.bin", "via provider \xC3\xBCn\xC3\xAF.bin", uc, err)) { printf("provider upload FAILED: %s\n", err.c_str()); return 1; }
        if (!p->browse_open(uc, err)) { printf("browse_open FAILED: %s\n", err.c_str()); return 1; }
        std::vector<CloudEntry> top;
        if (!p->list("", top, uc, err)) { printf("list FAILED: %s\n", err.c_str()); return 1; }
        std::vector<CloudEntry> picked;
        for (auto& e : top) { printf("  top: %s%s\n", e.name.c_str(), e.dir ? "/" : ""); if (e.dir) picked.push_back(e); }
        if (picked.size() != 2) { printf("FAILED: expected the folders 'PS4 Uplink' and 'Uplink test', got %zu folders\n", picked.size()); return 1; }
        std::vector<RecvItem> items;
        std::string note;
        if (!download_expand(p, picked, items, note, uc, err) || items.size() != 8) { printf("expand FAILED (%zu items): %s\n", items.size(), err.c_str()); return 1; }
        UploadStatus st;
        download_start(p, items, work + "/runner", &st);
        while (!st.finished) { usleep(100000); }
        download_wait();
        printf("runner: %s\n", st.summary.c_str());
        for (auto& e : st.errors) printf("  error: %s\n", e.c_str());
        if (!st.ok || st.done != st.all) { printf("FAILED: the download runner did not finish cleanly\n"); return 1; }
        for (auto& it : items) {
            std::string a, b, orig = it.rel.compare(0, 11, "Uplink test") == 0 ? work + it.rel.substr(11) : work + "/via.bin";
            read_text_file(work + "/runner/" + it.rel, a);
            read_text_file(orig, b);
            if (a != b) { printf("FAILED: %s differs from %s\n", it.rel.c_str(), orig.c_str()); return 1; }
            printf("RUNNER %s %zu bytes, identical\n", it.rel.c_str(), a.size());
        }
        printf("PROVIDER RECEIVE OK\n");
    }
    printf("ALL OK\n");
    return 0;
}
