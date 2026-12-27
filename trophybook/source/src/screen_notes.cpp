// The notes page: what the console said (left), and the settings (right).
#include "app.h"
#include "music.h"
#include "platform.h"
#include "timeutil.h"

#include <algorithm>

static const int ITEMS = 7;

static int count_with_pack(const UserBook& b)
{
    int n = 0;
    for (auto& s : b.sets)
        if (!s.trp.empty()) n++;
    return n;
}

static void draw_left(bool poster)
{
    (void)poster;
    UserBook& b = g_app.book();
    const int X = 108, Y = 100, W = 830, H = 590;
    draw_slip(X, Y, W, H, -0.5f, C_PAPER, 170);
    draw_tape(X + W / 2.0f, (float)Y + 4, 170, 34, 1.2f);
    ui_text(X + 46, Y + 40, "WHAT THE CONSOLE SAID", 30, C_INK, F_TITLE, 0, 5);
    draw_rule(X + 46, X + W - 46, Y + 92, alpha_of(C_INK, 120));
    int y = Y + 116;
    auto para = [&](const std::string& s, int size, uint32_t col, int face, int max_lines = 0) {
        y += ui_paragraph(X + 46, y, W - 92, s, size, col, face, size + 6, max_lines) + 14;
    };
    std::string about = b.rarity_found == 0
        ? "No rarity numbers found. They only exist on the console if it has been online and has looked at a game's trophy page; "
          "the book then shows the grade (platinum, gold, ...) and its points instead. If you expected numbers here, send the "
          "log (log.txt, see About) with a bug report."
        : strf("Rarity found for %d trophies. Sony's tiers: under 5%% ultra rare, under 15%% very rare, under 30%% rare, under 50%% uncommon.", b.rarity_found);
    std::string zone = strf("Time zone: UTC%+d:%02d.  Now: %s.", platform_utc_offset() / 3600, abs(platform_utc_offset() / 60) % 60, fmt_stamp_long(g_app.now).c_str());
    para(strf("Profile: %s (user %08x)", b.name.c_str(), (unsigned)b.user_id), 22, C_INK, F_TYPE, 1);
    para(b.local_report.empty() ? "trophy_local.db: -" : b.local_report, 20, C_INK, F_TYPE, 5);
    para(strf("Trophy packs found: %d of %d games (the pictures come from them).", count_with_pack(b), (int)b.sets.size()), 20, C_INK, F_TYPE, 2);
    // trophy_net.db can be long: it gets whatever the two notes under it leave free
    int below = (int)ui_wrap(about, W - 92, 20, F_BODY_IT).size() * 26 + (int)ui_wrap(zone, W - 92, 20, F_TYPE).size() * 26 + 2 * 14;
    int room = (Y + H - 24 - below - 14 - y) / 26;
    para(b.net_report.empty() ? "trophy_net.db: not read" : b.net_report, 20, C_INK, F_TYPE, std::max(1, room));
    para(about, 20, C_INK_SOFT, F_BODY_IT);
    para(zone, 20, C_INK, F_TYPE);
}

static std::string value_of(int i)
{
    switch (i) {
    case 0: return g_app.have_book() ? g_app.book().name : "-";
    case 1: return g_app.music ? "on" : "off";
    case 2: return g_app.show_secret ? "shown" : "hidden";
    default: return "";
    }
}

static const char* label_of(int i)
{
    static const char* n[ITEMS] = {"Whose book", "Music", "Secret trophies", "Save this page as a picture", "Send my pictures to a phone", "Forget my want list and notes", "About Trophy Book"};
    return n[i];
}

static std::string sub_of(int i)
{
    switch (i) {
    case 0: return g_app.users.size() > 1 ? strf("%d profiles have trophies on this console. Press the confirm button to switch.", (int)g_app.users.size()) : "The only profile with trophies on this console.";
    case 1: return "A quiet tune of my own, nothing from a game.";
    case 2: return "Whether the names of unearned secret trophies are printed.";
    case 3: return "A JPEG of the page you were on, kept on the console and on a USB stick.";
    case 4: return "A web page that lives only while its code is on screen.";
    case 5: return "Clears the flags and the notes you wrote. Trophies are never touched.";
    default: return "Version, where things are kept.";
    }
}

static void draw_right(NotesState& n, bool poster)
{
    const int X = 1002, W = 798;
    page_caps(X, 82, "THE SETTINGS", 30, C_IVORY, 9);
    ui_fill(X, 130, W, 1, alpha_of(C_GOLD_DK, 150));
    for (int i = 0; i < ITEMS; i++) {
        int y = 148 + i * 108;
        bool on = i == n.sel && !poster;
        if (on) {
            ui_fill(X - 6, y, W + 12, 100, alpha_of(C_GOLD, 26));
            ui_fill(X - 6, y, 4, 100, C_GOLD);
        }
        ui_text(X + 14, y + 10, label_of(i), 30, C_IVORY, F_BODY_B);
        std::string v = value_of(i);
        if (!v.empty()) ui_text_right(X + W - 8, y + 10, ui_fit(v, 30, F_BODY_B, 330), 30, C_GOLD_HI, F_BODY_B);
        ui_paragraph(X + 14, y + 52, W - 40, sub_of(i), 21, C_IVORY_DIM, F_BODY_IT, 26, 2);
    }
}

void draw_notes(NotesState& n, bool poster)
{
    if (!g_app.have_book()) return;
    draw_left(poster);
    draw_right(n, poster);
    draw_tabs(TAB_NOTES);
    if (!poster) draw_hints({{BTN_ACCEPT, "choose"}, {BTN_UP | BTN_DOWN, "move"}, {BTN_L1, "sections"}, {BTN_OPTIONS, "menu"}});
}

bool notes_input(NotesState& n, uint32_t b)
{
    if (b & BTN_DOWN) { n.sel = (n.sel + 1) % ITEMS; return true; }
    if (b & BTN_UP) { n.sel = (n.sel + ITEMS - 1) % ITEMS; return true; }
    if (!(b & BTN_ACCEPT)) return false;
    auto behind = [&] { frame_begin(false); draw_notes(n, false); };
    switch (n.sel) {
    case 0:
        if (g_app.users.size() > 1) {
            g_app.load_user((g_app.user + 1) % (int)g_app.users.size());
            setting_set("user", strf("%08x", (unsigned)g_app.book().user_id));
            toast("Now showing " + g_app.book().name + "'s book.");
        } else toast("There is only one profile with trophies here.");
        break;
    case 1:
        g_app.music = !g_app.music;
        music_set_enabled(g_app.music);
        setting_set("music", g_app.music ? "1" : "0");
        break;
    case 2:
        g_app.show_secret = !g_app.show_secret;
        setting_set("secret", g_app.show_secret ? "1" : "0");
        break;
    case 3: n.action = NA_SAVE; break;
    case 4: n.action = NA_PHONE; break;
    case 5:
        if (confirm_dialog("Forget your flags and notes?", "Every trophy on your want list is taken off it and every note you wrote is thrown away. Your trophies are not touched.", "forget", "keep", behind)) {
            for (auto& k : hunt_all()) hunt_set(k.first, k.second, HuntMark());
            toast("The want list and notes are empty.");
        }
        break;
    default:
        message_dialog("About Trophy Book",
                       strf("Version %s. A reader for the trophy list your console already keeps. It never changes any console file. "
                            "Your flags and notes are in %s/hunt.tsv, pictures in %s/share, the log in %s/log.txt. "
                            "Not made by or connected with Sony.",
                            APP_VERSION, platform_data_dir().c_str(), platform_data_dir().c_str(), platform_data_dir().c_str()),
                       behind);
        break;
    }
    return true;
}
