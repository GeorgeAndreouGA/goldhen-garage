// Handset - the TV screens are drawn like a printed programme guide: newsprint paper, League Gothic headlines, Newsreader text,
// spot colours, halftone pictures. This is the little drawing layer under them (software rendering into a 1920x1080 XRGB buffer).
#pragma once

#include "common.h"
#include <memory>

#define SCREEN_W 1920
#define SCREEN_H 1080

enum Face { F_GOTHIC = 0, F_SERIF, F_SERIF_B, F_SERIF_I, F_FACES };

// Colours are 0xAARRGGBB.
namespace pal {
const uint32_t paper = 0xFFEEEADDu;
const uint32_t ink = 0xFF1B1A17u;
const uint32_t grey = 0xFF6B675Cu;      // second ink: captions, ids, times
const uint32_t faint = 0xFFB8B2A1u;     // hairlines
const uint32_t red = 0xFFC5361Eu;       // games
const uint32_t blue = 0xFF21489Au;      // files
const uint32_t green = 0xFF2B7649u;     // notes
const uint32_t amber = 0xFF9A6A0Cu;
const uint32_t marker = 0xFFF1D648u;    // highlighter
const uint32_t white = 0xFFFBF9F2u;
}

// Event colours (Event::colour, also sent to the phone): what kind of line it is.
enum { K = 0, R = 1, G = 2, Y = 3, B = 4, M = 5, C = 6, W = 7 };
uint32_t pr_ink_of(int code);

// Loads the four faces (and the stand-ins for Greek and Cyrillic) from `fonts_dir` and the paper grain from `paper_png`, and makes the blank page. Call while /app0 is still readable.
bool pr_load(const std::string& fonts_dir, const std::string& paper_png, std::string& err);
// Where the shapes go.
void pr_target(uint32_t* px, int pitch);

// ---- text (positions are the left end of the baseline; sizes are CSS-like pixels for the em)
int pr_text_w(const std::string& s, int size, int face, int tracking = 0);
int pr_text(int x, int baseline, const std::string& s, int size, int face, uint32_t colour, int tracking = 0);
int pr_text_right(int right, int baseline, const std::string& s, int size, int face, uint32_t colour, int tracking = 0);
int pr_text_center(int cx, int baseline, const std::string& s, int size, int face, uint32_t colour, int tracking = 0);
// Text as it will be drawn: control characters become spaces, zero-width marks go, and every run of characters no font here has a glyph for
// (emoji, CJK) becomes one middle dot. The drawing functions do this themselves; call it to see what is left of a title.
std::string pr_clean(const std::string& s, bool keep_newlines = false);
std::vector<std::string> pr_wrap(const std::string& s, int max_w, int size, int face, int max_lines);
std::string pr_fit(const std::string& s, int max_w, int size, int face, int tracking = 0);   // cut with an ellipsis if too wide

// ---- shapes
void pr_page();                                                           // the blank paper
void pr_fill(int x, int y, int w, int h, uint32_t colour);
void pr_frame(int x, int y, int w, int h, int t, uint32_t colour);
void pr_rule2(int x0, int x1, int y, uint32_t colour);                    // the double rule under a masthead
void pr_dotted(int x0, int x1, int y, uint32_t colour);                   // a dotted leader
void pr_hatch(int x, int y, int w, int h, uint32_t colour);               // diagonal lines, the printed way to fill a bar
void pr_marker(int x, int y, int w, int h);                               // a highlighter stroke
void pr_disc(float cx, float cy, float r, uint32_t colour);
void pr_ring(float cx, float cy, float r, float t, uint32_t colour);
void pr_line(float x0, float y0, float x1, float y1, float t, uint32_t colour);
void pr_round(int x, int y, int w, int h, float r, uint32_t colour);      // filled rounded rectangle
void pr_dim(int alpha);                                                   // lays ink over everything drawn so far
enum { PAD_CROSS, PAD_CIRCLE, PAD_SQUARE, PAD_TRIANGLE };
void pr_pad_key(float cx, float cy, float r, int key, uint32_t disc, uint32_t symbol);
bool pr_qr(int x, int y, int box, const std::string& text);              // a QR code in a white box

// ---- halftone pictures: `rgb` is 4 bytes (w, h as 16-bit little endian) then w*h*3 bytes
struct Sprite { int w = 0, h = 0; std::vector<uint32_t> px; };           // premultiplied ARGB
std::shared_ptr<Sprite> pr_halftone(const std::string& rgb, int size);
void pr_blit(const Sprite& s, int x, int y);
