// Tally - the app: shared state, helpers and the screens
#pragma once

#include "common.h"
#include "capsule.h"
#include "ledger.h"
#include "library.h"
#include "tracker.h"
#include "ui.h"

struct GameView {
    const Game* g = nullptr;
    int64_t secs = 0;           // hours figure: the console's own when it keeps one, else what the tracker recorded
    const GameStats* gs = nullptr;
    int64_t last_day = 0;       // last local day with any sign of play (console or ledger), 0 = never seen
    bool tracked() const { return secs > 0; }
};

struct App {
    std::vector<Game> games;          // installed games plus ones only the ledger remembers
    ConsoleFacts facts;
    Ledger ledger;
    std::vector<GameView> views;      // what the screens list (homebrew hidden unless switched on)
    int64_t now = 0, today = 0;       // UTC epoch, local day
    bool hm = false;                  // show 14h 30m instead of 14.5
    bool week_sun = false;
    bool homebrew = false;
    bool music = true;
    bool capsule_pics = true;         // screenshots may appear in the month recap
    std::string prx;                  // the tracker plugin bundled in the package
    TrackerStatus tracker;
    bool tracker_seen_data = false;   // the ledger holds sessions

    void reload();                    // read the console, fold in the tracker's journal, rebuild everything
    void build_views();
    bool hours_known() const { return ledger.has_tracked() || facts.console_playtime; }
    const GameView* view_of(const std::string& id) const;
    std::string hours(int64_t secs) const;      // "14.5" or "14h 30m"
    std::string hours_unit(int64_t secs) const; // "h" or "" when the formatted text already carries its units
};
extern App g_app;

// art
const Halftone* art_for(const std::string& id, int size, float tilt = 0, int shape = 1);
// A halftone picture on a card with a drop shadow, optionally taped down.
void draw_art_card(const std::string& id, int x, int y, int art, float tilt, uint32_t seed, bool tape, int pad = 14);

// chrome shared by every screen
enum Tab { TAB_TODAY = 0, TAB_SHELF, TAB_CALENDAR, TAB_WRAPPED, TAB_NOTES, TAB_COUNT };
struct Hint { uint32_t btn; const char* text; };
void draw_chrome(int tab, bool tabs = true);
void draw_hints(const std::vector<Hint>& hints);
// One row of button hints with its left edge at x and the top of its icons at y. Returns where it ended.
int draw_hint_row(int x, int y, const std::vector<Hint>& hints);
void ink_label(int x, int y, const std::string& s, uint32_t ink = INK_BLACK, int size = 22);
// Blank screen state every frame starts from: multiply blending and ink grain on.
void begin_print();

// screens (each draws one frame; the main loop owns input)
struct TodayState { int dummy = 0; };
void draw_today();

struct ShelfState { int sel = 0, top = 0, sort = 0; bool open = false; };   // open: the page of the selected game is showing
void draw_shelf(ShelfState& s);
// Returns true when the press was used (so the main loop does not also treat it as a tab change or "back").
bool shelf_input(ShelfState& s, uint32_t b);

struct CalState { int y = 0, m = 0; int64_t sel = 0; };
void calendar_init(CalState& c);
void draw_calendar(CalState& c);
void calendar_input(CalState& c, uint32_t b);

struct NotesState { int sel = 0; std::string toast; float toast_t = 0; };
void draw_notes(NotesState& n);
void notes_input(NotesState& n, uint32_t b);
// Offers to replace an installed hour counter that is older than the one in this package.
void offer_tracker_update(const std::function<void()>& behind);

struct WrappedState { int year = 0; int page = 0; int mode = 0; MonthKey mk; std::string toast; float toast_t = 0; };   // mode 0: the year, 1: month by month (the time capsule)
void wrapped_init(WrappedState& w);
void draw_wrapped(WrappedState& w);
void wrapped_input(WrappedState& w, uint32_t b);
// Draws page `page` of the year-in-review as a full 1920x1080 poster (no screen furniture).
void wrapped_poster(const Wrapped& w, int page);
int wrapped_page_count(const Wrapped& w);
// Writes every page as a PNG to the data folder (and a USB drive when one is plugged in). Returns a message for the user.
std::string wrapped_export(int year, bool& ok);
std::string export_csv(bool& ok);
// The time capsule: one month as a few posters (capsule_posters.cpp).
void capsule_poster(const MonthStory& m, int page);
int capsule_page_count(const MonthStory& m);
std::string capsule_export(const MonthStory& m, bool& ok);

// modal confirm / message card; returns true when accepted. Blocks, drawing `behind` each frame first.
bool confirm_dialog(const std::string& title, const std::string& body, const std::string& yes, const std::string& no, const std::function<void()>& behind);
void message_dialog(const std::string& title, const std::string& body, const std::function<void()>& behind);

// the main loop uses these to draw the current tab behind a dialog
extern int g_tab;

// ---- small drawing helpers used by every screen
inline uint32_t ink_a(uint32_t ink, int alpha) { return (ink & 0x00FFFFFFu) | ((uint32_t)alpha << 24); }
// Draws text so that the top of its letters sits at `top` (not the top of the font's line box). Returns the y of the bottom of the letters.
int text_from_top(int x, int top, const std::string& s, int size, uint32_t color, int face, int tracking = 0);
// A big headline figure printed in two inks that did not line up. Shrinks to fit max_w. Returns the width used; fills the letters' bottom edge.
int numeral(int x, int top, const std::string& s, int max_w, int size, int& bottom, uint32_t ia = INK_PINK, uint32_t ib = INK_BLUE);
// A game's name with the glyphs the fonts lack removed.
std::string game_title(const Game& g);
// A small halftone picture of a game (no card).
void draw_thumb(const std::string& id, int x, int y, int size, float tilt = 0);
// An upright felt-pen column standing on `base`, h tall and w wide.
void draw_column(int cx, int base, int h, int w, uint32_t ink, uint32_t seed);
// A felt-pen bar whose length says how big a value is.
void draw_marker_bar(int x, int y, int w, double frac, uint32_t ink, uint32_t seed, float thickness = 14);
// A taped note with a hand-written heading and a few lines of typed text.
void draw_note(int x, int y, int w, const std::string& head, const std::string& body, float tilt, uint32_t seed);
std::string size_text(uint64_t bytes);   // "41.2 GB"

