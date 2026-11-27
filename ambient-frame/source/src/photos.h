#pragma once
#include "gfx.h"

// Background photo fetcher. One thread downloads, decodes and prepares the
// next full-screen slide while the current one is shown.

void photos_start(void);
// Take the prepared slide if there is one (returns 1). Caller owns *img.
int  photos_take(Image **img, char *credit, int credit_sz);
// Drop queued photos, e.g. after the source changed.
void photos_reset(void);
// Human readable status ("" when everything is fine).
void photos_status(char *out, int sz);
