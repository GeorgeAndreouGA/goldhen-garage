// Plays a URL through the real stream engine on the desktop and prints what happens (host test only).
//   stream_test URL [seconds] [buffer_ms]      LONGWAVE_WAV=out.wav records what the speaker would play
#include "../src/stream.h"
#include "../src/audio.h"
#include "../src/net.h"
#include "../src/platform.h"
#include <stdio.h>
#include <stdlib.h>

static const char* state_name(StreamState s)
{
    switch (s) {
    case ST_IDLE: return "idle"; case ST_CONNECTING: return "connecting"; case ST_BUFFERING: return "buffering";
    case ST_PLAYING: return "playing"; case ST_RECONNECTING: return "reconnecting"; case ST_ERROR: return "ERROR";
    }
    return "?";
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
    stream_play(argv[1], getenv("HLS") != nullptr, buf);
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
