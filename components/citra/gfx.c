#include "gfx.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define BH 16          // band height in rows
#define MAXP 6144      // points per frame (peak 3821)
#define MAXC 512       // contours per frame (peak 274)
#define MAXS 128       // shapes per frame (peak 60)

gm gm_mul(gm p, gm q)
{
    gm r = { p.a * q.a + p.c * q.b, p.b * q.a + p.d * q.b,
             p.a * q.c + p.c * q.d, p.b * q.c + p.d * q.d,
             p.a * q.e + p.c * q.f + p.e, p.b * q.e + p.d * q.f + p.f };
    return r;
}
gm gm_tr(float x, float y) { gm r = { 1, 0, 0, 1, x, y }; return r; }
gm gm_sc(float sx, float sy) { gm r = { sx, 0, 0, sy, 0, 0 }; return r; }
gm gm_rot(float deg)
{
    float c = cosf(deg * 0.017453292f), s = sinf(deg * 0.017453292f);
    gm r = { c, s, -s, c, 0, 0 };
    return r;
}
gm gm_rot_at(float deg, float cx, float cy)
{
    return gm_mul(gm_tr(cx, cy), gm_mul(gm_rot(deg), gm_tr(-cx, -cy)));
}
gm gm_inv(gm m)
{
    float det = m.a * m.d - m.b * m.c;
    if (fabsf(det) < 1e-12f) det = 1e-12f;
    float ia = m.d / det, ib = -m.b / det, ic = -m.c / det, id = m.a / det;
    gm r = { ia, ib, ic, id, -(ia * m.e + ic * m.f), -(ib * m.e + id * m.f) };
    return r;
}
cpt gm_ap(gm m, float x, float y)
{
    cpt r = { m.a * x + m.c * y + m.e, m.b * x + m.d * y + m.f };
    return r;
}
float gm_scale(gm m) { return sqrtf(fabsf(m.a * m.d - m.b * m.c)); }

gpaint gp_solid(uint32_t rgb, float alpha)
{
    gpaint p = { PAINT_SOLID, rgb, rgb, alpha, alpha, { 1, 0, 0, 1, 0, 0 } };
    return p;
}
gpaint gp_linear(cpt p0, cpt p1, uint32_t c0, float a0, uint32_t c1, float a1)
{
    float dx = p1.x - p0.x, dy = p1.y - p0.y, l2 = dx * dx + dy * dy;
    if (l2 < 1e-6f) l2 = 1e-6f;
    gpaint p = { PAINT_LINEAR, c0, c1, a0, a1,
                 { dx / l2, 0, dy / l2, 0, -(dx * p0.x + dy * p0.y) / l2, 0 } };
    return p;
}
gpaint gp_radial(gm unit_to_screen, uint32_t c0, float a0, uint32_t c1, float a1)
{
    gpaint p = { PAINT_RADIAL, c0, c1, a0, a1, gm_inv(unit_to_screen) };
    return p;
}

enum { OP_SHAPE, OP_COMPOSITE };
typedef struct {
    uint8_t op, target, has_clip;
    gpaint paint;
    gclip clip;
    int c0, cn;                 // contour range
    float x0, y0, x1, y1;       // bbox, screen px
} gshape;

static float s_x[MAXP], s_y[MAXP];
static int s_np;
static int s_cstart[MAXC], s_ccount[MAXC];
static int s_nc;
static gshape s_shape[MAXS];
static int s_ns, s_dropped;

void gfx_begin(void) { s_np = s_nc = s_ns = s_dropped = 0; }
int gfx_dropped(void) { return s_dropped; }

static gshape* cur(void) { return s_ns ? &s_shape[s_ns - 1] : 0; }

void gfx_shape(int target, gpaint paint, const gclip* clip)
{
    if (s_ns >= MAXS) { s_dropped++; return; }
    gshape* s = &s_shape[s_ns++];
    s->op = OP_SHAPE;
    s->target = (uint8_t)target;
    s->paint = paint;
    s->has_clip = clip != 0;
    if (clip) s->clip = *clip;
    s->c0 = s_nc;
    s->cn = 0;
    s->x0 = s->y0 = 1e9f;
    s->x1 = s->y1 = -1e9f;
}

void gfx_composite(uint32_t rgb)
{
    if (s_ns >= MAXS) { s_dropped++; return; }
    gshape* s = &s_shape[s_ns++];
    memset(s, 0, sizeof *s);
    s->op = OP_COMPOSITE;
    s->paint = gp_solid(rgb, 1);
    s->c0 = s_nc;
}

static int open_contour(void)
{
    gshape* s = cur();
    if (!s || s->op != OP_SHAPE || s_nc >= MAXC) { s_dropped++; return 0; }
    s_cstart[s_nc] = s_np;
    s_ccount[s_nc] = 0;
    s_nc++;
    s->cn++;
    return 1;
}
static void add_pt(float x, float y)
{
    if (s_np >= MAXP) { s_dropped++; return; }
    s_x[s_np] = x;
    s_y[s_np] = y;
    s_np++;
    s_ccount[s_nc - 1]++;
    gshape* s = cur();
    if (x < s->x0) s->x0 = x;
    if (x > s->x1) s->x1 = x;
    if (y < s->y0) s->y0 = y;
    if (y > s->y1) s->y1 = y;
}

void gfx_poly(gm m, const cpt* p, int n)
{
    if (n < 3 || !open_contour()) return;
    for (int i = 0; i < n; i++) {
        cpt q = gm_ap(m, p[i].x, p[i].y);
        add_pt(q.x, q.y);
    }
}

// Segment count follows the on-screen radius. dir < 0 winds the other way
// (only matters when mixed with other contours).
static void ellipse_dir(gm m, float cx, float cy, float rx, float ry, int dir)
{
    float r = (rx > ry ? rx : ry) * gm_scale(m);
    int n = (int)(r * 0.9f);
    if (n < 8) n = 8;
    if (n > 96) n = 96;
    if (!open_contour()) return;
    const float step = dir * 6.2831853f / n, cs = cosf(step), sn = sinf(step);
    float c = 1, s = 0;
    for (int i = 0; i < n; i++) {
        cpt q = gm_ap(m, cx + rx * c, cy + ry * s);
        add_pt(q.x, q.y);
        float c2 = c * cs - s * sn;
        s = s * cs + c * sn;
        c = c2;
    }
}
void gfx_ellipse(gm m, float cx, float cy, float rx, float ry) { ellipse_dir(m, cx, cy, rx, ry, 1); }

void gfx_offset(gm m, const cpt* p, int n, float d)
{
    if (n < 3 || !open_contour()) return;
    float area = 0;
    for (int i = 0; i < n; i++) {
        const cpt* a = &p[i];
        const cpt* b = &p[(i + 1) % n];
        area += a->x * b->y - b->x * a->y;
    }
    float side = area > 0 ? -1.f : 1.f;   // left normal points outward for a negative-area loop
    for (int i = 0; i < n; i++) {
        const cpt* a = &p[(i + n - 1) % n];
        const cpt* b = &p[i];
        const cpt* c = &p[(i + 1) % n];
        float ux = b->x - a->x, uy = b->y - a->y, vx = c->x - b->x, vy = c->y - b->y;
        float lu = sqrtf(ux * ux + uy * uy), lv = sqrtf(vx * vx + vy * vy);
        if (lu < 1e-6f) lu = 1e-6f;
        if (lv < 1e-6f) lv = 1e-6f;
        float n1x = -uy / lu, n1y = ux / lu, n2x = -vy / lv, n2y = vx / lv;
        float nx = n1x + n2x, ny = n1y + n2y, ln = sqrtf(nx * nx + ny * ny);
        if (ln < 1e-6f) { nx = n2x; ny = n2y; ln = 1; }
        nx /= ln;
        ny /= ln;
        float cs = nx * n2x + ny * n2y;   // cos of half the turn: miter = d / cs
        if (cs < 0.5f) cs = 0.5f;         // miter limit 2
        cpt q = gm_ap(m, b->x + side * nx * d / cs, b->y + side * ny * d / cs);
        add_pt(q.x, q.y);
    }
}

// Union of one quad per segment plus discs at caps and sharp joins, all wound
// the same way so the nonzero fill merges them.
void gfx_stroke(gm m, const cpt* p, int n, int closed, float width)
{
    if (n < 2) return;
    float hw = width * 0.5f;
    int segs = closed ? n : n - 1;
    for (int i = 0; i < segs; i++) {
        const cpt* a = &p[i];
        const cpt* b = &p[(i + 1) % n];
        float dx = b->x - a->x, dy = b->y - a->y, l = sqrtf(dx * dx + dy * dy);
        if (l < 1e-6f) continue;
        float nx = -dy / l * hw, ny = dx / l * hw;
        if (!open_contour()) return;
        cpt q;
        q = gm_ap(m, a->x + nx, a->y + ny); add_pt(q.x, q.y);
        q = gm_ap(m, b->x + nx, b->y + ny); add_pt(q.x, q.y);
        q = gm_ap(m, b->x - nx, b->y - ny); add_pt(q.x, q.y);
        q = gm_ap(m, a->x - nx, a->y - ny); add_pt(q.x, q.y);
    }
    for (int i = 0; i < n; i++) {
        int cap = !closed && (i == 0 || i == n - 1);
        if (!cap) {
            const cpt* a = &p[(i + n - 1) % n];
            const cpt* b = &p[i];
            const cpt* c = &p[(i + 1) % n];
            float ux = b->x - a->x, uy = b->y - a->y, vx = c->x - b->x, vy = c->y - b->y;
            float lu = sqrtf(ux * ux + uy * uy) * sqrtf(vx * vx + vy * vy);
            if (lu > 1e-9f && (ux * vx + uy * vy) / lu > 0.966f) continue;   // < 15 degree turn
        }
        ellipse_dir(m, p[i].x, p[i].y, hw, hw, -1);   // same winding as the quads
    }
}

// Per-band scratch, one per rendering core.
struct gfx_band {
    float acc[BH][GFX_W + 2];
    uint32_t touch[BH];   // bit i: an edge wrote acc[8i .. 8i+7] in this row (elsewhere coverage is constant)
    uint8_t mask[BH][GFX_W];
    uint8_t col[BH][GFX_W][3];
    uint16_t out[2][BH * GFX_W];   // alternate: flush may still be sending the last one
    int bh, flip;
};
static gfx_band* s_band;   // gfx_render()'s scratch, heap-allocated on first use to stay out of static RAM

gfx_band* gfx_band_new(void) { return (gfx_band*)calloc(1, sizeof(gfx_band)); }

// On the ESP32 floorf/fminf are library calls and float division is software.
static inline int ifloor(float x) { int i = (int)x; return i - (x < (float)i); }
static inline int iceil(float x) { int i = (int)x; return i + (x > (float)i); }
static inline float fmin2(float a, float b) { return a < b ? a : b; }
static inline float fmax2(float a, float b) { return a > b ? a : b; }
static inline float clampx(float x) { return x < 0 ? 0 : x > GFX_W ? GFX_W : x; }

// Signed-area accumulation of one edge (band-local y, 0 <= x <= GFX_W).
static void acc_line(gfx_band* B, float x0, float y0, float x1, float y1)
{
    if (y0 == y1) return;
    float dir = 1;
    if (y0 > y1) {
        float t = x0; x0 = x1; x1 = t;
        t = y0; y0 = y1; y1 = t;
        dir = -1;
    }
    if (y1 <= 0 || y0 >= B->bh) return;
    float dxdy = (x1 - x0) / (y1 - y0);
    // Stepping can round a hair past 0 or GFX_W: clamp, or ifloor gives -1 and row 0
    // writes before the band.
    float x = x0;
    if (y0 < 0) x = clampx(x - y0 * dxdy);
    int ys = y0 < 0 ? 0 : (int)y0;
    int ye = iceil(y1);
    if (ye > B->bh) ye = B->bh;
    for (int y = ys; y < ye; y++) {
        float* row = B->acc[y];
        float dy = fmin2((float)(y + 1), y1) - fmax2((float)y, y0);
        float xn = clampx(x + dxdy * dy);
        float d = dy * dir;
        float xa = x < xn ? x : xn, xb = x < xn ? xn : x;
        int ia = ifloor(xa), ib = iceil(xb);
        B->touch[y] |= (2u << ((ib > ia + 1 ? ib : ia + 1) >> 3)) - (1u << (ia >> 3));
        float xaf = (float)ia;
        if (ib <= ia + 1) {
            float xm = 0.5f * (x + xn) - xaf;
            row[ia] += d - d * xm;
            row[ia + 1] += d * xm;
        } else {
            float s = 1.f / (xb - xa);
            float f0 = xa - xaf;
            float a0 = 0.5f * s * (1 - f0) * (1 - f0);
            float f1 = xb - (float)ib + 1;
            float am = 0.5f * s * f1 * f1;
            row[ia] += d * a0;
            if (ib == ia + 2) {
                row[ia + 1] += d * (1 - a0 - am);
            } else {
                float a1 = s * (1.5f - f0);
                row[ia + 1] += d * (a1 - a0);
                float ds = d * s;
                for (int i = ia + 2; i < ib - 1; i++) row[i] += ds;
                float a2 = a1 + (ib - ia - 3) * s;
                row[ib - 1] += d * (1 - a2 - am);
            }
            row[ib] += d * am;
        }
        x = xn;
    }
}

// Split at x = 0 and x = W and clamp, so off-screen parts still count their winding.
static void edge(gfx_band* B, float x0, float y0, float x1, float y1, float by)
{
    y0 -= by;
    y1 -= by;
    if ((y0 <= 0 && y1 <= 0) || (y0 >= B->bh && y1 >= B->bh)) return;
    if (x0 >= 0 && x0 <= GFX_W && x1 >= 0 && x1 <= GFX_W) { acc_line(B, x0, y0, x1, y1); return; }
    float ts[4] = { 0, 1, 1, 1 };
    int nt = 1;
    if (x1 != x0) {
        float t = (0 - x0) / (x1 - x0);
        if (t > 0 && t < 1) ts[nt++] = t;
        t = (GFX_W - x0) / (x1 - x0);
        if (t > 0 && t < 1) ts[nt++] = t;
        if (nt == 3 && ts[1] > ts[2]) { float t2 = ts[1]; ts[1] = ts[2]; ts[2] = t2; }
    }
    ts[nt] = 1;
    for (int k = 0; k < nt; k++) {
        float ta = ts[k], tb = ts[k + 1];
        float ax = x0 + (x1 - x0) * ta, ay = y0 + (y1 - y0) * ta;
        float bx = x0 + (x1 - x0) * tb, by2 = y0 + (y1 - y0) * tb;
        acc_line(B, fmin2(fmax2(ax, 0), GFX_W), ay, fmin2(fmax2(bx, 0), GFX_W), by2);
    }
}

static void raster_shape(gfx_band* B, const gshape* s, int by)
{
    int x0 = ifloor(s->x0), x1 = iceil(s->x1);
    int r0 = ifloor(s->y0) - by, r1 = iceil(s->y1) - by;
    if (x0 < 0) x0 = 0;
    if (x1 > GFX_W - 1) x1 = GFX_W - 1;
    if (r0 < 0) r0 = 0;
    if (r1 > B->bh) r1 = B->bh;
    if (x0 > x1 || r0 >= r1) return;
    int clear_to = x1 + 2 > GFX_W + 1 ? GFX_W + 1 : x1 + 2;
    for (int r = r0; r < r1; r++) {
        memset(&B->acc[r][x0], 0, (clear_to - x0 + 1) * sizeof(float));
        B->touch[r] = 0;
    }
    for (int c = s->c0; c < s->c0 + s->cn; c++) {
        int st = s_cstart[c], n = s_ccount[c];
        for (int i = 0; i < n; i++) {
            int j = i + 1 < n ? i + 1 : 0;
            edge(B, s_x[st + i], s_y[st + i], s_x[st + j], s_y[st + j], (float)by);
        }
    }

    // Loop invariants in locals: the byte stores below may alias anything behind a pointer.
    const gpaint p = s->paint;
    const int target = s->target, kind = p.kind;
    const int fast = kind == PAINT_SOLID && p.a0 >= 0.998f;   // opaque solid: covered pixels just take the colour
    const float da = p.a1 - p.a0;
    float c0[3], dc[3];
    uint8_t v8[3];
    for (int k = 0; k < 3; k++) {
        v8[k] = (uint8_t)(p.c0 >> (16 - 8 * k) & 255);
        c0[k] = v8[k];
        dc[k] = (float)(p.c1 >> (16 - 8 * k) & 255) - c0[k];
    }
    // Clip ellipse: fully inside below in2, fully outside above out2 (squared, unit space).
    const gclip ck = s->clip;
    const int clipped = s->has_clip;
    float irx = 0, iry = 0, rmin = 1, in2 = -1, out2 = 0;
    if (clipped) {
        irx = 1 / ck.rx;
        iry = 1 / ck.ry;
        rmin = fmin2(ck.rx, ck.ry);
        float e = 0.5f / rmin;
        in2 = e < 1 ? (1 - e) * (1 - e) : -1;
        out2 = (1 + e) * (1 + e);
    }
    // One pixel at coverage |SUM|: clip, then paint. A macro so the loop keeps everything in registers.
#define PAINT(X, SUM) do { \
        const int x_ = (X); \
        float cov = (SUM) < 0 ? -(SUM) : (SUM); \
        if (cov < 0.002f) break; \
        if (cov > 1) cov = 1; \
        if (clipped) { \
            float dx = (x_ + 0.5f - ck.cx) * irx, k2 = dx * dx + cdy2; \
            if (k2 >= out2) break; \
            if (k2 > in2) { \
                float d = (1 - sqrtf(k2)) * rmin + 0.5f; \
                cov *= d > 1 ? 1 : d; \
                if (cov < 0.002f) break; \
            } \
        } \
        if (fast && cov >= 0.998f) { \
            if (target == GFX_MASK) mrow[x_] = v8[0]; \
            else { uint8_t* o = crow + 3 * x_; o[0] = v8[0]; o[1] = v8[1]; o[2] = v8[2]; } \
            break; \
        } \
        float t = 0, a = p.a0; \
        if (kind != PAINT_SOLID) { \
            float gu = gu0 + p.g.a * x_, gv = gv0 + p.g.b * x_; \
            float u = kind == PAINT_RADIAL ? sqrtf(gu * gu + gv * gv) : gu; \
            t = u < 0 ? 0 : u > 1 ? 1 : u; \
            a += da * t; \
        } \
        cov *= a; \
        if (target == GFX_MASK) { \
            float m = mrow[x_]; \
            mrow[x_] = (uint8_t)(m + (c0[0] + dc[0] * t - m) * cov + 0.5f); \
        } else { \
            uint8_t* o = crow + 3 * x_; \
            for (int k = 0; k < 3; k++) o[k] = (uint8_t)(o[k] + (c0[k] + dc[k] * t - o[k]) * cov + 0.5f); \
        } \
    } while (0)

    for (int r = r0; r < r1; r++) {
        const float py = by + r + 0.5f;
        float cdy2 = 0;
        int wx0 = x0, wx1 = x1;   // paint window: a clip trims it to the ellipse's span on this row
        if (clipped) {
            float dy = (py - ck.cy) * iry;
            cdy2 = dy * dy;
            if (cdy2 >= out2) continue;
            float hw = sqrtf(out2 - cdy2) * ck.rx;
            int a = ifloor(ck.cx - hw - 0.5f), b = iceil(ck.cx + hw - 0.5f);
            if (a > wx0) wx0 = a;
            if (b < wx1) wx1 = b;
            if (wx0 > wx1) continue;
        }
        const float* acc = B->acc[r];
        const uint32_t touched = B->touch[r];
        uint8_t* mrow = B->mask[r];
        uint8_t* crow = &B->col[r][0][0];
        const float gu0 = p.g.a * 0.5f + p.g.c * py + p.g.e, gv0 = p.g.b * 0.5f + p.g.d * py + p.g.f;
        float sum = 0;
        for (int x = x0; x <= wx1;) {
            const uint32_t t = touched >> (x >> 3);
            if (t & 1) {   // edges in this block: accumulate pixel by pixel
                int end = (x | 7) + 1;
                if (end > wx1 + 1) end = wx1 + 1;
                for (; x < end; x++) {
                    sum += acc[x];
                    if (x >= wx0) PAINT(x, sum);
                }
                continue;
            }
            // No edges up to the next touched block: constant coverage.
            int end = t ? ((x >> 3) + __builtin_ctz(t)) << 3 : wx1 + 1;
            if (end > wx1 + 1) end = wx1 + 1;
            const int xa = x < wx0 ? wx0 : x;
            x = end;
            const float cov = sum < 0 ? -sum : sum;
            if (xa >= end || cov < 0.002f) continue;
            if (fast && !clipped && cov >= 0.998f) {
                if (target == GFX_MASK) memset(mrow + xa, v8[0], end - xa);
                else for (uint8_t *o = crow + 3 * xa, *oe = crow + 3 * end; o < oe; o += 3) { o[0] = v8[0]; o[1] = v8[1]; o[2] = v8[2]; }
                continue;
            }
            for (int xi = xa; xi < end; xi++) PAINT(xi, sum);
        }
    }
#undef PAINT
}

static void composite(gfx_band* B, uint32_t rgb)
{
    const int v[3] = { (int)(rgb >> 16 & 255), (int)(rgb >> 8 & 255), (int)(rgb & 255) };
    for (int r = 0; r < B->bh; r++) {
        const uint8_t* mrow = B->mask[r];
        uint8_t* o = &B->col[r][0][0];
        for (int x = 0; x < GFX_W; x++, o += 3) {
            int m = mrow[x];
            if (!m) continue;
            if (m == 255) { o[0] = (uint8_t)v[0]; o[1] = (uint8_t)v[1]; o[2] = (uint8_t)v[2]; continue; }
            for (int k = 0; k < 3; k++) {
                int t = o[k] * (255 - m) + v[k] * m + 128;
                o[k] = (uint8_t)((t + (t >> 8)) >> 8);   // t / 255, rounded
            }
        }
    }
}

void gfx_render_bands(gfx_band* B, int* next, uint32_t top, uint32_t bottom,
                      void (*flush)(int y0, int y1, const uint16_t* be565))
{
    if (!B && !s_band) s_band = gfx_band_new();
    if (!B) B = s_band;
    if (!B) return;
    for (int band; (band = __atomic_fetch_add(next, 1, __ATOMIC_RELAXED)) * BH < GFX_H;) {
        const int by = band * BH;
        B->bh = GFX_H - by < BH ? GFX_H - by : BH;
        memset(B->mask, 0, sizeof B->mask);
        uint8_t* c = &B->col[0][0][0];
        for (int r = 0; r < B->bh; r++) {
            const float t = (by + r + 0.5f) / GFX_H;
            uint8_t bgc[3];
            for (int k = 0; k < 3; k++) {
                const int a = (int)(top >> (16 - 8 * k) & 255), b = (int)(bottom >> (16 - 8 * k) & 255);
                bgc[k] = (uint8_t)(a + (b - a) * t + 0.5f);
            }
            for (int x = 0; x < GFX_W; x++, c += 3) { c[0] = bgc[0]; c[1] = bgc[1]; c[2] = bgc[2]; }
        }
        for (int i = 0; i < s_ns; i++) {
            const gshape* s = &s_shape[i];
            if (s->op == OP_COMPOSITE) composite(B, s->paint.c0);
            else if (s->cn && s->y1 > by && s->y0 < by + B->bh) raster_shape(B, s, by);
        }
        B->flip ^= 1;
        uint16_t* o = B->out[B->flip];
        c = &B->col[0][0][0];
        for (int i = 0; i < B->bh * GFX_W; i++, c += 3) {
            uint16_t v = (uint16_t)((c[0] >> 3) << 11 | (c[1] >> 2) << 5 | c[2] >> 3);
            *o++ = (uint16_t)(v >> 8 | v << 8);   // the panel wants big-endian
        }
        flush(by, by + B->bh - 1, B->out[B->flip]);
    }
}

void gfx_render(uint32_t top, uint32_t bottom, void (*flush)(int y0, int y1, const uint16_t* be565))
{
    int next = 0;
    gfx_render_bands(0, &next, top, bottom, flush);
}
