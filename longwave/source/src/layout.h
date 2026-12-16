// Longwave - where everything sits on the 1920x1080 front of the set. Shared by the app and by the art generator.
#pragma once

// ---- the tuner (radio) screen
// dial glass
#define GL_X 112
#define GL_Y 170
#define GL_W 1696
#define GL_H 468
// brass bezel around it
#define GB_PAD 14
// cloth panel under the glass
#define CL_X 112
#define CL_Y 680
#define CL_W 1696
#define CL_H 348
// knobs
#define KNOB_R 92
#define KNOB_L_X 262
#define KNOB_R_X 1658
#define KNOB_Y 846
// preset keys
#define KEY_N 8
#define KEY_W 118
#define KEY_H 148
#define KEY_GAP 12
#define KEY_Y 722
#define KEY_X0 (960 - (KEY_N * KEY_W + (KEY_N - 1) * KEY_GAP) / 2)
// label strips under the keys
#define STRIP_Y 880
#define STRIP_H 34
// legend plate (what the buttons do)
#define LEG_X 390
#define LEG_Y 944
#define LEG_W 1140
#define LEG_H 62
// brand plate and the eye
#define BRAND_X 112
#define BRAND_Y 56
#define BRAND_W 430
#define BRAND_H 88
#define EYE_X 1708
#define EYE_Y 100
#define EYE_R 50

// ---- the book (station list) screen: the glass grows over the cloth
#define BK_GL_X 112
#define BK_GL_Y 56
#define BK_GL_W 1696
#define BK_GL_H 912
#define BK_LEG_X 390
#define BK_LEG_Y 986
#define BK_LEG_W 1140
#define BK_LEG_H 56
