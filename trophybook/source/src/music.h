// Trophy Book - calm background music, generated on the fly (no audio files in the package).
#pragma once
#include <stdint.h>

// Opens the console's audio output and starts the playback thread. Safe to call twice. On the desktop test build it does nothing.
bool music_start();
// Fades the music in or out. The thread keeps running (it just plays silence while off).
void music_set_enabled(bool on);
bool music_enabled();
// False when the console would not give us a sound output (the music then stays silent; nothing else is affected).
bool music_available();
// Renders `frames` stereo frames (interleaved S16, 48 kHz) of the tune. Used by the thread and by the desktop preview tool.
void music_render(int16_t* out, int frames);
// Length of one full loop of the tune, in seconds.
double music_loop_seconds();
