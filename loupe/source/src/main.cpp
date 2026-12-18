// Loupe - main loop: four pages (Table, Editions, Loose prints, Notes) switched with L1 / R1, and the darkroom while a proof runs.
#include "app.h"
#include "platform.h"
#include "sfo.h"
#include "timeutil.h"

#include <stdio.h>
#include <stdlib.h>

namespace {

struct Pages {
    int tab = TAB_TABLE;
    TableState table;
    EditionsState editions;
    LooseState loose;
    NotesState notes;
};

void draw_current(Pages& p)
{
    if (g_app.develop) {
        draw_chrome(p.tab);
        draw_develop();
        draw_toast();
        return;
    }
    switch (p.tab) {
    case TAB_TABLE: draw_table(p.table); break;
    case TAB_EDITIONS: draw_editions(p.editions); break;
    case TAB_LOOSE: draw_loose(p.loose); break;
    default: draw_notes(p.notes); break;
    }
}

uint64_t total_proof_bytes()
{
    uint64_t n = 0;
    for (const Title& t : g_app.lib.titles) {
        if (!g_app.is_shown(t)) continue;
        for (const Part& pt : t.parts) if (pt.missing.empty()) n += pt.size;
    }
    for (const Loose& l : g_app.loose) n += l.size;
    return n;
}

// The "More" menu. Returns true to leave the app.
bool options_menu(Pages& p)
{
    std::vector<std::string> items = {"Proof everything", "Quick look at everything", "Ask Sony about every update", "Save a report", "Look the console over again", "Leave Loupe"};
    int c = menu_dialog("MORE", items, [&] { draw_current(p); });
    switch (c) {
    case 0: {
        double est = (double)total_proof_bytes() / 190.0e6;
        std::string body = strf("Loupe will read %s in all, which takes about %s on a drive this fast. You can keep using Loupe while it works, and stop at any time. Games it already proved stay proved.", human_size(total_proof_bytes()).c_str(), duration_text(est).c_str());
        if (confirm_dialog("Proof everything?", body, "start", "not now", [&] { draw_current(p); })) {
            queue_all(D_PROOF);
            g_app.develop = true;
            ui_set_room(1);
        }
        break;
    }
    case 1: queue_all(D_LOOK); g_app.toast_say("Looking at everything"); break;
    case 2: queue_editions(nullptr); g_app.toast_say("Asking Sony"); break;
    case 3: {
        std::string w = save_report();
        g_app.toast_say(w.empty() ? "Could not write the report" : "Report saved: " + w);
        break;
    }
    case 4:
        if (g_jv.busy) g_app.toast_say("Wait for the current work to finish");
        else { g_app.reload(); g_app.toast_say(strf("%d games found", (int)g_app.lib.titles.size())); }
        break;
    case 5: return true;
    default: break;
    }
    return false;
}

} // namespace

int main()
{
    setvbuf(stdout, NULL, _IONBF, 0);
    std::string err;
#ifdef __PS4__
    const std::string assets = "/app0/assets";
#else
    const std::string assets = getenv("LOUPE_ASSETS") ? getenv("LOUPE_ASSETS") : "assets";
#endif
    // Everything that lives in the package is read first: /app0 disappears from view once platform_init() escapes the sandbox.
    std::string uerr;
    bool fonts_ok = ui_load_fonts(path_join(assets, "fonts"), uerr);
    bool ok = platform_init(err);
    log_init(path_join(platform_data_dir(), "log.txt"));
    if (!fonts_ok) logf("Font load before jailbreak failed: %s", uerr.c_str());
    if (!ui_init(path_join(assets, "fonts"), uerr)) {
        logf("UI init failed: %s", uerr.c_str());
        platform_notify("Loupe: " + uerr);
        return 1;
    }
    ui_set_confirm_cross(platform_cross_confirms());
    ui_prepare_room();
    if (!ok) {
        logf("Platform init failed: %s", err.c_str());
        for (;;) {
            uint32_t b = ui_buttons();
            if (b & BTN_ACCEPT) break;
            ui_begin_frame();
            draw_chrome(TAB_TABLE);
            ui_text_center(SCREEN_W / 2, 400, "Loupe cannot start", 70, C_CHALK, F_EDGE_B, 5);
            ui_paragraph(420, 520, 1080, err, 28, C_CHALK, F_BODY, 38, 6);
            ui_end_frame();
        }
        return 1;
    }
    logf("Loupe %s started (firmware %s)", APP_VERSION, fw_text(platform_firmware()).c_str());
    local_mkdirs(platform_data_dir());
    time_set_utc_offset(platform_utc_offset());
    settings_load();
    history_load();
    g_app.reload();
    editions_load(g_app.lib);
    for (const Title& t : g_app.lib.titles) g_app.last_asked = std::max(g_app.last_asked, t.ed.when);
    jobs_start();
    queue_start();

    Pages pages;
    if (const char* t = getenv("LOUPE_TAB")) pages.tab = atoi(t);
    if (getenv("LOUPE_DEVELOP")) { g_app.develop = true; ui_set_room(1); }

    bool dirty = true;
    double last_paint = -10;
    bool was_busy = false;
    for (;;) {
        uint32_t b = ui_buttons();
        int merged = app_pump();
        if (merged) dirty = true;

        // work has run out: leave the darkroom and say how it went
        if (was_busy && !g_jv.busy && jobs_idle()) {
            if (g_app.develop) {
                g_app.develop = false;
                ui_set_room(0);
                int f = attention_count(), u = unsure_count();
                g_app.toast_say(f ? strf("Done: %d title%s with problems", f, f == 1 ? "" : "s") : u ? strf("Done: nothing flawed, %d unsure", u) : "Done: nothing wrong found");
            }
            dirty = true;
        }
        was_busy = g_jv.busy;

        bool used = false;
        if (g_app.develop) {
            if (b) used = develop_input(b);
        } else {
            switch (pages.tab) {
            case TAB_TABLE: used = table_input(pages.table, b); break;
            case TAB_EDITIONS: used = editions_input(pages.editions, b); break;
            case TAB_LOOSE: used = loose_input(pages.loose, b); break;
            default: used = notes_input(pages.notes, b); break;
            }
            if (!used) {
                if (b & BTN_R1) pages.tab = (pages.tab + 1) % TAB_COUNT;
                if (b & BTN_L1) pages.tab = (pages.tab + TAB_COUNT - 1) % TAB_COUNT;
                if (b & BTN_OPTIONS) {
                    if (options_menu(pages)) break;
                    dirty = true;
                }
            }
        }
        if (b) dirty = true;
        double t = ui_time();
        if (g_jv.busy && t - last_paint > 0.10) dirty = true;      // the working frame pulses and the timer counts
        if (!g_app.toast.empty() && t < g_app.toast_until + 0.1) dirty = true;
        if (t - last_paint > 1.0) dirty = true;
        if (dirty) {
            ui_begin_frame();
            draw_current(pages);
            ui_end_frame();
            last_paint = t;
            dirty = false;
        } else {
            ui_idle();
        }
    }
    jobs_cancel();
    history_save();
    editions_save(g_app.lib);
    ui_shutdown();
    platform_shutdown();
    return 0;
}
