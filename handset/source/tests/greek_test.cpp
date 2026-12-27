// The TV prints Greek and Cyrillic. With Latin-only faces a Greek title showed as "Untitled", Greek file names and notes as dots,
// and Greek titles all sorted as the same string.
//   clang++ -std=c++17 -Isrc tests/greek_test.cpp src/print.cpp src/common.cpp third_party/qrcodegen.cpp -lpthread -o bin/greek_test && bin/greek_test
#include "print.h"
#include <stdio.h>
#include <string.h>
#define STB_IMAGE_IMPLEMENTATION   // app.cpp carries it in the real build
#define STBI_NO_STDIO
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#include "../third_party/stb_image.h"

static uint32_t g_screen[SCREEN_W * SCREEN_H];
static int g_bad = 0;

static void check(bool ok, const std::string& what)
{
    printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) g_bad++;
}

// what a short string looks like when drawn, so two letters can be told apart
static std::vector<uint32_t> picture(const std::string& s, int face)
{
    pr_target(g_screen, SCREEN_W);
    pr_fill(0, 0, 200, 140, pal::white);
    pr_text(30, 100, s, 72, face, pal::ink);
    std::vector<uint32_t> out;
    for (int y = 0; y < 140; y++) out.insert(out.end(), g_screen + y * SCREEN_W, g_screen + y * SCREEN_W + 200);
    return out;
}

int main()
{
    std::string err;
    if (!pr_load("assets/fonts", "assets/misc/paper.png", err)) { printf("FAIL fonts: %s\n", err.c_str()); return 1; }

    const std::string words = "Άλφα ΩΜΕΓΑ ΐϊ Привет";
    check(pr_clean(words) == words, "Greek and Cyrillic are kept: \"" + pr_clean(words) + "\"");
    check(pr_clean("Zo\xC3\xAB \xC5\x81\xC3\xB3" "d\xC5\xBA") == "Zo\xC3\xAB \xC5\x81\xC3\xB3" "d\xC5\xBA", "accented Latin is still kept");
    check(pr_clean("ab \xE6\x97\xA5\xE6\x9C\xAC cd") == "ab \xC2\xB7 cd", "what no face has is still one dot");

    static const char* face_name[F_FACES] = {"headline", "serif", "bold", "italic"};
    for (int f = 0; f < F_FACES; f++) {
        bool own = picture("α", f) != picture("β", f) && picture("α", f) != picture("?", f) && picture("Ж", f) != picture("?", f);
        check(own, std::string("the ") + face_name[f] + " face draws Greek and Cyrillic letters, not '?'");
    }
    check(pr_text_w("Ελληνικά", 40, F_SERIF_B) > pr_text_w("Ελλη", 40, F_SERIF_B), "a Greek word has its own width");

    check(fold_latin("Άλφα") < fold_latin("βήτα") && fold_latin("βήτα") < fold_latin("Γάμμα"), "Greek titles sort alphabetically, accents and capitals aside");
    check(fold_latin("ΒΉΤΑ") == fold_latin("βητα"), "a Greek title sorts the same in capitals and without accents");
    check(fold_latin("Zelda") < fold_latin("Άλφα"), "Latin titles still come first");
    check(fold_latin("Éclair") == "eclair", "accented Latin still folds");
    return g_bad != 0;
}
