// Loupe - the app: shared state and the screens
#pragma once

#include "common.h"
#include "jobs.h"
#include "library.h"
#include "ui.h"

enum Tab { TAB_TABLE = 0, TAB_LOOSE, TAB_NOTES, TAB_COUNT };

struct Hint { uint32_t btn; const char* text; };

struct Settings {
    bool homebrew = false;          // list homebrew and other titles that are not store games
    bool look_at_start = true;      // quick look at anything Loupe has no record of
};

struct App {
    Library lib;
    std::vector<Loose> loose;
    Settings set;
    bool hist_dirty = false;
    double hist_saved_at = 0;
    std::string toast;
    double toast_until = 0;
    bool develop = false;           // the darkroom screen is up
    bool quit = false;
    bool started_scan_done = false;
    std::string report_path;        // where the last report went

    bool is_shown(const Title& t) const { return set.homebrew || t.retail; }
    void reload();                                   // read the console again (only when no job is running)
    void toast_say(const std::string& s);
};
extern App g_app;
extern JobsView g_jv;                                       // the worker's state, refreshed once a frame by app_pump()

// ---- app.cpp: settings, queueing, results, report, chrome
void settings_load();
void settings_save();
int app_pump();                                            // returns how many results came in; collect finished jobs into the library; saves history when work is done
int queue_title(const Title& t, Depth depth, bool front);   // returns how many files the title has to check (0: nothing)
int queue_all(Depth depth);                                // ... and how many files and packages everything comes to
void queue_loose(const Loose& l, Depth depth, bool front);
void queue_start();
std::string save_report();                                 // returns where it went ("" on failure)
int attention_count();                                     // titles that are FLAWED
int unsure_count();
int unchecked_count();
void open_darkroom();                                      // only after something has been queued
bool app_finish_darkroom();                                // leaves it once the work has run out and says how it went (true if it did)

void draw_chrome(int tab);                                 // the frame around every page: title, page names, counts, and the worker's progress
void draw_chrome_static(int tab);                          // ... without the progress (that part changes while it works)
void draw_chrome_busy();
void draw_hints(const std::vector<Hint>& hints);
void draw_toast();
// Where a verdict shows: colour for its ink
uint32_t verdict_ink(Verdict v);
const char* title_word(const Title& t);
std::string when_text(int64_t when);                       // "12 Dec 2026"
std::string duration_text(double seconds);                 // "3 min", "1 h 12 min"
// Rubber stamp: a word in a box, turned
void draw_stamp(float cx, float cy, float w, float h, float angle_deg, const std::string& word, uint32_t ink, int size, uint32_t seed);
const Pic* title_pic(const Title& t, int size);
// Capitals (names printed on film edges): Latin, Greek and Cyrillic
std::string upper(const std::string& s);
// A title's name as the given face can print it (kana and the like are dropped); the id when nothing is left.
std::string shown_name(const Title& t, int face);
std::string shown_name(const Loose& l, int face);
// Film: a dark strip with edge printing, where the frames go
void draw_film_band(int x, int y, int w, int h, uint32_t seed, bool edge_print = true);
// The marks that say what was found, drawn on a square picture: red cross, yellow ?, chalk ring (looked) or ring and tick (proved).
void draw_verdict_marks(Verdict v, bool full, bool gone, int x, int y, int size, uint32_t seed);
// A square frame cut out of a title's picture at its stage of development, with the marks that say what was found.
void draw_frame(const Title& t, int x, int y, int size, bool selected, uint32_t seed, bool live = true);

// ---- dialogs (app.cpp). They run their own little loop and return when answered.
bool confirm_dialog(const std::string& title, const std::string& body, const std::string& yes, const std::string& no, const std::function<void()>& backdrop);
int menu_dialog(const std::string& title, const std::vector<std::string>& items, const std::function<void()>& backdrop);

// ---- screens (each draws one frame; the main loop owns input)
struct TableState {
    int sel = 0;         // index into the shown list
    std::string sel_id;  // ... and whose it is: results arriving reorder and empty the filtered lists, the cursor stays on its game
    std::vector<std::string> sheet;   // while the loupe page is open: the games as they were listed when it was opened
    int top = 0;         // first visible strip row
    int filter = 0;      // 0 all, 1 attention, 2 not checked
    bool detail = false;
    int part = 0;        // selected part in the loupe page
    float flip = 0;      // 0..1 animation when the loupe page opens
};
std::vector<int> table_list(int filter);   // indices into lib.titles
void draw_table(TableState& s);
bool table_input(TableState& s, uint32_t b);

struct LooseState { int sel = 0, top = 0; };
void draw_loose(LooseState& s);
bool loose_input(LooseState& s, uint32_t b);

struct NotesState { int sel = 0; bool confirm_forget = false; };
void draw_notes(NotesState& s);
bool notes_input(NotesState& s, uint32_t b);

void draw_develop();
bool develop_input(uint32_t b);
