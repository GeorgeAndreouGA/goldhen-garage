// Trophy Book - the app: shared state and the screens
#pragma once

#include "album.h"
#include "common.h"
#include "trophy.h"

enum Tab { TAB_CONTENTS = 0, TAB_WANTS, TAB_NOTES, TAB_COUNT };

struct App {
    std::vector<UserBook> users;
    int user = 0;
    int64_t now = 0;
    int64_t last_visit = 0;           // when the book was last opened (earlier trophies are not "new")
    bool music = true;
    bool show_secret = false;         // show the names of secret trophies that are not earned yet
    std::string load_error;

    UserBook& book() { return users[user]; }
    bool have_book() const { return !users.empty() && user >= 0 && user < (int)users.size(); }
    void load_user(int idx);
    bool is_fresh(const Trophy& t) const { return t.earned && t.when > last_visit && last_visit > 0; }
    int fresh_count() const;
};
extern App g_app;

// ---- the page everything is drawn on
void frame_begin(bool cover);          // backdrop for the cover or the open book
void draw_tabs(int tab);               // index tabs on the right edge of the book
// Game title in gold foil, shrunk or wrapped to fit w. Returns the height used.
int foil_title(int x, int y, int w, const std::string& s, int max_size = 56);
std::string count_text(int n);         // 1234 -> "1,234"
// A little row used on several pages: stamp-sized picture of a trophy with its name and a line of detail.
void draw_mini_stamp(const TrophySet& s, const Trophy& t, int x, int y, int size, bool fresh);

// ---- toast (a slip on the desk that fades)
void toast(const std::string& msg);
void draw_toast();
bool toast_active();

// ---- modal dialogs (blocking; they redraw `behind` each frame)
bool confirm_dialog(const std::string& title, const std::string& body, const std::string& yes, const std::string& no, const std::function<void()>& behind);
void message_dialog(const std::string& title, const std::string& body, const std::function<void()>& behind);
// A short menu on a slip. Returns the chosen index or -1 when cancelled.
int menu_dialog(const std::string& title, const std::vector<std::string>& items, const std::function<void()>& behind);
// A big QR code on a slip with a caption. Blocks until a button is pressed.
void qr_dialog(const std::string& title, const std::string& caption, const std::string& url, const std::function<void()>& behind);

// ---- screens: each draws one frame (poster = for a saved picture: no cursor, no hints)
struct ContentsState { int sel = 0; int sort = 0; };
void draw_contents(ContentsState& s, bool poster = false);
// Returns true when the press was used. Sets *open_set to a set index (into book().sets) when a game should open.
bool contents_input(ContentsState& s, uint32_t b, int* open_set);
const std::vector<int>& contents_order(int sort);
const char* sort_name(int sort);

struct GameState {
    int set = 0;                       // index into book().sets
    int filter = 0;                    // 0 all, 1 still to get, 2 wanted, 3 earned
    int sel = 0;                       // position in the filtered view
    std::vector<int> view;             // trophy indexes (into set.t) that pass the filter, in game order
    std::vector<std::pair<int, int>> pages;   // [first, last+1) positions in view for each page
    bool peek = false;                 // reveal the selected secret trophy
    int peek_id = -1;
};
void game_open(GameState& g, int set, int filter = 0, int trophy_id = -1);
void draw_game(GameState& g, bool poster = false);
// Returns true when the press was used. *back is set when the player left the game.
bool game_input(GameState& g, uint32_t b, bool* back);
const Trophy* game_selected(GameState& g);
void game_note_edit(GameState& g);
void game_guide_qr(GameState& g);

struct WantsState { int col = 0; int sel[2] = {0, 0}; };
void draw_wants(WantsState& w, bool poster = false);
// Returns true when the press was used. Sets *open_set (and *open_trophy / *open_filter) when a game should open.
bool wants_input(WantsState& w, uint32_t b, int* open_set, int* open_trophy, int* open_filter);
struct WantRow { int set = 0, ti = 0; };           // set index into book().sets, trophy index into set.t
std::vector<WantRow> want_rows();                   // unearned trophies on the want list, closest games first
std::vector<int> nearly_there();                    // sets worth finishing, fewest trophies left first
// A small print of a game's cover, held by photo corners (contents, want list).
void draw_cover_thumb(const TrophySet& s, int x, int y, int size);

enum { NA_NONE = -1, NA_SAVE = 0, NA_PHONE = 1 };
struct NotesState { int sel = 0; int action = NA_NONE; };   // action: set by notes_input when main has to do something (save a picture, send to a phone)
void draw_notes(NotesState& n, bool poster = false);
bool notes_input(NotesState& n, uint32_t b);

// ---- pictures to share
// Draws one frame of the current page for a poster; the caller (main) supplies the drawing function.
std::string share_save(const std::string& name, const std::function<void()>& draw_poster, bool& ok);
// Starts the little web server and shows its QR code until a button is pressed.
void share_to_phone(const std::function<void()>& behind);
std::vector<std::string> share_files();
