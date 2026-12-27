// Tally - NOTES: settings, the tracker switch, and a plain account of what the console told us.
#include "app.h"
#include "music.h"
#include "platform.h"
#include "timeutil.h"

#include <algorithm>

namespace {

enum { N_TRACKER, N_HOURS, N_WEEK, N_HOMEBREW, N_MUSIC, N_PICS, N_EXPORT, N_FORGET, N_COUNT };

struct Row { std::string head, desc, state; int kind; };   // kind 0: text state, 1: checkbox (state "on"/"off"), 2: action

std::vector<Row> rows()
{
    App& A = g_app;
    std::vector<Row> r(N_COUNT);
    r[N_TRACKER] = {"Hour counter", A.tracker.outdated ? "An older counter is installed. Press to update it."
                                   : A.tracker.installed() ? "A small GoldHEN plugin times every game you start. Press to remove it."
                                   : A.tracker.prx_present || A.tracker.ini_enabled ? "Half installed (plugin file or plugins.ini line is missing). Press to repair."
                                                                                     : "The PS4 keeps no hours. This adds a plugin that counts them.",
                    A.tracker.installed() ? "on" : "off", 1};
    r[N_HOURS] = {"Show time as", "Decimal hours or hours and minutes.", A.hm ? "14h 30m" : "14.5 h", 0};
    r[N_WEEK] = {"Week starts on", "For the calendar page.", A.week_sun ? "Sunday" : "Monday", 0};
    r[N_HOMEBREW] = {"Show apps and homebrew", "Video apps and homebrew are left out of lists and totals otherwise.", A.homebrew ? "on" : "off", 1};
    r[N_MUSIC] = {"Background music", music_available() ? "A quiet loop made up for this app." : "The console would not open a sound output.", A.music ? "on" : "off", 1};
    r[N_PICS] = {"Pictures in the month recap", "Screenshots from the console can be printed on the time capsule posters.", A.capsule_pics ? "on" : "off", 1};
    r[N_EXPORT] = {"Export to spreadsheet", "Two CSV files in /data/tally/export, and on a USB stick if one is in.", "", 2};
    r[N_FORGET] = {"Forget my history", "Deletes what Tally counted. The console's own records stay.", "", 2};
    return r;
}

}  // namespace

static const int ROW_H = 88, TOP = 196;

void draw_notes(NotesState& n)
{
    App& A = g_app;
    draw_chrome(TAB_NOTES);
    begin_print();
    std::vector<Row> rs = rows();
    for (int i = 0; i < N_COUNT; i++) {
        int y = TOP + i * ROW_H;
        bool sel = i == n.sel;
        if (sel) ui_highlighter(80, (float)y - 4, 960, ROW_H - 8, INK_PINK, 120, 1500 + (uint32_t)i);
        else if (i > 0) ui_dashed(88, (float)y - 8, 1030, (float)y - 8, 1.2f, 3, 6, ink_a(INK_GREY, 150));
        ui_text(104, y + 4, rs[i].head, 36, INK_BLACK, F_HEAD);
        ui_text(104, y + 46, ui_fit(rs[i].desc, 19, F_TYPE, 740), 19, INK_GREY, F_TYPE);
        if (rs[i].kind == 1) {
            int bx = 960, by = y + 10;
            ui_rrect_outline(bx, by, 44, 44, 6, 3, INK_BLACK);
            if (rs[i].state == "on") ui_marker_check((float)bx + 22, (float)by + 24, 54, 7, INK_PINK, 1600 + (uint32_t)i);
            ui_text_right(bx - 20, y + 16, rs[i].state == "on" ? "ON" : "OFF", 24, rs[i].state == "on" ? INK_BLACK : INK_GREY, F_TYPE_BOLD, 2);
        } else if (rs[i].kind == 0) {
            ui_text_right(1004, y + 14, rs[i].state, 30, INK_BLACK, F_TYPE_BOLD);
        } else {
            ui_text_right(1004, y + 8, ">", 40, INK_GREY, F_HEAD);
        }
    }

    // ---- what the console said
    const int cx = 1100, cw = SCREEN_W - 88 - cx;
    std::vector<std::string> ln;
    ConsoleFacts& f = A.facts;
    ln.push_back(f.db_ok ? strf("game list    read, %d games", f.games) : "game list    NOT READ: " + f.db_err);
    if (f.db_ok && !f.source.empty()) ln.push_back("             from " + f.source);
    if (f.db_ok) ln.push_back(strf("app.db       %s%s", human_size(f.db_bytes).c_str(), f.wal ? ", log replayed" : ""));
    ln.push_back(f.console_playtime ? "hours        kept by the console" : "hours        not kept by this console");
    if (f.console_playtime) ln.push_back("             " + f.console_playtime_col);
    const bool silent = A.tracker.installed() && !A.ledger.has_tracked();
    std::string tr = !A.tracker.goldhen_dir ? "GoldHEN folder not found" : A.tracker.outdated ? "installed, an older one" : silent ? "installed, nothing counted yet" : A.tracker.installed() ? "installed" : "not installed";
    ln.push_back("tracker      " + tr);
    if (silent) ln.push_back("             is Plugin Loader on in GoldHEN?");
    if (A.ledger.has_tracked()) ln.push_back(strf("history      %d sessions since %s", (int)A.ledger.sessions().size(), fmt_date_short(day_of(A.ledger.tracked_since())).c_str()));
    else ln.push_back("history      nothing counted yet");
    const CapsuleFacts& cf = capsule_facts();
    if (cf.trophy_unlocked > 0) ln.push_back(strf("trophies     %d unlocked, %d sets, %d tied to a game", cf.trophy_unlocked, cf.trophy_sets, cf.trophy_matched));
    else ln.push_back("trophies     none found" + (cf.trophy_note.empty() ? std::string() : ": " + cf.trophy_note));
    if (cf.photos + cf.clips > 0) ln.push_back(strf("pictures     %d screenshots, %d clips", cf.photos, cf.clips));
    else ln.push_back("pictures     none found" + (cf.capture_note.empty() ? std::string() : ": " + cf.capture_note));
    ln.push_back("data         " + platform_data_dir());
    ln.push_back(std::string("version      ") + APP_VERSION);
    int body_h = (int)ln.size() * 30;
    int ch = 130 + body_h;
    ui_blend(BL_NORMAL);
    ui_card(cx, 196, cw, ch, 0.5f, C_CARD, 1701, 90);
    begin_print();
    ui_text(cx + 34, 214, "what the console said", 38, INK_PINK, F_HAND);
    for (size_t i = 0; i < ln.size(); i++) ui_text(cx + 34, 276 + (int)i * 30, ui_fit(ln[i], 19, F_TYPE, cw - 68), 19, INK_BLACK, F_TYPE);
    ui_tape((float)cx + cw * 0.7f, 198, 160, 38, 3, ink_a(INK_YELLOW, 170), 1702);

    // ---- how it works, in plain words
    int hy = 196 + ch + 34;
    ink_label(cx, hy, "HOW THE HOURS WORK", INK_BLACK, 20);
    ui_marker_underline((float)cx, (float)hy + 34, 200, 4, INK_YELLOW, 1710);
    ui_paragraph(cx, hy + 52, cw,
                 "The PS4 only remembers when each game was last opened, not for how long. So without the counter you get dates and sizes; with it, "
                 "Tally gets the hours too. The counter is a tiny plugin that notes which game is running and writes a line to /data/tally. "
                 "It does not touch the game. Everything stays on this console.",
                 21, INK_BLACK, F_TYPE, 29);

    if (n.toast_t > 0) {
        n.toast_t -= 0.033f;
        ui_text_center(SCREEN_W / 2, 940, n.toast, 30, INK_BLUE, F_HAND);
    }
    draw_hints({{BTN_UP | BTN_DOWN, "choose"}, {BTN_ACCEPT, "change"}, {BTN_L1, "previous page"}, {BTN_R1, "next page"}, {BTN_OPTIONS, "quit"}});
}

// GoldHEN ships with plugin loading off; without it the counter is never started and nothing is counted.
static const char* LOADER_HINT = "In GoldHEN's menu, under Plugin Settings, \"Enable Plugin Loader\" must be on.";

void offer_tracker_update(const std::function<void()>& behind)
{
    App& A = g_app;
    if (!confirm_dialog("Update the hour counter?", "This version of Tally has a better counter than the one installed: play after rest mode now lands on the day it happened. "
                        "Nothing already counted changes.", "update", "not now", behind)) return;
    std::string msg;
    bool ok = tracker_install(A.prx, msg);
    message_dialog(ok ? "Counter updated" : "Could not update it", ok ? "The new counter is in place. Restart the console so GoldHEN picks it up." : msg, behind);
    A.reload();
}

static void toggle_tracker(NotesState& n)
{
    App& A = g_app;
    auto behind = [&] { draw_notes(n); };
    if (A.tracker.outdated) { offer_tracker_update(behind); return; }
    if (A.tracker.installed()) {
        if (!confirm_dialog("Turn the hour counter off?", "This deletes tally_tracker.prx from GoldHEN's plugin folder and takes its line out of plugins.ini. The hours already counted stay.", "turn off", "keep it", behind)) return;
        std::string msg;
        bool ok = tracker_remove(msg);
        message_dialog(ok ? "Counter removed" : "Could not remove it", msg + (ok ? "\nGames stop being timed the next time GoldHEN starts." : ""), behind);
    } else {
        if (A.prx.empty()) {
            message_dialog("Plugin missing", "tally_tracker.prx was not found inside the package, so it cannot be installed. Reinstall Tally from the release.", behind);
            return;
        }
        std::string body = strf("Tally will copy a small plugin (%s) into /data/GoldHEN/plugins and list it in plugins.ini. It only notes which game is running and for how long, and writes that to /data/tally. "
                                "GoldHEN loads plugins when it starts, so restart the console afterwards. You can remove it from this page at any time.", human_size(A.prx.size()).c_str());
        if (!confirm_dialog("Turn the hour counter on?", body, "turn on", "not now", behind)) return;
        std::string msg;
        bool ok = tracker_install(A.prx, msg);
        message_dialog(ok ? "Counter installed" : "Could not install it", ok ? msg + "\nRestart the console now. " + LOADER_HINT + " Games you start after that are timed." : msg, behind);
    }
    A.reload();
}

void notes_input(NotesState& n, uint32_t b)
{
    App& A = g_app;
    if (b & BTN_UP) n.sel = std::max(0, n.sel - 1);
    if (b & BTN_DOWN) n.sel = std::min(N_COUNT - 1, n.sel + 1);
    if (!(b & BTN_ACCEPT)) return;
    auto behind = [&] { draw_notes(n); };
    switch (n.sel) {
    case N_TRACKER: toggle_tracker(n); break;
    case N_HOURS: A.hm = !A.hm; setting_set("hm", A.hm ? "1" : "0"); break;
    case N_WEEK: A.week_sun = !A.week_sun; setting_set("week_sun", A.week_sun ? "1" : "0"); break;
    case N_HOMEBREW: A.homebrew = !A.homebrew; setting_set("homebrew", A.homebrew ? "1" : "0"); A.reload(); break;
    case N_PICS: A.capsule_pics = !A.capsule_pics; setting_set("capsule_pics", A.capsule_pics ? "1" : "0"); break;
    case N_MUSIC: A.music = !A.music; setting_set("music", A.music ? "1" : "0"); music_set_enabled(A.music); break;
    case N_EXPORT: {
        bool ok = false;
        std::string msg = export_csv(ok);
        message_dialog(ok ? "Exported" : "Could not export", msg, behind);
        break;
    }
    case N_FORGET:
        if (confirm_dialog("Forget everything Tally counted?", "This deletes the recorded sessions and launch dates in /data/tally. It cannot be undone. The console's own records and your games are not touched.", "forget it all", "keep it", behind)) {
            A.ledger.clear_all();
            A.reload();
            n.toast = "history cleared";
            n.toast_t = 2.5f;
        }
        break;
    }
}
