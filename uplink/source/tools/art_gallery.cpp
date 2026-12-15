// Draws every pictogram and primitive once and saves gallery.ppm (host only). Build: see the comment in the Makefile.
#include "../src/art.h"
#include <stdlib.h>
int main(int argc, char** argv)
{
    std::string err, dir = argc > 1 ? argv[1] : "assets/fonts";
    if (!ui_init(dir, err)) { fprintf(stderr, "%s\n", err.c_str()); return 1; }
    ui_begin_frame();
    ui_text(120, 70, "Uplink", 48, C_INK, F_SERIF_BOLD);
    ui_text(120, 130, "Send a thing to the cloud, kern AVA To Wo", 36, C_INK, F_SERIF);
    ui_text(120, 180, "Typewriter filename_2026-12-15.mp4  1.2 GB", 28, C_INK, F_MONO);
    ui_text(120, 220, "PRESS X TO CONTINUE", 20, C_INK2, F_LABEL, 0, 3);
    ui_text(700, 130, "italic note about the thing", 30, C_INK2, F_SERIF_IT);
    for (int i = 1; i <= 9; i++) art_icon(i, 160 + (i - 1) * 140, 330, 96, C_INK);
    art_plane(160, 480, 90, -20, C_INK, C_RED);
    art_cloud(320, 480, 100, C_INK2);
    art_console(480, 480, 120, C_INK2);
    art_note(640, 480, 80, C_INK);
    art_checkbox(740, 450, 56, false, C_INK2);
    art_checkbox(830, 450, 56, true, C_INK);
    art_monogram(1000, 480, 44, "GD", C_INK, false, 0);
    art_monogram(1110, 480, 44, "MG", C_GREEN, false, 0);
    art_monogram(1220, 480, 44, "DB", C_RED, true, C_SLIP);
    art_chevron(1320, 480, 36, 4, C_INK);
    art_dotted_arc(120, 640, 700, 640, 90, 0, 1, 3, 14, C_INK2);
    float px, py, ang;
    art_arc_point(120, 640, 700, 640, 90, 0.55f, &px, &py, &ang);
    art_plane(px, py, 70, ang, C_INK, C_RED);
    ui_shadow(800, 620, 420, 200, 20, 28, 12, 60);
    ui_slip(800, 620, 420, 200, 20, 16, 720, 1000, C_SLIP);
    ui_dotted(1000, 640, 1000, 800, 2.5f, 13, C_RULE);
    ui_stamp_text(1450, 700, "3 PICKED", 44, F_LABEL, C_RED, -6);
    ui_postmark(1600, 520, 60, "ONLINE", "15 DEC", "PS4", C_INK2, -12, 190);
    ui_stamp_glyph(1500, 850, 60, SG_TICK, C_GREEN, -8);
    ui_stamp_glyph(1640, 850, 60, SG_BANG, C_OCHRE, 6);
    ui_stamp_glyph(1780, 850, 60, SG_QUESTION, C_BLUE, -4);
    ui_stamp_glyph(1500, 990, 40, SG_CROSS, C_DEEPRED, 5);
    ui_rrect(120, 900, 600, 76, 12, C_INK);
    ui_text(150, 914, "A selected row", 40, C_SLIP, F_SERIF_BOLD);
    ui_button_icon(800, 920, 34, BTN_CROSS, C_INK);
    ui_button_icon(850, 920, 34, BTN_CIRCLE, C_INK);
    ui_button_icon(900, 920, 34, BTN_SQUARE, C_INK);
    ui_button_icon(950, 920, 34, BTN_TRIANGLE, C_INK);
    ui_screenshot("gallery.ppm");
    return 0;
}
