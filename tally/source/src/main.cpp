// Tally - main loop: five pages, switched with L1 / R1.
#include "app.h"
#include "music.h"
#include "platform.h"
#include "timeutil.h"

#include <stdlib.h>
#include <stdio.h>

static void draw_current(ShelfState& shelf, CalState& cal, NotesState& notes, WrappedState& wrapped)
{
    switch (g_tab) {
    case TAB_TODAY: draw_today(); break;
    case TAB_SHELF: draw_shelf(shelf); break;
    case TAB_CALENDAR: draw_calendar(cal); break;
    case TAB_WRAPPED: draw_wrapped(wrapped); break;
    default: draw_notes(notes); break;
    }
}

int main()
{
    setvbuf(stdout, NULL, _IONBF, 0);
    std::string err;
#ifdef __PS4__
    const std::string assets = "/app0/assets";
#else
    const std::string assets = getenv("TALLY_ASSETS") ? getenv("TALLY_ASSETS") : "assets";
#endif
    // Everything that lives in the package is read first: /app0 disappears from view once platform_init() escapes the sandbox.
    std::string uerr;
    bool fonts_ok = ui_load_fonts(path_join(assets, "fonts"), uerr);
    read_binary_file(path_join(assets, "tally_tracker.prx"), g_app.prx);
    bool ok = platform_init(err);
    log_init(path_join(platform_data_dir(), "log.txt"));
    if (!fonts_ok) logf("Font load before jailbreak failed: %s", uerr.c_str());
    if (!ui_init(path_join(assets, "fonts"), uerr)) {
        logf("UI init failed: %s", uerr.c_str());
        platform_notify("Tally: " + uerr);
        platform_shutdown();
        return 1;
    }
    ui_set_confirm_cross(platform_cross_confirms());
    ui_prepare_paper();
    if (!ok) {
        logf("Platform init failed: %s", err.c_str());
        message_dialog("Cannot start", err, [] { draw_chrome(TAB_TODAY, false); });
        ui_shutdown();
        platform_shutdown();
        return 1;
    }
    logf("Tally %s started", APP_VERSION);
    local_mkdirs(platform_data_dir());
    settings_open(path_join(platform_data_dir(), "settings.ini"));
    g_app.hm = setting_get("hm", "0") == "1";
    g_app.week_sun = setting_get("week_sun", "0") == "1";
    g_app.homebrew = setting_get("homebrew", "0") == "1";
    g_app.music = setting_get("music", "1") != "0";
    g_app.capsule_pics = setting_get("capsule_pics", "1") != "0";
    g_app.ledger.load(platform_data_dir());
    g_app.reload();
    music_set_enabled(g_app.music);
    music_start();

    ShelfState shelf;
    CalState cal;
    NotesState notes;
    WrappedState wrapped;
    calendar_init(cal);
    wrapped_init(wrapped);
    if (const char* t = getenv("TALLY_TAB")) g_tab = atoi(t);

#ifndef __PS4__
    if (getenv("TALLY_BENCH")) {   // how long one frame of each page takes to draw (desktop only)
        for (int tab = 0; tab < TAB_COUNT; tab++) {
            g_tab = tab;
            double t0 = ui_time();
            for (int i = 0; i < 10; i++) { ui_begin_frame(); draw_current(shelf, cal, notes, wrapped); }
            double t1 = ui_time();
            logf("bench: tab %d: %.1f ms a frame (first ten frames, caches cold)", tab, (t1 - t0) * 100.0);
            t0 = ui_time();
            for (int i = 0; i < 10; i++) { ui_begin_frame(); draw_current(shelf, cal, notes, wrapped); }
            t1 = ui_time();
            logf("bench: tab %d: %.1f ms a frame (warm)", tab, (t1 - t0) * 100.0);
        }
        // the month recap, page by page (the pictures are cut into halftones the first time a page is drawn)
        wrapped.mode = 1;
        g_tab = TAB_WRAPPED;
        int pages = capsule_page_count(capsule_month(g_app.ledger, wrapped.mk.y, wrapped.mk.m, g_app.capsule_pics));
        for (int p = 0; p < pages; p++) {
            wrapped.page = p;
            double t0 = ui_time();
            ui_begin_frame(); draw_current(shelf, cal, notes, wrapped);
            double t1 = ui_time();
            for (int i = 0; i < 10; i++) { ui_begin_frame(); draw_current(shelf, cal, notes, wrapped); }
            double t2 = ui_time();
            logf("bench: month page %d: first frame %.0f ms, then %.1f ms a frame", p + 1, (t1 - t0) * 1000.0, (t2 - t1) * 100.0);
        }
        return 0;
    }
#endif
    if (g_app.tracker.outdated && !g_app.prx.empty())
        offer_tracker_update([&] { draw_current(shelf, cal, notes, wrapped); });

    bool dirty = true;
    double last_paint = -10;
    for (;;) {
        // left open (or asleep) past midnight: "today" moved on, and there may be new sessions
        if (day_of(platform_now()) != g_app.today) { g_app.reload(); dirty = true; }
        uint32_t b = ui_buttons();
        bool used = false;
        const int tab_was = g_tab;
        switch (g_tab) {
        case TAB_SHELF: used = shelf_input(shelf, b); break;
        case TAB_CALENDAR: calendar_input(cal, b); break;
        case TAB_WRAPPED: wrapped_input(wrapped, b); break;
        case TAB_NOTES: notes_input(notes, b); break;
        default: break;
        }
        if (!used) {
            if (b & BTN_R1) g_tab = (g_tab + 1) % TAB_COUNT;
            if (b & BTN_L1) g_tab = (g_tab + TAB_COUNT - 1) % TAB_COUNT;
            if (b & BTN_OPTIONS) {
                if (confirm_dialog("Leave Tally?", "Your history stays where it is. The tracker, if it is on, keeps counting games.", "leave", "stay", [&] { draw_current(shelf, cal, notes, wrapped); })) break;
                dirty = true;
            }
        }
        if (g_tab != tab_was) notes.toast_t = wrapped.toast_t = 0;   // a toast belongs to the page that raised it
        if (b) dirty = true;
        double t = ui_time();
        if (notes.toast_t > 0 || wrapped.toast_t > 0 || (g_tab != TAB_WRAPPED && t - last_paint > 1.0)) dirty = true;   // toasts fade; the clock-ish bits refresh (the posters have none, and the picture page is slow to draw)
        if (dirty) {
            ui_begin_frame();
            draw_current(shelf, cal, notes, wrapped);
            ui_end_frame();
            last_paint = t;
            dirty = false;
        } else {
            ui_idle();
        }
    }
    ui_shutdown();
    platform_shutdown();
    return 0;
}
