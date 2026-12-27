// pr_wrap: a text cut to a number of lines ends in one ellipsis, not two.
//   clang++ -std=c++17 -Isrc tests/wrap_test.cpp src/print.cpp src/common.cpp third_party/qrcodegen.cpp -lpthread -o bin/wrap_test && bin/wrap_test
#include "print.h"
#include <stdio.h>
#define STB_IMAGE_IMPLEMENTATION   // app.cpp carries it in the real build
#define STBI_NO_STDIO
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#include "../third_party/stb_image.h"

static int ellipses(const std::string& s) { int n = 0; for (size_t p = s.find("\xE2\x80\xA6"); p != std::string::npos; p = s.find("\xE2\x80\xA6", p + 3)) n++; return n; }

int main()
{
    std::string err;
    if (!pr_load("assets/fonts", "assets/misc/paper.png", err)) { printf("FAIL fonts: %s\n", err.c_str()); return 1; }
    int bad = 0;
    for (const char* text : {"one\ntwo\nthree\nfour", "a note that runs on for long enough to need far more than the two lines it is given on the screen of the television"}) {
        auto lines = pr_wrap(text, 420, 32, F_SERIF, 2);
        bool ok = lines.size() == 2 && ellipses(lines.back()) == 1 && pr_text_w(lines.back(), 32, F_SERIF) <= 420;
        printf("%s two lines end \"%s\"\n", ok ? "ok  " : "FAIL", lines.back().c_str());
        if (!ok) bad++;
    }
    return bad != 0;
}
