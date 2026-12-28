// Live test of the file operations (the Files screen) against real MEGA, with a throwaway anonymous account.
//   mega_manage_live <cacert.pem> <workdir>
// Prints "SESSION <sid> <master>" at the end so another MEGA client can be pointed at the same account and asked what it sees.
#include "../src/mega.h"
#include "../src/net.h"
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>

static int fails = 0;
#define CHECK(x) do { if (x) printf("ok   %s\n", #x); else { printf("FAIL %s (line %d) %s\n", #x, __LINE__, err.c_str()); fails++; } fflush(stdout); } while (0)

static std::string make_file(const std::string& path, size_t n, unsigned seed)
{
    FILE* f = fopen(path.c_str(), "wb");
    unsigned x = seed * 2654435761u + 12345;
    for (size_t i = 0; i < n; i++) { x = x * 1103515245u + 12345u; fputc((x >> 16) & 255, f); }
    fclose(f);
    return path;
}

static std::string names(Mega& m, const std::string& folder)
{
    std::vector<MegaNodeInfo> v;
    std::string err, out;
    m.list_children(folder, v, err);
    for (auto& n : v) out += (out.empty() ? "" : ",") + n.name + (n.dir ? "/" + std::to_string(n.items) : "");
    return out;
}

int main(int argc, char** argv)
{
    if (argc < 3) { fprintf(stderr, "usage: mega_manage_live cacert.pem workdir\n"); return 2; }
    log_init("/tmp/mega_manage_live.log");
    std::string pem, err;
    if (!read_text_file(argv[1], pem) || !net_load_ca(pem, err)) { fprintf(stderr, "CA: %s\n", err.c_str()); return 2; }
    std::string work = argv[2];
    mkdir(work.c_str(), 0755);

    Mega m;
    CHECK(m.create_anonymous(err));
    MegaSession s = m.session();
    CHECK(m.resume(s, err));
    CHECK(m.load_tree(err));
    const std::string root = m.root_handle(), bin = m.bin_handle();
    CHECK(!root.empty() && !bin.empty());

    std::string photos, holiday, work_dir, tmp;
    CHECK(m.make_folder(root, "Photos", photos, err));
    CHECK(m.make_folder(photos, "Holiday", holiday, err));
    CHECK(m.make_folder(root, "Work", work_dir, err));
    CHECK(m.make_folder(root, "Ελλάδα 2026", tmp, err));
    CHECK(!m.make_folder(root, "bad/name", tmp, err));

    MegaUploadResult a, b, c;
    CHECK(m.upload_file(make_file(work + "/a.bin", 300000, 1), holiday, "beach.bin", nullptr, nullptr, nullptr, &a, err));
    CHECK(m.upload_file(make_file(work + "/b.bin", 2500000, 2), holiday, "sea.bin", nullptr, nullptr, nullptr, &b, err));
    CHECK(m.upload_file(make_file(work + "/c.bin", 0, 3), photos, "empty.bin", nullptr, nullptr, nullptr, &c, err));

    CHECK(m.load_tree(err));
    printf("     root: %s\n     photos: %s\n     holiday: %s\n", names(m, "").c_str(), names(m, photos).c_str(), names(m, holiday).c_str());
    CHECK(names(m, photos) == "Holiday/2,empty.bin");
    CHECK(m.file_matches(a.handle, work + "/a.bin"));
    CHECK(m.file_matches(b.handle, work + "/b.bin"));
    CHECK(m.file_matches(c.handle, work + "/c.bin"));
    CHECK(!m.file_matches(a.handle, work + "/b.bin"));
    CHECK(!m.file_matches(b.handle, make_file(work + "/b2.bin", 2500000, 9)));   // same size, other bytes
    MegaTotals t = m.totals(photos);
    CHECK(t.files == 3 && t.folders == 2 && t.bytes == 2800000);
    CHECK(m.find_child(photos, "Holiday", true) == holiday);
    CHECK(m.find_child(holiday, "sea.bin", false) == b.handle);

    // rename a file and a folder
    CHECK(m.rename(a.handle, "beach day.bin", err));
    CHECK(m.rename(holiday, "Summer", err));
    CHECK(m.load_tree(err));
    CHECK(names(m, photos) == "Summer/2,empty.bin");
    CHECK(names(m, holiday) == "beach day.bin,sea.bin");
    CHECK(m.file_matches(a.handle, work + "/a.bin"));

    // move: a folder with its contents, and a file
    CHECK(m.move(holiday, work_dir, err));
    CHECK(m.move(c.handle, root, err));
    CHECK(m.load_tree(err));
    CHECK(names(m, work_dir) == "Summer/2");
    CHECK(names(m, photos) == "");
    CHECK(!m.move(work_dir, holiday, err));   // into itself
    CHECK(!m.move(root, holiday, err));
    CHECK(!m.rename(root, "x", err));
    CHECK(!m.move_to_bin(root, err));

    // copy a folder tree, then a single file
    CHECK(m.copy(work_dir, photos, err));
    CHECK(m.copy(a.handle, root, err));
    CHECK(m.load_tree(err));
    std::string wc = m.find_child(photos, "Work", true);
    std::string sc = m.find_child(wc, "Summer", true);
    printf("     copy of Work: %s / %s\n", names(m, wc).c_str(), names(m, sc).c_str());
    CHECK(!wc.empty() && !sc.empty() && wc != work_dir && sc != holiday);
    CHECK(names(m, sc) == "beach day.bin,sea.bin");
    CHECK(names(m, work_dir) == "Summer/2");
    std::string copied = m.find_child(sc, "sea.bin", false);
    CHECK(m.download_file(copied, work + "/copied.bin", nullptr, err));
    CHECK(m.file_matches(copied, work + "/b.bin"));
    CHECK(m.find_child(root, "beach day.bin", false) != "" && m.find_child(root, "beach day.bin", false) != a.handle);

    // Rubbish Bin: in, back, and gone for good
    CHECK(m.move_to_bin(sc, err));
    CHECK(m.move_to_bin(b.handle, err));
    CHECK(m.load_tree(err));
    printf("     bin: %s\n", names(m, bin).c_str());
    CHECK(names(m, bin) == "Summer/2,sea.bin");
    CHECK(m.restore_target(sc) == wc);
    CHECK(m.restore(sc, err));
    CHECK(m.load_tree(err));
    CHECK(names(m, wc) == "Summer/2" && names(m, bin) == "sea.bin");
    CHECK(!m.remove_for_ever(a.handle, err));   // not in the bin: refused
    CHECK(m.remove_for_ever(b.handle, err));
    CHECK(m.load_tree(err));
    CHECK(names(m, bin) == "");
    CHECK(m.find_child(holiday, "sea.bin", false) == "");
    // a thing whose old folder is gone goes back to the Cloud Drive
    CHECK(m.move_to_bin(a.handle, err));
    CHECK(m.load_tree(err));
    CHECK(m.move_to_bin(holiday, err));
    CHECK(m.load_tree(err));
    CHECK(m.restore_target(a.handle) == root);
    CHECK(m.restore(a.handle, err));
    CHECK(m.load_tree(err));
    CHECK(m.parent_of(a.handle) == root);
    uint64_t used = 0, total = 0;
    CHECK(m.quota(used, total, err));
    printf("     quota %llu of %llu\n", (unsigned long long)used, (unsigned long long)total);

    printf("SESSION %s %s\n", s.sid.c_str(), base64url_encode(s.master.data(), s.master.size()).c_str());
    printf(fails ? "%d FAILED\n" : "MEGA MANAGE LIVE OK\n", fails);
    return fails ? 1 : 0;
}
