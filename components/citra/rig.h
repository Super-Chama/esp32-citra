// Citra's animation rig (clips, springs, blinks, sphere-mapped face, props), drawn
// through gfx.h. Portable C (no ESP-IDF includes): tests/host.c runs it on a PC.
#pragma once
#include <stdint.h>

// The page's orange badge, stretched over the whole screen (the page draws it as a circle).
#define RIG_BG_TOP    0xffaa00u
#define RIG_BG_BOTTOM 0xff7b1du

void rig_init(uint32_t seed);
void rig_tick(float dt);                    // advance dt seconds and emit one frame into gfx
void rig_still(const char* clip, float t);  // one frozen frame, like the page's ?clip=X&t=Y&still=1

int  rig_play(const char* clip);            // 0 if the clip is unknown
int  rig_poke(const char* kind);            // "spin", "bounce", "nod"; 0 if unknown
void rig_look(int hold, float x, float y);  // hold the gaze on x, y in -1..1; hold = 0 frees it
void rig_tap(void);                         // the top pad: poke, or wake Citra if asleep

const char* rig_clip(void);                 // clip playing now
