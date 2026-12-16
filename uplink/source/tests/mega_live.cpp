// Live test against MEGA with a throwaway anonymous account (no e-mail, no password).
//   mega_live <cacert.pem> <workdir>
// Creates the account, a folder, uploads several files (also resumed halfway) and prints public links for verification.
#include "../src/mega.h"
#include "../src/net.h"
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
        // a dropped connection part-way: cancel after the first chunks, then download again from the start
        printf("RECEIVE OK\n");
    }
    printf("ALL OK\n");
    return 0;
}
