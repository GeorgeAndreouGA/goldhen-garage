// Trophy Book - main loop: the cover, three sections (contents / want list / notes) and one game open at a time.
#include "app.h"
#include "music.h"
#include "platform.h"
#include "timeutil.h"

#include <stdio.h>
#include <stdlib.h>

enum Screen { S_COVER = 0, S_TAB, S_GAME };

struct Ui {
    int scr = S_COVER;
    int tab = TAB_CONTENTS;
    int from_tab = TAB_CONTENTS;     // where the open game goes back to
    ContentsState contents;
    WantsState wants;
    NotesState notes;
    GameState game;
};

static void draw_cover_extras()
{
    if (g_app.have_book()) {
        const int w = 400, h = 104, x = (SCREEN_W - w) / 2, y = 858;
        draw_slip(x, y, w, h, 0.7f, C_PAPER, 150);
        ui_text_center(x + w / 2, y + 12, "THIS BOOK BELONGS TO", 17, C_INK_SOFT, F_TITLE, 3);
        std::string nm = ui_fit(safe_title(g_app.book().name, F_HAND), 46, F_HAND, w - 40);
        ui_text_center(x + w / 2, y + 36, nm, 46, 0xFF2A3A63u, F_HAND);
    }
    draw_hints({{BTN_ACCEPT, "open the book"}, {BTN_OPTIONS, "menu"}});
}

// One frame of whatever is on screen. poster = for a saved picture (no cursor, no button hints, no toast).
static void draw_current(Ui& u, bool poster)
{
    if (u.scr == S_COVER) {
        frame_begin(true);
        draw_cover_extras();
        if (!poster) draw_toast();
        return;
    }
    frame_begin(false);
    if (u.scr == S_GAME) draw_game(u.game, poster);
    else if (u.tab == TAB_WANTS) draw_wants(u.wants, poster);
    else if (u.tab == TAB_NOTES) draw_notes(u.notes, poster);
    else draw_contents(u.contents, poster);
    if (!poster) draw_toast();
}

static std::string page_name(Ui& u)
{
    if (u.scr == S_GAME) {
        return trim(utf8_cut(sanitize_name(safe_title(g_app.book().sets[u.game.set].name, F_BODY)), 40));
    }
    if (u.scr == S_COVER) return "cover";
    return u.tab == TAB_WANTS ? "want-list" : u.tab == TAB_NOTES ? "notes" : "contents";
}

static void save_picture(Ui& u)
{
    bool ok = false;
    std::string msg = share_save(page_name(u), [&] {
        draw_current(u, true);
        // a credit line on the felt, so the picture says whose it is
        std::string who = g_app.have_book() ? safe_title(g_app.book().name, F_BODY) : "";
        ui_text_center(SCREEN_W / 2, 1026, "Trophy Book  \xC2\xB7  " + who + "  \xC2\xB7  " + fmt_stamp_date(g_app.now), 22, alpha_of(C_IVORY, 190), F_BODY_IT);
    }, ok);
    toast(msg);
}

static void send_pictures(Ui& u) { share_to_phone([&] { draw_current(u, false); }); }

// OPTIONS: returns true when the player chose to close the book.
static bool options_menu(Ui& u)
{
    std::vector<std::string> items = {"Save this page as a picture", "Send my pictures to a phone"};
    bool in_game = u.scr == S_GAME && game_selected(u.game);
    if (in_game) items.push_back("Open a guide on my phone");
    items.push_back("Close the book");
    int c = menu_dialog("The menu", items, [&] { draw_current(u, false); });
    if (c < 0) return false;
    if (c == 0) save_picture(u);
    else if (c == 1) send_pictures(u);
    else if (in_game && c == 2) game_guide_qr(u.game);
    else return confirm_dialog("Close the book?", "Your flags and notes are already kept. The trophies themselves are never touched.", "close", "stay", [&] { draw_current(u, false); });
    return false;
}

static void bench(Ui& u)
{
    struct Page { const char* name; int scr, tab; };
    static const Page pages[] = {{"cover", S_COVER, 0}, {"contents", S_TAB, TAB_CONTENTS}, {"want list", S_TAB, TAB_WANTS}, {"notes", S_TAB, TAB_NOTES}, {"game", S_GAME, 0}};
    for (auto& p : pages) {
        u.scr = p.scr;
        u.tab = p.tab;
        if (p.scr == S_GAME) game_open(u.game, 0, 0, -1);
        for (int pass = 0; pass < 2; pass++) {
            double t0 = ui_time();
            for (int i = 0; i < 10; i++) { draw_current(u, false); }
            logf("bench: %-9s %.1f ms a frame (%s)", p.name, (ui_time() - t0) * 100.0, pass ? "warm" : "caches cold");
        }
    }
}

int main()
{
    setvbuf(stdout, NULL, _IONBF, 0);
    std::string err;
#ifdef __PS4__
    const std::string assets = "/app0/assets";
#else
    const std::string assets = getenv("TROPHYBOOK_ASSETS") ? getenv("TROPHYBOOK_ASSETS") : "assets";
#endif
    // The fonts live in the package: read them first, because /app0 is gone once platform_init() leaves the sandbox.
    std::string uerr;
    bool fonts_ok = ui_load_fonts(path_join(assets, "fonts"), uerr);
    bool ok = platform_init(err);
    time_set_utc_offset(platform_utc_offset());     // before the first log line: the console's clock runs on UTC
    log_init(path_join(platform_data_dir(), "log.txt"));
    if (!fonts_ok) logf("Font load before the sandbox escape failed: %s", uerr.c_str());
    if (!ui_init(path_join(assets, "fonts"), uerr)) {
        logf("UI init failed: %s", uerr.c_str());
        platform_notify("Trophy Book: " + uerr);
        platform_shutdown();
        return 1;
    }
    ui_set_confirm_cross(platform_cross_confirms());
    Ui u;
    if (!ok) {
        logf("Platform init failed: %s", err.c_str());
        message_dialog("Cannot start", err, [&] { draw_current(u, false); });
        ui_shutdown();
        platform_shutdown();
        return 1;
    }
    int off = time_utc_offset();
    logf("Trophy Book %s started. Time zone UTC%c%d:%02d", APP_VERSION, off < 0 ? '-' : '+', abs(off) / 3600, abs(off) / 60 % 60);
    local_mkdirs(platform_data_dir());
    settings_open(path_join(platform_data_dir(), "settings.ini"));
    hunt_load(path_join(platform_data_dir(), "hunt.tsv"));
    g_app.now = platform_now();
    g_app.music = setting_get("music", "1") != "0";
    g_app.show_secret = setting_get("secret", "0") == "1";
    g_app.last_visit = (int64_t)strtoll(setting_get("last_visit", "0").c_str(), nullptr, 10);
    setting_set("last_visit", std::to_string((long long)g_app.now));   // the next visit counts from now

    g_app.users = trophy_list_users();
    if (g_app.users.empty()) {
        message_dialog("No trophies found",
                       "This console has no trophy list that Trophy Book can read (looked for /user/home/<user>/trophy/db/trophy_local.db). "
                       "Play a game that has trophies, then open the book again.",
                       [&] { draw_current(u, false); });
        ui_shutdown();
        platform_shutdown();
        return 0;
    }
    int pick = 0;
    std::string want_user = setting_get("user", "");
    for (size_t i = 0; i < g_app.users.size(); i++)
        if (!want_user.empty() && strf("%08x", (unsigned)g_app.users[i].user_id) == want_user) pick = (int)i;
    g_app.load_user(pick);
    music_set_enabled(g_app.music);
    music_start();

#ifndef __PS4__
    if (getenv("TROPHYBOOK_BENCH")) { bench(u); return 0; }
#endif

    bool dirty = true, quit = false;
    double last_paint = -10;
    while (!quit) {
        uint32_t b = ui_buttons();
        g_app.now = platform_now();
        if (b) {
            if (u.scr == S_COVER) {
                if (b & BTN_ACCEPT) { u.scr = S_TAB; u.tab = TAB_CONTENTS; }
                else if (b & BTN_OPTIONS) quit = options_menu(u);
            } else {
                bool used = false;
                if (u.scr == S_GAME) {
                    bool back = false;
                    used = game_input(u.game, b, &back);
                    if (back) { u.scr = S_TAB; u.tab = u.from_tab; }
                } else {
                    int os = -1, ot = -1, of = 0;
                    if (u.tab == TAB_CONTENTS) {
                        used = contents_input(u.contents, b, &os);
                        if (os >= 0) { game_open(u.game, os, 0, -1); u.from_tab = TAB_CONTENTS; u.scr = S_GAME; }
                    } else if (u.tab == TAB_WANTS) {
                        used = wants_input(u.wants, b, &os, &ot, &of);
                        if (os >= 0) { game_open(u.game, os, of, ot); u.from_tab = TAB_WANTS; u.scr = S_GAME; }
                    } else {
                        int who = g_app.user;
                        used = notes_input(u.notes, b);
                        if (g_app.user != who) { u.contents.sel = 0; u.wants = WantsState(); }   // another book: the cursors start over
                        int a = u.notes.action;
                        u.notes.action = NA_NONE;
                        if (a == NA_SAVE) save_picture(u);
                        else if (a == NA_PHONE) send_pictures(u);
                    }
                    if (!used) {
                        if (b & BTN_R1) { u.tab = (u.tab + 1) % TAB_COUNT; used = true; }
                        else if (b & BTN_L1) { u.tab = (u.tab + TAB_COUNT - 1) % TAB_COUNT; used = true; }
                        else if (b & BTN_BACK) { u.scr = S_COVER; used = true; }
                    }
                }
                if (!used && (b & BTN_OPTIONS)) quit = options_menu(u);
            }
            dirty = true;
        }
        double t = ui_time();
        if (toast_active() || t - last_paint > 1.0) dirty = true;
        if (dirty && ui_input_pending()) continue;   // answer every press first, then paint once
        if (dirty) {
            draw_current(u, false);
            ui_end_frame();
            last_paint = t;
            dirty = false;
        } else {
            ui_idle();
        }
    }
    logf("book closed");
    ui_shutdown();
    platform_shutdown();
    return 0;
}
