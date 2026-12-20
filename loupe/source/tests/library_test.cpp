// Loupe - tests for the library model and the worker, against the made-up console tools/make_fake_console.py builds.
//   LOUPE_ROOT=<fake console>  (made WITH damage)
#include "../src/jobs.h"
#include "../src/library.h"
#include "../src/platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int g_fail = 0, g_ok = 0;
#define CHECK(cond, ...) do { if (cond) { g_ok++; } else { g_fail++; printf("FAIL %s:%d  ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static Title* find(Library& lib, const char* id)
{
    for (Title& t : lib.titles) if (t.id == id) return &t;
    return nullptr;
}

static void drain(Library& lib, std::vector<Loose>& loose)
{
    // wait for the worker, merging results the way the app does
    for (int spin = 0; spin < 4000; spin++) {
        JobResult r;
        while (jobs_take(r)) {
            if (r.item.kind == JOB_PART) {
                Title* t = find(lib, r.item.key.c_str());
                if (t) for (size_t i = 0; i < t->parts.size(); i++) if (t->parts[i].path == r.item.path) library_accept(lib, t->id, (int)i, r.proof);
            } else {
                loose_accept(loose, r.proof);
            }
        }
        if (jobs_idle() && !jobs_view().busy) return;
        sleep_ms(5);
    }
    printf("worker did not finish\n");
    g_fail++;
}

static void queue_all(const Library& lib, Depth depth)
{
    for (const Title& t : lib.titles)
        for (const Part& p : t.parts) {
            if (!p.missing.empty()) continue;
            JobItem it;
            it.kind = JOB_PART; it.key = t.id; it.path = p.path; it.label = t.name; it.depth = depth; it.bytes = p.size;
            jobs_add(it);
        }
}

// `library_test layout <peruser|plain|appinfo|empty>`: only the scan, against a console whose app.db keeps its game list that way.
static int layout_main(const std::string& layout)
{
    std::string err;
    platform_init(err);
    local_mkdirs(platform_data_dir());
    Library lib;
    library_scan(lib, nullptr);
    bool listed = layout != "empty";
    std::string note;
    for (const std::string& n : lib.notes) if (n.compare(0, 9, "database:") == 0) note = n;
    printf("  [%s] %s\n", layout.c_str(), note.c_str());
    CHECK(lib.titles.size() == (listed ? 15u : 14u), "%s: every title the folders or the database know is found (got %d)", layout.c_str(), (int)lib.titles.size());
    CHECK(lib.db_ok, "%s: app.db opens", layout.c_str());
    CHECK(lib.db_listed == listed, "%s: a list of games %s found", layout.c_str(), listed ? "is" : "is not");
    int in_db = 0, named = 0, dbitem = 0;
    for (const Title& t : lib.titles) {
        if (t.in_db) in_db++;
        if (t.in_db && t.name != t.id) named++;
        for (const Check& c : t.inventory) if (c.name == "Database") dbitem++;
    }
    if (listed) {
        // 13 store games and emby_ps4 are listed; CUSA90013 is only a folder; the system app is hidden
        CHECK(lib.db_games == 14, "%s: 14 titles listed, got %d", layout.c_str(), lib.db_games);
        CHECK(in_db == 14, "%s: 14 titles are known to the console, got %d", layout.c_str(), in_db);
        CHECK(named == in_db, "%s: every listed title has its name", layout.c_str());
        Title* stray = find(lib, "CUSA90013");
        CHECK(stray && !stray->in_db && dbitem == 1, "%s: only the folder the console does not list is called out (%d)", layout.c_str(), dbitem);
        if (layout == "peruser") CHECK(note.find("in 2 lists") != std::string::npos, "both users' lists are read: %s", note.c_str());
    } else {
        CHECK(lib.db_games == 0 && in_db == 0, "%s: nothing is listed", layout.c_str());
        // the console has not said which folders are leftovers, so Loupe must not call any of them that
        CHECK(dbitem == 0, "%s: no folder is called 'not listed by the console' when there was no list to compare with (%d)", layout.c_str(), dbitem);
        bool names = false;
        for (const std::string& n : lib.notes) if (n.find("database tables:") != std::string::npos && n.find("tbl_misc") != std::string::npos) names = true;
        CHECK(names, "%s: the tables the file does hold are written down", layout.c_str());
    }
    printf("library_test layout %s: %d checks passed, %d failed\n", layout.c_str(), g_ok, g_fail);
    return g_fail ? 1 : 0;
}

int main(int argc, char** argv)
{
    if (argc >= 3 && std::string(argv[1]) == "layout") return layout_main(argv[2]);
    std::string err;
    platform_init(err);
    local_mkdirs(platform_data_dir());
    history_load();
    Library lib;
    std::vector<Loose> loose;
    library_scan(lib, nullptr);
    loose_scan(loose);
    jobs_start();

    // ---- what the scan finds
    CHECK(lib.titles.size() == 15, "15 titles on the made-up console (14 store games and a homebrew app), got %d", (int)lib.titles.size());
    CHECK(find(lib, "EMBR00001") && !find(lib, "EMBR00001")->retail, "homebrew is not a store game");
    CHECK(find(lib, "NPXS20001") == nullptr, "system apps are not listed");
    Title* gone = find(lib, "CUSA90010");
    CHECK(gone && !gone->has_folder && !gone->parts.empty() && !gone->parts[0].missing.empty(), "a game whose folder is gone shows as a missing part");
    Title* empty = find(lib, "CUSA90014");
    CHECK(empty && !empty->parts.empty() && !empty->parts[0].missing.empty(), "an empty game folder shows as missing");
    Title* stray = find(lib, "CUSA90013");
    CHECK(stray && !stray->in_db, "a folder the database does not list is noticed");
    Title* nosfo = find(lib, "CUSA90011");
    CHECK(nosfo && !nosfo->inventory.empty(), "a title with no param.sfo is noticed without reading any file");
    CHECK(loose.size() >= 4, "loose packages on USB and in /data/pkg: %d", (int)loose.size());
    for (const Title& t : lib.titles) CHECK(t.verdict() == V_NONE || !t.parts[0].missing.empty() || !t.inventory.empty(), "nothing is judged before it is looked at: %s", t.id.c_str());

    // ---- quick look, then full proof
    queue_all(lib, D_LOOK);
    for (const Loose& l : loose) { JobItem it; it.kind = JOB_LOOSE; it.key = l.path; it.path = l.path; it.depth = D_LOOK; it.want_icon = true; it.bytes = 65536; jobs_add(it); }
    drain(lib, loose);
    Title* rot = find(lib, "CUSA90003");
    CHECK(rot && rot->verdict() == V_SOUND && !rot->full(), "a bit flipped deep in the game data is not seen by a quick look (it reads headers only), and is not called a proof");
    Title* cut = find(lib, "CUSA90006");
    CHECK(cut && cut->verdict() == V_FLAW, "a copy cut short is flawed even in a quick look");
    bool icon_seen = false;
    for (const Loose& l : loose) if (!l.icon.empty()) icon_seen = true;
    CHECK(icon_seen, "loose packages brought their pictures");

    queue_all(lib, D_PROOF);
    drain(lib, loose);
    CHECK(rot->verdict() == V_FLAW && rot->full(), "full proof finds the flipped bit: verdict %d", (int)rot->verdict());
    const Part* rp = rot->worst_part();
    CHECK(rp && rp->proof.pfs_only && !rp->proof.checks.empty(), "the flip is in the PFS image only, and the check list is kept");
    Title* patch = find(lib, "CUSA90008");
    CHECK(patch && patch->verdict() == V_FLAW, "a damaged update package flaws the title");
    bool patch_bad = false, game_ok = false;
    if (patch) for (const Part& p : patch->parts) { if (p.kind == PK_PATCH && p.eff == V_FLAW) patch_bad = true; if (p.kind == PK_GAME && p.eff == V_SOUND) game_ok = true; }
    CHECK(patch_bad && game_ok, "only the update part is flawed, the game data is fine");
    CHECK(find(lib, "CUSA90001")->verdict() == V_SOUND && find(lib, "CUSA90001")->full(), "an undamaged game is sound after a full proof");
    CHECK(stray && stray->verdict() == V_UNSURE, "a game the database does not list is unsure, not flawed");
    CHECK(nosfo && nosfo->verdict() == V_FLAW, "missing param.sfo is a flaw");
    CHECK(gone->verdict() == V_FLAW && empty->verdict() == V_FLAW, "missing game folders are flaws");
    int bad_loose = 0, good_loose = 0;
    for (const Loose& l : loose) { if (l.verdict() == V_FLAW) bad_loose++; else if (l.verdict() == V_SOUND) good_loose++; }
    CHECK(bad_loose >= 2 && good_loose >= 2, "loose packages: %d flawed, %d sound", bad_loose, good_loose);

    // ---- history survives a restart, including the check list
    history_save();
    history_load();
    Library again;
    library_scan(again, nullptr);
    Title* rot2 = find(again, "CUSA90003");
    CHECK(rot2 && rot2->verdict() == V_FLAW && rot2->full(), "the result of the proof is remembered");
    const Part* rp2 = rot2 ? rot2->worst_part() : nullptr;
    CHECK(rp2 && rp2->proof.checks.size() == rp->proof.checks.size() && rp2->proof.checks.back().v == V_FLAW, "the check list is remembered too");

    // ---- the seal: unchanged bytes that disagree with their header but did not change since the last proof are unsure, not flawed
    setenv("LOUPE_NOW", "1800000000", 1);
    queue_all(again, D_PROOF);
    std::vector<Loose> none;
    drain(again, none);
    Title* rot3 = find(again, "CUSA90003");
    const Part* rp3 = rot3 ? rot3->worst_part() : nullptr;
    CHECK(rp3 && rp3->eff == V_UNSURE && rp3->note.find("byte for byte") != std::string::npos, "same bytes as an earlier proof: unsure with a note (eff %d)", rp3 ? (int)rp3->eff : -1);
    unsetenv("LOUPE_NOW");

    // ---- "every package disagrees the same way" points at the console
    {
        Library l;
        for (int i = 0; i < 3; i++) {
            Title t;
            t.id = strf("CUSA9%04d", i); t.name = t.id;
            Part p;
            p.path = "/x/" + t.id; p.have_proof = true;
            p.proof.depth = D_PROOF; p.proof.is_pkg = true; p.proof.verdict = V_FLAW; p.proof.pfs_only = true; p.proof.pfs_hex = strf("%064d", i);
            t.parts.push_back(p);
            l.titles.push_back(t);
        }
        library_recompute(l);
        bool all_unsure = true;
        for (Title& t : l.titles) if (t.parts[0].eff != V_UNSURE) all_unsure = false;
        CHECK(all_unsure, "three packages with the same PFS-only disagreement and none sound: the console is suspected");
        Title ok;
        ok.id = "CUSA90099"; ok.name = ok.id;
        Part q; q.path = "/x/ok"; q.have_proof = true; q.proof.depth = D_PROOF; q.proof.is_pkg = true; q.proof.verdict = V_SOUND;
        ok.parts.push_back(q);
        l.titles.push_back(ok);
        library_recompute(l);
        bool all_flaw = true;
        for (size_t i = 0; i < 3; i++) if (l.titles[i].parts[0].eff != V_FLAW) all_flaw = false;
        CHECK(all_flaw, "one sound package among them: they are real damage again");
    }

    // ---- cancel
    {
        setenv("LOUPE_SLOW_MBS", "4", 1);
        JobItem it; it.kind = JOB_LOOSE; it.key = it.path = loose.empty() ? "" : loose[0].path;
        for (const Loose& l : loose) if (l.size > 3 * 1000 * 1000) { it.key = it.path = l.path; it.bytes = l.size; break; }
        it.depth = D_PROOF;
        jobs_add(it);
        sleep_ms(300);
        JobsView v = jobs_view();
        CHECK(v.busy && v.file_total > 0, "a slow proof is running and reports its size");
        jobs_cancel();
        std::vector<Loose> l2 = loose;
        drain(again, l2);
        CHECK(jobs_idle(), "cancel stops the worker");
        unsetenv("LOUPE_SLOW_MBS");
        JobItem it2 = it; it2.depth = D_LOOK;
        jobs_add(it2);
        drain(again, l2);
        CHECK(jobs_idle(), "and it takes new work afterwards");
    }

    printf("library_test: %d checks passed, %d failed\n", g_ok, g_fail);
    return g_fail ? 1 : 0;
}
