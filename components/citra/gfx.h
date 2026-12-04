// Anti-aliased vector rasterizer for the 240x240 panel: exact-area coverage (font-rs style),
// nonzero-ish fill. Portable C (no ESP-IDF includes) so tests/host.c runs it on a PC.
#pragma once
#include <stdint.h>
#include "citra_types.h"

#define GFX_W 240
#define GFX_H 240

// SVG matrix(a b c d e f): x' = a x + c y + e,  y' = b x + d y + f
typedef struct { float a, b, c, d, e, f; } gm;
gm  gm_mul(gm p, gm q);                         // apply q, then p
gm  gm_tr(float x, float y);
gm  gm_sc(float sx, float sy);
gm  gm_rot(float deg);
gm  gm_rot_at(float deg, float cx, float cy);  // SVG rotate(deg cx cy)
gm  gm_inv(gm m);
cpt gm_ap(gm m, float x, float y);
float gm_scale(gm m);                          // sqrt(|det|): average scale

// GFX_MASK: one grey channel, like the rig's SVG <mask> (white shows the mascot, black cuts
// a hole). GFX_COLOR: RGB; gfx_composite() paints a colour through the mask.
enum { GFX_MASK, GFX_COLOR };
enum { PAINT_SOLID, PAINT_LINEAR, PAINT_RADIAL };
typedef struct {
    uint8_t kind;
    uint32_t c0, c1;   // 0xRRGGBB at t = 0 / 1 (the mask uses the red byte)
    float a0, a1;      // alpha at t = 0 / 1
    gm g;              // screen -> gradient space: linear t = u.x, radial t = |u|
} gpaint;
gpaint gp_solid(uint32_t rgb, float alpha);
gpaint gp_linear(cpt p0, cpt p1, uint32_t c0, float a0, uint32_t c1, float a1);  // screen points
gpaint gp_radial(gm unit_circle_to_screen, uint32_t c0, float a0, uint32_t c1, float a1);

// Optional clip: inside an axis-aligned ellipse, screen px.
typedef struct { float cx, cy, rx, ry; } gclip;

// A frame is a display list built in paint order, starting at gfx_begin().
void gfx_begin(void);
void gfx_shape(int target, gpaint paint, const gclip* clip);   // the contours that follow join this shape
void gfx_poly(gm m, const cpt* p, int n);                      // closed contour
void gfx_ellipse(gm m, float cx, float cy, float rx, float ry);
void gfx_offset(gm m, const cpt* p, int n, float d);           // contour grown outward by d
void gfx_stroke(gm m, const cpt* p, int n, int closed, float width);   // round joins + caps
void gfx_composite(uint32_t rgb);                              // colour = mix(colour, rgb, mask)
// Renders in 16-row bands (no full framebuffer: the board has no PSRAM). Background:
// vertical gradient from the top row to the bottom row (equal colours = solid).
void gfx_render(uint32_t bg_top, uint32_t bg_bottom, void (*flush)(int y0, int y1, const uint16_t* be565));

// Render bands until none are left, each with this caller's scratch (NULL = a default one,
// allocated on first use). Each band is taken from *next, a counter shared by every core
// rendering this frame (zero it first), so a busy core just takes fewer bands. The display
// list is only read while rendering.
// flush may return before the pixels are sent: each scratch alternates two output
// buffers, so a buffer is rewritten only after the next flush from it has returned.
typedef struct gfx_band gfx_band;
gfx_band* gfx_band_new(void);   // about 46 KB; NULL if out of memory
void gfx_render_bands(gfx_band* b, int* next, uint32_t bg_top, uint32_t bg_bottom,
                      void (*flush)(int y0, int y1, const uint16_t* be565));
int  gfx_dropped(void);   // shapes, contours or points dropped this frame (list full); should stay 0
