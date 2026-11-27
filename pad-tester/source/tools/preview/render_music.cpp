// Renders 60 s of the in-app music to a WAV for listening on a PC.
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include "../../src/music.h"
int main(int argc, char **argv) {
    const int sr = 48000, secs = argc > 2 ? atoi(argv[2]) : 60, n = sr * secs;
    int16_t *buf = (int16_t *)malloc(n * 4);
    for (int i = 0; i < n; i += 256) musicRender(buf + i * 2, 256);
    FILE *f = fopen(argc > 1 ? argv[1] : "music.wav", "wb");
    uint32_t dsz = n * 4, rsz = 36 + dsz, fmt = 16, rate = sr, br = sr * 4; uint16_t pcm = 1, chn = 2, ba = 4, bits = 16;
    fwrite("RIFF", 1, 4, f); fwrite(&rsz, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f); fwrite(&fmt, 4, 1, f);
    fwrite(&pcm, 2, 1, f); fwrite(&chn, 2, 1, f); fwrite(&rate, 4, 1, f); fwrite(&br, 4, 1, f);
    fwrite(&ba, 2, 1, f); fwrite(&bits, 2, 1, f); fwrite("data", 1, 4, f); fwrite(&dsz, 4, 1, f);
    fwrite(buf, 4, n, f); fclose(f);
    int peak = 0; long long sum = 0;
    for (int i = 0; i < n * 2; i++) { int v = abs(buf[i]); if (v > peak) peak = v; sum += (long long)buf[i] * buf[i]; }
    printf("peak %d  rms %.0f\n", peak, __builtin_sqrt((double)sum / (n * 2)));
}
