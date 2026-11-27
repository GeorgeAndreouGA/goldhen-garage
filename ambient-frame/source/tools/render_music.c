// Renders N seconds of a music style to a WAV file (desktop only).
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include "../src/music.h"
#include "../src/config.h"
Config g_cfg;
int main(int argc, char **argv) {
    if (argc < 4) { fprintf(stderr, "usage: render_music style seconds out.wav\n"); return 1; }
    int style = atoi(argv[1]); int secs = atoi(argv[2]);
    music_set_volume(100); music_set_style(style);
    FILE *f = fopen(argv[3], "wb");
    int frames = secs * 48000;
    int16_t *buf = malloc(frames * 4);
    for (int i = 0; i < frames; i += 256) music_render(buf + i * 2, 256);
    unsigned data = frames * 4, v;
    fwrite("RIFF", 1, 4, f); v = 36 + data; fwrite(&v, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f);
    v = 16; fwrite(&v, 4, 1, f); unsigned short s = 1; fwrite(&s, 2, 1, f); s = 2; fwrite(&s, 2, 1, f);
    v = 48000; fwrite(&v, 4, 1, f); v = 48000 * 4; fwrite(&v, 4, 1, f); s = 4; fwrite(&s, 2, 1, f); s = 16; fwrite(&s, 2, 1, f);
    fwrite("data", 1, 4, f); fwrite(&data, 4, 1, f); fwrite(buf, 4, frames, f); fclose(f);
    double sum = 0; int peak = 0;
    for (int i = 0; i < frames * 2; i++) { sum += (double)buf[i] * buf[i]; if (abs(buf[i]) > peak) peak = abs(buf[i]); }
    printf("%s: rms %.1f dBFS peak %.1f dBFS\n", music_style_name(style), 10 * log10(sum / (frames * 2) / (32768.0 * 32768)), 20 * log10(peak / 32768.0));
    return 0;
}
