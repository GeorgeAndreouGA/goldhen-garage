// Loupe - tests for the app layer (app.cpp and the pages' input), without a screen:
//   LOUPE_ROOT=<fake console>  LOUPE_ASSETS=<assets>  bin/app_test
#include "../src/app.h"
#include "../src/platform.h"
#include "../src/ui_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <map>

static int g_fail = 0, g_ok = 0;
#define CHECK(cond, ...) do { if (cond) { g_ok++; } else { g_fail++; printf("FAIL %s:%d  ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

// Every lead byte has all its continuation bytes, and no continuation byte stands alone.
static bool whole_utf8(const std::string& s)
{
    for (size_t i = 0; i < s.size();) {
        unsigned char c = (unsigned char)s[i];
        size_t n = c < 0x80 ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 0;
        if (!n || i + n > s.size()) return false;
        for (size_t k = 1; k < n; k++) if (((unsigned char)s[i + k] & 0xC0) != 0x80) return false;
        i += n;
    }
    return true;
}

// The pixels a piece of text paints in one of the faces.
static std::string inked(const std::string& s, int face)
{
    std::string out;
    ui_glyph_run(s, 0, 0, 40, face, 0, [&](int x, int y, unsigned a) { if (a > 127) out += std::to_string(x) + "," + std::to_string(y) + ";"; });
    return out;
}

static void wait_worker()
{
    for (int i = 0; i < 12000 && jobs_view().busy; i++) sleep_ms(5);
}

// Merge everything the worker has finished.
static void settle()
{
    wait_worker();
    for (int i = 0; i < 200; i++) { app_pump(); if (jobs_idle()) break; sleep_ms(2); }
    app_pump();
}

static void forget_everything()
{
    jobs_cancel();
    settle();
    local_remove(path_join(platform_data_dir(), "history.tsv"));
    history_load();
    g_app.loose.clear();
    g_app.reload();
    g_app.develop = false;
    g_app.hist_dirty = false;
}

static int pos_of(int filter, const std::string& id)
{
    std::vector<int> l = table_list(filter);
    for (size_t i = 0; i < l.size(); i++) if (g_app.lib.titles[(size_t)l[i]].id == id) return (int)i;
    return -1;
}

// Which games the next quick look (Triangle) is for.
static std::string looked_title(TableState& s)
{
    settle();
    table_input(s, BTN_TRIANGLE);
    wait_worker();
    std::string id;
    JobResult r;
    while (jobs_take(r)) {
        id = r.item.key;
        for (Title& t : g_app.lib.titles)
            if (t.id == id) { for (size_t i = 0; i < t.parts.size(); i++) if (t.parts[i].path == r.item.path) library_accept(g_app.lib, t.id, (int)i, r.proof); break; }
    }
    return id;
}

int main()
{
    std::string err, assets = getenv("LOUPE_ASSETS") ? getenv("LOUPE_ASSETS") : "assets";
    platform_init(err);
    local_mkdirs(platform_data_dir());
    if (!ui_init(path_join(assets, "fonts"), err)) { printf("%s\n", err.c_str()); return 1; }
    ui_prepare_room();
    history_load();
    g_app.reload();
    jobs_start();
    size_t own_loose = g_app.loose.size();

    // ---- Greek (and Cyrillic) names are drawn, in every face
    {
        const std::string greek = "\xCE\x9F\xCE\xB4\xCF\x8D\xCF\x83\xCF\x83\xCE\xB5\xCE\xB9\xCE\xB1";   // Odysseia, in Greek letters
        const std::string cyrillic = "\xD0\x9C\xD0\xB8\xD1\x80";
        int dropped = 0, question = 0;
        for (int face = 0; face < F_FACES; face++) {
            if (ui_printable(greek, face) != greek || ui_printable(cyrillic, face) != cyrillic) dropped++;
            for (const char* letter : {"\xCE\x9F", "\xCE\xB4", "\xCF\x8D", "\xCE\xA9", "\xD0\x9C"})
                if (inked(letter, face).empty() || inked(letter, face) == inked("?", face)) question++;
        }
        CHECK(dropped == 0, "no face drops Greek or Cyrillic letters from a name (%d do)", dropped);
        CHECK(question == 0, "and none paints a question mark or nothing for them (%d did)", question);
        Title t;
        t.id = "CUSA99999";
        t.name = greek;
        CHECK(shown_name(t, F_EDGE_B) == greek, "a Greek game title is shown, not its ID");
    }

    // ---- names in capitals: accented and Greek letters too (Greek capitals carry no accent)
    {
        CHECK(upper("Pok\xC3\xA9mon") == "POK\xC3\x89MON", "an accented letter is capitalised: %s", upper("Pok\xC3\xA9mon").c_str());
        CHECK(upper("\xCE\x9F\xCE\xB4\xCF\x8D\xCF\x83\xCF\x83\xCE\xB5\xCE\xB9\xCE\xB1 \xCF\x82") == "\xCE\x9F\xCE\x94\xCE\xA5\xCE\xA3\xCE\xA3\xCE\x95\xCE\x99\xCE\x91 \xCE\xA3",
              "Greek goes to capitals without its accents");
        CHECK(upper("\xD0\xBC\xD0\xB8\xD1\x80 12:05") == "\xD0\x9C\xD0\x98\xD0\xA0 12:05", "Cyrillic too, and digits are left alone");
    }

    // ---- a long name is cut between letters, never through one
    {
        const std::string names[3] = {"Pok\xC3\xA9mon \xC3\x89\xC3\xA9\xC3\xA8\xC3\xAA\xC3\xAB\xC3\xAE\xC3\xAF",
                                      "\xE3\x83\x9A\xE3\x83\xAB\xE3\x82\xBD\xE3\x83\x8A\xE3\x83\x95\xE3\x82\xA1\xE3\x82\xA4\xE3\x83\x96", "\xF0\x9F\x8E\xAE\xF0\x9F\x8E\xAE\xF0\x9F\x8E\xAE\xF0\x9F\x8E\xAE"};
        int broken = 0;
        for (const std::string& n : names)
            for (int w = 8; w < 400; w += 3)
                if (!whole_utf8(ui_fit(n, 24, F_BODY, w))) broken++;
        CHECK(broken == 0, "a shortened name has no half letters (%d widths gave one)", broken);
    }

    // ---- a game that is gone has nothing to proof: no empty darkroom
    {
        TableState s;
        s.sel = pos_of(0, "CUSA90010");
        CHECK(s.sel >= 0, "the missing game is on the table");
        table_input(s, BTN_SQUARE);
        CHECK(!g_app.develop, "proofing a game with no files left does not open a darkroom with nothing in it");
        g_app.develop = false;
    }

    // ---- the loupe page stays on the game being read when a result moves it out of the filtered list
    {
        forget_everything();
        TableState s;
        s.filter = 2;   // NOT CHECKED
        std::string first = g_app.lib.titles[(size_t)table_list(2)[0]].id;
        table_input(s, BTN_ACCEPT);
        CHECK(s.detail, "the loupe page opens");
        std::string a = looked_title(s);
        CHECK(a == first, "Triangle looks at the game that is open (%s)", a.c_str());
        std::string b = looked_title(s);   // the first look's result has arrived: the game is no longer "not checked"
        CHECK(b == first, "and it is still the game on screen after its result arrived (now %s)", b.c_str());
        table_input(s, BTN_L2);
        std::string c = looked_title(s);
        CHECK(c == first, "L2 does not swap the game under the loupe (now %s)", c.c_str());
    }

    // ---- "Quick look at everything" includes the loose packages
    {
        forget_everything();
        queue_all(D_LOOK);
        wait_worker();
        size_t loose = 0;
        JobResult r;
        while (jobs_take(r)) if (r.item.kind == JOB_LOOSE) loose++;
        CHECK(loose == own_loose, "%zu of %zu loose packages were looked at", loose, own_loose);
    }

    // ---- asking for one game while everything is queued puts it next
    {
        forget_everything();
        setenv("LOUPE_SLOW_MBS", "2", 1);
        queue_all(D_PROOF);
        sleep_ms(60);
        const Title* last = nullptr;
        for (const Title& t : g_app.lib.titles) if (g_app.is_shown(t)) for (const Part& p : t.parts) if (p.missing.empty()) { last = &t; break; }
        CHECK(last != nullptr, "there is a last game");
        queue_title(*last, D_PROOF, true);
        JobsView v = jobs_view();
        CHECK(!v.upcoming.empty() && v.upcoming[0].key == last->id, "the game asked for is next in the tray (%s, not %s)", v.upcoming.empty() ? "-" : v.upcoming[0].key.c_str(), last->id.c_str());
        jobs_cancel();
        unsetenv("LOUPE_SLOW_MBS");
        settle();
    }

    // ---- what is finished is on disk before the whole batch is
    {
        forget_everything();
        setenv("LOUPE_SLOW_MBS", "4", 1);
        queue_all(D_PROOF);
        int merged = 0;
        for (int i = 0; i < 4000 && !merged && jobs_view().busy; i++) { merged += app_pump(); sleep_ms(5); }
        std::string h;
        read_text_file(path_join(platform_data_dir(), "history.tsv"), h);
        CHECK(merged && jobs_view().busy, "one result is in while the rest is still being read");
        CHECK(!h.empty(), "and it has been saved: closing Loupe now does not lose it");
        jobs_cancel();
        unsetenv("LOUPE_SLOW_MBS");
        settle();
    }

    // ---- many results waiting at once: none is dropped
    {
        for (int i = 0; i < 150; i++) write_text_file(platform_path(strf("/data/pkg/many %03d.pkg", i)), "not a package");
        forget_everything();
        for (const Loose& l : g_app.loose) queue_loose(l, D_LOOK, false);
        size_t n = g_app.loose.size();
        wait_worker();
        settle();
        size_t got = 0;
        for (const Loose& l : g_app.loose) if (l.have_proof) got++;
        CHECK(n > 100 && got == n, "%zu of %zu results arrived", got, n);
    }

    // ---- "Forget what Loupe remembers" forgets the loose packages too
    {
        NotesState s;
        s.sel = 4;
        ui_inject_buttons(BTN_CROSS);   // "forget" in the dialog
        notes_input(s, BTN_ACCEPT);
        size_t kept = 0;
        for (const Loose& l : g_app.loose) if (l.have_proof) kept++;
        CHECK(kept == 0, "%zu loose packages still remember their result", kept);
    }

    printf("app_test: %d checks passed, %d failed\n", g_ok, g_fail);
    return g_fail ? 1 : 0;
}
