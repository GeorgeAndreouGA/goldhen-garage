#pragma once
#include <stdint.h>
bool musicStart();                       // opens the audio port and starts the music thread
void musicSetEnabled(bool on);           // fades the music in or out
bool musicEnabled();
void musicRender(int16_t *out, int frames); // 48 kHz stereo, used by the thread and the preview
