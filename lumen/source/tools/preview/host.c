// Desktop preview: draws the app's screens with the real ui.c into PNGs.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ui.h"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"
uint32_t* back;
void say(const char* fmt, ...) { va_list ap; va_start(ap, fmt); vfprintf(stderr, fmt, ap); va_end(ap); fputc('\n', stderr); }
uint8_t* read_all(const char* path, size_t* size) {
    FILE* f = fopen(path, "rb"); if (!f) return NULL;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t* b = malloc(n + 1); fread(b, 1, n, f); fclose(f); b[n] = 0; *size = n; return b;
}
void save(const char* path) {
    uint8_t* rgb = malloc(SCREEN_W * SCREEN_H * 3);
    for (int i = 0; i < SCREEN_W * SCREEN_H; i++) { uint32_t p = back[i]; rgb[3*i] = p >> 16; rgb[3*i+1] = p >> 8; rgb[3*i+2] = p; }
    stbi_write_png(path, SCREEN_W, SCREEN_H, 3, rgb, SCREEN_W * 3); free(rgb); fprintf(stderr, "wrote %s\n", path);
}
void scenes(const char* out);   // scenes.c
int main(int argc, char** argv) {
    back = calloc(SCREEN_W * SCREEN_H, 4);
    ui_lang = LANG_EN;
    if (ui_init(argv[1])) { fprintf(stderr, "ui_init: %s\n", ui_error); return 1; }
    scenes(argv[2]);
    return 0;
}
