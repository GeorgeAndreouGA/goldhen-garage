// Longwave - software-rendered UI engine: 1920x1080 framebuffer, TrueType text, anti-aliased shapes, gradients and light,
// DualShock input. Everything draws into the current target: the screen, or a layer that is painted once (the cabinet).
// What the app looks like lives in art.cpp and app.cpp; this file only draws.
#pragma once

#include "common.h"

#define SCREEN_W 1920
#define SCREEN_H 1080

#define RGB(r, g, b) (0xFF000000u | ((uint32_t)(r) << 16) | ((uint32_t)(g) << 8) | (uint32_t)(b))
#define ARGB(a, r, g, b) (((uint32_t)(a) << 24) | ((uint32_t)(r) << 16) | ((uint32_t)(g) << 8) | (uint32_t)(b))

// Typefaces
enum Face { F_COND = 0, F_COND_BOLD = 1, F_COND_LIGHT = 2, F_LABEL = 3, F_LABEL_LIGHT = 4, F_BRAND = 5, F_FACES = 6 };

enum Button : uint32_t {
    BTN_UP = 1 << 0, BTN_DOWN = 1 << 1, BTN_LEFT = 1 << 2, BTN_RIGHT = 1 << 3,
    BTN_CROSS = 1 << 4, BTN_CIRCLE = 1 << 5, BTN_SQUARE = 1 << 6, BTN_TRIANGLE = 1 << 7,
    BTN_L1 = 1 << 8, BTN_R1 = 1 << 9, BTN_OPTIONS = 1 << 10, BTN_L2 = 1 << 11, BTN_R2 = 1 << 12, BTN_TOUCH = 1 << 13,
};

typedef std::vector<uint32_t> Layer;   // SCREEN_W x SCREEN_H pixels, 0xAARRGGBB

// Reads the font files. On the console this works from /app0/assets; the screen and the pad are opened here too.
bool ui_init(const std::string& font_dir, std::string& err);
void ui_shutdown();

// ---- frames
Layer ui_new_layer();
void ui_target(Layer* layer);                    // draw into this layer; nullptr = the screen
void ui_begin_frame(const Layer& background);    // the screen starts as a copy of the layer
void ui_end_frame();                             // present and wait for the next frame (60 a second on the console, 30 on the desktop)
uint32_t ui_buttons();                           // buttons pressed this frame (d-pad and left stick auto-repeat while held)
// The two rules behind ui_buttons(), on their own for the tests. ui_stick_buttons: the d-pad direction a stick position (0..255 each
// way, 128 = centre) stands for. ui_auto_repeat: what counts as pressed this frame, given what is held now and was held before.
uint32_t ui_stick_buttons(int x, int y);
uint32_t ui_auto_repeat(uint32_t cur, uint32_t prev, double now, double& repeat_at);
uint32_t ui_held();                              // buttons down now
void ui_sticks(float& lx, float& ly, float& rx, float& ry);   // -1..1
void ui_clip(int x, int y, int w, int h);        // everything after is cut to this box
void ui_unclip();

// ---- shapes. Colours carry their own alpha. Everything except ui_fill is anti-aliased.
void ui_fill(int x, int y, int w, int h, uint32_t color);
void ui_frame_rect(int x, int y, int w, int h, uint32_t color, int t = 2);
void ui_rrect(int x, int y, int w, int h, int r, uint32_t color);
void ui_rrect_outline(int x, int y, int w, int h, int r, float t, uint32_t color);   // the line sits inside the box
void ui_shadow(int x, int y, int w, int h, int r, int blur, int dy, int alpha);      // soft shadow around a box, nothing inside it
void ui_circle(float cx, float cy, float r, uint32_t color);
void ui_ring(float cx, float cy, float r, float t, uint32_t color);
void ui_arc(float cx, float cy, float r, float t, float a0, float a1, uint32_t color);   // angles in degrees, 0 = right, clockwise
void ui_ellipse(float cx, float cy, float rx, float ry, uint32_t color);
void ui_line(float x0, float y0, float x1, float y1, float t, uint32_t color);       // round ends
void ui_dotted(float x0, float y0, float x1, float y1, float dot_r, float gap, uint32_t color);
void ui_poly(const float* xy, int n, uint32_t color);                                // filled polygon, xy = x0,y0,x1,y1,...
void ui_polyline(const float* xy, int n, float t, uint32_t color);                   // open path with round joins

// ---- gradients, light and texture
uint32_t ui_mix(uint32_t a, uint32_t b, float t);                                     // colour blend, alpha too
void ui_fill_vgrad(int x, int y, int w, int h, uint32_t top, uint32_t bottom);
void ui_fill_hgrad(int x, int y, int w, int h, uint32_t left, uint32_t right);
void ui_rrect_vgrad(int x, int y, int w, int h, int r, uint32_t top, uint32_t bottom);
// A disc shaded like a lit sphere-ish knob: `inner` at the highlight (hx, hy are -1..1 offsets from the middle), `outer` at the rim.
void ui_circle_grad(float cx, float cy, float r, uint32_t inner, uint32_t outer, float hx, float hy);
// Adds light (screen blend) in an ellipse that fades smoothly to nothing at its edge.
void ui_light(float cx, float cy, float rx, float ry, uint32_t color, float strength);
// Multiplies the box's colours (dark < 1 darkens, > 1 brightens a little).
void ui_shade(int x, int y, int w, int h, float factor);
// Darkens towards the edges of a box: a vignette.
void ui_vignette(int x, int y, int w, int h, float strength, float power = 2.0f);
// Adds film grain to a box.
void ui_grain(int x, int y, int w, int h, int amount, uint32_t seed);
float ui_vnoise(float x, float y, uint32_t seed);                                     // smooth value noise, 0..1, one cell per unit
uint32_t ui_hash(int x, int y);
void ui_blit(const Layer& src, int x, int y, int w, int h);                           // copies a box of a layer onto the target

// ---- text. UTF-8, top-left at (x, y). `tracking` adds pixels between letters (small caps labels).
int ui_text(int x, int y, const std::string& s, int size, uint32_t color, int face = F_COND, int max_w = 0, int tracking = 0);
int ui_text_width(const std::string& s, int size, int face = F_COND, int tracking = 0);
void ui_text_center(int cx, int y, const std::string& s, int size, uint32_t color, int face = F_COND, int tracking = 0);
void ui_text_right(int rx, int y, const std::string& s, int size, uint32_t color, int face = F_COND, int tracking = 0);
int ui_text_height(int size, int face = F_COND);   // line height for a size
std::string ui_printable(const std::string& s, int face = F_COND);   // s without the characters no face can draw (Arabic, CJK ...)
std::string ui_fit(const std::string& s, int size, int face, int max_w, int tracking = 0);   // s cut with an ellipsis to fit

// Controller button icon (BTN_CROSS / CIRCLE / SQUARE / TRIANGLE), drawn as an outline in a size x size box.
void ui_button_icon(int x, int y, int size, uint32_t btn, uint32_t color);

// On-screen keyboard (system IME dialog). Returns false if cancelled.
bool ui_text_input(const std::string& title, std::string& value);

// Pictures: the cabinet fronts ship as JPEG files, exactly SCREEN_W x SCREEN_H.
bool ui_load_picture(const std::string& path, Layer& out);
void ui_snapshot(Layer& out);                           // the frame drawn so far
void ui_blend_layer(const Layer& src, int alpha256);    // lays a picture over the frame at alpha/256 (the cross-fade between screens)

// Save the current frame as a PPM image (host test build only).
bool ui_screenshot(const std::string& path);
// Host builds: LONGWAVE_SCRIPT drives the UI (see ui.cpp). The app can read commands the script leaves for it.
bool ui_script_command(std::string& cmd);
void ui_inject_buttons(uint32_t b);
