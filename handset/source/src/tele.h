// Handset - a teletext screen: 52 x 27 character cells of text and 2x3 mosaic blocks, drawn the way a Mullard SAA5050 would.
// Pages are composed into a Tele and drawn with tele_render(); see tv.cpp for the pages themselves.
#pragma once

#include "common.h"

#define SCREEN_W 1920
#define SCREEN_H 1080
#define TCOLS 52
#define TROWS 27
#define CELL_W 36
#define CELL_H 40

// The seven teletext colours plus black.
enum { K = 0, R = 1, G = 2, Y = 3, B = 4, M = 5, C = 6, W = 7 };

enum { TF_TOP = 1, TF_BOTTOM = 2, TF_FLASH = 4, TF_SEP = 8, TF_MOSAIC = 16 };   // double-height halves, flash, separated blocks, mosaic cell

struct TCell {
    uint32_t ch = ' ';   // code point, or the six-bit pattern for a mosaic cell
    uint8_t fg = W, bg = K, flags = 0;
    bool operator==(const TCell& o) const { return ch == o.ch && fg == o.fg && bg == o.bg && flags == o.flags; }
    bool operator!=(const TCell& o) const { return !(*this == o); }
};

struct SixCell { uint8_t pat, fg, bg; };

struct Tele {
    TCell c[TROWS][TCOLS];
    void clear(int bg = K);
    // Puts text at (row, col). bg < 0 keeps whatever colour is already behind it. dbl = double height: the text takes this row and the one below.
    // Returns the number of cells written. Text that doesn't fit in max_w cells (0 = to the edge) is cut with an ellipsis.
    int text(int row, int col, const std::string& s, int fg, int bg = -1, bool dbl = false, int max_w = 0, bool flash = false);
    int text_right(int row, int right_col, const std::string& s, int fg, int bg = -1, bool dbl = false);   // ends at right_col (inclusive)
    int text_center(int row, int c0, int c1, const std::string& s, int fg, int bg = -1, bool dbl = false);
    void fill(int row0, int col0, int row1, int col1, int bg);   // inclusive, background only
    void mosaic(int row, int col, int pattern, int fg, int bg = K, bool sep = false);
    void sixcells(int row, int col, int cols, const SixCell* cells, int stride_cols);   // blit a quantised picture
    void rule(int row, int col0, int col1, int fg, int bg = -1);   // a thin line of mosaic blocks
    // The block-letter word mark, 4 cells per letter and 4 rows high; colours holds one teletext colour per letter.
    void logo(int row, int col, const char* word, const int* colours);
    bool operator==(const Tele& o) const;
};

// How many cells a UTF-8 string takes after folding it to what the teletext character set has.
int tele_width(const std::string& s);
// Folds a UTF-8 string to the teletext set (accents stripped where the font has no glyph, symbols dropped).
std::string tele_fold(const std::string& s);
// Cuts `s` to at most `cells` cells, adding an ellipsis if it had to.
std::string tele_ellipsis(const std::string& s, int cells);

// Picture to mosaic: the RGBA image is scaled to cols*2 x rows*3 blocks and each cell is given the two colours and the pattern that fit best.
void tele_quantise(const uint8_t* rgba, int w, int h, int cols, int rows, std::vector<SixCell>& out);

// Drawing target: a 1920x1080 XRGB framebuffer.
void tele_render(const Tele& t, uint32_t* px, int pitch, bool flash_on);
// A QR code in a white box; (x, y, size) in pixels. Returns false if the text doesn't fit.
bool tele_draw_qr(uint32_t* px, int pitch, int x, int y, int box, const std::string& text);
uint32_t tele_rgb(int colour);
