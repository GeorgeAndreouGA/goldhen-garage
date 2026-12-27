// Trophy Book - checks of the parts that need no console: names cut on letter boundaries, the guide search code staying
// readable in any alphabet, Greek being printable, and long words being wrapped.  Run from trophybook/source.
#include "../src/album.h"
#include "../src/timeutil.h"
#include "../src/trophy.h"
#include "../src/ui.h"
#include "../third_party/qrcodegen.hpp"

#include <stdio.h>
#include <stdlib.h>

static int g_fail = 0, g_ok = 0;
#define CHECK(cond, ...) do { if (cond) { g_ok++; } else { g_fail++; printf("FAIL %s:%d  ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static bool valid_utf8(const std::string& s)
{
    for (size_t i = 0; i < s.size();) {
        unsigned char c = (unsigned char)s[i];
        size_t n = c < 0x80 ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 0;
        if (!n || i + n > s.size()) return false;
        for (size_t k = 1; k < n; k++)
            if (((unsigned char)s[i + k] & 0xC0) != 0x80) return false;
        i += n;
    }
    return true;
}

static std::string url_decode(const std::string& s)
{
    std::string o;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '%' && i + 2 < s.size()) { o += (char)strtol(s.substr(i + 1, 2).c_str(), nullptr, 16); i += 2; }
        else o += s[i] == '+' ? ' ' : s[i];
    }
    return o;
}

static std::string times(const std::string& s, int n)
{
    std::string o;
    for (int i = 0; i < n; i++) o += s;
    return o;
}

int main()
{
    std::string err;
    CHECK(ui_load_fonts("assets/fonts", err), "fonts load: %s", err.c_str());

    // cutting names
    const std::string greek = times("Αθήνα ", 30);
    for (size_t n = 0; n < 40; n++) CHECK(utf8_cut(greek, n).size() <= n && valid_utf8(utf8_cut(greek, n)), "utf8_cut at %zu", n);
    CHECK(valid_utf8(sanitize_name(greek)) && sanitize_name(greek).size() <= 80, "a long Greek name makes a valid file name");

    // the guide search: a code the game page can draw (version 9, 53 modules), whatever the alphabet
    struct { const char* what; std::string game, trophy; } cases[] = {
        {"short", "Lantern Hollow", "Every Last One"},
        {"long Latin", "A Very Long Name Indeed: The Chronicles of the Sunken Observatory", "Finish the whole thing without being hit once, anywhere"},
        {"Greek", "Μυστικά του Αιγαίου", "Βρες τον Αμφορέα του Ναυαγίου στα βαθιά"},
        {"Greek, short trophy", "Μυστικά του Αιγαίου και του Ιονίου", "Φάρος"},
        {"Japanese", times("ひかりの旅", 6), times("ともしび", 8)},
        {"marks and signs", "Assassin's Creed\xC2\xAE IV\xE2\x84\xA2", "\"Who's there?\" + 100% & more = #1"},
        {"emoji", times("\xF0\x9F\x8E\xAE", 40), times("\xF0\x9F\x8F\x86", 40)},
    };
    for (auto& c : cases) {
        std::string url = guide_url(c.game, c.trophy);
        std::string words = url_decode(url.substr(url.find("?q=") + 3));
        CHECK(url.size() <= 180, "%s: %zu bytes", c.what, url.size());
        CHECK(valid_utf8(words), "%s: the cut leaves whole letters: %s", c.what, url.c_str());
        CHECK(url.size() > 13 && url.compare(url.size() - 13, 13, "+trophy+guide") == 0, "%s: it still asks for a trophy guide: %s", c.what, url.c_str());
        CHECK(words.find("\xE2\x84\xA2") == std::string::npos && words.find("\xC2\xAE") == std::string::npos, "%s: no trade mark signs", c.what);
        int side = qrcodegen::QrCode::encodeText(url.c_str(), qrcodegen::QrCode::Ecc::MEDIUM).getSize();
        CHECK(side <= 53, "%s: %d modules would not be drawn on the game page", c.what, side);
    }
    CHECK(guide_url("Lantern Hollow", "Every Last One") == "https://www.google.com/search?q=Lantern+Hollow+Every+Last+One+trophy+guide",
          "short names are kept whole: %s", guide_url("Lantern Hollow", "Every Last One").c_str());

    // Greek is printable (the book faces have none: the fallback face supplies it), kana is still left out
    for (int face = 0; face < F_FACES; face++)
        CHECK(ui_printable("Μυστικά ΑΙΓΑΊΟΥ ώϊΰ", face) == "Μυστικά ΑΙΓΑΊΟΥ ώϊΰ", "face %d prints Greek: '%s'", face, ui_printable("Μυστικά ΑΙΓΑΊΟΥ ώϊΰ", face).c_str());
    CHECK(safe_title("ひかりの旅 (Journey)", F_BODY) == "(Journey)", "kana is left out: '%s'", safe_title("ひかりの旅 (Journey)", F_BODY).c_str());
    CHECK(ui_text_width("Αιγαίο", 30, F_BODY) > 40, "Greek has a width");

    // wrapping never leaves a line wider than its box, also when a word cannot fit
    const std::string cols = "tbl_trophy_net_title (id,trophy_title_id,time_fetched,trophy_set_version,earned_count,time_last_updated) /data/trophybook/" + times("x", 200) + " " + times("Ω", 150);
    for (int w : {120, 300, 738}) {
        auto lines = ui_wrap(cols, w, 20, F_TYPE);
        std::string joined;
        for (auto& l : lines) {
            CHECK(ui_text_width(l, 20, F_TYPE) <= w, "width %d: '%s' is %d", w, l.c_str(), ui_text_width(l, 20, F_TYPE));
            CHECK(valid_utf8(l), "width %d: whole letters", w);
            joined += l;
        }
        std::string want;
        for (char c : cols) if (c != ' ') want += c;
        std::string got;
        for (char c : joined) if (c != ' ') got += c;
        CHECK(got == want, "width %d: nothing is lost in wrapping", w);
    }

    // a name cut with "..." loses whole letters: half a letter is a broken byte that eats the dots after it
    for (const std::string& name : {std::string("Pokémon Légendes"), times("Αιγαίο ", 6), times("ひかり", 8)})
        for (int face = 0; face < F_FACES; face++)
            for (int w = 20; w < 260; w += 7) {
                std::string cut = ui_fit(name, 30, face, w);
                if (!valid_utf8(cut)) { CHECK(false, "face %d, width %d: '%s' is cut inside a letter", face, w, cut.c_str()); break; }
                g_ok++;
            }

    // "2 months", never "1 months"
    for (int d = 14; d < 800; d++) CHECK(fmt_ago(1000 - d, 1000).compare(0, 9, "1 months ") != 0, "%d days: %s", d, fmt_ago(1000 - d, 1000).c_str());

    printf("unit_test: %d checks passed, %d failed\n", g_ok, g_fail);
    return g_fail ? 1 : 0;
}
