// Uplink - the little drawings: paper plane, pictograms, cloud, checkbox. Everything is made from ui.h shapes, no image files.
#pragma once

#include "ui.h"

enum Icon { IC_NONE = 0, IC_CAMERA, IC_FILM, IC_SAVE, IC_USB, IC_FOLDER, IC_FILE, IC_USER, IC_DISK, IC_PLUS,
            IC_MOVE, IC_COPY, IC_RENAME, IC_BIN, IC_INFO, IC_RESTORE, IC_SORT, IC_SEND, IC_AGAIN, IC_TICK };

// The paper plane that stands for "send". Points right when angle is 0. c1 is the upper wing, c2 the lower one.
void art_plane(float cx, float cy, float size, float angle_deg, uint32_t c1, uint32_t c2);
// Line pictograms inside a size x size box centred on (cx, cy).
void art_icon(int icon, float cx, float cy, float size, uint32_t color);
void art_cloud(float cx, float cy, float size, uint32_t color, uint32_t fill = 0);
void art_console(float cx, float cy, float size, uint32_t color);
void art_note(float cx, float cy, float size, uint32_t color);   // a pair of beamed eighth notes
// An empty box, or one ticked in red ink the way someone would with a pen.
void art_checkbox(int x, int y, int size, bool checked, uint32_t box_color);
// A small round monogram stamp, e.g. "GD" for Google Drive. ring_color draws the ring and letters.
void art_monogram(float cx, float cy, float r, const std::string& letters, uint32_t color, bool filled, uint32_t fill_text_color);
// Right-pointing arrow for "this opens something".
void art_chevron(float cx, float cy, float size, float t, uint32_t color);
// A curved dotted flight path from (x0,y0) to (x1,y1) that bows upward by `lift`; returns points along it for placing a plane.
void art_arc_point(float x0, float y0, float x1, float y1, float lift, float t, float* px, float* py, float* angle_deg);
void art_dotted_arc(float x0, float y0, float x1, float y1, float lift, float t0, float t1, float dot_r, float gap, uint32_t color);
