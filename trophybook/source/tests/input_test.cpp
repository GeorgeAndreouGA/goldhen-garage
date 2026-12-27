// Trophy Book - the pad press logic (src/padevents.h): a short tap is never lost, a held direction repeats on time, and what is held at
// start-up is not a press. The console samples every 4 ms; the tests do the same.
#include "../src/padevents.h"
#include "../src/ui.h"

#include <stdio.h>
#include <vector>

static int g_fail = 0, g_ok = 0;
#define CHECK(cond, ...) do { if (cond) { g_ok++; } else { g_fail++; printf("FAIL %s:%d  ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

struct Ev { double t; uint32_t b; bool rep; };

// Plays a list of (from, to, buttons) holds, samples every 4 ms for `total` seconds, returns the presses.
struct Hold { double from, to; uint32_t b; };
static std::vector<Ev> play(const std::vector<Hold>& holds, double total)
{
    PadEvents pe;
    pe.repeat_keys = BTN_UP | BTN_DOWN | BTN_LEFT | BTN_RIGHT;
    std::vector<Ev> out;
    for (double t = 0; t < total; t += 0.004) {
        uint32_t cur = 0;
        for (const Hold& h : holds) if (t >= h.from && t < h.to) cur |= h.b;
        bool rep = false;
        uint32_t e = pe.feed(cur, t, rep);
        if (e) out.push_back({t, e, rep});
    }
    return out;
}

int main()
{
    // a 30 ms tap (shorter than one slow frame) gives exactly one press
    auto a = play({{1.0, 1.030, BTN_CROSS}}, 2.0);
    CHECK(a.size() == 1 && a[0].b == BTN_CROSS, "a 30 ms tap is one press, got %d", (int)a.size());

    // five quick taps 120 ms apart are five presses
    std::vector<Hold> taps;
    for (int i = 0; i < 5; i++) taps.push_back({1.0 + i * 0.120, 1.0 + i * 0.120 + 0.045, BTN_DOWN});
    auto b = play(taps, 3.0);
    CHECK(b.size() == 5, "five quick taps are five presses, got %d", (int)b.size());
    for (const Ev& e : b) CHECK(!e.rep, "a tap is not a repeat");

    // a held direction: one press, then repeats after 0.38 s, every 85 ms
    auto c = play({{1.0, 2.0, BTN_RIGHT}}, 3.0);
    CHECK(c.size() >= 8 && c.size() <= 10, "one second held: a press and about 7 repeats, got %d", (int)c.size());
    CHECK(!c[0].rep && c[0].t < 1.01, "the first press comes at once");
    CHECK(c.size() > 1 && c[1].t > 1.37 && c[1].t < 1.41, "the first repeat comes after 0.38 s, at %.3f", c.size() > 1 ? c[1].t : 0.0);
    CHECK(c.size() > 2 && c[2].t - c[1].t > 0.08 && c[2].t - c[1].t < 0.095, "repeats are about 85 ms apart, %.3f", c.size() > 2 ? c[2].t - c[1].t : 0.0);
    CHECK(c.back().t < 2.0, "nothing repeats after the button is let go");

    // buttons that are not directions never repeat
    auto d = play({{1.0, 3.0, BTN_CROSS}}, 4.0);
    CHECK(d.size() == 1, "a held cross is one press, got %d", (int)d.size());

    // changing direction while holding starts the delay again
    auto e = play({{1.0, 1.6, BTN_LEFT}, {1.2, 1.9, BTN_UP}}, 3.0);
    int ups = 0; double up_first = 0;
    for (const Ev& v : e) if (v.b & BTN_UP) { if (!ups) up_first = v.t; ups++; }
    CHECK(ups >= 1 && up_first >= 1.19 && up_first < 1.22, "a new direction is pressed at once (%.3f)", up_first);

    // whatever is held when the app starts is not a press (the button that launched it)
    auto f = play({{0.0, 0.3, BTN_CROSS}}, 1.0);
    CHECK(f.empty(), "a button held from the start is not a press, got %d", (int)f.size());

    // two buttons at the same moment arrive together
    auto g = play({{1.0, 1.1, BTN_L1 | BTN_CROSS}}, 2.0);
    CHECK(g.size() == 1 && g[0].b == (BTN_L1 | BTN_CROSS), "two buttons pressed together are one event with both");

    printf("input_test: %d checks passed, %d failed\n", g_ok, g_fail);
    return g_fail ? 1 : 0;
}
