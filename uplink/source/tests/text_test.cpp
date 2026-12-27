// Every face must be able to show file and account names in Latin, Greek and Cyrillic letters, not rows of "?". Each
// sample letter is drawn and the pixels compared with "?" drawn the same way.
//   text_test <assets/fonts> <workdir>
#include "../src/ui.h"
#include "../src/common.h"
#include <stdio.h>
#include <string>

static std::string draw(const std::string& text, int face, const std::string& file)
{
    ui_begin_frame();
    ui_fill(0, 0, SCREEN_W, SCREEN_H, 0xFFFFFFFFu);
    ui_text(100, 100, text, 40, 0xFF000000u, face);
    ui_screenshot(file);
    std::string px;
    read_text_file(file, px);
    return px;
}

int main(int argc, char** argv)
{
    std::string err;
    if (argc < 3 || !ui_init(argv[1], err)) { printf("fonts: %s\n", err.c_str()); return 2; }
    const std::string file = std::string(argv[2]) + "/shot.ppm";
    struct S { const char* what; const char* letter; };   // one letter at a time, so one that works cannot hide the others
    const S samples[] = {{"a Greek capital", "Ψ"}, {"a Greek small letter", "λ"}, {"an accented Greek letter", "ά"}, {"a Cyrillic capital", "Ж"},
                         {"a Cyrillic small letter", "ф"}, {"an accented Latin letter", "é"}};
    const int faces[] = {F_SERIF, F_SERIF_BOLD, F_SERIF_IT, F_LABEL, F_MONO, F_MONO_BOLD};
    int fails = 0;
    for (int f : faces) {
        const std::string unknown = draw("?", f, file);
        if (unknown.empty()) { printf("FAIL: nothing drawn\n"); return 1; }
        for (const S& s : samples)
            if (draw(s.letter, f, file) == unknown) { printf("FAIL: face %d shows %s as ?\n", f, s.what); fails++; }
    }
    printf(fails ? "TEXT TESTS FAILED (%d)\n" : "TEXT TESTS OK\n", fails);
    return fails ? 1 : 0;
}
