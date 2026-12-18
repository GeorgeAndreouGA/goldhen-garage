// Trophy Book - the look: an open stock book (black pages, clear strips, perforated stamps) lying on a felt desk.
// Everything on screen is drawn by the functions below; the screens only decide what goes where.
#pragma once

#include "trophy.h"
#include "ui.h"

// ---- colours (0xAARRGGBB)
#define C_FELT      0xFF252B31u
#define C_COVER     0xFF6B1E29u   // oxblood cloth
#define C_COVER_DK  0xFF4A1219u
#define C_GOLD      0xFFD9B35Cu
#define C_GOLD_HI   0xFFF6E3A4u
#define C_GOLD_DK   0xFF8B6A27u
#define C_PAGE      0xFF17181Bu   // black card
#define C_STRIP     0xFF1E2024u
#define C_IVORY     0xFFEDE6D2u   // text on black
#define C_IVORY_DIM 0xFFA9A18Du
#define C_MUTED     0xFF6E6A60u
#define C_PAPER     0xFFF0E9D6u   // labels, stamp margins
#define C_INK       0xFF201D1Au   // text on paper
#define C_INK_SOFT  0xFF5B554Bu
#define C_RED       0xFFC23B2Eu   // stamp-pad red
#define C_BLUE_INK  0xFF27324Eu   // postmarks

// Book geometry (the spread). Pages are 882 px wide, split at x = 960.
#define BOOK_X0 48
#define BOOK_X1 1872
#define BOOK_Y0 22
#define BOOK_Y1 1002
#define LPAGE_X0 78
#define LPAGE_X1 954
#define RPAGE_X0 966
#define RPAGE_X1 1842
#define PAGE_Y0 52
#define PAGE_Y1 972

uint32_t grade_color(int grade);          // medal metal: platinum / gold / silver / bronze
uint32_t grade_ink(int grade);            // the stamp's printed colour
uint32_t rarity_color(int tier);          // common (grey) ... ultra rare (gold)
uint32_t alpha_of(uint32_t color, int a);
uint32_t mix_color(uint32_t a, uint32_t b, float t);

// Backdrops. Slow (about a second on the console), so they are made once.
std::vector<uint32_t> album_make_spread();   // the open book
std::vector<uint32_t> album_make_cover();    // the closed book, with its title in gold

// ---- drawing kit
// Text in gold foil: lit from above, with a darker lower edge and a few sparkles.
int ui_text_foil(int x, int y, const std::string& s, int size, int face, int tracking = 0, int max_w = 0);
void ui_text_foil_center(int cx, int y, const std::string& s, int size, int face, int tracking = 0);
// Draws an image at (x, y). alpha 0..255. gray > 0 turns it into a pale ghost of itself (the missing stamp).
void ui_blit(const Img& img, int x, int y, int alpha = 255);
void ui_blit_ghost(const Img& img, int x, int y, int alpha, uint32_t tint);

enum StampState { ST_EARNED = 0, ST_MISSING = 1, ST_SECRET = 2 };
struct StampLook {
    int grade = G_BRONZE;
    int state = ST_EARNED;
    bool selected = false, wanted = false, fresh = false;
    int64_t when = 0;                  // earned moment (postmark)
    uint32_t seed = 1;
    int index = 0;                     // shown on missing stamps, the way an album numbers its spaces
};
int stamp_pic_size(int stamp_size);        // edge of the picture inside a stamp of that size
// A stamp with its perforations, tinted by grade, holding `pic` (may be null) at size s x s. Missing ones are an empty printed space.
void draw_stamp(int x, int y, int s, const Img* pic, const StampLook& look);
// A clear strip of plastic laid over a row of stamps.
void draw_strip(int x, int y, int w, int h);
// The page behind a row: a very slightly lighter pocket.
void draw_pocket(int x, int y, int w, int h);
// A medal seal (a round sticker) showing a count.
void draw_seal(float cx, float cy, float r, int grade, const std::string& text, int text_size);
// A strip of perforated stamps used as a meter, filled to frac.
void draw_perf_meter(int x, int y, int w, int h, double frac);
// A piece of paper stuck to the page, optionally turned. Shadow included.
void draw_slip(int x, int y, int w, int h, float angle_deg, uint32_t color = C_PAPER, int shadow = 120);
void draw_tape(float cx, float cy, float w, float h, float angle_deg, uint32_t color = 0x99E8DDB0u, uint32_t seed = 1);
// A postmark: ring with a date inside and wavy cancel lines running off to the right.
void draw_postmark(float cx, float cy, float r, int64_t when, uint32_t seed, int alpha = 215);
// A sticky page flag clipped to something (the "wanted" mark).
void draw_flag(int x, int y, int w, int h, uint32_t color);
// A starburst sticker with a word in it.
void draw_burst(float cx, float cy, float r, const std::string& text, float angle_deg);
// QR code (black on white) with its quiet zone, centred in a box x box square. Returns false when the text is too long.
bool draw_qr(int x, int y, int box, const std::string& text);
// Gold corner brackets around a rectangle (the cursor).
void draw_brackets(int x, int y, int w, int h, int len, uint32_t color = C_GOLD_HI);
// Small round button hints along the bottom of the desk.
struct Hint { uint32_t btn; const char* text; };
void draw_hints(const std::vector<Hint>& hints);
// A thin gold rule with a diamond in the middle.
void draw_rule(int x0, int x1, int y, uint32_t color = C_GOLD_DK);
// Text helpers that print on the black page
int page_text(int x, int y, const std::string& s, int size, uint32_t color, int face = F_BODY, int max_w = 0, int tracking = 0);
void page_caps(int x, int y, const std::string& s, int size, uint32_t color, int tracking = 4);
// Formatting
std::string fmt_stamp_date(int64_t when);        // "12 Dec 2026"
std::string fmt_stamp_long(int64_t when);        // "Saturday 12 December 2026, 21:49"
std::string fmt_since(int64_t when, int64_t now);   // "today", "3 days ago"
// A game name with the letters the fonts lack removed ("Untitled" when nothing is left).
std::string safe_title(const std::string& s, int face);

// A modal paper card in the middle of the screen. Draws over whatever is on screen.
void draw_card(int w, int h, const std::string& title, const std::string& body, int body_size = 28);
