// Host test for the time capsule: reads the made-up console (tools/gen_fake_console.py) with the real code and compares what it finds
// with what the generator says it put there (expect.txt): trophy sets tied to games, pictures tied to games, the numbers of each month.
//   usage: capsule_test <fake console folder>
// The generator writes screenshots in three kinds of folders (by title id, by game name, loose) and trophy sets whose names only partly
// match their game (one matches only through the play sessions, one belongs to nothing), so every way of tying things together is used.
#include "capsule.h"
#include "ledger.h"
#include "library.h"
#include "platform.h"
#include "timeutil.h"

#include <assert.h>
#include <map>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); g_fail++; } } while (0)
#define CHECK_EQ(a, b) do { long long _a = (long long)(a), _b = (long long)(b); if (_a != _b) { printf("FAIL %s:%d: %s == %s (%lld vs %lld)\n", __FILE__, __LINE__, #a, #b, _a, _b); g_fail++; } } while (0)

static void unit_tests()
{
    time_set_utc_offset(7200);   // console local time = UTC+2
    int64_t t = 0;
    // 3 Dec 2026 21:15:05 local = 19:15:05 UTC
    int64_t want = days_from_civil(2026, 12, 3) * 86400 + 19 * 3600 + 15 * 60 + 5;
    CHECK(capsule_parse_stamp("Lanternfall_20261203211505.jpg", t)); CHECK_EQ(t, want);
    CHECK(capsule_parse_stamp("Screenshot_20261203_211505.jpg", t)); CHECK_EQ(t, want);
    CHECK(capsule_parse_stamp("Salt Road_2026-12-03_21-15-05.jpg", t)); CHECK_EQ(t, want);
    CHECK(capsule_parse_stamp("clip_20261203-211505.mp4", t)); CHECK_EQ(t, want);
    CHECK(!capsule_parse_stamp("IMG_0001.jpg", t));
    CHECK(!capsule_parse_stamp("12345678901234.jpg", t));            // not a date
    CHECK(!capsule_parse_stamp("20261303_211505.jpg", t));           // month 13
    CHECK(!capsule_parse_stamp("screenshot_1.jpg", t));

    CHECK_EQ(capsule_parse_iso("2026-12-03T19:15:05.00Z"), want);
    CHECK_EQ(capsule_parse_iso("2026-12-03 19:15:05"), want);
    CHECK_EQ(capsule_parse_iso("0001-01-01T00:00:00.00Z"), 0);       // a trophy that is not unlocked
    CHECK_EQ(capsule_parse_iso(""), 0);
    CHECK_EQ(capsule_parse_iso("never"), 0);

    CHECK(capsule_title_id_in("CUSA12345/shot.jpg") == "CUSA12345");
    CHECK(capsule_title_id_in("a/b/Game_CUSA00419_20170101.jpg") == "CUSA00419");
    CHECK(capsule_title_id_in("xCUSA12345/shot.jpg") == "");          // glued to other letters
    CHECK(capsule_title_id_in("CUSA123456/shot.jpg") == "");          // one digit too many
    CHECK(capsule_title_id_in("Moth Kingdom/shot.jpg") == "");

    CHECK(capsule_norm("Lanternfall\xE2\x84\xA2 (PS4)") == "lanternfallps4");
    CHECK(capsule_name_score("lanternfall", "lanternfall") > capsule_name_score("lanternfall", "lanternfallps4"));
    CHECK(capsule_name_score("lanternfall", "lanternfallps4") > 0);
    CHECK_EQ(capsule_name_score("salt", "saltroad"), 0);               // too short to trust a partial match
    CHECK_EQ(capsule_name_score("gravelgold", "gravelandgold"), 0);
    CHECK_EQ(capsule_name_score("", "x"), 0);

    // Greek names are names too: not stripped to their digits, and the same in capitals, with or without accents
    CHECK(capsule_norm("Οδύσσεια 2") == capsule_norm("ΟΔΥΣΣΕΙΑ 2") && capsule_norm("Οδύσσεια 2") == "οδυσσεια2");
    CHECK(capsule_norm("Ο Άρχοντας\xC2\xAE \xE2\x80\x93 Ώρες") == "οαρχοντασωρεσ");
    CHECK_EQ(capsule_name_score(capsule_norm("Κάστρο 2"), capsule_norm("Θάλασσα 2")), 0);
    CHECK_EQ(capsule_name_score(capsule_norm("Άρη"), capsule_norm("Άρης Επιστρέφει")), 0);   // three letters: too few to trust
    CHECK(capsule_name_score(capsule_norm("Θάλασσα"), capsule_norm("Θάλασσα Deluxe")) > 0);
}

int main(int argc, char** argv)
{
    unit_tests();
    if (argc < 2) { printf("capsule tests (units only): %s\n", g_fail ? "FAIL" : "PASS"); return g_fail ? 1 : 0; }
    std::string root = argv[1];
    setenv("TALLY_ROOT", root.c_str(), 1);
    setenv("TALLY_TZ", "120", 1);
    time_set_utc_offset(platform_utc_offset());

    Ledger L;
    CHECK(L.load(root + "/data/tally"));
    ConsoleFacts cf;
    std::vector<Game> games = library_load(cf);
    CHECK(cf.db_ok);
    L.observe(games);
    L.rebuild();
    capsule_load(games, L);
    const CapsuleFacts& f = capsule_facts();

    std::map<std::string, std::string> sets;                       // NPWR -> expected game id or "-"
    std::map<std::string, std::string> caps;                       // relative path -> expected game id
    struct Exp { int trophies = 0, g[5] = {0}, photos = 0, clips = 0; };
    std::map<std::string, Exp> months;
    int trophies_total = -1, photos_total = -1, clips_total = -1;
    FILE* fp = fopen((root + "/expect.txt").c_str(), "r");
    CHECK(fp != nullptr);
    char line[2048];
    while (fp && fgets(line, sizeof(line), fp)) {
        char a[1024], b[1024];
        int n;
        std::string ln = line;
        while (!ln.empty() && (ln.back() == '\n' || ln.back() == '\r')) ln.pop_back();
        if (sscanf(ln.c_str(), "trophies_total %d", &n) == 1) trophies_total = n;
        else if (sscanf(ln.c_str(), "photos_total %d", &n) == 1) photos_total = n;
        else if (sscanf(ln.c_str(), "clips_total %d", &n) == 1) clips_total = n;
        else if (ln.compare(0, 4, "set ") == 0 && sscanf(ln.c_str() + 4, "%1023s %1023s", a, b) == 2) sets[a] = b;
        else if (ln.compare(0, 4, "cap ") == 0) {
            size_t sp = ln.rfind(' ');
            caps[ln.substr(4, sp - 4)] = ln.substr(sp + 1);
        } else if (ln.compare(0, 6, "month ") == 0) {
            char key[32];
            Exp e;
            std::string rest = ln.substr(6);
            sscanf(rest.c_str(), "%31s", key);
            const char* p = strchr(rest.c_str(), ' ');
            while (p && *p) {
                int v;
                p++;
                if (sscanf(p, "trophies=%d", &v) == 1) e.trophies = v;
                else if (sscanf(p, "g1=%d", &v) == 1) e.g[1] = v;
                else if (sscanf(p, "g2=%d", &v) == 1) e.g[2] = v;
                else if (sscanf(p, "g3=%d", &v) == 1) e.g[3] = v;
                else if (sscanf(p, "g4=%d", &v) == 1) e.g[4] = v;
                else if (sscanf(p, "photos=%d", &v) == 1) e.photos = v;
                else if (sscanf(p, "clips=%d", &v) == 1) e.clips = v;
                p = strchr(p, ' ');
            }
            months[key] = e;
        }
    }
    if (fp) fclose(fp);

    // ---- totals
    CHECK_EQ(f.trophy_unlocked, trophies_total);
    CHECK_EQ(f.photos, photos_total);
    CHECK_EQ(f.clips, clips_total);
    CHECK_EQ(f.trophy_dbs, 1);
    CHECK(f.trophy_note.empty());
    CHECK(f.capture_note.empty());
    CHECK_EQ(f.trophy_sets, (int)sets.size());

    // ---- every set is tied to the game the generator made it for (or to nothing)
    int checked_sets = 0;
    for (auto& kv : sets) {
        std::string got = "-";
        bool seen = false;
        for (const Trophy& t : capsule_trophies()) if (t.set_id == kv.first) { got = t.game.empty() ? "-" : t.game; seen = true; break; }
        if (!seen) continue;   // a set with nothing unlocked is not read
        if (got != kv.second) { printf("FAIL set %s: got %s, expected %s\n", kv.first.c_str(), got.c_str(), kv.second.c_str()); g_fail++; }
        checked_sets++;
    }
    CHECK(checked_sets >= 10);

    // ---- every picture is tied to the game it was taken in
    int checked_caps = 0, by_kind[3] = {0, 0, 0};
    for (const Capture& c : capsule_captures()) {
        if (c.video) continue;
        std::string rel = c.path.substr(root.size());
        auto it = caps.find(rel);
        if (it == caps.end()) { printf("FAIL picture %s was not expected\n", rel.c_str()); g_fail++; continue; }
        if (c.game != it->second) { printf("FAIL picture %s: got game '%s', expected '%s'\n", rel.c_str(), c.game.c_str(), it->second.c_str()); g_fail++; }
        checked_caps++;
        if (rel.find("/photo/CUSA") != std::string::npos) by_kind[0]++; else if (rel.find("Screenshot_") != std::string::npos) by_kind[2]++; else by_kind[1]++;
    }
    CHECK_EQ(checked_caps, photos_total);
    CHECK(by_kind[0] > 0 && by_kind[1] > 0 && by_kind[2] > 0);   // all three ways of filing were exercised

    // ---- the months
    int months_checked = 0;
    for (auto& kv : months) {
        int y = 0, m = 0;
        sscanf(kv.first.c_str(), "%d-%d", &y, &m);
        MonthStory s = capsule_month(L, y, m, true);
        const Exp& e = kv.second;
        if ((int)s.trophies.size() != e.trophies || s.tcount[1] != e.g[1] || s.tcount[2] != e.g[2] || s.tcount[3] != e.g[3] || s.tcount[4] != e.g[4] || s.photos != e.photos || s.clips != e.clips) {
            printf("FAIL month %s: trophies %d/%d (%d %d %d %d vs %d %d %d %d), photos %d/%d, clips %d/%d\n", kv.first.c_str(), (int)s.trophies.size(), e.trophies, s.tcount[1], s.tcount[2], s.tcount[3], s.tcount[4],
                   e.g[1], e.g[2], e.g[3], e.g[4], s.photos, e.photos, s.clips, e.clips);
            g_fail++;
        }
        CHECK(s.any);
        CHECK((int)s.picks.size() <= 6);
        CHECK((int)s.picks.size() == (s.photos < 6 ? s.photos : 6));
        for (size_t i = 1; i < s.picks.size(); i++) CHECK(s.picks[i - 1].when <= s.picks[i].when);
        // best first: platinum before gold before silver before bronze
        for (size_t i = 1; i < s.trophies.size(); i++) CHECK(s.trophies[i - 1].grade <= s.trophies[i].grade);
        // the month's pictures are switched off: none are picked, and it says so when there are some
        MonthStory h = capsule_month(L, y, m, false);
        CHECK(h.picks.empty());
        CHECK(h.pictures_hidden == (e.photos > 0));
        int tot = 0;
        for (int d = 1; d <= 31; d++) tot += s.dtrophies[d];
        CHECK_EQ(tot, e.trophies);
        months_checked++;
    }
    CHECK(months_checked >= 8);

    // a month nothing happened in
    MonthStory none = capsule_month(L, 2030, 1, true);
    CHECK(!none.any);
    CHECK_EQ(none.pages(), 1);
    // the month list: oldest first, every expected month is in it
    std::vector<MonthKey> ms = capsule_months(L);
    for (size_t i = 1; i < ms.size(); i++) CHECK(ms[i - 1] < ms[i]);
    CHECK(!ms.empty() && ms.back() == (MonthKey{2026, 12}));
    // November 2026 has everything: five pages
    MonthStory nov = capsule_month(L, 2026, 11, true);
    CHECK_EQ(nov.pages(), 5);
    CHECK(nov.secs > 0 && nov.prev_secs > 0 && !nov.top.empty());

    printf("capsule tests: %s (%d sets, %d pictures, %d months checked)\n", g_fail ? "FAIL" : "PASS", checked_sets, checked_caps, months_checked);
    return g_fail ? 1 : 0;
}
