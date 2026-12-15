// Renders the background tune to a WAV file on the desktop: render_music out.wav [loops]
#include "../src/music.h"
#include <stdio.h>
#include <stdlib.h>
#include <vector>
#include <algorithm>
int main(int argc, char** argv)
{
    const char* path = argc > 1 ? argv[1] : "uplink-music.wav";
    int loops = argc > 2 ? atoi(argv[2]) : 1;
    const int SR = 48000;
    long frames = (long)(music_loop_seconds() * SR) * loops;
    std::vector<int16_t> pcm((size_t)frames * 2);
    music_set_enabled(true);
    for (long done = 0; done < frames;) {
        int n = (int)std::min<long>(1024, frames - done);   // same block size as the console thread
        music_render(pcm.data() + done * 2, n);
        done += n;
    }
    FILE* f = fopen(path, "wb");
    if (!f) return 1;
    uint32_t data_len = (uint32_t)(pcm.size() * 2), riff = 36 + data_len, sr = SR, br = SR * 4, fmt = 16;
    uint16_t pcmfmt = 1, ch = 2, align = 4, bits = 16;
    fwrite("RIFF", 1, 4, f); fwrite(&riff, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f); fwrite(&fmt, 4, 1, f);
    fwrite(&pcmfmt, 2, 1, f); fwrite(&ch, 2, 1, f); fwrite(&sr, 4, 1, f); fwrite(&br, 4, 1, f); fwrite(&align, 2, 1, f); fwrite(&bits, 2, 1, f);
    fwrite("data", 1, 4, f); fwrite(&data_len, 4, 1, f); fwrite(pcm.data(), 2, pcm.size(), f);
    fclose(f);
    fprintf(stderr, "wrote %s: %.1f s\n", path, (double)frames / SR);
    return 0;
}
