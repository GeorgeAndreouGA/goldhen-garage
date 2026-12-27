// Longwave - sound output: a ring of 48 kHz stereo samples fed by the stream thread, played by a thread of its own,
// plus the sounds of the set itself (static between stations, key clicks).
#pragma once

#include <stdint.h>
#include <stddef.h>

// Opens the console's audio output and starts the playback thread. Safe to call twice. Returns false when the console
// gave no port (the app then runs silent, the screen still works).
bool audio_start();
bool audio_available();

// ---- producer side (the stream thread)
size_t audio_free_frames();
size_t audio_fill_frames();
// Appends `frames` stereo frames (interleaved S16, 48 kHz). The caller checks audio_free_frames() first.
void audio_push(const int16_t* stereo, size_t frames);
// Drops everything queued (station change).
void audio_flush();
// True while the ring is played; false = the speaker carries only static (or silence).
void audio_set_playing(bool on);
bool audio_playing();
// True once if the ring ran dry while playing since the last call.
bool audio_take_underrun();

// ---- the set
void audio_set_volume(float v);        // 0..1, perceptual
float audio_volume();
void audio_set_static(float level);    // 0 = none, 1 = the loudest static; fades smoothly
void audio_set_static_enabled(bool on); // the set-up switch: off = no static anywhere (tuning, connecting, a lost signal)
void audio_set_master(float gain);     // 0..1: the sleep timer's fade-out
void audio_click(float strength);      // a key or knob: a short mechanical tick
float audio_level();                   // 0..1 signal strength for the tuning eye
