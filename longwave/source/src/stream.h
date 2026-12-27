// Longwave - the stream engine: connects to a station, unpacks MP3, AAC or HLS, and feeds the speaker.
#pragma once

#include "common.h"

enum StreamState { ST_IDLE, ST_CONNECTING, ST_BUFFERING, ST_PLAYING, ST_RECONNECTING, ST_ERROR };

struct StreamInfo {
    StreamState state = ST_IDLE;
    std::string error;      // when state == ST_ERROR: a sentence for the screen
    std::string format;     // "MP3", "AAC", "HE-AAC", "HLS AAC" ...
    std::string title;      // now playing, from the stream's own metadata
    std::string name;       // the station's own name for itself (icy-name)
    int kbps = 0;           // measured bit rate of what arrives
    int rate = 0;           // sample rate of the audio
    int channels = 0;
    float buffer_s = 0;     // seconds queued
    int generation = 0;
};

void stream_init();
// Starts (or switches to) a station; returns at once. `buffer_ms`: how much to queue before the sound starts. `cc`: the station's
// country code, for song titles that are not UTF-8 (see to_utf8).
void stream_play(const std::string& url, bool hls, int buffer_ms, const std::string& cc = "");
void stream_stop();
StreamInfo stream_info();
// Pure helpers, public for the tests.
std::string stream_resolve_url(const std::string& base, const std::string& ref);
