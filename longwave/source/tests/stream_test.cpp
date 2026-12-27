// Plays a URL through the real stream engine on the desktop and prints what happens (host test only).
//   stream_test URL [seconds] [buffer_ms]      LONGWAVE_WAV=out.wav records what the speaker would play
//   stream_test --switch MP3_URL AAC_URL       changes station while one is playing and checks what the screen is told
#include "../src/stream.h"
#include "../src/audio.h"
#include "../src/net.h"
#include "../src/platform.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static const char* state_name(StreamState s)
{
    switch (s) {
    case ST_IDLE: return "idle"; case ST_CONNECTING: return "connecting"; case ST_BUFFERING: return "buffering";
    case ST_PLAYING: return "playing"; case ST_RECONNECTING: return "reconnecting"; case ST_ERROR: return "ERROR";
    }
    return "?";
}

// After a change of station the screen must never be told that the OLD one is "playing" under the new one's number, and a
// station that has started must not fall straight back to "buffering" (a leftover from the station before).
static int switch_test(const char* a, const char* b)
{
    const char* url[2] = {a, b};
    const char* want[2] = {"MP3", "AAC"};
    int bad = 0;
    for (int round = 0; round < 6; round++) {
        stream_play(url[round & 1], false, 1500);
        const int gen = stream_info().generation;
        bool played = false;
        double t0 = now_s();
        while (now_s() - t0 < 1.5) {
            StreamInfo s = stream_info();
            if (s.generation != gen) { printf("FAIL the number changed by itself\n"); return 1; }
            if (s.state == ST_PLAYING) {
                if (!played && s.format != want[round & 1]) { printf("FAIL round %d: \"playing\" with format '%s', wanted %s\n", round, s.format.c_str(), want[round & 1]); bad++; break; }
                played = true;
            } else if (played) { printf("FAIL round %d: started, then fell back to %s\n", round, state_name(s.state)); bad++; break; }
            usleep(100);
        }
        if (!played) { printf("FAIL round %d: never played\n", round); bad++; }
    }
    printf(bad ? "switching FAILED\n" : "switching OK\n");
    return bad ? 1 : 0;
}

int main(int argc, char** argv)
{
    if (argc < 2) { fprintf(stderr, "usage: stream_test URL [seconds] [buffer_ms]\n"); return 2; }
    int secs = argc > 2 ? atoi(argv[2]) : 10;
    int buf = argc > 3 ? atoi(argv[3]) : 1500;
    std::string pem, err;
    read_text_file(getenv("LONGWAVE_CA") ? getenv("LONGWAVE_CA") : "assets/cacert.pem", pem);
    if (!net_load_ca(pem, err)) { fprintf(stderr, "CA: %s\n", err.c_str()); return 1; }
    platform_init(err);
    audio_start();
    audio_set_volume(1.0f);
    stream_init();
    if (!strcmp(argv[1], "--switch")) return argc > 3 ? switch_test(argv[2], argv[3]) : 2;
    stream_play(argv[1], getenv("HLS") != nullptr, buf, getenv("STATION_CC") ? getenv("STATION_CC") : "");
    for (int i = 0; i < secs * 4; i++) {
        sleep_ms(250);
        if (i % 4 == 3) {
            StreamInfo s = stream_info();
            printf("t=%2ds %-12s fmt=%-10s %dHz %dch %3dkbps buf=%.1fs level=%.2f title='%s' name='%s' %s\n", (i + 1) / 4, state_name(s.state), s.format.c_str(),
                   s.rate, s.channels, s.kbps, s.buffer_s, audio_level(), s.title.c_str(), s.name.c_str(), s.error.c_str());
            fflush(stdout);
        }
    }
    return 0;
}
