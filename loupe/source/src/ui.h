// Loupe - software-rendered UI engine: 1920x1080 framebuffer, TrueType text, anti-aliased shapes, DualShock input.
// Everything is "printed": colours are inks that multiply into the paper, the way a risograph lays them down.
// ui.cpp has the plumbing (screen, text, shapes, input); riso.cpp has the print effects (halftone, marker, tape).
#pragma once

#include <functional>

#include "common.h"

#define SCREEN_W 1920
#define SCREEN_H 1080

// The room: a dark workshop with a light table in it. Colours are 0xAARRGGBB.
#define C_ROOM      0xFF0B0D0Fu
#define C_TABLE_HI  0xFFDCE7E9u   // the glass in the middle of the light table
#define C_TABLE_LO  0xFF8FA2A9u   // ... towards its edges
#define C_FILM      0xFF0D0A09u   // developed film base
#define C_EDGE      0xFFE8A133u   // the amber printing along a film's edge
#define C_EDGE_DIM  0xFF8E5C1Cu
#define C_RED       0xFFD93A2Fu   // china marker
#define C_YELLOW    0xFFF3CF35u
#define C_CHALK     0xFFF5F2E9u   // white grease pencil
#define C_PAPER     0xFFF2EEE1u   // a lab form lying on the table
#define C_PAPER_DK  0xFFDDD6C3u
#define C_INK       0xFF1D2125u   // type on the form
#define C_FORM_BLUE 0xFF31508Au   // the form's printed rules
#define C_TAPE      0xFFEADC9Eu   // masking tape
#define C_SAFE      0xFFFF4A24u   // darkroom safelight
#define C_GOOD      0xFF3E7F4Fu   // stamp: sound
#define C_LED       0xFFFF3B20u   // the timer's red digits

// The light table's glass, on screen
#define TABLE_X 36
#define TABLE_Y 132
#define TABLE_W 1848
#define TABLE_H 866

// Typefaces
enum Face { F_EDGE = 0, F_EDGE_M = 1, F_EDGE_B = 2, F_BODY = 3, F_BODY_B = 4, F_HAND = 5, F_MONO = 6, F_MONO_B = 7, F_FACES = 8 };

enum Button : uint32_t {
    BTN_UP = 1 << 0, BTN_DOWN = 1 << 1, BTN_LEFT = 1 << 2, BTN_RIGHT = 1 << 3,
    BTN_CROSS = 1 << 4, BTN_CIRCLE = 1 << 5, BTN_SQUARE = 1 << 6, BTN_TRIANGLE = 1 << 7,
    BTN_L1 = 1 << 8, BTN_R1 = 1 << 9, BTN_OPTIONS = 1 << 10,
    BTN_L2 = 1 << 13, BTN_R2 = 1 << 14, BTN_ACCEPT = 1 << 11,    // whichever of cross / circle the console uses to confirm
    BTN_BACK = 1 << 12,      // and the other one
};

// Reads the font files into memory. On PS4 call this BEFORE the sandbox escape: once the process
// takes init's root directory, /app0 (the app's own package) is no longer visible.
bool ui_load_fonts(const std::string& font_dir, std::string& err);
bool ui_init(const std::string& font_dir, std::string& err);
void ui_shutdown();

void ui_begin_frame();        // paints the paper
void ui_end_frame();          // present and wait for the next frame
void ui_idle();               // nothing changed: wait for the next frame without repainting
uint32_t ui_buttons();        // the next press that was made (every press is kept, however slow the frames are; the d-pad auto-repeats while held)
bool ui_input_pending();      // more presses are waiting: the caller can skip painting and answer them first
void ui_flush_input();        // forget presses made while nothing was listening (start-up)
void ui_set_confirm_cross(bool cross_confirms);

// ---- blending. Multiply is how inks behave: yellow over pink gives orange, and a second layer of the same ink does not darken twice.
enum Blend { BL_NORMAL = 0, BL_MULTIPLY = 1 };
void ui_blend(int mode);
int ui_blend_mode();
// Ink grain: uneven coverage in multiplied colour, like ink that did not quite reach the paper everywhere.
void ui_grain(bool on);

// ---- shapes. Colours carry their own alpha.
void ui_fill(int x, int y, int w, int h, uint32_t color);
void ui_frame_rect(int x, int y, int w, int h, uint32_t color, int t = 2);
void ui_rrect(int x, int y, int w, int h, int r, uint32_t color);
void ui_rrect_outline(int x, int y, int w, int h, int r, float t, uint32_t color);
void ui_shadow(int x, int y, int w, int h, int r, int blur, int dy, int alpha);
void ui_circle(float cx, float cy, float r, uint32_t color);
void ui_ring(float cx, float cy, float r, float t, uint32_t color);
void ui_line(float x0, float y0, float x1, float y1, float t, uint32_t color);
void ui_poly(const float* xy, int n, uint32_t color);
void ui_polyline(const float* xy, int n, float t, uint32_t color);
void ui_dashed(float x0, float y0, float x1, float y1, float t, float dash, float gap, uint32_t color);

// ---- text. UTF-8, top-left at (x, y). `tracking` adds pixels between letters.
int ui_text(int x, int y, const std::string& s, int size, uint32_t color, int face = F_BODY, int max_w = 0, int tracking = 0);
int ui_text_width(const std::string& s, int size, int face = F_BODY, int tracking = 0);
void ui_text_center(int cx, int y, const std::string& s, int size, uint32_t color, int face = F_BODY, int tracking = 0);
void ui_text_right(int rx, int y, const std::string& s, int size, uint32_t color, int face = F_BODY, int tracking = 0);
int ui_text_height(int size, int face = F_BODY);   // line height for a size
// Where the ink of a string really starts and ends, in pixels below the y it would be drawn at (a font's line box is taller than its letters).
void ui_text_ink_box(const std::string& s, int size, int face, int& top, int& bottom);
// Cut a string to a width with an ellipsis, without drawing.
std::string ui_fit(const std::string& s, int size, int face, int max_w, int tracking = 0);
// Word-wrapped paragraph; returns the height used. max_lines 0 = unlimited (the last line gets an ellipsis when cut).
int ui_paragraph(int x, int y, int w, const std::string& s, int size, uint32_t color, int face = F_BODY, int line_h = 0, int max_lines = 0);
// A glyph the fonts lack is shown as '?'. Strip them from a name so a title in kana does not turn into a row of question marks.
std::string ui_printable(const std::string& s, int face);

// ---- grease pencil, tape, paper (pencil.cpp)

// Text turned by angle_deg about its middle (hand-stuck labels). Cached after the first draw.
void ui_text_tilted(float cx, float cy, const std::string& s, int size, int face, uint32_t color, float angle_deg, int tracking = 0);

// Strokes made with a grease pencil. `seed` makes each one different but stable from frame to frame.
void ui_marker_line(float x0, float y0, float x1, float y1, float w, uint32_t ink, uint32_t seed);
void ui_marker_path(const float* xy, int n, float w, uint32_t ink, uint32_t seed);
void ui_marker_circle(float cx, float cy, float rx, float ry, float w, uint32_t ink, uint32_t seed, float turns = 1.08f);
void ui_marker_underline(float x, float y, float len, float w, uint32_t ink, uint32_t seed);
void ui_marker_check(float cx, float cy, float size, float w, uint32_t ink, uint32_t seed);
void ui_marker_cross(float cx, float cy, float size, float w, uint32_t ink, uint32_t seed);
void ui_marker_arrow(float x0, float y0, float x1, float y1, float w, uint32_t ink, uint32_t seed);

// Strip of masking tape across (cx, cy), turned by angle_deg.
void ui_tape(float cx, float cy, float w, float h, float angle_deg, uint32_t color, uint32_t seed);
// A bit of paper lying on the table: soft shadow, optional turn.
void ui_card(int x, int y, int w, int h, float angle_deg, uint32_t color, uint32_t seed, int shadow = 90);
void ui_registration(float cx, float cy, float r, uint32_t ink);
uint32_t ui_hash(uint32_t a, uint32_t b = 0, uint32_t c = 0);
float ui_noise(float x, float y, uint32_t seed);   // smooth value noise, -1..1

// Controller button icon (BTN_CROSS / CIRCLE / SQUARE / TRIANGLE), drawn as an outline in a size x size box.
void ui_button_icon(int x, int y, int size, uint32_t btn, uint32_t color);

// Save the current frame (host test build and the "share" pictures).
bool ui_screenshot(const std::string& path);             // PPM
bool ui_save_png(const std::string& path);               // PNG of the whole frame
bool ui_save_jpg(const std::string& path, int quality);  // JPEG of the whole frame
// ---- snapshots. Painting a whole page takes tens of milliseconds on the console, moving a cursor should not. A page paints its
// parts that do not change into the frame once and saves them; later frames start from that copy and only paint what moved.
//   if (!ui_snapshot_restore(SNAP_PAGE, key)) { paint the still parts; ui_snapshot_save(SNAP_PAGE, key); }
//   paint the moving parts (after ui_snapshot_patch() of the places they cover, when they sit on top of something still)
// `key` says what the still parts show: when it differs from the saved one the page is painted again. 0 is never a key.
enum { SNAP_PAGE = 0, SNAP_DIALOG = 1, SNAP_SLOTS = 2 };
bool ui_snapshot_restore(int slot, uint64_t key);
void ui_snapshot_save(int slot, uint64_t key);
// Puts the saved picture back inside a rectangle (to repaint something there from clean).
void ui_snapshot_patch(int slot, int x, int y, int w, int h);
struct SnapKey {
    uint64_t h = 0xcbf29ce484222325ull;
    SnapKey& add(uint64_t v) { h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2); h *= 0x100000001b3ull; return *this; }
    uint64_t get() const { return h ? h : 1; }
};
// Host builds: queue fake button presses for screenshots and tests.
void ui_inject_buttons(uint32_t b);

float ui_time();   // seconds since start, for gentle animation
// The room is painted once. mode 0: lights on (the light table), 1: safelight (the darkroom while something is developing).
void ui_prepare_room();
void ui_set_room(int mode);

// ---- pictures (image.cpp): an icon turned into something that can be drawn at any development stage
struct Pic;
// Loads a PNG (path) or an in-memory PNG, scales it to size x size. Cached. nullptr when it cannot be read.
const Pic* pic_load(const std::string& path, int size);
const Pic* pic_from_png(const std::string& key, const std::string& png, int size);
// Made-up art for a title without an icon.
const Pic* pic_generated(uint32_t seed, int size);
// develop 0 = the orange negative, 1 = the finished positive. alpha 0-255.
void pic_draw(const Pic* p, int x, int y, float develop, int alpha = 255);
// The picture seen through a round lens of the given radius centred on (cx, cy): slightly magnified and bent towards the rim.
void pic_draw_lens(const Pic* p, float cx, float cy, float radius, float develop);
void pic_clear_cache();
