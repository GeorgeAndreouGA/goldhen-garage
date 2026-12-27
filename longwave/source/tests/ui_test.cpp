// Rules in the UI engine that need no screen (desktop build only): auto-repeat by the clock at 30 and at 60 frames a second, the
// left stick giving one direction at a time, and long names cut between characters. Run from source/ (it reads assets/fonts).
//   make bin/ui_test && bin/ui_test
#include "../src/ui.h"
#include <stdio.h>

// every lead byte has all of its continuation bytes, and there are no strays
static bool whole_letters(const std::string& s)
{
    for (size_t i = 0; i < s.size();) {
        unsigned char c = (unsigned char)s[i++];
        int n = c < 0x80 ? 0 : (c >> 5) == 6 ? 1 : (c >> 4) == 14 ? 2 : (c >> 3) == 30 ? 3 : -1;
        if (n < 0) return false;
        while (n--) if (i >= s.size() || ((unsigned char)s[i++] & 0xC0) != 0x80) return false;
    }
    return true;
}

static int fails = 0;
static void check(const char* what, bool ok) { printf("%s %s\n", ok ? "PASS" : "FAIL", what); if (!ok) fails++; }

// holds `held` for `secs` at `fps` and returns how many frames counted it as a press; first_again = time of the first repeat
static int hold(uint32_t held, double secs, int fps, double* first_again)
{
    double repeat_at = 0;
    uint32_t prev = 0;
    int presses = 0;
    for (int f = 0; f < (int)(secs * fps + 0.5); f++) {
        double t = 1000.0 + (double)f / fps;
        if (ui_auto_repeat(held, prev, t, repeat_at) & held) {
            if (++presses == 2 && first_again) *first_again = t - 1000.0;
        }
        prev = held;
    }
    return presses;
}

int main()
{
    for (int fps = 30; fps <= 60; fps += 30) {
        char s[128];
        double again = 0;
        snprintf(s, sizeof(s), "%d fps: a button held for 0.35 s is one press", fps);
        check(s, hold(BTN_RIGHT, 0.35, fps, nullptr) == 1);
        int n = hold(BTN_RIGHT, 1.4, fps, &again);
        snprintf(s, sizeof(s), "%d fps: held, it repeats after 0.4 s (%.2f) about 15 times a second (%d presses in 1.4 s)", fps, again, n);
        check(s, again >= 0.39 && again <= 0.45 && n >= 14 && n <= 18);
        snprintf(s, sizeof(s), "%d fps: a face button never repeats", fps);
        check(s, hold(BTN_CROSS, 2.0, fps, nullptr) == 1);
    }
    std::string err;
    check("fonts load", ui_init("assets/fonts", err));
    // accented Latin, Cyrillic and Greek names: two bytes a letter, so cutting a byte at a time would break one
    const char* names[] = {"R\xC3\xA1""dio \xC3\x89\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9",
                           "\xD0\xA0\xD0\xB0\xD0\xB4\xD0\xB8\xD0\xBE \xD0\x9C\xD0\xB0\xD1\x8F\xD0\xBA \xD0\x9C\xD0\xBE\xD1\x81\xD0\xBA\xD0\xB2\xD0\xB0",
                           "\xCE\xA1\xCE\xB1\xCE\xB4\xCE\xB9\xCF\x8C\xCF\x86\xCF\x89\xCE\xBD\xCE\xBF \xCE\x91\xCE\xB8\xCE\xAE\xCE\xBD\xCE\xB1"};
    for (const char* n : names) {
        int broken = 0, cuts = 0;
        for (int w = 30; w < ui_text_width(n, 30, F_COND); w += 5) {
            std::string f = ui_fit(n, 30, F_COND, w);
            cuts++;
            if (!whole_letters(f) || ui_text_width(f, 30, F_COND) > w) broken++;
        }
        char what[160];
        snprintf(what, sizeof(what), "a long name is cut between letters: %s (%d of %d widths broken)", n, broken, cuts);
        check(what, cuts > 5 && broken == 0);
    }
    // song titles arrive in whatever the broadcaster's software writes; (bytes, station's country, what the screen should get)
    const struct { const char* what; const char* in; const char* cc; const char* want; } text[] = {
        {"UTF-8 stays as it is", "\xCE\x91 - b", "GR", "\xCE\x91 - b"},
        {"a Greek station's Windows-1253 title", "\xC4\xC5\xCD \xC5\xD7\xD9 \xD0\xCF\xCB\xCB\xC1", "GR", "ΔΕΝ ΕΧΩ ΠΟΛΛΑ"},
        {"the same with accents, from Cyprus", "\xA2\xF3\xF4\xE1 \xFC\xEB\xE1", "CY", "Άστα όλα"},
        {"a Russian station's Windows-1251 title", "\xCC\xE0\xFF\xEA - \xB8\xEB\xEA\xE0", "RU", "Маяк - ёлка"},
        {"a Latin title on a Greek station stays Latin", "Bj\xF6rk - Caf\xE9", "GR", "Björk - Café"},
        {"Latin-1 elsewhere", "Caf\xE9 Cr\xE9\xE9" "e", "FR", "Café Créée"},
        {"a Windows apostrophe and dash are kept", "Don\x92t Stop \x96 Now", "GB", "Don’t Stop – Now"},
        {"UTF-8 cut off in the middle of a letter", "\xCE\x9C\xCE\xB1\xCF", "GR", "Μα"},
    };
    for (const auto& c : text) {
        const std::string got = to_utf8(c.in, c.cc);
        char what[200];
        snprintf(what, sizeof(what), "%s: \"%s\"", c.what, got.c_str());
        check(what, got == c.want);
    }
    check("the stick at rest is nothing", ui_stick_buttons(128, 128) == 0 && ui_stick_buttons(150, 90) == 0);
    check("the stick pushed straight", ui_stick_buttons(0, 128) == BTN_LEFT && ui_stick_buttons(255, 128) == BTN_RIGHT &&
                                       ui_stick_buttons(128, 0) == BTN_UP && ui_stick_buttons(128, 255) == BTN_DOWN);
    check("a slanted push is one direction only", ui_stick_buttons(30, 40) == BTN_LEFT && ui_stick_buttons(220, 10) == BTN_UP);
    printf(fails ? "%d check(s) failed\n" : "all passed\n", fails);
    return fails ? 1 : 0;
}
