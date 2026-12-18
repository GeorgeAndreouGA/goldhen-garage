// Renders the tune to a WAV file on the desktop: tools/render_music out.wav [loops]
#include "../src/music.h"
#include <stdio.h>
#include <stdlib.h>
#include <vector>

int main(int argc, char** argv)
{
    const char* path = argc > 1 ? argv[1] : "trophybook-music.wav";
    int loops = argc > 2 ? atoi(argv[2]) : 1;
    int frames = (int)(music_loop_seconds() * 48000) * loops;
    std::vector<int16_t> pcm((size_t)frames * 2);
    for (int i = 0; i < frames; i += 1024) music_render(&pcm[(size_t)i * 2], i + 1024 <= frames ? 1024 : frames - i);
    FILE* f = fopen(path, "wb");
    if (!f) return 1;
    uint32_t data = (uint32_t)pcm.size() * 2, riff = 36 + data, rate = 48000, brate = 48000 * 4, fmt = 16;
    uint16_t pcmfmt = 1, ch = 2, align = 4, bits = 16;
    fwrite("RIFF", 1, 4, f); fwrite(&riff, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f); fwrite(&fmt, 4, 1, f);
    fwrite(&pcmfmt, 2, 1, f); fwrite(&ch, 2, 1, f); fwrite(&rate, 4, 1, f); fwrite(&brate, 4, 1, f); fwrite(&align, 2, 1, f); fwrite(&bits, 2, 1, f);
    fwrite("data", 1, 4, f); fwrite(&data, 4, 1, f); fwrite(pcm.data(), 2, pcm.size(), f);
    fclose(f);
    printf("wrote %s: %.1f s\n", path, (double)frames / 48000);
    return 0;
}
