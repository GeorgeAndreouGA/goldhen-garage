// Draws the print effects on one page, to look at them while tuning (host build only).
#include "../src/ui.h"
#include "../src/library.h"
#include "../src/platform.h"
#include <stdio.h>

int main()
{
    std::string err;
    if (!ui_init("assets/fonts", err)) { fprintf(stderr, "%s\n", err.c_str()); return 1; }
    ui_prepare_paper();
    ui_begin_frame();
    ui_blend(BL_MULTIPLY);
    ui_grain(true);
    ui_text_over(90, 60, "TALLY", 190, F_DISPLAY, INK_PINK, INK_BLUE, 7, 6);
    ui_text(100, 270, "hours, kept honestly", 54, INK_BLACK, F_HEAD_IT);
    ui_text(100, 340, "THIS WEEK  14.5 h  tracked since 9 Feb", 28, INK_BLACK, F_TYPE_BOLD, 0, 2);
    ui_text(100, 380, "Gravel & Gold  Moth Kingdom  Lanternfall", 26, INK_GREY, F_TYPE);
    ui_text(100, 420, "keep going!", 44, INK_BLUE, F_HAND);
    ui_highlighter(100, 500, 520, 46, INK_YELLOW, 235, 5);
    ui_text(112, 506, "Neon Paddock", 34, INK_BLACK, F_HEAD);
    ui_marker_circle(900, 540, 80, 46, 7, INK_PINK, 11);
    ui_text(870, 520, "31", 40, INK_BLACK, F_TYPE_BOLD);
    ui_marker_underline(100, 590, 400, 7, INK_PINK, 7);
    ui_marker_arrow(700, 640, 900, 580, 6, INK_BLUE, 3);
    ui_marker_check(1000, 600, 50, 8, INK_PINK, 4);
    ui_marker_cross(1100, 600, 44, 8, INK_BLUE, 4);
    ui_marker_tally(100, 660, 13, 70, 7, INK_BLACK, 9);
    ui_dots(1250, 60, 560, 160, 9, 15, INK_PINK, [](float x, float y) { return (x - 1250) / 560.0f; });
    ui_dots(1250, 240, 560, 120, 9, 75, INK_BLUE, [](float x, float y) { return 1 - (x - 1250) / 560.0f; });
    ui_blend(BL_NORMAL);
    int x = 1250, y = 400;
    const char* ids[] = {"CUSA90001", "CUSA90005", "CUSA90007", "CUSA90009"};
    for (int i = 0; i < 4; i++) {
        std::string p = library_icon_path(ids[i]);
        ui_card(x - 12 + (i % 2) * 300, y - 12 + (i / 2) * 300, 284, 284, (i % 2 ? 1.4f : -1.1f), C_CARD, i);
        ui_blend(BL_MULTIPLY);
        ui_halftone_draw(ui_halftone_load(p, 260, 0, 1), x + (i % 2) * 300, y + (i / 2) * 300);
        ui_blend(BL_NORMAL);
    }
    ui_blend(BL_MULTIPLY);
    ui_tape(1260, 400, 120, 36, -22, (INK_YELLOW & 0x00FFFFFFu) | (150u << 24), 1);
    ui_halftone_draw(ui_halftone_generate(7, 200, -3, 2), 100, 780);
    ui_halftone_draw(ui_halftone_load(library_icon_path("CUSA90002"), 200, 3, 2), 330, 780);
    ui_halftone_draw(ui_halftone_load(library_icon_path("CUSA90003"), 96, 0, 1), 560, 780);
    ui_halftone_draw(ui_halftone_load(library_icon_path("CUSA90004"), 96, 0, 1), 680, 780);
    ui_text_tilted(900, 900, "NO. 1", 54, F_HAND, INK_PINK, -6);
    ui_blend(BL_NORMAL);
    ui_registration(40, 40, 10, INK_BLACK);
    ui_registration(SCREEN_W - 40, SCREEN_H - 40, 10, INK_BLACK);
    ui_save_png("/tmp/gallery.png");
    return 0;
}
