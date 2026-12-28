// Uplink - software-rendered UI engine: 1920x1080 framebuffer, TrueType text, anti-aliased shapes, DualShock input.
// The look (cream paper, airmail border, ink and a red stamp) lives in app.cpp and art.cpp; this file only draws.
#pragma once

#include "common.h"

#define SCREEN_W 1920
#define SCREEN_H 1080

// Palette (0xAARRGGBB). Warm paper, black-brown ink, one stamp red, a postal blue that only the border uses.
#define C_PAPER     0xFFEFE6D0u   // the page
#define C_SLIP      0xFFF8F2E3u   // lighter slips and cards laid on the page
#define C_INK       0xFF1F1D1Au
#define C_INK2      0xFF5B544Au   // secondary text
#define C_INK3      0xFF8F8571u   // faint text, empty boxes
#define C_RULE      0xFFCFC3A8u   // hairlines on the page
#define C_RED       0xFFC8402Fu
#define C_BLUE      0xFF2B4D8Cu
#define C_GREEN     0xFF2F7D4Fu
#define C_OCHRE     0xFFA85D12u
#define C_DEEPRED   0xFF9E2A1Cu

// Typefaces
enum Face { F_SERIF = 0, F_SERIF_BOLD = 1, F_SERIF_IT = 2, F_LABEL = 3, F_MONO = 4, F_MONO_BOLD = 5, F_FACES = 6 };

enum Button : uint32_t {
    BTN_UP = 1 << 0, BTN_DOWN = 1 << 1, BTN_LEFT = 1 << 2, BTN_RIGHT = 1 << 3,
    BTN_CROSS = 1 << 4, BTN_CIRCLE = 1 << 5, BTN_SQUARE = 1 << 6, BTN_TRIANGLE = 1 << 7,
    BTN_L1 = 1 << 8, BTN_R1 = 1 << 9, BTN_OPTIONS = 1 << 10,
};

// Reads the font files into memory. On PS4 call this BEFORE the sandbox escape: once the process
// takes init's root directory, /app0 (the app's own package) is no longer visible.
bool ui_load_fonts(const std::string& font_dir, std::string& err);
bool ui_init(const std::string& font_dir, std::string& err);
void ui_shutdown();

void ui_begin_frame();        // paints the paper (with its airmail border)
void ui_end_frame();          // present and wait for the next frame (~30 fps)
uint32_t ui_buttons();        // buttons pressed this frame (d-pad auto-repeats while held)

// ---- shapes. Colours carry their own alpha. Everything except ui_fill is anti-aliased.
void ui_fill(int x, int y, int w, int h, uint32_t color);
void ui_frame_rect(int x, int y, int w, int h, uint32_t color, int t = 2);
void ui_rrect(int x, int y, int w, int h, int r, uint32_t color);
void ui_rrect_outline(int x, int y, int w, int h, int r, float t, uint32_t color);   // the line sits inside the box
void ui_shadow(int x, int y, int w, int h, int r, int blur, int dy, int alpha);      // soft shadow around a box, nothing inside it
void ui_circle(float cx, float cy, float r, uint32_t color);
void ui_ring(float cx, float cy, float r, float t, uint32_t color);
void ui_line(float x0, float y0, float x1, float y1, float t, uint32_t color);       // round ends
void ui_dotted(float x0, float y0, float x1, float y1, float dot_r, float gap, uint32_t color);
void ui_poly(const float* xy, int n, uint32_t color);                                // filled polygon, xy = x0,y0,x1,y1,...
void ui_polyline(const float* xy, int n, float t, uint32_t color);                   // open path with round joins
// A card with round corners and semicircle bites out of its edges, like a ticket stub: side_notch_y >= 0 bites both
// the left and right edges at that y; mid_notch_x >= 0 bites the top and bottom edges at that x.
void ui_slip(int x, int y, int w, int h, int r, int notch_r, int side_notch_y, int mid_notch_x, uint32_t color);

// ---- text. UTF-8, top-left at (x, y). `tracking` adds pixels between letters (small caps labels).
int ui_text(int x, int y, const std::string& s, int size, uint32_t color, int face = F_SERIF, int max_w = 0, int tracking = 0);
int ui_text_width(const std::string& s, int size, int face = F_SERIF, int tracking = 0);
void ui_text_center(int cx, int y, const std::string& s, int size, uint32_t color, int face = F_SERIF, int tracking = 0);
void ui_text_right(int rx, int y, const std::string& s, int size, uint32_t color, int face = F_SERIF, int tracking = 0);
int ui_text_height(int size, int face = F_SERIF);   // line height for a size

// ---- rubber stamps: ink drawn into a mask, rotated and speckled so they look pressed by hand
void ui_stamp_text(float cx, float cy, const std::string& s, int size, int face, uint32_t color, float angle_deg, bool box = true, int tracking = 2);
// A circular postmark: two rings and up to three lines of text, plus a wavy cancellation over `wave_len` pixels to the left.
void ui_postmark(float cx, float cy, float r, const std::string& top, const std::string& mid, const std::string& bot,
                 uint32_t color, float angle_deg, int wave_len);
enum StampGlyph { SG_TICK, SG_CROSS, SG_BANG, SG_QUESTION };
void ui_stamp_glyph(float cx, float cy, float r, int glyph, uint32_t color, float angle_deg);

// Controller button icon (BTN_CROSS / CIRCLE / SQUARE / TRIANGLE), drawn as an outline in a size x size box.
void ui_button_icon(int x, int y, int size, uint32_t btn, uint32_t color);

// On-screen keyboard (system IME dialog). Returns false if cancelled.
// any_language: offer every keyboard the console has (file and folder names), not just Latin letters.
bool ui_text_input(const std::string& title, std::string& value, bool password = false, bool numeric = false, bool any_language = false);

// Save the current frame as a PPM image (host test build only).
bool ui_screenshot(const std::string& path);
// Host builds: queue fake button presses / text input for screenshots and tests.
void ui_inject_buttons(uint32_t b);
void ui_inject_text(const std::string& s);

// Small helpers shared by the screens
float ui_time();   // seconds since start, for gentle animation
