// PS4 NetSave - minimal immediate-mode UI: 1920x1080 software framebuffer, TrueType text, DualShock input
#pragma once

#include "common.h"

#define SCREEN_W 1920
#define SCREEN_H 1080

// Palette (0xAARRGGBB): warm black, paper white, one signal-orange accent.
#define C_BG        0xFF0E0D0Bu
#define C_HILITE    0xFF1C1A16u   // selected row
#define C_RULE      0xFF2E2A24u   // hairlines
#define C_TRACK     0xFF262320u   // empty progress track
#define C_TEXT      0xFFEDE6D6u
#define C_DIM       0xFF8A8273u
#define C_FAINT     0xFF55503Fu
#define C_ACCENT    0xFFFF5A1Fu
#define C_OK        0xFFA8C256u
#define C_WARN      0xFFF2B134u
#define C_ERR       0xFFFF5C4Au

// Typefaces
enum Face { F_MONO = 0, F_MONO_BOLD = 1, F_DISPLAY = 2 };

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

void ui_begin_frame();
void ui_end_frame();          // present and wait for the next frame (~30 fps)
uint32_t ui_buttons();        // buttons pressed this frame (d-pad auto-repeats while held)

void ui_fill(int x, int y, int w, int h, uint32_t color);
void ui_frame_rect(int x, int y, int w, int h, uint32_t color, int t = 2);
// Draws UTF-8 text with its top-left at (x, y). Returns the width drawn.
int ui_text(int x, int y, const std::string& s, int size, uint32_t color, int face = F_MONO, int max_w = 0);
int ui_text_width(const std::string& s, int size, int face = F_MONO);
void ui_text_center(int cx, int y, const std::string& s, int size, uint32_t color, int face = F_MONO);
// Controller button icon (BTN_CROSS / CIRCLE / SQUARE / TRIANGLE), drawn as an outline in a size x size box.
void ui_button_icon(int x, int y, int size, uint32_t btn, uint32_t color);

// On-screen keyboard (system IME dialog). Returns false if cancelled.
bool ui_text_input(const std::string& title, std::string& value, bool password = false, bool numeric = false);

// Save the current frame as a PPM image (host test build only).
bool ui_screenshot(const std::string& path);
// Host builds: queue fake button presses / text input for screenshots and tests.
void ui_inject_buttons(uint32_t b);
void ui_inject_text(const std::string& s);
