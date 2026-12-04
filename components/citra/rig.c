// Section names follow the rig page's script, so each part can be checked against
// its JS original. Clips, springs and traced shapes come from citra_data.h.
#include "rig.h"
#include "gfx.h"
#include "citra_data.h"
#include <math.h>
#include <string.h>

#define D2R 0.017453292f
#define PI_F 3.14159265f
#define NKEYS(a) ((int)(sizeof(a) / sizeof((a)[0])))

static float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
static gm mul3(gm a, gm b, gm c) { return gm_mul(a, gm_mul(b, c)); }

static uint32_t s_rng = 0x2545f491;
static float rnd(void)
{
    s_rng ^= s_rng << 13;
    s_rng ^= s_rng >> 17;
    s_rng ^= s_rng << 5;
    return (float)(s_rng >> 8) * (1.0f / 16777216.0f);
}

// Stage (the page's 400 x 500 space) -> panel: viewBox "24 84 352 352" on 240 px.
#define VS (240.0f / 352.0f)
// Screen pixels to move the whole scene down (negative = up), after the page mapping.
#ifndef RIG_SHIFT_Y
#define RIG_SHIFT_Y 15
#endif
static gm view(void) { return gm_mul(gm_tr(0, RIG_SHIFT_Y), gm_mul(gm_sc(VS, VS), gm_tr(-24, -84))); }
static const gm ART = { 0.16801f, 0, 0, 0.16801f, 27.96f, 95.92f };   // 2048 art space -> stage

// ---------- sphere ----------
typedef struct { float x, y, z; } v3;
static float R_cyw = 1, R_syw = 0, R_cp = 1, R_sp = 0;

static void set_rot(float yaw, float pitch)
{
    R_cyw = cosf(yaw * D2R);
    R_syw = sinf(yaw * D2R);
    R_cp = cosf(pitch * D2R);
    R_sp = sinf(pitch * D2R);
}
// Pitch first (positive = chin down), then yaw (positive = face turns to screen right).
static v3 rot3(float nx, float ny, float nz)
{
    float y1 = ny * R_cp + nz * R_sp, z1 = -ny * R_sp + nz * R_cp;
    v3 r = { nx * R_cyw + z1 * R_syw, y1, -nx * R_syw + z1 * R_cyw };
    return r;
}
static v3 lift(float x, float y)
{
    float nx = (x - SPH_CX) / SPH_RX, ny = (y - SPH_CY) / SPH_RY;
    return rot3(nx, ny, sqrtf(fmaxf(0, 1 - nx * nx - ny * ny)));
}
static cpt to_screen(v3 q) { cpt r = { SPH_CX + q.x * SPH_RX, SPH_CY + q.y * SPH_RY }; return r; }
static float horizon_angle(v3 a, v3 b)
{
    float t = a.z / (a.z - b.z);
    return atan2f(a.y + (b.y - a.y) * t, a.x + (b.x - a.x) * t);
}
static v3 on_limb(float ang) { v3 r = { cosf(ang), sinf(ang), 0 }; return r; }

// Affine matrix for a flat card at depth z0 on the sphere.
static gm card_matrix(float z0)
{
    float k = SPH_RX / SPH_RY;
    gm m = { R_cyw, 0, -k * R_sp * R_syw, R_cp,
             SPH_CX - SPH_CX * R_cyw + SPH_CY * k * R_sp * R_syw + SPH_RX * z0 * R_cp * R_syw,
             SPH_CY - SPH_CY * R_cp + SPH_RY * z0 * R_sp };
    return m;
}
static float card_depth(float ax, float ay, float z0)
{
    return rot3((ax - SPH_CX) / SPH_RX, (ay - SPH_CY) / SPH_RY, z0).z;
}

// ---------- geometry ----------
// Closed Catmull-Rom through P, k points per span (the page's densify / closedPath).
static int densify(const cpt* P, int n, int k, cpt* out)
{
    int m = 0;
    for (int i = 0; i < n; i++) {
        const cpt *p0 = &P[(i - 1 + n) % n], *p1 = &P[i], *p2 = &P[(i + 1) % n], *p3 = &P[(i + 2) % n];
        for (int j = 0; j < k; j++) {
            float t = (float)j / k, t2 = t * t, t3 = t2 * t;
            out[m].x = 0.5f * (2 * p1->x + (p2->x - p0->x) * t + (2 * p0->x - 5 * p1->x + 4 * p2->x - p3->x) * t2
                               + (3 * p1->x - p0->x - 3 * p2->x + p3->x) * t3);
            out[m].y = 0.5f * (2 * p1->y + (p2->y - p0->y) * t + (2 * p0->y - 5 * p1->y + 4 * p2->y - p3->y) * t2
                               + (3 * p1->y - p0->y - 3 * p2->y + p3->y) * t3);
            m++;
        }
    }
    return m;
}

// Optional per-point warp for the eyes: x' = ex + (x - ex) sx + gx, y' = ey + (y - ey + gy) sy.
typedef struct { float ex, ey, sx, sy, gx, gy; } warp;

// Closed shape -> outline on the sphere (art space), 0 points when fully behind. A part
// that turns behind is cut along the horizon and closed with the limb arc.
static int sphere_shape(const cpt* P, int n, const warp* w, int smooth, cpt* out)
{
    static v3 Q[192];
    int start = -1, all = 1;
    for (int i = 0; i < n; i++) {
        float x = P[i].x, y = P[i].y;
        if (w) {
            x = w->ex + (x - w->ex) * w->sx + w->gx;
            y = w->ey + (y - w->ey + w->gy) * w->sy;
        }
        Q[i] = lift(x, y);
        if (Q[i].z >= 0) { if (start < 0) start = i; }
        else all = 0;
    }
    if (start < 0) return 0;
    if (all) {
        static cpt T[192];
        for (int i = 0; i < n; i++) T[i] = to_screen(Q[i]);
        if (smooth > 1) return densify(T, n, smooth, out);
        memcpy(out, T, n * sizeof(cpt));
        return n;
    }
    int m = 0;
    float exit = 0;
    for (int k = 0; k < n; k++) {
        v3 a = Q[(start + k) % n], b = Q[(start + k + 1) % n];
        if (a.z >= 0) out[m++] = to_screen(a);
        if ((a.z >= 0) == (b.z >= 0)) continue;
        float ang = horizon_angle(a, b);
        if (a.z >= 0) { exit = ang; out[m++] = to_screen(on_limb(ang)); continue; }
        float d = fmodf(ang - exit + 3 * PI_F, 2 * PI_F) - PI_F;   // short way round the limb
        int steps = (int)ceilf(fabsf(d) / 0.1f);
        for (int j = 1; j < steps; j++) out[m++] = to_screen(on_limb(exit + d * j / steps));
        out[m++] = to_screen(on_limb(ang));
    }
    return m;
}

// Open stroke (the happy ^ eyes): the visible runs only. Returns the run count.
static int sphere_stroke(const cpt* P, int n, cpt* out, int* rs, int* rn)
{
    int m = 0, runs = 0, pen = 0;
    for (int k = 0; k < n; k++) {
        v3 a = lift(P[k].x, P[k].y);
        if (a.z >= 0) {
            if (!pen && runs < 4) { rs[runs] = m; rn[runs++] = 0; }
            out[m++] = to_screen(a);
            rn[runs - 1]++;
            pen = 1;
        }
        if (k + 1 < n) {
            v3 b = lift(P[k + 1].x, P[k + 1].y);
            if ((a.z >= 0) != (b.z >= 0)) {
                if (!pen && runs < 4) { rs[runs] = m; rn[runs++] = 0; }
                out[m++] = to_screen(on_limb(horizon_angle(a, b)));
                rn[runs - 1]++;
                pen = b.z >= 0;
            }
        }
    }
    return runs;
}

// Mouth: the outline of the opening; drawn as a dark fill under an even white stroke (the lips).
static int mouth_pts(float smile, float open, float width, float skew, float wave, float x, cpt* out)
{
    float b = clampf(smile / 0.42f, -1, 1.7f);
    float o = clampf(open, 0, 1.2f);
    float ab = fminf(1, fabsf(b));
    float round = o * (1 - ab);
    float ro = fminf(1, o * 2.4f);
    float hw = 168 * (0.8f + 0.2f * fabsf(b)) * (1 - 0.2f * o) * (1 - 0.5f * round) * width;
    float y0 = 1222 + (b < 0 ? -b * 26 : 0) - (b > 1 ? (b - 1) * 24 : 0);
    float H = 150 * o;
    float up = 60 * b - 0.62f * H - 40 * round;
    float lo = 60 * b + 18 * ab + 0.38f * H + 30 * round;
    float ue = 1.2f - 0.7f * ro, le = 0.75f - 0.25f * ro;
    float cx = 1022 + x + skew * 30;
    enum { N = 24 };
    cpt upper[N + 1];
    for (int i = 0; i <= N; i++) {
        float u = -cosf(PI_F * i / N);
        float base = fmaxf(0, 1 - u * u);
        float lean = 1 + skew * 0.55f * u;
        float mid = y0 - skew * 46 * u + wave * 16 * sinf(u * PI_F * 2) * sqrtf(base);
        float yu = mid + up * lean * powf(base, ue);
        float X = cx + u * hw;
        upper[i].x = X;
        upper[i].y = yu;
        out[i].x = X;
        out[i].y = fmaxf(mid + lo * lean * powf(base, le), yu + 1);
    }
    int m = N + 1;
    for (int i = N - 1; i >= 1; i--) out[m++] = upper[i];
    return m;
}

// Polygon with each corner rounded by a quadratic through it (the page's roundPoly).
static int round_poly(const cpt* P, int n, float r, cpt* out)
{
    int m = 0;
    for (int i = 0; i < n; i++) {
        cpt p = P[i], e[2];
        const cpt* nb[2] = { &P[(i + n - 1) % n], &P[(i + 1) % n] };
        for (int s = 0; s < 2; s++) {
            float L = hypotf(nb[s]->x - p.x, nb[s]->y - p.y);
            if (L == 0) L = 1;
            float k = fminf(r, L / 2) / L;
            e[s].x = p.x + (nb[s]->x - p.x) * k;
            e[s].y = p.y + (nb[s]->y - p.y) * k;
        }
        out[m++] = e[0];
        for (int s = 1; s <= 4; s++) {
            float t = s / 4.0f, a = (1 - t) * (1 - t), bq = 2 * (1 - t) * t, c = t * t;
            out[m].x = a * e[0].x + bq * p.x + c * e[1].x;
            out[m].y = a * e[0].y + bq * p.y + c * e[1].y;
            m++;
        }
    }
    return m;
}

static int circle_pts(float cx, float cy, float r, int n, cpt* out)
{
    for (int i = 0; i < n; i++) {
        out[i].x = cx + r * cosf(6.2831853f * i / n);
        out[i].y = cy + r * sinf(6.2831853f * i / n);
    }
    return n;
}

// ---------- book prop ----------
static float ease(int e, float t);
static float book_top_y(float d)
{
    int n = NKEYS(BOOK_TOP), i = 1;
    while (i < n - 1 && d > BOOK_TOP[i].x - SPINE) i++;
    cpt a = BOOK_TOP[i - 1], b = BOOK_TOP[i];
    return a.y + ((b.y - a.y) * (d - (a.x - SPINE))) / (b.x - a.x);
}
// The page being turned, flip 0 (on the right half) .. 1 (on the left).
static int page_pts(float flip, cpt* out)
{
    float e = ease(EASE_INOUT, flip), s = sinf(PI_F * flip);
    int m = 0;
    out[m].x = SPINE; out[m++].y = 1890;
    float a1 = 0;
    for (int i = 0; i <= 16; i++) {
        float r = i / 16.0f, a = fminf(PI_F, PI_F * e + 0.45f * s * r * r);
        out[m].x = SPINE + r * PAGE_W * cosf(a);
        out[m].y = book_top_y(r * PAGE_W) + 40 - 400 * s * sinf(a) * powf(r, 0.7f);
        m++;
        a1 = a;
    }
    out[m].x = SPINE + 0.94f * PAGE_W * cosf(a1 - 0.12f * s);
    out[m++].y = 1890;
    return m;
}

// ---------- clips ----------
static float ease(int e, float t)
{
    switch (e) {
    case EASE_LIN: return t;
    case EASE_IN: return t * t * t;
    case EASE_OUT: { float u = 1 - t; return 1 - u * u * u; }
    case EASE_OUTBACK: { float c1 = 1.70158f, c3 = c1 + 1, u = t - 1; return 1 + c3 * u * u * u + c1 * u * u; }
    default: { if (t < 0.5f) return 4 * t * t * t; float u = -2 * t + 2; return 1 - u * u * u / 2; }
    }
}

static float sample(const ck_key* k, int n, float t)
{
    if (!n) return 0;
    if (t <= k[0].t) return k[0].v;
    for (int i = 0; i < n - 1; i++) {
        const ck_key *a = &k[i], *b = &k[i + 1];
        if (t <= b->t) {
            float d = b->t - a->t;
            float u = (t - a->t) / (d != 0 ? d : 1);
            return a->v + (b->v - a->v) * ease(b->ease, clamp01(u));
        }
    }
    return k[n - 1].v;
}

static void eval_clip(int ci, float t, float* pose)
{
    memcpy(pose, REST_POSE, sizeof REST_POSE);
    if (ci < 0) return;
    const ck_clip* c = &CK_CLIPS[ci];
    float time = c->loop ? fmodf(fmodf(t, c->length) + c->length, c->length) : clampf(t, 0, c->length);
    for (int i = 0; i < c->ntracks; i++) {
        const ck_track* tr = &CK_TRACKS[c->first_track + i];
        pose[tr->ch] = sample(&CK_KEYS[tr->first], tr->count, time);
    }
}

static float lerp_angle(float a, float b, float u)
{
    float d = fmodf(b - a + 540, 360) - 180;
    return a + d * u;
}
static float smoother(float u) { return u * u * u * (u * (u * 6 - 15) + 10); }

// ---------- springs ----------
typedef struct { float x, v; } spring;
static spring s_sp[SP_COUNT];

static float step_spring(int i, float target, float dt)
{
    // Closed form, so a long frame cannot blow the spring up.
    spring* s = &s_sp[i];
    float w = SPRING_DEF[i][1] * PI_F * 2, z = SPRING_DEF[i][2];
    float x0 = s->x - target, v0 = s->v;
    float wd = w * sqrtf(fmaxf(0, 1 - z * z));
    float e = expf(-z * w * dt), cs = cosf(wd * dt), sn = sinf(wd * dt);
    float A = x0, B = wd < 1e-4f ? 0 : (v0 + z * w * x0) / wd;
    s->x = target + e * (A * cs + B * sn);
    s->v = e * ((B * wd - A * z * w) * cs - (A * wd + B * z * w) * sn);
    if (!isfinite(s->x) || !isfinite(s->v)) { s->x = target; s->v = 0; }
    return s->x;
}

static void snap_springs(const float* pose)
{
    for (int i = 0; i < SP_COUNT; i++) {
        s_sp[i].x = SPRING_CH[i] >= 0 ? pose[(int)SPRING_CH[i]] : 0;
        s_sp[i].v = 0;
    }
}

// ---------- state ----------
static struct {
    int name, prev;
    float t, prev_t, blend, clock;
    float blinks[8];
    int nblinks;
    float next_blink;
    float sac_x, sac_y, sac_next;
    float vis_open, vis_width;
    int fid;                       // FIDGETS index, -1 none
    float fid_start, fid_hold, fid_next, fid_gate;
} S;
static int s_look_hold;
static float s_look_x, s_look_y;
static float s_viseme_time, s_zclock, s_twclock, s_last_yaw, s_last_hop;
static int s_freeze, s_poke_turn;
static struct { int kind; float t; } s_pokes[8];
static int s_npokes;
enum { POKE_SPIN, POKE_BOUNCE, POKE_NOD };

static const ck_clip* clip(void) { return &CK_CLIPS[S.name]; }

static float fidget_amount(void)
{
    if (S.fid < 0) return 0;
    float age = S.clock - S.fid_start, a = 0;
    if (age < 0.2f) a = ease(EASE_OUT, age / 0.2f);
    else if (age < 0.2f + S.fid_hold) a = 1;
    else if (age < 0.45f + S.fid_hold) a = 1 - ease(EASE_INOUT, (age - 0.2f - S.fid_hold) / 0.25f);
    return a * S.fid_gate;
}

static void trigger_blink(float delay)
{
    if (S.nblinks < 8) S.blinks[S.nblinks++] = S.clock + delay;
}

static float blink_open(void)
{
    float closed = 0;
    int keep = 0;
    for (int i = 0; i < S.nblinks; i++) {
        float start = S.blinks[i], age = S.clock - start;
        if (age < -0.01f) { S.blinks[keep++] = start; continue; }
        if (age > 0.22f) continue;
        S.blinks[keep++] = start;
        float k = age < 0.055f ? 1 - ease(EASE_OUT, age / 0.055f) : ease(EASE_OUT, (age - 0.055f) / 0.1f);
        closed = fmaxf(closed, 1 - k);
    }
    S.nblinks = keep;
    return 1 - closed;
}

// ---------- pokes (impulses added after the springs) ----------
static float hump(float a, float t0, float t1)
{
    if (a <= t0 || a >= t1) return 0;
    float s = sinf(PI_F * (a - t0) / (t1 - t0));
    return s * s;
}
static void poke_idx(int kind)
{
    if (s_freeze) return;
    if (s_npokes < 8) { s_pokes[s_npokes].kind = kind; s_pokes[s_npokes].t = 0; s_npokes++; }
    trigger_blink(0.02f);
}
static void poke_sum(float dt, float* yaw, float* pitch, float* hop, float* sq)
{
    *yaw = *pitch = *hop = *sq = 0;
    for (int i = s_npokes - 1; i >= 0; i--) {
        s_pokes[i].t += dt;
        float a = fminf(1, s_pokes[i].t / POKE_LEN[s_pokes[i].kind]);
        if (s_pokes[i].kind == POKE_SPIN) *yaw += 180 * (1 - cosf(PI_F * a));
        else if (s_pokes[i].kind == POKE_NOD) *pitch += 16 * hump(a, 0, 1);
        else {
            *hop -= 46 * sinf(PI_F * clamp01((a - 0.14f) / 0.72f));
            *sq += 0.09f * (hump(a, 0, 0.18f) + hump(a, 0.82f, 1)) - 0.05f * hump(a, 0.18f, 0.82f);
        }
        if (a >= 1) {
            for (int j = i; j < s_npokes - 1; j++) s_pokes[j] = s_pokes[j + 1];
            s_npokes--;
        }
    }
}

static void pose_at(float* out)
{
    float a[CH_COUNT], b[CH_COUNT];
    eval_clip(S.prev, S.prev_t, a);
    eval_clip(S.name, S.t, b);
    float u = smoother(fminf(1, S.blend));
    for (int i = 0; i < CH_COUNT; i++)
        out[i] = CH_IS_ANGLE[i] ? lerp_angle(a[i], b[i], u) : a[i] + (b[i] - a[i]) * u;
}

static void play_idx(int ci)
{
    S.prev = S.name;
    S.prev_t = S.t;
    S.name = ci;
    S.t = 0;
    S.blend = 0;
    if (CK_CLIPS[ci].blink_on_start) trigger_blink(0.05f);
    if (CK_CLIPS[ci].gaze == GAZE_LOCKED) { S.sac_x = 0; S.sac_y = 0; }
}

// ---------- draw ----------
#define MW gp_solid(0xffffff, 1)
#define MB gp_solid(0x000000, 1)
#define GAP 12.0f   // the page's .gap stroke is 24 wide, painted under the fill: 12 shows outside

static void gap_shape(int target, gm m, const cpt* p, int n, float gap, gpaint stroke, gpaint fill)
{
    gfx_shape(target, stroke, 0);
    gfx_offset(m, p, n, gap);
    gfx_shape(target, fill, 0);
    gfx_poly(m, p, n);
}
static void gap_mask(gm m, const ccontour* c)
{
    gap_shape(GFX_MASK, m, c[0].pts, c[0].n, GAP, MB, MW);
}
static void stroke_all(int target, gm m, const ccontour* cs, int nc, float width, gpaint p, const gclip* clip)
{
    gfx_shape(target, p, clip);
    for (int i = 0; i < nc; i++) gfx_stroke(m, cs[i].pts, cs[i].n, cs[i].closed, width);
}

// Face geometry for this frame, art space. Drawn once, and again through the lens.
static cpt f_panel[512], f_mouth[160], f_disc[2][256], f_sock[2][192], f_pup[2][96], f_arc[2][48];
static int n_panel, n_mouth, n_disc[2], n_sock[2], n_pup[2], n_arc_runs[2], arc_rs[2][4], arc_rn[2][4];
static float arc_w[2];

// shape: 0 open eye, +1 happy ^, -1 asleep. The first half closes the eye, the second bends the line.
static void eye_geom(int i, float open, float shape, float gx, float gy)
{
    const ceye* e = &G_EYES[i];
    float ex = e->c.x, ey = e->c.y;
    float squeeze = clamp01(fabsf(shape) * 2), arcA = clamp01(fabsf(shape) * 2 - 1);
    n_disc[i] = n_sock[i] = n_pup[i] = n_arc_runs[i] = 0;
    if (arcA > 0.01f) {
        cpt P[17];
        for (int k = 0; k <= 16; k++) {
            float u = -1 + k / 8.0f;
            P[k].x = ex + u * 128;
            P[k].y = shape > 0 ? ey + 28 * arcA - 123 * arcA * (1 - u * u) : ey + 40 * arcA + 58 * arcA * (1 - u * u);
        }
        n_arc_runs[i] = sphere_stroke(P, 17, f_arc[i], arc_rs[i], arc_rn[i]);
        arc_w[i] = roundf(27 + (shape > 0 ? 35 : 12) * arcA);
        return;
    }
    float sy = fmaxf(0.075f, open * (1 - squeeze));
    float sx = 0.94f + fminf(sy, 1.2f) * 0.06f;
    float ss = fmaxf(0, (sy - 0.12f) / 0.88f);   // socket closes a little sooner, so a shut eye is a clean bar
    warp disc = { ex, ey, sx, sy, 0, 0 }, inner = { ex, ey, sx, ss, gx, gy };
    n_disc[i] = sphere_shape(e->disc, e->ndisc, &disc, 1, f_disc[i]);
    if (ss > 0.02f) n_sock[i] = sphere_shape(e->sock, e->nsock, &inner, 1, f_sock[i]);
    if (ss > 0.3f) n_pup[i] = sphere_shape(e->pup, e->npup, &inner, 1, f_pup[i]);
}

static void draw_face(gm M, const gclip* clip)
{
    gfx_shape(GFX_MASK, MB, clip);
    gfx_ellipse(M, SPH_CX, SPH_CY, SPH_RX + GAP, SPH_RY + GAP);
    gfx_shape(GFX_MASK, MW, clip);
    gfx_ellipse(M, SPH_CX, SPH_CY, SPH_RX, SPH_RY);
    if (n_panel) { gfx_shape(GFX_MASK, MB, clip); gfx_poly(M, f_panel, n_panel); }
    for (int i = 0; i < 2; i++) if (n_disc[i]) { gfx_shape(GFX_MASK, MW, clip); gfx_poly(M, f_disc[i], n_disc[i]); }
    for (int i = 0; i < 2; i++) if (n_sock[i]) { gfx_shape(GFX_MASK, MB, clip); gfx_poly(M, f_sock[i], n_sock[i]); }
    for (int i = 0; i < 2; i++) if (n_pup[i]) { gfx_shape(GFX_MASK, MW, clip); gfx_poly(M, f_pup[i], n_pup[i]); }
    for (int i = 0; i < 2; i++) {
        if (!n_arc_runs[i]) continue;
        gfx_shape(GFX_MASK, MW, clip);
        for (int r = 0; r < n_arc_runs[i]; r++) gfx_stroke(M, &f_arc[i][arc_rs[i][r]], arc_rn[i][r], 0, arc_w[i]);
    }
    if (n_mouth) {
        gfx_shape(GFX_MASK, MB, clip);
        gfx_poly(M, f_mouth, n_mouth);
        gfx_shape(GFX_MASK, MW, clip);
        gfx_stroke(M, f_mouth, n_mouth, 1, 24);
    }
}

static void draw_leaf(gm m, float ink)
{
    gap_shape(GFX_MASK, m, S_LEAF_SKIN[0].pts, S_LEAF_SKIN[0].n, GAP, gp_solid(0, ink), MW);
    gfx_shape(GFX_MASK, gp_solid(0, ink), 0);
    gfx_poly(m, S_LEAF_VEIN[0].pts, S_LEAF_VEIN[0].n);
}

static void apply(const float* pose, float dt)
{
    const int freeze = s_freeze;
    const int gaze = clip()->gaze;
    const int tracking = s_look_hold && gaze != GAZE_LOCKED;
    const float aimW = gaze == GAZE_MICRO ? 0.55f : 1;
    const float nx = tracking ? s_look_x * aimW : 0, ny = tracking ? s_look_y * aimW : 0;
    const float dartX = gaze == GAZE_LOCKED || tracking ? 0 : S.sac_x * (gaze == GAZE_MICRO ? 0.45f : 1);
    const float dartY = gaze == GAZE_LOCKED || tracking ? 0 : S.sac_y * (gaze == GAZE_MICRO ? 0.45f : 1);
    // Looking is mostly a turn of the head on the sphere. Pupils lead it a little.
    const float lookTX = pose[CH_lookX] + (tracking ? nx * 2.2f : dartX);
    const float lookTY = pose[CH_lookY] + (tracking ? ny * 1.6f : dartY);
    const float yawT = pose[CH_yaw] + (tracking ? nx * MAX_YAW : dartX * 2.2f);
    const float pitchT = pose[CH_pitch] + (tracking ? ny * MAX_PITCH : dartY * 1.6f);
#define RUN(sp, target) (freeze ? (target) : step_spring(sp, (target), dt))
    float lookX = RUN(SP_lookX, lookTX), lookY = RUN(SP_lookY, lookTY);
    float headRot = RUN(SP_headRot, pose[CH_headRot]);
    float pk_yaw = 0, pk_pitch = 0, pk_hop = 0, pk_sq = 0;
    if (!freeze) poke_sum(dt, &pk_yaw, &pk_pitch, &pk_hop, &pk_sq);
    // Keep the yaw spring within half a turn of its target (clips that turn to 360 and loop).
    if (!freeze) s_sp[SP_yaw].x += 360 * floorf((yawT - s_sp[SP_yaw].x) / 360 + 0.5f);
    float yaw = RUN(SP_yaw, yawT) + pk_yaw;
    float pitch = RUN(SP_pitch, pitchT) + pk_pitch;
    float hop = pose[CH_hop] + pk_hop, sq = pose[CH_squash] + pk_sq;

    // Follow-through: leaf and ears lag behind turns and hops.
    float inv = freeze || dt <= 0 ? 0 : 1 / dt;
    float yawVel = (fmodf(fmodf(yaw - s_last_yaw, 360) + 540, 360) - 180) * inv;
    float hopVel = (hop - s_last_hop) * inv;
    s_last_yaw = yaw;
    s_last_hop = hop;
    float leafAng = RUN(SP_leaf, pose[CH_leaf] - yawVel * 0.035f + hopVel * 0.05f);
    float aL = RUN(SP_earL, pose[CH_earL] - hopVel * 0.05f);
    float aR = RUN(SP_earR, pose[CH_earR] + hopVel * 0.05f);

    float showX = clampf(lookX, -8.5f, 8.5f), showY = clampf(lookY, -6.2f, 6.2f);
    float leanX = tracking ? nx * 8 : 0, leanY = tracking ? ny * 6 : 0;

    gm B = mul3(gm_tr(0, hop), gm_tr(200, 280), gm_mul(gm_rot(pose[CH_bodyRot]), gm_tr(-200, -280)));
    float sy = fmaxf(0.6f, 1 - sq), sx = powf(sy, -0.68f);
    gm SQ = mul3(gm_tr(200, 395), gm_sc(sx, sy), gm_tr(-200, -395));
    gm K = mul3(gm_tr(pose[CH_headX] + leanX, pose[CH_headY] + leanY), gm_tr(200, 272),
                gm_mul(gm_rot(headRot), gm_tr(-200, -272)));

    set_rot(yaw, pitch);
    n_panel = sphere_shape(G_PANEL, NKEYS(G_PANEL), 0, 2, f_panel);

    float open = pose[CH_eyeOpen] * blink_open();
    float gx = showX * LOOK, gy = showY * LOOK;
    eye_geom(0, open * (1 - pose[CH_wink]), fmaxf(pose[CH_eyeShape], pose[CH_wink]) - pose[CH_eyeSleep], gx, gy);
    eye_geom(1, open, pose[CH_eyeShape] - pose[CH_eyeSleep], gx, gy);

    float mOpen = pose[CH_mouthOpen], mWidth = pose[CH_mouthWidth];
    if (clip()->speak && S.blend > 0.45f) {
        mOpen = fmaxf(mOpen, S.vis_open);
        mWidth *= S.vis_width;
    }
    float fa = freeze ? 0 : fidget_amount();
    static const float NOFID[6] = { 0 };
    const float* F = S.fid >= 0 ? FIDGETS[S.fid] : NOFID;   // smile open width skew wave x
    {
        cpt mp[64];
        int n = mouth_pts(RUN(SP_mSmile, pose[CH_smile] + F[0] * fa), RUN(SP_mOpen, mOpen + F[1] * fa),
                          RUN(SP_mWidth, mWidth * (1 + F[2] * fa)), RUN(SP_mSkew, pose[CH_mouthSkew] + F[3] * fa),
                          RUN(SP_mWave, pose[CH_mouthWave] + F[4] * fa), RUN(SP_mX, pose[CH_mouthX] + F[5] * fa), mp);
        n_mouth = sphere_shape(mp, n, 0, 1, f_mouth);
    }

    // Prop springs, run in the page's order.
    float hatV = RUN(SP_hat, pose[CH_hat]);
    int hatOn = hatV > 0.35f;
    float bookUp = RUN(SP_book, pose[CH_book]);
    float ribbon = RUN(SP_ribbon, -(pose[CH_bookRot] - (1 - bookUp) * 10 + pose[CH_bodyRot]));
    s_zclock = freeze ? S.t : pose[CH_zzz] > 0.01f ? s_zclock + dt : 0;
    if (s_zclock > 66) s_zclock -= 33;   // keep float precision; whole Z cycles (3.3 s)
    float lapV = RUN(SP_laptop, pose[CH_laptop]);
    float hamV = RUN(SP_hammer, pose[CH_hammer]);
    float lensV = RUN(SP_lens, pose[CH_lens]);
    float cloverV = RUN(SP_clover, pose[CH_clover]);
    float thumbV = RUN(SP_thumb, pose[CH_thumb]);
    s_twclock = freeze ? S.t : pose[CH_sparkle] > 0.01f ? s_twclock + dt : 0;
    if (s_twclock > 19) s_twclock -= 9.5f;   // whole twinkle cycles (0.95 s)

    // Coin swivel: Citra on the badge is the front, the logo disc the back.
    float ca = fmodf(fmodf(pose[CH_coin], 360) + 360, 360);
    int back = ca > 90 && ca < 270;
    float csx = fmaxf(0.001f, fabsf(cosf(ca * D2R)));
    float shade = 0.22f * (1 - fabsf(cosf(ca * D2R)));
    const gm V = view();
    const gm CS = mul3(gm_tr(200, 260), gm_sc(csx, 1), gm_tr(-200, -260));
    const gm R = gm_mul(V, CS);   // the mask is drawn in the front coin's space

    gfx_begin();
    if (!back) {
        // The mascot mask: bob > squash > skull > art.
        gm H = gm_mul(mul3(R, B, SQ), gm_mul(K, ART));
        gap_mask(gm_mul(H, gm_mul(card_matrix(EAR_Z), gm_rot_at(-aL * 0.45f, 1024, 1048))), S_EAR_L);
        gap_mask(gm_mul(H, gm_mul(card_matrix(EAR_Z), gm_rot_at(-aR * 0.45f, 1024, 1048))), S_EAR_R);
        // The leaf swaps layers at the horizon and goes edge-on at 90 degrees; fade its ink at both.
        gm Lf = gm_mul(H, gm_mul(card_matrix(LEAF_Z), gm_rot_at(leafAng, 960, 555)));
        float leafDepth = card_depth(960, 555, LEAF_Z);
        float ink = fminf(clamp01(fabsf(leafDepth) / 0.12f), clamp01(fabsf(R_cyw) / 0.3f));
        if (!hatOn && leafDepth < 0) draw_leaf(Lf, ink);
        draw_face(H, 0);
        if (!hatOn && leafDepth >= 0) draw_leaf(Lf, ink);

        // Hand lens over the screen-right eye; the glass shows the face magnified LENS_M.
        float lv = lensV * clamp01(lift(G_EYES[1].c.x, G_EYES[1].c.y).z / 0.35f);
        if (lv >= 0.02f) {
            cpt ec = to_screen(lift(G_EYES[1].c.x, G_EYES[1].c.y));
            float cx = ec.x + sinf(S.clock * 1.7f) * 10, cy = ec.y + sinf(S.clock * 2.3f) * 12 + (1 - lv) * 300;
            gm L = mul3(H, gm_tr(cx, cy), gm_sc(lv, lv));
            gap_shape(GFX_MASK, gm_mul(L, gm_rot(-38)), S_LENS_HANDLE[0].pts, S_LENS_HANDLE[0].n, GAP, MB, MW);
            gfx_shape(GFX_MASK, MB, 0);
            gfx_ellipse(L, 0, 0, 244, 244);
            cpt lc = gm_ap(L, 0, 0);
            float lr = 190 * gm_scale(L);
            gclip glass = { lc.x, lc.y, lr, lr };
            draw_face(gm_mul(H, mul3(gm_tr(cx, cy), gm_sc(LENS_M, LENS_M), gm_tr(-cx, -cy))), &glass);
            gfx_shape(GFX_MASK, gp_solid(0xffffff, 0.06f), &glass);
            gfx_ellipse(L, 0, 0, 190, 190);
            stroke_all(GFX_MASK, L, S_LENS_GLINT, S_LENS_GLINT_N, 20, gp_solid(0xffffff, 0.55f), &glass);
            cpt ring[48];
            gfx_shape(GFX_MASK, MW, 0);
            gfx_stroke(L, ring, circle_pts(0, 0, 211, 48, ring), 1, 42);
        }

        // Props: in front of the head, rising in from the bottom of the screen. The page clips
        // them to its badge circle; here the whole screen is the badge.
        gm P = mul3(R, B, ART);
        if (lapV >= 0.003f) {   // laptop, back of the lid toward us; its light spills onto the face
            gm T = mul3(P, gm_tr(0, (1 - lapV) * 1300 - pose[CH_tap] * 6), gm_rot_at((1 - lapV) * 8, 1024, 1700));
            float glow = clamp01(lapV) * (0.85f + 0.15f * pose[CH_tap]);
            gfx_shape(GFX_MASK, gp_radial(mul3(T, gm_tr(1024, 1316), gm_sc(480, 270)), 0xffffff, 0.34f * glow, 0xffffff, 0), 0);
            gfx_ellipse(T, 1024, 1316, 480, 270);
            gap_mask(T, S_LID);
            gm TL = mul3(T, gm_tr(1024, 1600), gm_mul(gm_sc(0.28f, 0.28f), gm_tr(-900, -338)));
            gap_shape(GFX_MASK, TL, S_LEAF_SKIN[0].pts, S_LEAF_SKIN[0].n, GAP, MB, MB);
            gap_mask(T, S_LAP_BASE);
        }
        if (hamV >= 0.003f) {   // plank, nail and hammer; the grip follows the nail down
            gm T = mul3(P, gm_tr(0, (1 - hamV) * 1300), gm_rot_at((1 - hamV) * -8, 1024, 1760));
            gap_mask(T, S_BOARD);
            stroke_all(GFX_MASK, T, S_BOARD_INK, S_BOARD_INK_N, 13, MB, 0);
            float top = 1710 - (190 * (1 - pose[CH_nail]) + 6) - 30, N = NAIL_X;
            cpt nail[8] = { { N - 50, top }, { N + 50, top }, { N + 50, top + 30 }, { N + 14, top + 30 },
                            { N + 14, 1712 }, { N - 14, 1712 }, { N - 14, top + 30 }, { N - 50, top + 30 } }, np[48];
            gap_shape(GFX_MASK, T, np, round_poly(nail, 8, 8, np), GAP, MB, MW);
            float spark = pose[CH_spark];
            if (spark >= 0.02f) {
                gfx_shape(GFX_MASK, gp_solid(0xffffff, spark), 0);
                for (int i = 0; i < 5; i++) {
                    float a = (-165 + i * 37.5f) * D2R, ra = 70 + (1 - spark) * 90, rb = ra + 90 * spark;
                    cpt ln[2] = { { N + cosf(a) * ra, top + sinf(a) * ra }, { N + cosf(a) * rb, top + sinf(a) * rb } };
                    gfx_stroke(T, ln, 2, 0, 17);
                }
            }
            gm Th = mul3(T, gm_tr(N + 420, top - 150), gm_rot(pose[CH_swing]));
            gap_mask(Th, S_HAM_HANDLE);
            gap_mask(Th, S_HAM_HEAD);
            stroke_all(GFX_MASK, Th, S_HAM_INK, S_HAM_INK_N, 13, MB, 0);
        }
        for (int i = 0; i < 3; i++) {   // Zs drift up from beside the head, one every 1.1 s
            float age = s_zclock / 3.3f - i / 3.0f, u = fmodf(age, 1);
            float a = age < 0 ? 0 : pose[CH_zzz] * clamp01(u / 0.15f) * clamp01((1 - u) / 0.4f);
            if (a < 0.01f) continue;
            float x = 1660 + u * 280 + sinf(u * 7 + i * 2) * 45, y = 600 - u * 640, rot = -12 + sinf(u * 5 + i * 2) * 10;
            gm T = mul3(P, gm_tr(x, y), gm_mul(gm_rot(rot), gm_sc(0.6f + u * 0.9f, 0.6f + u * 0.9f)));
            stroke_all(GFX_MASK, T, S_ZZZ, S_ZZZ_N, 24, gp_solid(0xffffff, a), 0);
        }
        if (bookUp >= 0.003f) {   // book held up, covers toward us; halves hinge at the spine
            float b = bookUp, yawB = pose[CH_bookYaw];
            gm T = mul3(P, gm_tr(0, (1 - b) * 1350 + pose[CH_bookY]), gm_rot_at(pose[CH_bookRot] - (1 - b) * 10, 1024, 1600));
            float k = cosf(20 * D2R), sR = cosf((20 - yawB) * D2R) / k, sL = cosf((20 + yawB) * D2R) / k;
#define BX(px) (SPINE + ((px) - SPINE) * ((px) < SPINE ? sL : sR))
            gap_mask(gm_mul(T, gm_rot_at(ribbon, 1024, 1960)), S_RIBBON);
            float flip = pose[CH_page];
            cpt buf[24], rp[128];
            if (flip > 0.002f && flip < 0.998f) {
                int n = page_pts(flip, buf);
                for (int i = 0; i < n; i++) buf[i].x = BX(buf[i].x);
                gap_shape(GFX_MASK, T, rp, round_poly(buf, n, 34, rp), GAP, MB, MW);
            }
            int n = NKEYS(BOOK_SIL);
            for (int i = 0; i < n; i++) { buf[i].x = BX(BOOK_SIL[i].x); buf[i].y = BOOK_SIL[i].y; }
            gap_shape(GFX_MASK, T, rp, round_poly(buf, n, 30, rp), GAP, MB, MW);
            gfx_shape(GFX_MASK, MB, 0);
            cpt spine[2] = { { SPINE, 1302 }, { SPINE, 1980 } };
            gfx_stroke(T, spine, 2, 0, 15);
            for (int l = 0; l < NKEYS(BOOK_LINES); l++)
                for (int mir = 0; mir < 2; mir++) {
                    cpt ln[2];
                    for (int j = 0; j < 2; j++) {
                        float px = BOOK_LINES[l][j].x;
                        if (mir) px = 2 * SPINE - px;
                        ln[j].x = BX(px);
                        ln[j].y = BOOK_LINES[l][j].y;
                    }
                    gfx_stroke(T, ln, 2, 0, 15);
                }
#undef BX
        }

        // Front of the coin: Citra painted through the mask onto the orange background.
        gfx_composite(0xffffff);
    }

    // Sticker extras: own colours, outside the mask, not on the body.
    const gm SV = gm_mul(V, ART);
    if (cloverV >= 0.01f) {
        gm T = mul3(SV, gm_tr(CLOVER_AT.x, CLOVER_AT.y), gm_mul(gm_rot(pose[CH_cloverRot] - (1 - cloverV) * 70), gm_sc(cloverV, cloverV)));
        stroke_all(GFX_COLOR, T, S_STEM, S_STEM_N, 40, gp_solid(0x34bc40, 1), 0);
        const ccontour* leaves[4] = { S_CLOVER_LEAF0, S_CLOVER_LEAF1, S_CLOVER_LEAF2, S_CLOVER_LEAF3 };
        for (int i = 0; i < 4; i++)
            gap_shape(GFX_COLOR, T, leaves[i][0].pts, leaves[i][0].n, 12, gp_solid(0xffffff, 1), gp_solid(0x34bc40, 1));
        stroke_all(GFX_COLOR, T, S_CLOVER_INK, S_CLOVER_INK_N, 16, gp_solid(0xffffff, 0.85f), 0);
    }
    if (thumbV >= 0.01f) {
        float pump = pose[CH_thumbPump];
        gm T = mul3(SV, gm_tr(THUMB_AT.x, THUMB_AT.y - 70 * pump),
                    gm_mul(gm_rot(-8 - 12 * pump - (1 - thumbV) * 50), gm_sc(1.35f * thumbV, 1.35f * thumbV)));
        const ccontour* parts[5] = { S_PALM, S_FINGER0, S_FINGER1, S_FINGER2, S_FINGER3 };
        for (int i = 0; i < 5; i++)
            gap_shape(GFX_COLOR, T, parts[i][0].pts, parts[i][0].n, 17, gp_solid(0xff7b1d, 1), gp_solid(0xffffff, 1));
        stroke_all(GFX_COLOR, T, S_THUMB_CREASE, S_THUMB_CREASE_N, 20, gp_solid(0xff7b1d, 1), 0);
    }
    for (int i = 0; i < NKEYS(TWINKLES); i++) {   // twinkles pop one after another
        float age = s_twclock / 0.95f - i * 0.21f, u = fmodf(age, 1);
        float sn = sinf(PI_F * clamp01(u / 0.62f));
        float a = age < 0 ? 0 : pose[CH_sparkle] * sn * sn;
        if (a < 0.02f) continue;
        float s = a * TWINKLES[i][2] * 150;
        gm T = mul3(SV, gm_tr(TWINKLES[i][0], TWINKLES[i][1]), gm_mul(gm_rot(u * 50), gm_sc(s, s)));
        gfx_shape(GFX_COLOR, gp_linear(gm_ap(T, -1, -1), gm_ap(T, 1, 1), 0xffc300, 1, 0xff7b1d, 1), 0);
        gfx_poly(T, S_TWINKLE[0].pts, S_TWINKLE[0].n);
    }

    // Santa hat: its own copy of the head's transforms, plus the head's turn as a card.
    if (hatV >= 0.01f) {
        gm T = gm_mul(gm_mul(mul3(V, B, SQ), gm_mul(K, ART)),
                      mul3(card_matrix(HAT_Z), gm_tr(0, -(1 - hatV) * 900), gm_rot_at(-6, 1024, 380)));
        gap_shape(GFX_COLOR, T, S_HAT_CONE[0].pts, S_HAT_CONE[0].n, 11, gp_solid(0x9e1219, 1), gp_solid(0xe0242b, 1));
        gap_shape(GFX_COLOR, T, S_HAT_POM[0].pts, S_HAT_POM[0].n, 10, gp_solid(0xd7cfc7, 1), gp_solid(0xffffff, 1));
        gap_shape(GFX_COLOR, T, S_HAT_BRIM[0].pts, S_HAT_BRIM[0].n, 10, gp_solid(0xd7cfc7, 1), gp_solid(0xffffff, 1));
    }

    float snow = pose[CH_snow];
    if (snow >= 0.01f) {
        for (int i = 0; i < NKEYS(FLAKES); i++) {   // the whole screen is the snow globe
            const float* fk = FLAKES[i];   // x r laps off amp sways
            float y = 74 + fmodf(pose[CH_snowT] * fk[2] + fk[3], 1) * 372;
            float x = fk[0] + sinf(2 * PI_F * (pose[CH_snowT] * fk[5] + fk[3])) * fk[4];
            gfx_shape(GFX_COLOR, gp_solid(0xffffff, fminf(1, snow)), 0);
            gfx_ellipse(V, x, y, fk[1], fk[1]);
        }
    }

    // Back of the coin: the logo on a near-white disc, then the shine.
    if (back) {
        gm CB = gm_mul(V, CS);
        gfx_shape(GFX_COLOR, gp_linear(gm_ap(CB, 25, 85), gm_ap(CB, 375, 435), 0xf5f2ef, 1, 0xe8e2dc, 1), 0);
        gfx_ellipse(CB, 200, 260, 175, 175);
        cpt rim[96];
        gfx_shape(GFX_COLOR, gp_solid(0xe4ddd6, 1), 0);
        gfx_stroke(CB, rim, circle_pts(200, 260, 175, 96, rim), 1, 2);
        gm LG = mul3(CB, gm_tr(83.69f, 143.44f), gm_sc(1.25f, 1.25f));
        for (int i = 0; i < S_LOGO_N; i++) {
            gfx_shape(GFX_COLOR, gp_solid(S_LOGO[i].rgb, 1), 0);
            for (int c = 0; c < S_LOGO[i].n; c++) gfx_poly(LG, S_LOGO[i].c[c].pts, S_LOGO[i].c[c].n);
        }
        float shine = pose[CH_shine];
        if (shine > 0.001f && shine < 0.999f) {
            cpt c = gm_ap(CB, 200, 260);
            gclip disc = { c.x, c.y, 176 * fabsf(CB.a), 176 * fabsf(CB.d) };
            gm T = mul3(CB, gm_tr(200 - 260 + 520 * shine, 260 - 260 + 520 * shine), gm_rot(45));
            static const float BANDS[2][2] = { { -44, 88 }, { -110, 30 } };   // x, width: soft band, thin glint
            for (int i = 0; i < 2; i++)
                for (int h = 0; h < 2; h++) {   // each band fades in to its middle, then out
                    float x0 = BANDS[i][0] + h * BANDS[i][1] / 2, x1 = x0 + BANDS[i][1] / 2;
                    cpt q[4] = { { x0, -300 }, { x1, -300 }, { x1, 300 }, { x0, 300 } };
                    gfx_shape(GFX_COLOR, gp_linear(gm_ap(T, x0, 0), gm_ap(T, x1, 0), 0xffffff, (float)h, 0xffffff, (float)!h), &disc);
                    gfx_poly(T, q, 4);
                }
        }
        if (shade > 0.002f) { gfx_shape(GFX_COLOR, gp_solid(0, shade), 0); gfx_ellipse(CB, 200, 260, 176, 176); }
    }
#undef RUN
}

static void update_viseme(float dt)
{
    const float step = 0.092f;
    const int nv = NKEYS(VISEME);
    s_viseme_time = fmodf(s_viseme_time + dt, step * nv);
    int i = (int)floorf(s_viseme_time / step);
    float u = fmodf(s_viseme_time, step) / step;
    const float *a = VISEME[i % nv], *b = VISEME[(i + 1) % nv];
    float su = u * u * (3 - 2 * u);
    S.vis_open = a[0] + (b[0] - a[0]) * su;
    S.vis_width = a[1] + (b[1] - a[1]) * su;
}

// Shift every absolute time back, so the float clock never runs out of precision.
static void rebase(float by)
{
    S.clock -= by;
    S.next_blink -= by;
    S.sac_next -= by;
    S.fid_start -= by;
    S.fid_next -= by;
    for (int i = 0; i < S.nblinks; i++) S.blinks[i] -= by;
}

void rig_tick(float dt)
{
    S.clock += dt;
    S.t += dt;
    S.prev_t += dt;
    if (S.clock > 1000) rebase(1000);
    const ck_clip* c = clip();
    if (c->loop && S.t > 1000 * c->length) S.t -= 1000 * c->length;   // same phase, still precise
    if (S.blend < 1) S.blend = fminf(1, S.blend + dt / c->blend_in);
    if (!c->loop && S.t >= c->length && S.blend >= 1 && c->then >= 0) play_idx(c->then);
    c = clip();
    const int locked = c->gaze == GAZE_LOCKED;
    const int canFidget = !locked && c->gaze == GAZE_FREE && !c->speak;
    S.fid_gate = clamp01(S.fid_gate + (canFidget ? dt : -dt) / 0.2f);
    if (canFidget && S.clock >= S.fid_next) {
        float hold = 0.8f + rnd() * 0.9f;
        S.fid = (int)(rnd() * NKEYS(FIDGETS));
        S.fid_start = S.clock;
        S.fid_hold = hold;
        S.fid_next = S.clock + hold + 3 + rnd() * 4.5f;
    }
    if ((!locked || c->blinks) && S.clock >= S.next_blink) {
        trigger_blink(0);
        if (rnd() < 0.22f) trigger_blink(0.18f);
        S.next_blink = S.clock + 2.2f + rnd() * 2.6f;
    } else if (locked && S.clock >= S.next_blink) {
        S.next_blink = S.clock + 0.35f;
    }
    if (!locked && S.clock >= S.sac_next) {
        int g = (int)(rnd() * NKEYS(GAZES));
        S.sac_x = GAZES[g][0];
        S.sac_y = GAZES[g][1];
        S.sac_next = S.clock + 0.8f + rnd() * 1.3f;
    }
    update_viseme(dt);
    float pose[CH_COUNT];
    pose_at(pose);
    apply(pose, dt);
}

void rig_init(uint32_t seed)
{
    memset(&S, 0, sizeof S);
    S.name = S.prev = CLIP_idle;
    S.blend = 1;
    S.next_blink = 1.5f;
    S.sac_next = 0.8f;
    S.fid = -1;
    S.fid_next = 4;
    S.vis_width = 1;
    for (int i = 0; i < SP_COUNT; i++) { s_sp[i].x = SPRING_DEF[i][0]; s_sp[i].v = 0; }
    s_rng = seed ? seed : 0x2545f491;
    s_freeze = s_look_hold = s_npokes = s_poke_turn = 0;
    s_viseme_time = s_zclock = s_twclock = s_last_yaw = s_last_hop = 0;
}

static int find_clip(const char* name)
{
    for (int i = 0; i < CLIP_COUNT; i++)
        if (!strcmp(CK_CLIPS[i].name, name)) return i;
    return -1;
}

void rig_still(const char* name, float t)
{
    int ci = find_clip(name);
    rig_init(1);
    if (ci >= 0) S.name = S.prev = ci;
    S.t = t;
    s_freeze = 1;
    if (clip()->speak) { s_viseme_time = t; update_viseme(0); }
    float pose[CH_COUNT];
    pose_at(pose);
    snap_springs(pose);
    apply(pose, 0);
}

int rig_play(const char* name)
{
    int ci = find_clip(name);
    if (ci < 0) return 0;
    play_idx(ci);
    return 1;
}

int rig_poke(const char* kind)
{
    static const char* K[3] = { "spin", "bounce", "nod" };
    for (int i = 0; i < 3; i++)
        if (!strcmp(kind, K[i])) { poke_idx(i); return 1; }
    return 0;
}

void rig_look(int hold, float x, float y)
{
    s_look_hold = hold;
    s_look_x = clampf(x, -1, 1);
    s_look_y = clampf(y, -1, 1);
}

void rig_tap(void)
{
    if (S.name == CLIP_sleep || S.name == CLIP_asleep) { play_idx(CLIP_surprise); return; }
    static const int CYCLE[4] = { POKE_SPIN, POKE_BOUNCE, POKE_NOD, POKE_BOUNCE };
    poke_idx(CYCLE[s_poke_turn++ % 4]);
}

const char* rig_clip(void) { return CK_CLIPS[S.name].name; }
