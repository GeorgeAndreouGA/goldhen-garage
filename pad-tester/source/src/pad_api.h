// Pad / user / system declarations for PS4 Pad Tester.
// Declared here (instead of orbis/Pad.h) because OpenOrbis leaves several pad
// functions without real prototypes. Layouts follow the public ScePad structs.
#pragma once
#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

// Button bits reported to applications. SHARE and PS are normally consumed
// by the system and never reach apps; we still watch the unknown bits.
enum {
    PAD_L3 = 0x0002, PAD_R3 = 0x0004, PAD_OPTIONS = 0x0008,
    PAD_UP = 0x0010, PAD_RIGHT = 0x0020, PAD_DOWN = 0x0040, PAD_LEFT = 0x0080,
    PAD_L2 = 0x0100, PAD_R2 = 0x0200, PAD_L1 = 0x0400, PAD_R1 = 0x0800,
    PAD_TRIANGLE = 0x1000, PAD_CIRCLE = 0x2000, PAD_CROSS = 0x4000, PAD_SQUARE = 0x8000,
    PAD_TOUCHPAD = 0x100000, PAD_INTERCEPTED = 0x80000000u,
};

typedef struct { float x, y, z, w; } PadQuat;
typedef struct { float x, y, z; } PadVec3;

typedef struct {
    uint16_t x, y;
    uint8_t id;
    uint8_t reserve[3];
} PadTouch;

typedef struct {
    uint8_t touchNum;
    uint8_t reserve[3];
    uint32_t reserve1;
    PadTouch touch[2];
} PadTouchData;

typedef struct {
    uint32_t extensionUnitId;
    uint8_t reserve;
    uint8_t dataLength;
    uint8_t data[10];
} PadExtUnitData;

// 120 bytes, same layout as ScePadData.
typedef struct {
    uint32_t buttons;
    uint8_t lx, ly, rx, ry;
    uint8_t l2, r2;
    uint8_t padding[2];
    PadQuat orientation;
    PadVec3 acceleration;      // in G
    PadVec3 angularVelocity;   // in rad/s
    PadTouchData touchData;
    uint8_t connected;
    uint64_t timestamp;        // microseconds
    PadExtUnitData extensionUnitData;
    uint8_t connectedCount;
    uint8_t reserve[2];
    uint8_t deviceUniqueDataLen;
    uint8_t deviceUniqueData[12];
} PadData;

typedef struct {
    float pixelDensity;
    uint16_t resX, resY;
    uint8_t deadZoneLeft, deadZoneRight;
    uint8_t connectionType;
    uint8_t connectedCount;
    uint8_t connected;
    uint8_t pad_[3];
    int32_t deviceClass;
    uint8_t reserve[8];
} PadControllerInfo;

typedef struct { uint8_t r, g, b, a; } PadColor;
typedef struct { uint8_t largeMotor, smallMotor; } PadVibration;

int scePadInit(void);
int scePadOpen(int userId, int type, int index, const void *param);
int scePadClose(int handle);
int scePadGetHandle(int userId, int type, int index);
int scePadRead(int handle, PadData *data, int num);
int scePadReadState(int handle, PadData *data);
int scePadGetControllerInformation(int handle, PadControllerInfo *info);
int scePadSetLightBar(int handle, const PadColor *color);
int scePadResetLightBar(int handle);
int scePadSetVibration(int handle, const PadVibration *param);
int scePadResetOrientation(int handle);
int scePadSetMotionSensorState(int handle, bool enable);
int scePadSetTiltCorrectionState(int handle, bool enable);
int scePadSetAngularVelocityDeadbandState(int handle, bool enable);

typedef struct { int32_t userId[4]; } UserIdList;
int sceUserServiceInitialize(const void *params);
int sceUserServiceGetLoginUserIdList(UserIdList *list);
int sceUserServiceGetUserName(int userId, char *name, size_t size);

int sceSystemServiceHideSplashScreen(void);

#ifdef __cplusplus
}
#endif

static_assert(sizeof(PadData) == 120, "PadData must match ScePadData");
static_assert(sizeof(PadControllerInfo) == 28, "PadControllerInfo must match ScePadControllerInformation");
