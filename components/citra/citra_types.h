// Types for the generated citra_data.h (see tools/gen_citra_data.mjs).
#pragma once

enum { EASE_LIN, EASE_IN, EASE_OUT, EASE_INOUT, EASE_OUTBACK };
enum { GAZE_FREE, GAZE_MICRO, GAZE_LOCKED };

typedef struct { float x, y; } cpt;
typedef struct { float t, v; unsigned char ease; } ck_key;
typedef struct { unsigned char ch; unsigned short first, count; } ck_track;
typedef struct {
    const char* name;
    unsigned char loop, gaze, blinks, blink_on_start, speak;
    float length, blend_in;
    signed char then;                 // clip index to play after a one-shot, -1 none
    unsigned short first_track, ntracks;
} ck_clip;
typedef struct { cpt c; const cpt* disc; int ndisc; const cpt* sock; int nsock; const cpt* pup; int npup; } ceye;
typedef struct { const cpt* pts; unsigned short n; unsigned char closed; } ccontour;
typedef struct { const ccontour* c; int n; unsigned int rgb; } clogo;
