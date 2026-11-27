// PS4 Pad Tester - live controller diagnostics for jailbroken PS4 (GoldHEN / OpenOrbis).
// Shows sticks (drift, deadzone, range), buttons, analog triggers, touchpad,
// motion sensors, and lets you drive the light bar and rumble motors.

#include <sys/types.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <algorithm>
#include <stdint.h>
#ifdef HOST_PREVIEW
#include <stdlib.h>
extern "C" uint64_t sceKernelGetProcessTime(void);
extern "C" int sceKernelUsleep(unsigned);
#else
#include <orbis/libkernel.h>
#endif

#include "gfx.h"
#include "pad_api.h"
#include "music.h"

// ---------------------------------------------------------------- palette
// Warm near-black with one signal colour, like bench test gear.
static const uint32_t C_BG = RGB(17, 17, 19);
static const uint32_t C_SURF = RGB(30, 31, 35);
static const uint32_t C_SURF2 = RGB(40, 41, 46);
static const uint32_t C_LINE = RGB(44, 45, 50);
static const uint32_t C_INK = RGB(236, 232, 224);
static const uint32_t C_MUTED = RGB(140, 138, 132);
static const uint32_t C_FAINT = RGB(78, 78, 82);
static const uint32_t C_ACCENT = RGB(255, 176, 32);
static const uint32_t C_RED = RGB(255, 96, 80);
static const uint32_t C_BLUE = RGB(122, 162, 214);

// ---------------------------------------------------------------- state
#define MAX_SLOTS 4
#define REACH_BUCKETS 72
#define TRAIL 48
#define TGRID_W 32
#define TGRID_H 16
#define HIST 240

struct StickStats {
    float reach[REACH_BUCKETS];
    int trailX[TRAIL], trailY[TRAIL];
    int trailPos = 0;
    float centerX = 127.5f, centerY = 127.5f;
    float maxRestOffset = 0;
};

enum LightMode { LIGHT_DEFAULT, LIGHT_RED, LIGHT_GREEN, LIGHT_BLUE, LIGHT_WHITE, LIGHT_DIM, LIGHT_CYCLE, LIGHT_COUNT };
static const char *kLightNames[] = { "System", "Red", "Green", "Blue", "White", "Dim", "Cycle" };

enum RumbleMode { RUMBLE_OFF, RUMBLE_TRIGGERS, RUMBLE_LARGE, RUMBLE_SMALL, RUMBLE_BOTH, RUMBLE_PULSE, RUMBLE_COUNT };
static const char *kRumbleNames[] = { "Off", "Triggers drive it", "Heavy motor", "Light motor", "Both, half power", "Pulse" };

struct Slot {
    bool used = false;
    int userId = -1;
    char name[32] = {};
    int handle = -1;
    int openErr = 0;

    PadData cur = {};
    PadControllerInfo info = {};
    int infoErr = 0;
    bool connected = false;

    uint32_t prevButtons = 0;
    uint32_t seenButtons = 0;
    uint32_t pressCount[32] = {};

    StickStats ls, rs;
    int l2DigitalAt = -1, r2DigitalAt = -1;
    int l2Max = 0, r2Max = 0;

    bool motionSeen = false;
    bool touchSeen = false;
    uint8_t touchGrid[TGRID_H][TGRID_W] = {};
    int lastTouchX[2] = {-1, -1}, lastTouchY[2] = {-1, -1};

    uint64_t rateWindowStart = 0;
    int rateSamples = 0;
    int rateHz = 0;
    bool readFallback = false;

    int dzL = 13, dzR = 13;
    int lightMode = LIGHT_DEFAULT;
    int lightErr = 0;
    PadColor lightColor = {0, 0, 0, 255};
    int rumbleMode = RUMBLE_OFF;
    PadVibration vib = {0, 0};
    PadVibration vibSent = {0, 0};
    int vibErr = 0;
    bool motionOn = true;
    int motionErr = 0;

    uint64_t lastActivity = 0;
    float hist[6][HIST] = {}; // gyro xyz, accel xyz, one sample per frame
    int histPos = 0;
};

static Slot g_slots[MAX_SLOTS];
static int g_active = -1;
static uint64_t g_now = 0;
static int g_frame = 0;

static void resetStats(Slot &s) {
    s.seenButtons = 0;
    memset(s.pressCount, 0, sizeof s.pressCount);
    for (StickStats *st : {&s.ls, &s.rs}) {
        memset(st->reach, 0, sizeof st->reach);
        for (int i = 0; i < TRAIL; i++) st->trailX[i] = st->trailY[i] = -1;
        st->maxRestOffset = 0;
    }
    s.l2DigitalAt = s.r2DigitalAt = -1;
    s.l2Max = s.r2Max = 0;
    s.motionSeen = s.touchSeen = false;
    memset(s.touchGrid, 0, sizeof s.touchGrid);
}

// ---------------------------------------------------------------- pad management
static void applyMotion(Slot &s) {
    s.motionErr = scePadSetMotionSensorState(s.handle, s.motionOn);
    scePadSetTiltCorrectionState(s.handle, false);
    scePadSetAngularVelocityDeadbandState(s.handle, false); // show raw gyro noise
}

static void openSlot(Slot &s, int userId) {
    s = Slot();
    s.used = true;
    s.userId = userId;
    if (sceUserServiceGetUserName(userId, s.name, sizeof s.name) != 0) snprintf(s.name, sizeof s.name, "User %d", userId);
    int h = scePadOpen(userId, 0, 0, nullptr);
    if (h < 0 && (uint32_t)h == 0x80920004u) h = scePadGetHandle(userId, 0, 0); // already opened
    if (h < 0) { s.openErr = h; s.handle = -1; return; }
    s.handle = h;
    s.infoErr = scePadGetControllerInformation(h, &s.info);
    if (s.infoErr == 0) {
        if (s.info.deadZoneLeft) s.dzL = s.info.deadZoneLeft;
        if (s.info.deadZoneRight) s.dzR = s.info.deadZoneRight;
    }
    applyMotion(s);
    resetStats(s);
    s.rateWindowStart = g_now;
}

static void refreshUsers() {
    UserIdList list;
    for (int i = 0; i < 4; i++) list.userId[i] = -1;
    if (sceUserServiceGetLoginUserIdList(&list) != 0) return;

    // close slots whose user logged out
    for (Slot &s : g_slots) {
        if (!s.used) continue;
        bool still = false;
        for (int i = 0; i < 4; i++) if (list.userId[i] == s.userId) still = true;
        if (!still) {
            if (s.handle >= 0) scePadClose(s.handle);
            s = Slot();
        }
    }
    // open slots for new users
    for (int i = 0; i < 4; i++) {
        int uid = list.userId[i];
        if (uid == -1 || uid == 0xFF) continue;
        bool have = false;
        for (Slot &s : g_slots) if (s.used && s.userId == uid) have = true;
        if (have) continue;
        for (Slot &s : g_slots) if (!s.used) { openSlot(s, uid); break; }
    }
}

static void trackStick(StickStats &st, int x, int y, bool &moved) {
    float nx = (x - 127.5f) / 127.5f, ny = (y - 127.5f) / 127.5f;
    float r = sqrtf(nx * nx + ny * ny);
    float a = atan2f(ny, nx);
    int b = (int)((a + (float)M_PI) / (2 * (float)M_PI) * REACH_BUCKETS) % REACH_BUCKETS;
    if (r > 0.5f && r > st.reach[b]) st.reach[b] = r;
    int last = (st.trailPos + TRAIL - 1) % TRAIL;
    if (st.trailX[last] < 0 || abs(st.trailX[last] - x) + abs(st.trailY[last] - y) > 2) {
        st.trailX[st.trailPos] = x; st.trailY[st.trailPos] = y;
        st.trailPos = (st.trailPos + 1) % TRAIL;
    }
    if (st.trailX[last] >= 0 && abs(st.trailX[last] - x) + abs(st.trailY[last] - y) > 10) moved = true;
}

static void processSample(Slot &s, const PadData &d) {
    bool moved = false;
    uint32_t pressed = d.buttons & ~s.prevButtons;
    for (int b = 0; b < 32; b++) if (pressed & (1u << b)) s.pressCount[b]++;
    s.seenButtons |= d.buttons & ~PAD_INTERCEPTED;
    if (d.buttons != s.prevButtons) moved = true;
    s.prevButtons = d.buttons;

    trackStick(s.ls, d.lx, d.ly, moved);
    trackStick(s.rs, d.rx, d.ry, moved);

    if ((d.buttons & PAD_L2) && (s.l2DigitalAt < 0 || d.l2 < s.l2DigitalAt)) s.l2DigitalAt = d.l2;
    if ((d.buttons & PAD_R2) && (s.r2DigitalAt < 0 || d.r2 < s.r2DigitalAt)) s.r2DigitalAt = d.r2;
    s.l2Max = std::max<int>(s.l2Max, d.l2);
    s.r2Max = std::max<int>(s.r2Max, d.r2);
    if (d.l2 > 20 || d.r2 > 20) moved = true;

    const PadVec3 &ac = d.acceleration, &gy = d.angularVelocity;
    if (ac.x != 0 || ac.y != 0 || ac.z != 0 || gy.x != 0 || gy.y != 0 || gy.z != 0) s.motionSeen = true;

    int rx = s.info.resX ? s.info.resX : 1920, ry = s.info.resY ? s.info.resY : 943;
    int n = std::min<int>(d.touchData.touchNum, 2);
    if (n > 0) { s.touchSeen = true; moved = true; }
    for (int i = 0; i < n; i++) {
        int gx = d.touchData.touch[i].x * TGRID_W / rx, gyy = d.touchData.touch[i].y * TGRID_H / ry;
        if (gx >= 0 && gx < TGRID_W && gyy >= 0 && gyy < TGRID_H) s.touchGrid[gyy][gx] = 1;
    }
    if (moved) s.lastActivity = g_now;
}

static void pollSlot(Slot &s) {
    if (!s.used || s.handle < 0) return;
    static PadData buf[64];
    int n = s.readFallback ? -1 : scePadRead(s.handle, buf, 64);
    if (n < 0) {
        s.readFallback = true;
        if (scePadReadState(s.handle, &buf[0]) != 0) { s.connected = false; return; }
        n = 1;
    }
    if (n == 0) { s.connected = s.cur.connected; }
    else {
        std::sort(buf, buf + n, [](const PadData &a, const PadData &b) { return a.timestamp < b.timestamp; });
        for (int i = 0; i < n; i++) if (buf[i].connected) processSample(s, buf[i]);
        s.cur = buf[n - 1];
        s.connected = s.cur.connected;
        s.rateSamples += n;
    }
    const PadVec3 &gv = s.cur.angularVelocity, &av = s.cur.acceleration;
    float v6[6] = { gv.x, gv.y, gv.z, av.x, av.y, av.z };
    for (int k = 0; k < 6; k++) s.hist[k][s.histPos] = v6[k];
    s.histPos = (s.histPos + 1) % HIST;
    if (g_now - s.rateWindowStart >= 1000000) {
        s.rateHz = s.readFallback ? 0 : s.rateSamples;
        s.rateSamples = 0;
        s.rateWindowStart = g_now;
        s.infoErr = scePadGetControllerInformation(s.handle, &s.info); // refresh once a second
    }
}

// ---------------------------------------------------------------- outputs
static PadColor hsv(float h) {
    float r = fabsf(h * 6 - 3) - 1, g = 2 - fabsf(h * 6 - 2), b = 2 - fabsf(h * 6 - 4);
    auto c = [](float v) { return (uint8_t)(std::min(1.f, std::max(0.f, v)) * 255); };
    return { c(r), c(g), c(b), 255 };
}

static void updateOutputs(Slot &s) {
    if (s.handle < 0) return;
    // light bar
    if (s.lightMode == LIGHT_CYCLE) {
        if (g_frame % 3 == 0) {
            s.lightColor = hsv((g_frame % 360) / 360.f);
            s.lightErr = scePadSetLightBar(s.handle, &s.lightColor);
        }
    }
    // rumble
    PadVibration v = {0, 0};
    switch (s.rumbleMode) {
    case RUMBLE_TRIGGERS: v.largeMotor = s.cur.l2; v.smallMotor = s.cur.r2; break;
    case RUMBLE_LARGE: v.largeMotor = 255; break;
    case RUMBLE_SMALL: v.smallMotor = 255; break;
    case RUMBLE_BOTH: v.largeMotor = 128; v.smallMotor = 128; break;
    case RUMBLE_PULSE: if ((g_now / 250000) % 2 == 0) { v.largeMotor = 200; v.smallMotor = 200; } break;
    }
    s.vib = v;
    if (v.largeMotor != s.vibSent.largeMotor || v.smallMotor != s.vibSent.smallMotor) {
        s.vibErr = scePadSetVibration(s.handle, &v);
        s.vibSent = v;
    }
}

static void setLightMode(Slot &s, int mode) {
    static const PadColor fixed[] = { {0,0,0,255}, {255,0,0,255}, {0,255,0,255}, {0,0,255,255}, {255,255,255,255}, {16,16,16,255} };
    s.lightMode = mode;
    if (mode == LIGHT_DEFAULT) { s.lightErr = scePadResetLightBar(s.handle); s.lightColor = {0, 0, 0, 255}; }
    else if (mode != LIGHT_CYCLE) { s.lightColor = fixed[mode]; s.lightErr = scePadSetLightBar(s.handle, &s.lightColor); }
}

static void stopOutputs(Slot &s) {
    if (s.handle < 0) return;
    PadVibration z = {0, 0};
    scePadSetVibration(s.handle, &z);
    s.vibSent = z;
    scePadResetLightBar(s.handle);
}

// ---------------------------------------------------------------- menu
enum MenuItem { MI_MUSIC, MI_LIGHT, MI_RUMBLE, MI_DZL, MI_DZR, MI_MOTION, MI_CALIBRATE, MI_RESET_ORIENT, MI_RESET_STATS, MI_CLOSE, MI_COUNT };
static bool g_menuOpen = false;
static int g_menuSel = 0;
static uint64_t g_optionsDownAt = 0;
static bool g_optionsLatched = false;

static void menuInput(Slot &s, uint32_t pressedEdge) {
    if (pressedEdge & PAD_UP) g_menuSel = (g_menuSel + MI_COUNT - 1) % MI_COUNT;
    if (pressedEdge & PAD_DOWN) g_menuSel = (g_menuSel + 1) % MI_COUNT;
    int dir = (pressedEdge & PAD_RIGHT) ? 1 : (pressedEdge & PAD_LEFT) ? -1 : 0;
    bool ok = pressedEdge & PAD_CROSS;
    if (pressedEdge & PAD_CIRCLE) { g_menuOpen = false; return; }
    switch (g_menuSel) {
    case MI_MUSIC: if (dir || ok) musicSetEnabled(!musicEnabled()); break;
    case MI_LIGHT: if (dir || ok) setLightMode(s, (s.lightMode + (dir ? dir : 1) + LIGHT_COUNT) % LIGHT_COUNT); break;
    case MI_RUMBLE: if (dir || ok) s.rumbleMode = (s.rumbleMode + (dir ? dir : 1) + RUMBLE_COUNT) % RUMBLE_COUNT; break;
    case MI_DZL: s.dzL = std::min(100, std::max(0, s.dzL + dir)); break;
    case MI_DZR: s.dzR = std::min(100, std::max(0, s.dzR + dir)); break;
    case MI_MOTION: if (dir || ok) { s.motionOn = !s.motionOn; applyMotion(s); } break;
    case MI_CALIBRATE:
        if (ok) {
            s.ls.centerX = s.cur.lx; s.ls.centerY = s.cur.ly;
            s.rs.centerX = s.cur.rx; s.rs.centerY = s.cur.ry;
        }
        break;
    case MI_RESET_ORIENT: if (ok) scePadResetOrientation(s.handle); break;
    case MI_RESET_STATS: if (ok) resetStats(s); break;
    case MI_CLOSE: if (ok) g_menuOpen = false; break;
    }
}

// ---------------------------------------------------------------- layout
static Gfx G;
static uint32_t *g_static = nullptr; // pre-rendered layer: background, pad body, frames, labels

static const float PAD_CX = 960, PAD_CY = 400;
static const float LSC_X = 300, RSC_X = 1620, SC_Y = 390, SC_R = 150; // stick scopes
static const int MOT_X = 64, MOT_W = 1016, GYRO_Y = 762, ACC_Y = 900, MOT_H = 96;
static const int DEV_X = 1380, DEV_R = 1856, DEV_Y = 716;

struct Btn { uint32_t mask; float x, y, w, h; int kind; }; // kind: 0 rrect, 1 face circle
enum FaceGlyph { G_NONE, G_TRI, G_CIRC, G_CROSS, G_SQR };

static void label(float x, float y, const char *s, uint32_t c = C_MUTED) { G.text(x, y, s, F_LABEL, c, 2.2f); }
static void labelCentered(float cx, float y, const char *s, uint32_t c = C_MUTED) {
    G.text(cx - Gfx::measure(s, F_LABEL, 2.2f) / 2.f, y, s, F_LABEL, c, 2.2f);
}

// pad silhouette: body + two grips, smooth-unioned
static float smin(float a, float b, float k) {
    float h = std::max(k - fabsf(a - b), 0.f) / k;
    return std::min(a, b) - h * h * k * 0.25f;
}
static float capsule(float px, float py, float ax, float ay, float bx, float by, float r) {
    float dx = bx - ax, dy = by - ay;
    float t = std::min(1.f, std::max(0.f, ((px - ax) * dx + (py - ay) * dy) / (dx * dx + dy * dy)));
    return hypotf(px - ax - t * dx, py - ay - t * dy) - r;
}
static float padShape(float px, float py) {
    float bx = fabsf(px - PAD_CX) - (330 - 105), by = fabsf(py - (PAD_CY - 35)) - (105 - 105);
    float body = hypotf(std::max(bx, 0.f), std::max(by, 0.f)) + std::min(std::max(bx, by), 0.f) - 105;
    float gl = capsule(px, py, PAD_CX - 250, PAD_CY + 10, PAD_CX - 296, PAD_CY + 160, 80);
    float gr = capsule(px, py, PAD_CX + 250, PAD_CY + 10, PAD_CX + 296, PAD_CY + 160, 80);
    return smin(body, smin(gl, gr, 30), 40);
}

static void scopeBezel(float cx, float cy, const char *name) {
    labelCentered(cx, cy - SC_R - 58, name);
    G.fillCircle(cx, cy, SC_R, RGB(21, 21, 24));
    G.strokeCircle(cx, cy, SC_R, 1.5f, C_LINE);
    for (int i = 0; i < 72; i++) { // bezel ticks every 5 degrees, longer every 45
        float a = i * 6.2831853f / 72;
        float len = (i % 9 == 0) ? 12 : 5;
        float c = cosf(a), s = sinf(a);
        G.line(cx + c * (SC_R + 6), cy + s * (SC_R + 6), cx + c * (SC_R + 6 + len), cy + s * (SC_R + 6 + len), 1.2f,
               i % 9 == 0 ? C_FAINT : C_LINE);
    }
    G.line(cx - 8, cy, cx + 8, cy, 1, C_FAINT);
    G.line(cx, cy - 8, cx, cy + 8, 1, C_FAINT);
}

static void buildStatic() {
    G.fb = g_static;
    G.clear(C_BG);
    // soft vignette lift behind the pad
    for (int y = 120; y < 660; y++)
        for (int x = 520; x < 1400; x++) {
            float d = hypotf((x - PAD_CX) / 440.f, (y - PAD_CY) / 270.f);
            if (d < 1) G.blend(x, y, RGB(28, 28, 31), (1 - d) * 0.6f);
        }
    // top bar
    G.text(64, 38, "padtester", F_TITLE, C_INK);
    G.text(64 + Gfx::measure("padtester", F_TITLE) + 12, 52, "1.0", F_LABEL, C_FAINT, 1);
    G.rect(64, 104, 1792, 1, C_LINE);

    // pad silhouette
    for (int y = 180; y < 680; y++)
        for (int x = 560; x < 1360; x++) {
            float d = padShape(x + 0.5f, y + 0.5f);
            if (d < 1.5f) {
                float fill = std::min(1.f, std::max(0.f, 0.5f - d));
                // light from above: slightly lighter top edge
                uint32_t col = mix(C_SURF, RGB(36, 37, 42), (PAD_CY + 60 - y) / 300.f);
                G.blend(x, y, col, fill);
                float edge = std::min(1.f, std::max(0.f, 1.f - fabsf(d + 0.75f)));
                if (edge > 0) G.blend(x, y, RGB(64, 65, 72), edge);
            }
        }
    // touchpad well, sticks wells, PS button, share/options
    G.fillRRect(PAD_CX - 150, 270, 300, 122, 14, RGB(36, 37, 42));
    G.strokeRRect(PAD_CX - 150, 270, 300, 122, 14, 1.2f, RGB(62, 63, 70));
    for (float sx : {PAD_CX - 120, PAD_CX + 120}) {
        G.fillCircle(sx, 450, 54, RGB(20, 20, 23));
        G.strokeCircle(sx, 450, 54, 1.2f, RGB(56, 57, 63));
    }
    G.strokeCircle(PAD_CX, 452, 14, 1.5f, C_FAINT);
    G.fillRRect(PAD_CX - 178, 286, 12, 30, 6, RGB(48, 49, 54));   // share (system only)
    G.fillRRect(PAD_CX + 166, 286, 12, 30, 6, RGB(48, 49, 54));   // options base

    // scopes
    scopeBezel(LSC_X, SC_Y, "LEFT STICK");
    scopeBezel(RSC_X, SC_Y, "RIGHT STICK");

    // motion
    G.rect(64, 690, 1792, 1, C_LINE);
    label(MOT_X, DEV_Y - 8, "MOTION");
    for (int k = 0; k < 2; k++) {
        int y = k ? ACC_Y : GYRO_Y;
        G.rect(MOT_X, y + MOT_H / 2, MOT_W, 1, C_LINE);
        G.rect(MOT_X, y, 1, MOT_H, C_LINE);
        G.text(MOT_X + 12, y - 2, k ? "accel  g" : "gyro  rad/s", F_LABEL, C_FAINT, 1);
    }
    // device
    label(DEV_X, DEV_Y - 8, "DEVICE");
    G.rect(1320, 716, 1, 280, C_LINE);
}

// ---------------------------------------------------------------- dynamic parts
static void drawGlyph(float cx, float cy, int g, uint32_t c) {
    switch (g) {
    case G_TRI: {
        float r = 11, a0 = -1.5708f;
        float px[3], py[3];
        for (int i = 0; i < 3; i++) { px[i] = cx + cosf(a0 + i * 2.0944f) * r; py[i] = cy + 2 + sinf(a0 + i * 2.0944f) * r; }
        for (int i = 0; i < 3; i++) G.line(px[i], py[i], px[(i + 1) % 3], py[(i + 1) % 3], 2.2f, c);
        break;
    }
    case G_CIRC: G.strokeCircle(cx, cy, 9, 2.2f, c); break;
    case G_CROSS: G.line(cx - 8, cy - 8, cx + 8, cy + 8, 2.2f, c); G.line(cx - 8, cy + 8, cx + 8, cy - 8, 2.2f, c); break;
    case G_SQR: G.strokeRRect(cx - 8, cy - 8, 16, 16, 1.5f, 2.2f, c); break;
    }
}

static void drawPad(Slot &s) {
    uint32_t b = s.cur.buttons;
    auto state = [&](uint32_t m, uint32_t &fill, uint32_t &edge, uint32_t &ink) {
        bool down = b & m, seen = s.seenButtons & m;
        fill = down ? C_ACCENT : C_SURF2;
        edge = down ? C_ACCENT : seen ? RGB(120, 118, 112) : RGB(66, 67, 72);
        ink = down ? C_BG : seen ? C_INK : C_MUTED;
    };
    uint32_t f, e, k;

    // light bar strip along the top edge
    bool lightKnown = s.lightMode != LIGHT_DEFAULT;
    uint32_t lc = lightKnown ? RGB(s.lightColor.r, s.lightColor.g, s.lightColor.b) : RGB(60, 70, 96);
    G.fillRRect(PAD_CX - 110, 252, 220, 6, 3, lc, lightKnown ? 1 : 0.6f);

    // shoulders: L2/R2 are analog gauges, L1/R1 plain
    for (int side = 0; side < 2; side++) {
        float x = side ? PAD_CX + 160 : PAD_CX - 300;
        uint32_t m2 = side ? PAD_R2 : PAD_L2, m1 = side ? PAD_R1 : PAD_L1;
        int v = side ? s.cur.r2 : s.cur.l2, dig = side ? s.r2DigitalAt : s.l2DigitalAt;
        // L2 gauge
        G.fillRRect(x, 180, 140, 30, 10, C_SURF2);
        if (v > 0) G.fillRRect(x, 180, std::max(20.f, 140.f * v / 255), 30, 10, mix(RGB(120, 84, 20), C_ACCENT, v / 255.f));
        state(m2, f, e, k);
        G.strokeRRect(x, 180, 140, 30, 10, 1.5f, (b & m2) ? C_INK : e);
        if (dig >= 0) G.line(x + 140.f * dig / 255, 176, x + 140.f * dig / 255, 214, 1.5f, C_INK, 0.6f);
        G.text(x + 14, 184, side ? "R2" : "L2", F_LABEL, v > 120 ? C_BG : k, 1);
        char num[8]; snprintf(num, sizeof num, "%d", v);
        if (side) G.text(x + 152, 182, num, F_MONO, C_MUTED); else G.textRight(x - 12, 182, num, F_MONO, C_MUTED);
        // L1
        state(m1, f, e, k);
        G.fillRRect(x + 6, 220, 128, 24, 9, f);
        G.strokeRRect(x + 6, 220, 128, 24, 9, 1.5f, e);
        G.text(x + 20, 223, side ? "R1" : "L1", F_LABEL, k, 1);
    }

    // d-pad
    const float dx = PAD_CX - 250, dy = 345;
    struct { uint32_t m; float x, y, w, h; } dp[4] = {
        {PAD_UP, dx - 18, dy - 56, 36, 40}, {PAD_DOWN, dx - 18, dy + 16, 36, 40},
        {PAD_LEFT, dx - 56, dy - 18, 40, 36}, {PAD_RIGHT, dx + 16, dy - 18, 40, 36}};
    for (auto &d : dp) {
        state(d.m, f, e, k);
        G.fillRRect(d.x, d.y, d.w, d.h, 6, f);
        G.strokeRRect(d.x, d.y, d.w, d.h, 6, 1.5f, e);
    }
    // little arrows on the d-pad
    state(PAD_UP, f, e, k);    G.line(dx - 6, dy - 33, dx, dy - 40, 2, k); G.line(dx, dy - 40, dx + 6, dy - 33, 2, k);
    state(PAD_DOWN, f, e, k);  G.line(dx - 6, dy + 33, dx, dy + 40, 2, k); G.line(dx, dy + 40, dx + 6, dy + 33, 2, k);
    state(PAD_LEFT, f, e, k);  G.line(dx - 33, dy - 6, dx - 40, dy, 2, k); G.line(dx - 40, dy, dx - 33, dy + 6, 2, k);
    state(PAD_RIGHT, f, e, k); G.line(dx + 33, dy - 6, dx + 40, dy, 2, k); G.line(dx + 40, dy, dx + 33, dy + 6, 2, k);

    // face buttons
    const float fx = PAD_CX + 250, fy = 345;
    struct { uint32_t m; float ox, oy; int g; } fb[4] = {
        {PAD_TRIANGLE, 0, -44, G_TRI}, {PAD_CROSS, 0, 44, G_CROSS}, {PAD_SQUARE, -44, 0, G_SQR}, {PAD_CIRCLE, 44, 0, G_CIRC}};
    for (auto &d : fb) {
        state(d.m, f, e, k);
        G.fillCircle(fx + d.ox, fy + d.oy, 23, f);
        G.strokeCircle(fx + d.ox, fy + d.oy, 23, 1.5f, e);
        drawGlyph(fx + d.ox, fy + d.oy, d.g, k);
    }

    // options
    state(PAD_OPTIONS, f, e, k);
    G.fillRRect(PAD_CX + 166, 286, 12, 30, 6, (b & PAD_OPTIONS) ? C_ACCENT : (s.seenButtons & PAD_OPTIONS) ? RGB(120, 118, 112) : RGB(66, 67, 72));

    // touchpad: coverage, fingers, click
    const float tx = PAD_CX - 150, ty = 270, tw = 300, th = 122;
    int rx = s.info.resX ? s.info.resX : 1920, ry = s.info.resY ? s.info.resY : 943;
    for (int gy = 0; gy < TGRID_H; gy++)
        for (int gx = 0; gx < TGRID_W; gx++)
            if (s.touchGrid[gy][gx])
                G.rect((int)(tx + 6 + gx * (tw - 12) / TGRID_W), (int)(ty + 6 + gy * (th - 12) / TGRID_H),
                       (int)((tw - 12) / TGRID_W) - 1, (int)((th - 12) / TGRID_H) - 1, C_ACCENT, 0.16f);
    if (b & PAD_TOUCHPAD) G.strokeRRect(tx, ty, tw, th, 14, 2.5f, C_ACCENT);
    else if (s.seenButtons & PAD_TOUCHPAD) G.strokeRRect(tx, ty, tw, th, 14, 1.2f, RGB(120, 118, 112));
    int n = std::min<int>(s.cur.touchData.touchNum, 2);
    for (int i = 0; i < n; i++) {
        const PadTouch &t = s.cur.touchData.touch[i];
        float px = tx + 6 + (tw - 12) * t.x / rx, py = ty + 6 + (th - 12) * t.y / ry;
        G.fillCircle(px, py, 13, C_INK, 0.18f);
        G.fillCircle(px, py, 6, C_INK);
    }

    // sticks: cap moves within the well
    for (int side = 0; side < 2; side++) {
        float wx = side ? PAD_CX + 120 : PAD_CX - 120, wy = 450;
        int rawx = side ? s.cur.rx : s.cur.lx, rawy = side ? s.cur.ry : s.cur.ly;
        uint32_t m = side ? PAD_R3 : PAD_L3;
        float ox = (rawx - 127.5f) / 127.5f * 18, oy = (rawy - 127.5f) / 127.5f * 18;
        state(m, f, e, k);
        G.fillCircle(wx + ox, wy + oy, 34, (b & m) ? C_ACCENT : RGB(46, 47, 52));
        G.strokeCircle(wx + ox, wy + oy, 34, 1.5f, e);
        G.strokeCircle(wx + ox, wy + oy, 24, 1, (b & m) ? C_BG : RGB(60, 61, 66));
    }

    // checklist line under the pad
    static const uint32_t all[] = {PAD_UP, PAD_DOWN, PAD_LEFT, PAD_RIGHT, PAD_TRIANGLE, PAD_CIRCLE, PAD_CROSS, PAD_SQUARE,
                                   PAD_L1, PAD_R1, PAD_L2, PAD_R2, PAD_L3, PAD_R3, PAD_OPTIONS, PAD_TOUCHPAD};
    int seen = 0;
    for (uint32_t m : all) if (s.seenButtons & m) seen++;
    char line[64];
    snprintf(line, sizeof line, "%d of 16 buttons", seen);
    float w = Gfx::measure(line, F_BODY);
    float x0 = PAD_CX - w / 2;
    if (seen == 16) { G.fillCircle(x0 - 16, 612, 5, C_ACCENT); }
    G.text(x0, 596, line, F_BODY, seen == 16 ? C_INK : C_MUTED);
    // 16 small pips, one per button
    for (int i = 0; i < 16; i++)
        G.fillCircle(PAD_CX - 7.5f * 14 + i * 14, 640, 3, (s.seenButtons & all[i]) ? C_INK : C_FAINT);
}

static void drawScope(float cx, float cy, StickStats &st, int rawX, int rawY, int dz, bool click) {
    // deadzone ring
    float dzr = dz / 128.f * SC_R;
    if (dzr > 2) G.dashedCircle(cx, cy, dzr, 1.2f, 24, C_MUTED, 0.7f);
    // reach trace
    float sum = 0; int filled = 0;
    for (int b = 0; b < REACH_BUCKETS; b++) {
        int nb = (b + 1) % REACH_BUCKETS;
        float r0 = st.reach[b], r1 = st.reach[nb];
        if (r0 > 0) { sum += fabsf(r0 - 1.0f); filled++; }
        if (r0 <= 0 || r1 <= 0) continue;
        float a0 = (b + 0.5f) / REACH_BUCKETS * 6.2831853f - 3.14159265f;
        float a1 = (nb + 0.5f) / REACH_BUCKETS * 6.2831853f - 3.14159265f;
        G.line(cx + cosf(a0) * r0 * SC_R, cy + sinf(a0) * r0 * SC_R, cx + cosf(a1) * r1 * SC_R, cy + sinf(a1) * r1 * SC_R, 1.6f, C_ACCENT, 0.8f);
    }
    // fading trail
    for (int i = 1; i < TRAIL; i++) {
        int a = (st.trailPos + i - 1) % TRAIL, bb = (st.trailPos + i) % TRAIL;
        if (st.trailX[a] < 0 || st.trailX[bb] < 0) continue;
        float t = (float)i / TRAIL;
        G.line(cx + (st.trailX[a] - 127.5f) / 127.5f * SC_R, cy + (st.trailY[a] - 127.5f) / 127.5f * SC_R,
               cx + (st.trailX[bb] - 127.5f) / 127.5f * SC_R, cy + (st.trailY[bb] - 127.5f) / 127.5f * SC_R, 2, C_INK, t * 0.35f);
    }
    float nx = (rawX - 127.5f) / 127.5f, ny = (rawY - 127.5f) / 127.5f;
    float px = cx + nx * SC_R, py = cy + ny * SC_R;
    G.line(cx, cy, px, py, 1, C_INK, 0.25f);
    if (click) G.fillCircle(px, py, 14, C_ACCENT);
    G.fillCircle(px, py, 7, C_INK);

    // readout
    float off = hypotf(rawX - st.centerX, rawY - st.centerY);
    float offPct = off / 127.5f * 100.f;
    char buf[64];
    snprintf(buf, sizeof buf, "%+.2f  %+.2f", nx, ny);
    for (char *p = buf; *p; p++) if (*p == '+') *p = ' ';
    float w = Gfx::measure(buf, F_MONO_L);
    G.text(cx - w / 2, cy + SC_R + 22, buf, F_MONO_L, C_INK);
    uint32_t oc = offPct < 4 ? C_MUTED : offPct < 10 ? C_ACCENT : C_RED;
    snprintf(buf, sizeof buf, "off centre %.1f%%", offPct);
    G.text(cx - SC_R, cy + SC_R + 70, buf, F_BODY, oc);
    snprintf(buf, sizeof buf, "dz %d", dz);
    G.textRight(cx + SC_R, cy + SC_R + 70, buf, F_BODY, C_MUTED);
    if (filled > REACH_BUCKETS / 2) snprintf(buf, sizeof buf, "roundness error %.1f%%", sum / filled * 100.f);
    else snprintf(buf, sizeof buf, "roll the stick around the rim");
    G.text(cx - SC_R, cy + SC_R + 98, buf, F_BODY, C_FAINT);
}

static void drawMotion(Slot &s) {
    static const uint32_t cols[3] = { C_INK, C_ACCENT, C_BLUE };
    static const char *axis[3] = { "x", "y", "z" };
    for (int k = 0; k < 2; k++) {
        int y0 = k ? ACC_Y : GYRO_Y;
        float range = k ? 2.f : 4.f;
        float mid = y0 + MOT_H / 2.f, half = MOT_H / 2.f - 4;
        for (int c = 0; c < 3; c++) {
            const float *h = s.hist[k * 3 + c];
            float lx = 0, ly = 0;
            for (int i = 0; i < HIST; i++) {
                float v = h[(s.histPos + i) % HIST] / range;
                v = std::max(-1.f, std::min(1.f, v));
                float x = MOT_X + 2 + (MOT_W - 4) * i / (float)(HIST - 1), y = mid - v * half;
                if (i) G.line(lx, ly, x, y, 1.6f, cols[c], 0.85f);
                lx = x; ly = y;
            }
            float cur = h[(s.histPos + HIST - 1) % HIST];
            G.fillCircle(MOT_X + MOT_W + 24, y0 + 14 + c * 32 + 10, 4, cols[c]);
            G.text(MOT_X + MOT_W + 36, y0 + 14 + c * 32, axis[c], F_BODY, C_MUTED);
            char num[24]; snprintf(num, sizeof num, "%+.3f", cur);
            G.textRight(1300, y0 + 14 + c * 32, num, F_MONO, C_INK);
        }
    }
    if (!s.motionOn) G.text(MOT_X + 160, DEV_Y - 10, "sensors off", F_BODY, C_ACCENT);
    else if (!s.motionSeen) G.text(MOT_X + 160, DEV_Y - 10, "no data yet, this pad may not have a gyro", F_BODY, C_MUTED);
}

static const char *deviceClassName(int c) {
    switch (c) {
    case 0: return "Standard pad";
    case 1: return "Guitar";
    case 2: return "Drums";
    case 3: return "DJ turntable";
    case 4: return "Dance mat";
    case 5: return "Navigation";
    case 6: return "Wheel";
    case 7: return "Arcade stick";
    case 8: return "Flight stick";
    case 9: return "Gun";
    default: return "Unknown";
    }
}

static const char *connectionName(int c) {
    switch (c) {
    case 0: return "Local";
    case 1: return "Remote Play, Vita";
    case 2: return "Remote Play";
    default: return "Unknown";
    }
}

static void drawDevice(Slot &s) {
    float y = DEV_Y + 30;
    auto row = [&](const char *k, const char *v, uint32_t vc = C_INK) {
        G.text(DEV_X, y, k, F_BODY, C_MUTED);
        G.textRight(DEV_R, y, v, F_BODY_M, vc);
        y += 40;
    };
    char buf[64];
    if (s.infoErr) { snprintf(buf, sizeof buf, "error %08X", (uint32_t)s.infoErr); row("Info", buf, C_RED); }
    else {
        row("Connection", connectionName(s.info.connectionType));
        snprintf(buf, sizeof buf, "%s", deviceClassName(s.info.deviceClass));
        row("Type", buf);
    }
    if (s.readFallback) row("Report rate", "n/a", C_MUTED);
    else { snprintf(buf, sizeof buf, "%d Hz", s.rateHz); row("Report rate", buf); }
    if (s.touchSeen || s.info.resX) { snprintf(buf, sizeof buf, "%d \xC3\x97 %d", s.info.resX ? s.info.resX : 1920, s.info.resY ? s.info.resY : 943); row("Touchpad", buf); }
    else row("Touchpad", "not seen yet", C_MUTED);
    snprintf(buf, sizeof buf, "%s%s", kLightNames[s.lightMode], s.lightErr ? ", refused" : "");
    row("Light bar", buf, s.lightErr ? C_RED : C_INK);
    if (s.rumbleMode == RUMBLE_OFF) row("Rumble", "Off", C_MUTED);
    else { snprintf(buf, sizeof buf, "%d / %d%s", s.vib.largeMotor, s.vib.smallMotor, s.vibErr ? ", refused" : ""); row("Rumble", buf, s.vibErr ? C_RED : C_ACCENT); }
}

static void drawTopBar() {
    float x = 1856;
    for (int i = MAX_SLOTS - 1; i >= 0; i--) {
        Slot &s = g_slots[i];
        char name[40];
        uint32_t c;
        if (!s.used) { snprintf(name, sizeof name, "\xE2\x80\x94"); c = C_FAINT; }
        else { snprintf(name, sizeof name, "%.14s", s.name); c = (i == g_active) ? C_INK : (s.connected ? C_MUTED : C_FAINT); }
        float w = Gfx::measure(name, F_BODY_M);
        G.text(x - w, 44, name, F_BODY_M, c);
        char idx[4]; snprintf(idx, sizeof idx, "%d", i + 1);
        G.text(x - w - 22, 46, idx, F_MONO, C_FAINT);
        if (i == g_active) G.fillCircle(x - w - 34, 58, 4, C_ACCENT);
        x -= w + 76;
    }
}

static void drawFooter(bool hasPad) {
    G.text(64, 1022, hasPad ? "Hold OPTIONS for settings" : "", F_BODY, C_FAINT);
    G.textRight(1856, 1022, "PS button to quit", F_BODY, C_FAINT);
}

static void drawMenu(Slot &s) {
    const int X = 1400;
    G.rect(X, 0, SCREEN_W - X, SCREEN_H, RGB(22, 22, 25));
    G.rect(X, 0, 1, SCREEN_H, C_LINE);
    G.text(X + 48, 40, "Settings", F_TITLE, C_INK);
    char val[64];
    for (int i = 0; i < MI_COUNT; i++) {
        const char *lab = "";
        val[0] = 0;
        switch (i) {
        case MI_MUSIC: lab = "Music"; snprintf(val, sizeof val, "%s", musicEnabled() ? "On" : "Off"); break;
        case MI_LIGHT: lab = "Light bar"; snprintf(val, sizeof val, "%s", kLightNames[s.lightMode]); break;
        case MI_RUMBLE: lab = "Rumble"; snprintf(val, sizeof val, "%s", kRumbleNames[s.rumbleMode]); break;
        case MI_DZL: lab = "Left deadzone"; snprintf(val, sizeof val, "%d", s.dzL); break;
        case MI_DZR: lab = "Right deadzone"; snprintf(val, sizeof val, "%d", s.dzR); break;
        case MI_MOTION: lab = "Motion sensors"; snprintf(val, sizeof val, "%s", s.motionOn ? "On" : "Off"); break;
        case MI_CALIBRATE: lab = "Recentre sticks"; break;
        case MI_RESET_ORIENT: lab = "Reset orientation"; break;
        case MI_RESET_STATS: lab = "Clear results"; break;
        case MI_CLOSE: lab = "Done"; break;
        }
        float y = 130 + i * 72;
        bool sel = i == g_menuSel;
        if (sel) { G.rect(X + 1, (int)y - 14, SCREEN_W - X, 60, RGB(34, 34, 38)); G.rect(X, (int)y - 14, 4, 60, C_ACCENT); }
        G.text(X + 48, y, lab, F_BODY_M, sel ? C_INK : C_MUTED);
        if (val[0]) {
            float w = G.textRight(SCREEN_W - 64, y, val, F_BODY_M, sel ? C_ACCENT : C_MUTED);
            if (sel && i <= MI_MOTION) { // left/right chevrons
                float cy = y + 13, lx = SCREEN_W - 64 - w - 22, rx = SCREEN_W - 50;
                G.line(lx + 6, cy - 6, lx, cy, 2, C_MUTED); G.line(lx, cy, lx + 6, cy + 6, 2, C_MUTED);
                G.line(rx - 6, cy - 6, rx, cy, 2, C_MUTED); G.line(rx, cy, rx - 6, cy + 6, 2, C_MUTED);
            }
        }
    }
    const char *hint = g_menuSel == MI_CALIBRATE ? "Let go of both sticks, then press cross." : "D-pad to move, cross to select, circle to close.";
    G.text(X + 48, 1022, hint, F_BODY, C_FAINT);
}

static void drawWaiting() {
    const char *a = "Waiting for a controller";
    const char *b = "Turn one on and press its PS button, then pick a user.";
    G.rect(560, 560, 800, 90, C_BG, 0.85f);
    G.text(PAD_CX - Gfx::measure(a, F_TITLE) / 2.f, 570, a, F_TITLE, C_INK);
    G.text(PAD_CX - Gfx::measure(b, F_BODY) / 2.f, 616, b, F_BODY, C_MUTED);
}

// ---------------------------------------------------------------- main
int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    sceSystemServiceHideSplashScreen();
    if (!videoInit()) { printf("[padtester] video init failed\n"); for (;;) sceKernelUsleep(1000000); }

    static uint32_t staticLayer[SCREEN_W * SCREEN_H];
    g_static = staticLayer;
    buildStatic();

    struct { uint32_t priority; } up = { 0x2FF };
    sceUserServiceInitialize(&up);
    int prc = scePadInit();
    if (!musicStart()) printf("[padtester] music failed to start\n");
    printf("[padtester] scePadInit=%d\n", prc);

    uint32_t prevActiveButtons = 0;
    for (;;) {
        g_now = sceKernelGetProcessTime();
        if (g_frame % 30 == 0) refreshUsers();
        for (Slot &s : g_slots) pollSlot(s);

        // follow the pad with the most recent activity
        int best = -1; uint64_t bestT = 0;
        for (int i = 0; i < MAX_SLOTS; i++) {
            Slot &s = g_slots[i];
            if (!s.used || s.handle < 0 || !s.connected) continue;
            if (best < 0 || s.lastActivity > bestT) { best = i; bestT = s.lastActivity; }
        }
        if (best != g_active) {
            if (g_active >= 0 && g_slots[g_active].used) stopOutputs(g_slots[g_active]);
            g_active = best;
            g_menuOpen = false;
            prevActiveButtons = best >= 0 ? g_slots[best].cur.buttons : 0;
        }
        for (int i = 0; i < MAX_SLOTS; i++) {
            Slot &s = g_slots[i];
            if (s.used && i != g_active && s.rumbleMode != RUMBLE_OFF) { s.rumbleMode = RUMBLE_OFF; updateOutputs(s); }
        }

        G.fb = videoBackBuffer();
        G.blit(g_static);
        drawTopBar();

        if (g_active >= 0) {
            Slot &s = g_slots[g_active];
            uint32_t b = s.cur.buttons;
            uint32_t edge = b & ~prevActiveButtons;
            prevActiveButtons = b;

            // hold OPTIONS ~0.8 s to open or close settings
            if (b & PAD_OPTIONS) {
                if (!g_optionsDownAt) g_optionsDownAt = g_now;
                if (!g_optionsLatched && g_now - g_optionsDownAt > 800000) { g_menuOpen = !g_menuOpen; g_optionsLatched = true; g_menuSel = 0; }
            } else { g_optionsDownAt = 0; g_optionsLatched = false; }
            if (g_menuOpen && !g_optionsLatched) menuInput(s, edge);

            updateOutputs(s);

            drawPad(s);
            drawScope(LSC_X, SC_Y, s.ls, s.cur.lx, s.cur.ly, s.dzL, b & PAD_L3);
            drawScope(RSC_X, SC_Y, s.rs, s.cur.rx, s.cur.ry, s.dzR, b & PAD_R3);
            drawMotion(s);
            drawDevice(s);
            drawFooter(true);
            if (g_menuOpen) drawMenu(s);
        } else {
            drawWaiting();
            drawFooter(false);
        }

        videoFlip();
        g_frame++;
    }
    return 0;
}
