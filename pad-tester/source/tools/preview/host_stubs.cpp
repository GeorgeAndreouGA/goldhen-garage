// Desktop preview: renders a few frames with synthetic pad data to PNG so the
// layout can be checked without a console. Not part of the PS4 build.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "../../src/gfx.h"
#include "../../src/pad_api.h"

static uint32_t g_buf[SCREEN_W * SCREEN_H];
static int g_frames = 0;
static uint64_t g_t = 0;
static int g_menuFrame = -1;

extern "C" {
uint64_t sceKernelGetProcessTime(void) { return g_t; }
int sceKernelUsleep(unsigned) { return 0; }
int scePadInit(void) { return 0; }
int scePadOpen(int u, int, int, const void *) { return u == 1 ? 7 : 8; }
int scePadClose(int) { return 0; }
int scePadGetHandle(int, int, int) { return 7; }
int scePadRead(int h, PadData *d, int) {
    if (h != 7) { memset(d, 0, sizeof *d); return 1; }
    float t = g_frames / 60.f;
    memset(d, 0, sizeof *d);
    d->connected = 1;
    d->timestamp = g_t;
    d->lx = (uint8_t)(128 + 127 * cosf(t * 3)); d->ly = (uint8_t)(128 + 127 * sinf(t * 3));
    d->rx = 133; d->ry = 124;
    d->l2 = 180; d->r2 = 40;
    d->buttons = PAD_CROSS | PAD_L2 | PAD_UP | (g_frames > 3 ? PAD_R3 : 0);
    if (getenv("MENU")) d->buttons |= (g_frames > 10 && g_frames < 70) ? PAD_OPTIONS : 0;
    d->acceleration = {0.02f, 0.98f, -0.12f};
    d->angularVelocity = {0.01f, -0.3f, 1.2f};
    d->orientation = {0.1f, 0.2f, 0.0f, 0.97f};
    d->touchData.touchNum = 2;
    d->touchData.touch[0] = {(uint16_t)(400 + g_frames * 10), 300, 3, {}};
    d->touchData.touch[1] = {1500, 700, 4, {}};
    return 1;
}
int scePadReadState(int h, PadData *d) { return scePadRead(h, d, 1); }
int scePadGetControllerInformation(int, PadControllerInfo *i) {
    memset(i, 0, sizeof *i); i->pixelDensity = 44.86f; i->resX = 1920; i->resY = 943;
    i->deadZoneLeft = 13; i->deadZoneRight = 13; i->connectedCount = 1; i->connected = 1; return 0;
}
int scePadSetLightBar(int, const PadColor *) { return 0; }
int scePadResetLightBar(int) { return 0; }
int scePadSetVibration(int, const PadVibration *) { return 0; }
int scePadResetOrientation(int) { return 0; }
int scePadSetMotionSensorState(int, bool) { return 0; }
int scePadSetTiltCorrectionState(int, bool) { return 0; }
int scePadSetAngularVelocityDeadbandState(int, bool) { return 0; }
int sceUserServiceInitialize(const void *) { return 0; }
int sceUserServiceGetLoginUserIdList(UserIdList *l) { l->userId[0] = 1; l->userId[1] = 2; l->userId[2] = -1; l->userId[3] = -1; return 0; }
int sceUserServiceGetUserName(int u, char *n, size_t sz) { snprintf(n, sz, u == 1 ? "george" : "Player2"); return 0; }
int sceSystemServiceHideSplashScreen(void) { return 0; }
}

bool videoInit() { return true; }
uint32_t *videoBackBuffer() { return g_buf; }
void videoFlip() {
    g_frames++; g_t += 16667;
    if (g_frames == 90) {
        FILE *f = fopen(getenv("OUT") ? getenv("OUT") : "preview.ppm", "wb");
        fprintf(f, "P6 %d %d 255\n", SCREEN_W, SCREEN_H);
        for (int i = 0; i < SCREEN_W * SCREEN_H; i++) { uint8_t p[3] = {(uint8_t)(g_buf[i] >> 16), (uint8_t)(g_buf[i] >> 8), (uint8_t)g_buf[i]}; fwrite(p, 1, 3, f); }
        fclose(f); exit(0);
    }
}
