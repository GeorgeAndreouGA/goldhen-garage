// Draws the look on its own (backdrops, a few stamps, seals, slips) so it can be judged before any screen exists.
#include "../src/album.h"
#include "../src/platform.h"
#include "../src/timeutil.h"
#include <stdio.h>
#include <stdlib.h>

int main(int argc, char** argv)
{
    std::string err;
    const char* assets = getenv("TROPHYBOOK_ASSETS") ? getenv("TROPHYBOOK_ASSETS") : "assets";
    if (!ui_init(path_join(assets, "fonts"), err)) { printf("ui: %s\n", err.c_str()); return 1; }
    time_set_utc_offset(0);
    auto users = trophy_list_users();
    std::string e;
    trophy_load(users[0], e);
    TrophySet& set = users[0].sets[0];
    double t0 = ui_time();
    auto spread = album_make_spread();
    printf("spread: %.2f s\n", ui_time() - t0);
    t0 = ui_time();
    auto cover = album_make_cover();
    printf("cover: %.2f s\n", ui_time() - t0);
    ui_set_backdrop(&cover);
    ui_begin_frame();
    ui_save_png("/tmp/tb-cover.png");
    ui_set_backdrop(&spread);
    ui_begin_frame();
    int S = 176, p = stamp_pic_size(S);
    for (int row = 0; row < 3; row++) {
        draw_pocket(1000, 150 + row * 272, 800, S + 40);
        for (int c = 0; c < 4; c++) {
            int i = row * 4 + c;
            const Trophy& t = set.t[i];
            const Img* pic = trophy_picture(set, t.id, p);
            StampLook lk;
            lk.grade = t.grade;
            lk.state = t.earned ? ST_EARNED : (t.hidden ? ST_SECRET : ST_MISSING);
            lk.when = t.when; lk.seed = 100 + i; lk.index = i + 1;
            lk.selected = (i == 5); lk.wanted = (i == 7 || i == 9); lk.fresh = (i == 2);
            draw_stamp(1020 + c * 196, 168 + row * 272, S, pic, lk);
        }
        draw_strip(1000, 150 + row * 272, 800, S + 40);
    }
    draw_seal(200, 300, 38, G_PLATINUM, "1", 30);
    draw_seal(300, 300, 38, G_GOLD, "4", 30);
    draw_seal(400, 300, 38, G_SILVER, "11", 30);
    draw_seal(500, 300, 38, G_BRONZE, "20", 30);
    draw_perf_meter(120, 380, 700, 44, 0.62);
    ui_text_foil(120, 100, "Lantern Hollow", 56, F_BODY_B, 0);
    page_caps(120, 190, "THE DROWNED QUARTER", 28, C_IVORY_DIM, 5);
    draw_rule(120, 820, 240);
    draw_slip(130, 480, 420, 150, -1.5f);
    ui_text(150, 500, "Carry the Ferryman", 36, C_INK, F_BODY_B);
    ui_text(150, 560, "Collect 25 moth.", 28, C_INK_SOFT, F_BODY_IT);
    draw_tape(340, 478, 120, 30, -3);
    draw_qr(620, 480, 200, "https://www.google.com/search?q=lantern+hollow+carry+the+ferryman+trophy+guide");
    draw_hints({{BTN_CROSS, "want"}, {BTN_SQUARE, "note"}, {BTN_TRIANGLE, "filter"}, {BTN_CIRCLE, "back"}});
    ui_save_png("/tmp/tb-spread.png");
    printf("done\n");
    return 0;
}
