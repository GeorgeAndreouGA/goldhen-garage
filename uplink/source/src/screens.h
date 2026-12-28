// Uplink - the pieces the screens share (defined in app.cpp unless noted).
#pragma once

#include "common.h"
#include "ui.h"
#include "art.h"
#include "cloud.h"
#include <functional>

static const int MX = 124;                       // left margin
static const int RX = SCREEN_W - MX;             // right edge of the content
static const int CONTENT_W = RX - MX;
static const int RULE_Y = 240;                   // the double rule under the title
static const int BODY_Y = 280;                   // first line of content
static const int FOOT_Y = 958;                   // the thin rule above the button hints

struct Item {
    std::string text, sub, right;
    uint32_t right_color = 0;        // 0 = ordinary ink
    bool right_mono = false;         // sizes read better in the typewriter face
    bool mono_text = false;          // file names are set in the typewriter face
    int icon = IC_NONE;
    std::string monogram;            // letters in a ring instead of an icon
    uint32_t monogram_color = C_INK;
    bool checkable = false, checked = false;
};

// Letterhead, title, rules and button hints ("x:select|o:back"; x o s t draw the controller symbols).
void draw_chrome(const std::string& title, const std::string& hints, bool home = false, const std::string& footnote = "");
void draw_list(const std::vector<Item>& items, int sel, int& scroll, int x, int y, int w, int h, int rowh = 92);
// Generic menu. Returns the chosen index, -1 for back, -2 when `extra` handled a button.
int menu(const std::string& title, const std::string& heading, const std::vector<Item>& items, int start = 0,
         const std::string& hints = "", std::function<bool(uint32_t, int)> extra = nullptr, int* scroll_io = nullptr);
// A notice card; the first line of `text` is the headline. With yesno, true for X and false for O. With `triangle`, the
// yes button is triangle instead, for things that cannot be undone: a second press of X cannot do them.
bool message(const std::string& title, const std::string& text, bool yesno = false, uint32_t color = C_INK, const char* triangle = nullptr);
// Runs fn on a worker thread while the screen shows `text`. O cancels. False when the user cancelled.
bool run_task(const std::string& title, const std::string& text, std::function<void(UploadControl&)> fn);
std::string clip_left(const std::string& s, int size, int face, int max_w);

// The send screens, for one account that is already chosen.
void send_to(Provider* p);
// Asks where to save what was picked in the cloud, and gets it. False when the user backed out.
bool receive_picked(Provider* p, const std::vector<CloudEntry>& picked);
void accounts_screen();

void files_screen();   // files.cpp
