// Longwave - the look: a 1950s table radio, painted in code.
#pragma once

#include "ui.h"

// Palette
#define C_WOOD_D   RGB(0x26, 0x14, 0x0A)
#define C_WOOD_M   RGB(0x4C, 0x2B, 0x16)
#define C_WOOD_L   RGB(0x80, 0x52, 0x2C)
#define C_BRASS    RGB(0xB5, 0x8D, 0x3F)
#define C_BRASS_H  RGB(0xEE, 0xD6, 0x8C)
#define C_BRASS_D  RGB(0x6A, 0x4B, 0x1A)
#define C_IVORY    RGB(0xEA, 0xE0, 0xC4)
#define C_IVORY_D  RGB(0xB5, 0xA7, 0x84)
#define C_INK      RGB(0x2B, 0x1B, 0x0E)    // printing on the glass
#define C_INK_SOFT RGB(0x5E, 0x45, 0x25)
#define C_NEEDLE   RGB(0xC8, 0x2E, 0x1A)
#define C_LAMP     RGB(0xFF, 0xB8, 0x50)
#define C_EYE      RGB(0x8C, 0xFF, 0x9A)
#define C_GLASS_C  RGB(0xF6, 0xE4, 0xB0)    // lit middle of the glass
#define C_GLASS_E  RGB(0xC6, 0x9C, 0x55)    // its dim edges

// Paints the front of the radio (wood, brass, glass, cloth, key wells, plates) into a layer. Takes a few seconds: it runs on the
// desktop (tools/gen_art) and the result is shipped as a picture.
void art_paint_tuner(Layer& out);
// The same cabinet with the dial glass grown over the speaker cloth, for browsing the station list.
void art_paint_book(Layer& out);

// The package icon, painted into the top-left 512 x 512 pixels.
void art_paint_icon(Layer& out);

// ---- live parts (drawn every frame over the pictures)
// The tuning eye: a glowing fan whose shadow wedge narrows as the signal gets stronger.
void art_eye(float cx, float cy, float r, float signal, float glow);
// A bakelite-and-ivory knob turned to `angle` degrees.
void art_knob(float cx, float cy, float r, float angle_deg);
// A preset key. pressed: 0 up, 1 down. label_on: lit lamp inside.
void art_key(int x, int y, int w, int h, float pressed, bool lit);
// A jewel lamp on the glass.
void art_lamp(float cx, float cy, float r, float on);
// A little musical note, ink coloured.
void art_note(float cx, float cy, float s, uint32_t color);
// Engraved plate text: lettering cut into brass.
void art_engrave(int x, int y, const std::string& s, int size, int face, int tracking, bool centered);
