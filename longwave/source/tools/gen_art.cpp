// Longwave art generator (desktop only). Paints the two cabinet fronts and writes them as PPM pictures; tools/gen_art.sh turns them
// into the JPEGs that ship in assets/. Usage: gen_art <font dir> <output dir>
#include "../src/art.h"
#include <stdio.h>
#include <time.h>

static bool write_ppm(const Layer& L, const std::string& path)
{
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) return false;
    fprintf(f, "P6\n%d %d\n255\n", SCREEN_W, SCREEN_H);
    std::vector<unsigned char> row((size_t)SCREEN_W * 3);
    for (int y = 0; y < SCREEN_H; y++) {
        for (int x = 0; x < SCREEN_W; x++) {
            uint32_t p = L[(size_t)y * SCREEN_W + x];
            row[x * 3] = (p >> 16) & 255; row[x * 3 + 1] = (p >> 8) & 255; row[x * 3 + 2] = p & 255;
        }
        fwrite(row.data(), 1, row.size(), f);
    }
    fclose(f);
    return true;
}

int main(int argc, char** argv)
{
    if (argc < 3) { fprintf(stderr, "usage: gen_art <font dir> <output dir>\n"); return 1; }
    std::string err;
    if (!ui_init(argv[1], err)) { fprintf(stderr, "%s\n", err.c_str()); return 1; }
    std::string out = argv[2];
    clock_t t0 = clock();
    Layer tuner = ui_new_layer();
    art_paint_tuner(tuner);
    fprintf(stderr, "tuner painted in %.1f s\n", (double)(clock() - t0) / CLOCKS_PER_SEC);
    write_ppm(tuner, out + "/tuner.ppm");
    t0 = clock();
    Layer book = ui_new_layer();
    art_paint_book(book);
    fprintf(stderr, "book painted in %.1f s\n", (double)(clock() - t0) / CLOCKS_PER_SEC);
    write_ppm(book, out + "/book.ppm");
    Layer icon = ui_new_layer();
    art_paint_icon(icon);
    write_ppm(icon, out + "/icon.ppm");
    return 0;
}
