#pragma once
#include <stdint.h>

// Background music: procedurally generated ambient styles (no recordings,
// so nothing to license) plus the user's own MP3/WAV files.

int         music_style_count(void);          // includes "Off" (0) and "My music" (last)
const char *music_style_name(int style);
void        music_start(void);                // starts the audio thread
void        music_set_style(int style);
void        music_set_volume(int vol);        // 0..100
void        music_now_playing(char *out, int sz);   // track name for "My music"

// Used by the audio thread, and by the desktop build to render previews.
void        music_render(int16_t *interleaved, int frames);
