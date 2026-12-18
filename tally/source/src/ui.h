// Tally - software-rendered UI engine: 1920x1080 framebuffer, TrueType text, anti-aliased shapes, DualShock input.
// Everything is "printed": colours are inks that multiply into the paper, the way a risograph lays them down.
// ui.cpp has the plumbing (screen, text, shapes, input); riso.cpp has the print effects (halftone, marker, tape).
#pragma once

#include <functional>

#include "common.h"

#define SCREEN_W 1920
#define SCREEN_H 1080

// The page and the four inks (0xAARRGGBB). Pink, blue and yellow are riso-style spot inks; black is the "key" ink.
#define C_PAPER     0xFFEFE8D6u
#define C_CARD      0xFFF7F2E4u   // a lighter bit of paper stuck on the page
#define INK_PINK    0xFFFF4DA6u
#define INK_BLUE    0xFF1F6FC4u
#define INK_YELLOW  0xFFFFE23Bu
#define INK_BLACK   0xFF26211Fu
#define INK_GREY    0xFF7D756Bu   // pencil / faded type
#define INK_ORANGE  0xFFFF6B3Du   // not an ink: pink under yellow looks like this; used where we cannot overprint

// Typefaces
enum Face { F_DISPLAY = 0, F_HEAD = 1, F_HEAD_IT = 2, F_TYPE = 3, F_TYPE_BOLD = 4, F_HAND = 5, F_FACES = 6 };

enum Button : uint32_t {
    BTN_UP = 1 << 0, BTN_DOWN = 1 << 1, BTN_LEFT = 1 << 2, BTN_RIGHT = 1 << 3,
    BTN_CROSS = 1 << 4, BTN_CIRCLE = 1 << 5, BTN_SQUARE = 1 << 6, BTN_TRIANGLE = 1 << 7,
    BTN_L1 = 1 << 8, BTN_R1 = 1 << 9, BTN_OPTIONS = 1 << 10,
    BTN_ACCEPT = 1 << 11,    // whichever of cross / circle the console uses to confirm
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
uint32_t ui_buttons();        // buttons pressed this frame (d-pad auto-repeats while held)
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
int ui_text(int x, int y, const std::string& s, int size, uint32_t color, int face = F_TYPE, int max_w = 0, int tracking = 0);
int ui_text_width(const std::string& s, int size, int face = F_TYPE, int tracking = 0);
void ui_text_center(int cx, int y, const std::string& s, int size, uint32_t color, int face = F_TYPE, int tracking = 0);
void ui_text_right(int rx, int y, const std::string& s, int size, uint32_t color, int face = F_TYPE, int tracking = 0);
int ui_text_height(int size, int face = F_TYPE);   // line height for a size
// Where the ink of a string really starts and ends, in pixels below the y it would be drawn at (a font's line box is taller than its letters).
void ui_text_ink_box(const std::string& s, int size, int face, int& top, int& bottom);
// Cut a string to a width with an ellipsis, without drawing.
std::string ui_fit(const std::string& s, int size, int face, int max_w, int tracking = 0);
// Word-wrapped paragraph; returns the height used. max_lines 0 = unlimited (the last line gets an ellipsis when cut).
int ui_paragraph(int x, int y, int w, const std::string& s, int size, uint32_t color, int face = F_TYPE, int line_h = 0, int max_lines = 0);
// A glyph the fonts lack is shown as '?'. Strip them from a name so a title in kana does not turn into a row of question marks.
std::string ui_printable(const std::string& s, int face);

// ---- print effects (riso.cpp)

// Text printed twice, the second ink a few pixels off: the look of two drums that did not line up.
void ui_text_over(int x, int y, const std::string& s, int size, int face, uint32_t ink_top, uint32_t ink_back, int dx, int dy, int max_w = 0, int tracking = 0);
// Text turned by angle_deg about its middle (hand-stuck labels). Cached after the first draw.
void ui_text_tilted(float cx, float cy, const std::string& s, int size, int face, uint32_t color, float angle_deg, int tracking = 0);

// A picture turned into a halftone print: the icon is separated into pink, blue, yellow and black dots.
struct Halftone;
// size: edge in pixels. tilt: degrees. shape: 0 square, 1 rounded corners, 2 circle. Returns nullptr when the file cannot be read.
const Halftone* ui_halftone_load(const std::string& png_path, int size, float tilt_deg = 0, int shape = 1, int tone = 0);
void ui_halftone_draw(const Halftone* h, int x, int y, int alpha = 255);
int ui_halftone_size(const Halftone* h);
int ui_halftone_height(const Halftone* h);
// A photograph (PNG or JPEG) as a halftone print w x h pixels, cropped from the middle to that shape. nullptr when it cannot be read.
const Halftone* ui_halftone_load_photo(const std::string& path, int w, int h, float tilt_deg = 0, int tone = 0);
void ui_halftone_clear_cache();
// Cover art made up on the spot for a game without an icon (same size and shape options as above). Stable for a given seed.
const Halftone* ui_halftone_generate(uint32_t seed, int size, float tilt_deg = 0, int shape = 1);

// A field of dots: density(x, y) in 0..1 at each dot centre. Angles in degrees. Multiplies like ink.
void ui_dots(int x, int y, int w, int h, float cell, float angle_deg, uint32_t ink, const std::function<float(float, float)>& density);

// Felt-tip strokes. `seed` makes each one different but stable from frame to frame.
void ui_marker_line(float x0, float y0, float x1, float y1, float w, uint32_t ink, uint32_t seed);
void ui_marker_path(const float* xy, int n, float w, uint32_t ink, uint32_t seed);
void ui_marker_circle(float cx, float cy, float rx, float ry, float w, uint32_t ink, uint32_t seed, float turns = 1.08f);
void ui_marker_underline(float x, float y, float len, float w, uint32_t ink, uint32_t seed);
void ui_marker_check(float cx, float cy, float size, float w, uint32_t ink, uint32_t seed);
void ui_marker_cross(float cx, float cy, float size, float w, uint32_t ink, uint32_t seed);
void ui_marker_arrow(float x0, float y0, float x1, float y1, float w, uint32_t ink, uint32_t seed);
// n tally strokes: four uprights and a slash per five. (x, y) top-left; h = height of one stroke. Returns the width used.
int ui_marker_tally(int x, int y, int n, int h, float w, uint32_t ink, uint32_t seed);
// A highlighter band: flat ends with slightly ragged edges, drawn in multiply.
void ui_highlighter(float x, float y, float w, float h, uint32_t ink, int alpha, uint32_t seed);

// Strip of translucent tape across (cx, cy), turned by angle_deg.
void ui_tape(float cx, float cy, float w, float h, float angle_deg, uint32_t color, uint32_t seed);
// A bit of paper stuck on the page: soft shadow, a slightly rough edge, optional turn.
void ui_card(int x, int y, int w, int h, float angle_deg, uint32_t color, uint32_t seed, int shadow = 90);
// Crop / registration mark.
void ui_registration(float cx, float cy, float r, uint32_t ink);
// Sprite helpers shared by the screens: build once, draw many times.
uint32_t ui_hash(uint32_t a, uint32_t b = 0, uint32_t c = 0);
float ui_noise(float x, float y, uint32_t seed);   // smooth value noise, -1..1

// Controller button icon (BTN_CROSS / CIRCLE / SQUARE / TRIANGLE), drawn as an outline in a size x size box.
void ui_button_icon(int x, int y, int size, uint32_t btn, uint32_t color);

// Save the current frame (host test build and the "share" pictures).
bool ui_screenshot(const std::string& path);             // PPM
bool ui_save_png(const std::string& path);               // PNG of the whole frame
bool ui_save_jpg(const std::string& path, int quality);  // JPEG of the whole frame (much smaller: what the share pictures use)
// Host builds: queue fake button presses for screenshots and tests.
void ui_inject_buttons(uint32_t b);

float ui_time();   // seconds since start, for gentle animation
// Called once the first screen is up so the paper (which takes a moment to print) is made at the right time.
void ui_prepare_paper();
