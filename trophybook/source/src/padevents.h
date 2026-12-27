// Trophy Book - turns samples of the pad's buttons into presses. Pure logic (no console calls) so the desktop tests can run it.
//
// The console build samples the pad every 4 ms on its own thread and feeds each sample here; every press that comes out is queued
// for the screen to answer, however long the screen takes to paint.
#pragma once

#include <stdint.h>

struct PadEvents {
    uint32_t prev = 0;
    double held_since = 0, last_rep = 0;
    bool primed = false;
    uint32_t repeat_keys = 0;          // the buttons that repeat while held (the d-pad)
    double delay = 0.38, every = 0.085;

    // `cur` is what is held at time `t` (seconds). Returns the buttons that count as pressed now; `repeated` says that the
    // result is only an auto-repeat of a held direction (the caller may drop those when it is already behind).
    uint32_t feed(uint32_t cur, double t, bool& repeated)
    {
        repeated = false;
        if (!primed) { primed = true; prev = cur; held_since = last_rep = t; return 0; }   // what is held at the start is not a press
        uint32_t press = cur & ~prev;
        uint32_t keys = cur & repeat_keys;
        uint32_t ev = press;
        if (!keys || (press & repeat_keys)) { held_since = t; last_rep = t; }               // nothing held, or a new direction: the delay starts again
        else if (t - held_since >= delay && t - last_rep >= every) { ev |= keys; last_rep = t; repeated = true; }
        prev = cur;
        return ev;
    }
};
