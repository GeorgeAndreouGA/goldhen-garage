// Host integration test: backs up and restores a fake PS4 save folder through real SMB, FTP, SFTP and NFS
// servers. tests/run-servers.sh starts the servers used during development.
//   NETSAVE_ROOT=/tmp/netsave-root NETSAVE_TEST_HOST=127.0.0.5 bin/hosttest
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <memory>

#include "../src/common.h"
#include "../src/platform.h"
#include "../src/remote.h"
#include "../src/saves.h"
#include "../src/scan.h"
#include "../src/savedb.h"
#include "../third_party/sqlite/sqlite3.h"

static int g_fail = 0;
#define CHECK(c, ...) do { if (c) printf("  ok   " __VA_ARGS__); else { printf("  FAIL " __VA_ARGS__); g_fail++; } printf("\n"); } while (0)

static void put32(std::string& s, size_t off, uint32_t v) { for (int i = 0; i < 4; i++) s[off + i] = (char)((v >> (8 * i)) & 255); }
static void put16(std::string& s, size_t off, uint16_t v) { s[off] = (char)(v & 255); s[off + 1] = (char)(v >> 8); }

// Minimal param.sfo with one TITLE entry
static std::string make_sfo(const std::string& title)
{
    std::string keys = std::string("TITLE") + '\0';
    while (keys.size() % 4) keys += '\0';
    std::string data = title + '\0';
    uint32_t maxlen = 128;
    std::string s(20 + 16, '\0');
    memcpy(&s[0], "\0PSF", 4);
    put32(s, 4, 0x101);
    put32(s, 8, 20 + 16);
    put32(s, 12, 20 + 16 + (uint32_t)keys.size());
    put32(s, 16, 1);
    put16(s, 20, 0); put16(s, 22, 0x0204); put32(s, 24, (uint32_t)data.size()); put32(s, 28, maxlen); put32(s, 32, 0);
    s += keys;
    data.resize(maxlen, '\0');
    s += data;
    return s;
}

static std::string random_bytes(size_t n, unsigned seed)
{
    std::string s(n, '\0');
    for (size_t i = 0; i < n; i++) { seed = seed * 1103515245u + 12345u; s[i] = (char)(seed >> 16); }
    return s;
}

static const char* USER_HEX = "1eb71bbd";
static std::string g_home;

static std::string save_dir(const char* tid) { return g_home + "/" + USER_HEX + "/savedata/" + tid; }

static void make_fake_console(const std::string& root)
{
    std::string cmd = "rm -rf '" + root + "'";
    if (system(cmd.c_str()) != 0) {}
    g_home = root + "/user/home";
    local_mkdirs(save_dir("CUSA00001"));
    local_mkdirs(save_dir("CUSA00002"));
    write_text_file(save_dir("CUSA00001") + "/sdimg_SAVEDATA00", random_bytes(5 * 1024 * 1024 + 123, 1));  // > 1 chunk
    write_text_file(save_dir("CUSA00001") + "/SAVEDATA00.bin", random_bytes(96, 2));
    write_text_file(save_dir("CUSA00002") + "/sdimg_SAVE0001", random_bytes(300000, 3));
    write_text_file(save_dir("CUSA00002") + "/SAVE0001.bin", random_bytes(96, 4));
    write_text_file(root + "/user/appmeta/CUSA00001/param.sfo", make_sfo("Test Game: One"));
    // A made-up save database in the shape the PS4 uses (the real columns are read at run time).
    std::string dbdir = root + "/system_data/savedata/" + USER_HEX + "/db/user";
    local_mkdirs(dbdir);
    unlink((dbdir + "/savedata.db").c_str());
    sqlite3* db = nullptr;
    sqlite3_open((dbdir + "/savedata.db").c_str(), &db);
    sqlite3_exec(db, "CREATE TABLE savedata (id INTEGER PRIMARY KEY, title_id TEXT, dir_name TEXT, main_title TEXT, sub_title TEXT, detail TEXT, tmp_dir_name TEXT, is_broken INTEGER, user_param BLOB, blocks INTEGER, free_blocks INTEGER, size_kib INTEGER, mtime INTEGER, fake_broken INTEGER, account_id INTEGER, user_id INTEGER, faked_owner INTEGER, cloud_icon_url TEXT, cloud_revision INTEGER, game_title_id TEXT);"
                     "INSERT INTO savedata (title_id, dir_name, main_title, size_kib, mtime, user_param) VALUES "
                     "('CUSA00001','SAVEDATA00','Test Game: One',5121,1764300000,x'00ff10'),"
                     "('CUSA00002','SAVE0001','Two',293,1764300001,NULL),('CUSA09999','X','Other',1,2,NULL);", nullptr, nullptr, nullptr);
    sqlite3_close(db);
}

static int db_count(const std::string& tid)
{
    PsUser u; u.hex = USER_HEX;
    sqlite3* db = nullptr;
    sqlite3_open(savedb_path(u).c_str(), &db);
    sqlite3_stmt* st = nullptr;
    sqlite3_prepare_v2(db, ("SELECT count(*) FROM savedata WHERE title_id='" + tid + "' AND mtime=1764300000 AND size_kib=5121 AND user_param=x'00ff10'").c_str(), -1, &st, nullptr);
    int n = sqlite3_step(st) == SQLITE_ROW ? sqlite3_column_int(st, 0) : -1;
    sqlite3_finalize(st);
    sqlite3_close(db);
    return n;
}

static void db_delete(const std::string& tid)
{
    PsUser u; u.hex = USER_HEX;
    sqlite3* db = nullptr;
    sqlite3_open(savedb_path(u).c_str(), &db);
    sqlite3_exec(db, ("DELETE FROM savedata WHERE title_id='" + tid + "'").c_str(), nullptr, nullptr, nullptr);
    sqlite3_close(db);
}

static bool same_file(const std::string& a, const std::string& b)
{
    std::string x, y;
    return read_text_file(a, x) && read_text_file(b, y) && x == y;
}

static void test_server(const char* label, ServerConfig cfg)
{
    printf("\n== %s ==\n", label);
    PsUser u;
    u.id = 0x1eb71bbd;
    u.hex = USER_HEX;
    u.name = "george";
    std::vector<SaveTitle> titles = saves_for_user(u);
    CHECK(titles.size() == 2, "found 2 local save folders (%d)", (int)titles.size());
    if (titles.size() != 2) return;

    // Keep the originals to compare after restore
    std::string orig = "/tmp/netsave-orig";
    if (system(("rm -rf " + orig + " && cp -r " + save_dir("CUSA00001") + " " + orig).c_str()) != 0) {}

    // The user browses to a folder (here: <home>/<base>, created like the browser's "new folder") and backs up into it.
    std::unique_ptr<Remote> r(remote_create(cfg.proto));
    if (!r->connect(cfg)) { CHECK(false, "connect: %s", r->error().c_str()); return; }
    std::string dest = cfg.base.empty() ? r->home() : path_join(r->home(), cfg.base);
    printf("       home %s, backing up into %s\n", r->home().c_str(), dest.c_str());
    CHECK(remote_mkdirs(*r, dest), "create %s: %s", dest.c_str(), r->error().c_str());
    r->disconnect();

    JobProgress bp;
    run_backup(cfg, u, titles, dest, bp);
    for (auto& e : bp.errors) printf("       error: %s\n", e.c_str());
    CHECK(bp.ok, "backup: %s", bp.summary.c_str());
    CHECK(bp.bytes_done == bp.bytes_total, "uploaded %llu of %llu bytes", (unsigned long long)bp.bytes_done, (unsigned long long)bp.bytes_total);

    if (!r->connect(cfg)) { CHECK(false, "reconnect: %s", r->error().c_str()); return; }
    std::string err;
    std::string game = path_join(dest, "CUSA00001 - Test Game_ One");
    BackupInfo gi;
    CHECK(inspect_backup_folder(*r, game, gi, err) && gi.kind == BackupInfo::GAME && !gi.snapshots.empty(),
          "game folder is recognised (kind %d, %d backups) %s", (int)gi.kind, (int)gi.snapshots.size(), err.c_str());
    if (gi.snapshots.empty()) return;
    CHECK(gi.title_id == "CUSA00001" && gi.user_hex == USER_HEX, "game folder ids: %s %s", gi.title_id.c_str(), gi.user_hex.c_str());
    BackupInfo si;
    CHECK(inspect_backup_folder(*r, gi.snapshots[0].path, si, err) && si.kind == BackupInfo::SNAPSHOT && si.title_id == "CUSA00001",
          "dated folder is recognised (kind %d, %s)", (int)si.kind, si.title_id.c_str());
    BackupInfo none;
    CHECK(inspect_backup_folder(*r, dest, none, err) && none.kind == BackupInfo::NONE, "the parent folder is not taken for a backup");
    std::vector<RemoteSnapshot> snaps = gi.snapshots;
    r->disconnect();

    std::vector<RemoteEntry> sl;
    r->connect(cfg);
    r->list(snaps[0].path, sl);
    bool has_rows = false;
    for (auto& e : sl) has_rows |= e.name == "savedata-db.txt";
    r->disconnect();
    CHECK(has_rows, "backup holds the save database rows");

    // Damage the local save and drop it from the save list (like a deleted save), then restore it
    write_text_file(save_dir("CUSA00001") + "/sdimg_SAVEDATA00", "broken");
    db_delete("CUSA00001");
    CHECK(db_count("CUSA00001") == 0, "save list entry removed before restore");
    JobProgress rp;
    run_restore(cfg, snaps[0].path, si.title_id, u, rp);
    for (auto& e : rp.errors) printf("       error: %s\n", e.c_str());
    CHECK(rp.ok, "restore: %s", rp.summary.c_str());
    CHECK(same_file(orig + "/sdimg_SAVEDATA00", save_dir("CUSA00001") + "/sdimg_SAVEDATA00"), "restored image matches original");
    CHECK(same_file(orig + "/SAVEDATA00.bin", save_dir("CUSA00001") + "/SAVEDATA00.bin"), "restored key file matches original");
    CHECK(!local_exists(save_dir("CUSA00001") + "/netsave.txt"), "manifest not copied into the save folder");
    CHECK(!local_exists(save_dir("CUSA00001") + "/savedata-db.txt"), "database rows not copied into the save folder");
    CHECK(db_count("CUSA00001") == 1, "save list entry is back, with the same values (%d)", db_count("CUSA00001"));
}

int main()
{
    const char* host_env = getenv("NETSAVE_TEST_HOST");
    std::string host = host_env ? host_env : "127.0.0.5";
    std::string root = getenv("NETSAVE_ROOT") ? getenv("NETSAVE_ROOT") : "/tmp/netsave-root";
    make_fake_console(root);
    log_init(root + "/data/netsave/log.txt");

    printf("== param.sfo ==\n");
    CHECK(game_name("CUSA00001") == "Test Game: One", "game name '%s'", game_name("CUSA00001").c_str());
    CHECK(sanitize_name("Test Game: One") == "Test Game_ One", "sanitize '%s'", sanitize_name("Test Game: One").c_str());

    {
        printf("\n== save list entry for an old backup (no stored rows) ==\n");
        PsUser u; u.hex = USER_HEX; u.id = 0x1eb71bbd;
        SaveDirInfo d; d.dir_name = "NEWDIR"; d.blocks = 160; d.has_details = true; d.main_title = "Main"; d.sub_title = "Sub"; d.detail = "Det"; d.user_param = 7;
        std::string rep, err;
        bool ok = savedb_register(u, "CUSA05555", {d}, "", root + "/data/netsave/undo/test", rep, err);
        CHECK(ok, "register: %s %s", rep.c_str(), err.c_str());
        sqlite3* db = nullptr;
        sqlite3_open(savedb_path(u).c_str(), &db);
        sqlite3_stmt* st = nullptr;
        sqlite3_prepare_v2(db, "SELECT main_title, size_kib, user_param FROM savedata WHERE title_id='CUSA05555' AND dir_name='NEWDIR'", -1, &st, nullptr);
        bool row = sqlite3_step(st) == SQLITE_ROW;
        CHECK(row && std::string((const char*)sqlite3_column_text(st, 0)) == "Main" && sqlite3_column_int(st, 1) == 5120 && sqlite3_column_int(st, 2) == 7,
              "new entry has the title, size and list param");
        sqlite3_finalize(st);
        sqlite3_close(db);
        CHECK(local_exists(root + "/data/netsave/undo/test/savedata.db"), "safety copy of the database kept");
        CHECK(!local_exists(root + "/data/netsave/savedata-work.db"), "work copy removed");
        rep.clear();
        CHECK(savedb_register(u, "CUSA05555", {d}, "", "", rep, err) && rep.find("already") != std::string::npos, "second run keeps the entry: %s", rep.c_str());
    }

    std::string only = getenv("NETSAVE_TEST_ONLY") ? getenv("NETSAVE_TEST_ONLY") : "";
    auto want = [&](const char* p) { return only.empty() || only.find(p) != std::string::npos; };

    if (want("SMB")) {
        printf("\n== SMB share list ==\n");
        ServerConfig s;
        s.proto = Proto::SMB; s.host = host; s.user = "tester"; s.pass = "pw123";
        std::vector<std::string> shares;
        std::string err;
        bool ok = smb_list_shares(s, shares, err);
        std::string all;
        for (auto& x : shares) all += x + " ";
        CHECK(ok && shares.size() >= 2, "shares: %s%s", all.c_str(), err.c_str());
        s.share = "backup";
        test_server("SMB with login", s);
        ServerConfig g;
        g.proto = Proto::SMB; g.host = host; g.share = "public"; g.base = "ps4/backups";
        test_server("SMB guest, subfolder", g);
        ServerConfig bad = s;
        bad.pass = "wrong";
        std::unique_ptr<Remote> r(remote_create(Proto::SMB));
        CHECK(!r->connect(bad), "wrong password is rejected: %s", r->error().c_str());
    }
    if (want("FTP")) {
        ServerConfig f;
        f.proto = Proto::FTP; f.host = host; f.user = "tester"; f.pass = "pw123";
        test_server("FTP (home folder)", f);
    }
    if (want("SFTP")) {
        ServerConfig f;
        f.proto = Proto::SFTP; f.host = host; f.user = "tester"; f.pass = "pw123";
        test_server("SFTP (home folder)", f);
        f.pass = "nope";
        std::unique_ptr<Remote> r(remote_create(Proto::SFTP));
        CHECK(!r->connect(f), "wrong password is rejected: %s", r->error().c_str());
    }
    if (want("NFS")) {
        printf("\n== NFS export list ==\n");
        std::vector<std::string> ex;
        std::string err;
        bool ok = nfs_list_exports(host, ex, err);
        CHECK(ok && !ex.empty(), "exports: %s%s", ex.empty() ? "" : ex[0].c_str(), err.c_str());
        ServerConfig n;
        n.proto = Proto::NFS; n.host = host; n.share = ex.empty() ? "/srv/nfs" : ex[0];
        test_server("NFS", n);
    }
    if (want("SCAN")) {
        printf("\n== network scan (NETSAVE_FAKE_NET=%s) ==\n", getenv("NETSAVE_FAKE_NET") ? getenv("NETSAVE_FAKE_NET") : "real");
        ScanState st;
        run_scan(st);
        for (auto& h : st.hosts)
            printf("       %s %-16s SMB=%d FTP=%d SFTP=%d NFS=%d\n", h.ip_str.c_str(), h.name.c_str(), h.svc[0], h.svc[1], h.svc[2], h.svc[3]);
        bool found = false;
        for (auto& h : st.hosts)
            if (h.ip_str == host) found = h.svc[0] && h.svc[1] && h.svc[2] && h.svc[3];
        CHECK(found, "scan found all four services on %s (%s)", host.c_str(), st.range.c_str());
    }
    printf("\n%s: %d failure(s)\n", g_fail ? "FAILED" : "PASSED", g_fail);
    return g_fail ? 1 : 0;
}
