// The rig and rasterizer built for a PC.
//
//   gcc -O2 -std=c11 -fsingle-precision-constant -o /tmp/citra tests/host.c -lm
//   /tmp/citra                      # self-check: oracle poses, sphere maths, 60 s of every clip
//   /tmp/citra still idle 1.2 a.ppm # one frozen frame, like the page's ?clip=idle&t=1.2&still=1
//   /tmp/citra sheet sheet.ppm      # every clip at 40% of its length, 6 per row
#include "../components/citra/gfx.c"
#include "../components/citra/rig.c"
#include "oracle.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

static uint8_t s_img[GFX_H][GFX_W][3];
static void flush(int y0, int y1, const uint16_t* px)
{
    for (int y = y0; y <= y1; y++)
        for (int x = 0; x < GFX_W; x++) {
            uint16_t v = *px++;
            v = (uint16_t)(v >> 8 | v << 8);
            s_img[y][x][0] = (uint8_t)((v >> 11) << 3);
            s_img[y][x][1] = (uint8_t)((v >> 5 & 63) << 2);
            s_img[y][x][2] = (uint8_t)((v & 31) << 3);
        }
}

static int near(float a, float b, float tol) { return fabsf(a - b) < tol; }

static int selfcheck(void)
{
    int bad = 0;
    // 1. Clip sampling matches the page's evalClip, sample for sample.
    for (size_t i = 0; i < sizeof ORACLE / sizeof ORACLE[0]; i++) {
        float pose[CH_COUNT];
        eval_clip(ORACLE[i].clip, ORACLE[i].t, pose);
        if (!near(pose[ORACLE[i].ch], ORACLE[i].v, 2e-3f * (1 + fabsf(ORACLE[i].v)))) {
            if (bad++ < 10) printf("oracle: %s ch%d t=%.3f got %.5f want %.5f\n", CK_CLIPS[ORACLE[i].clip].name,
                                   ORACLE[i].ch, ORACLE[i].t, pose[ORACLE[i].ch], ORACLE[i].v);
        }
    }
    // 2. The page's selfCheck: rest pose is identity, card matrix = 3D rotation, hiding at the limb.
    set_rot(0, 0);
    for (int i = 0; i < NKEYS(G_PANEL); i++) {
        cpt p = to_screen(lift(G_PANEL[i].x, G_PANEL[i].y));
        assert(near(p.x, G_PANEL[i].x, 0.05f) && near(p.y, G_PANEL[i].y, 0.05f));
    }
    set_rot(27, -11);
    gm m = card_matrix(LEAF_Z);
    const float L[3][2] = { { 960, 555 }, { 428, 376 }, { 1371, 158 } };
    for (int i = 0; i < 3; i++) {
        v3 r = rot3((L[i][0] - SPH_CX) / SPH_RX, (L[i][1] - SPH_CY) / SPH_RY, LEAF_Z);
        cpt q = gm_ap(m, L[i][0], L[i][1]);
        assert(near(q.x, SPH_CX + r.x * SPH_RX, 0.1f) && near(q.y, SPH_CY + r.y * SPH_RY, 0.1f));
    }
    set_rot(180, 0);
    cpt out[512];
    assert(lift(1022, 1054).z < 0);
    assert(sphere_shape(G_EYES[0].disc, G_EYES[0].ndisc, 0, 1, out) == 0);
    set_rot(135, 0);
    int n = sphere_shape(G_PANEL, NKEYS(G_PANEL), 0, 1, out);
    for (int i = 0; i < n; i++) assert(out[i].x > SPH_CX);   // a sliver at the limb, not the whole head
    assert(card_depth(960, 555, LEAF_Z) < 0);
    // 3. Every clip runs 60 s (with pokes, gaze, taps) without NaN or a full display list,
    //    rendered into a band with guard bytes around it: nothing may write outside the band.
    int maxp = 0, maxc = 0, maxs = 0;
    enum { GUARD = 64 };
    uint8_t* raw = calloc(1, sizeof(gfx_band) + 2 * GUARD);
    gfx_band* guarded = (gfx_band*)(raw + GUARD);
    for (int c = 0; c < CLIP_COUNT; c++) {
        rig_init(c + 1);
        rig_play(CK_CLIPS[c].name);
        for (int f = 0; f < 60 * 30; f++) {
            if (f == 100) rig_tap();
            if (f == 400) rig_poke("spin");
            if (f == 700) rig_look(1, 0.7f, -0.4f);
            rig_tick(1 / 30.0f);
            if (s_np > maxp) maxp = s_np;
            if (s_nc > maxc) maxc = s_nc;
            if (s_ns > maxs) maxs = s_ns;
            for (int i = 0; i < s_np; i++)
                if (!isfinite(s_x[i]) || !isfinite(s_y[i])) { printf("NaN in %s frame %d\n", CK_CLIPS[c].name, f); return 1; }
            if (gfx_dropped()) { printf("display list full in %s frame %d\n", CK_CLIPS[c].name, f); return 1; }
            int next = 0;
            if (f % 3 == 0) gfx_render_bands(guarded, &next, RIG_BG_TOP, RIG_BG_BOTTOM, flush);
            for (int i = 0; i < GUARD; i++)
                if (raw[i] || raw[GUARD + sizeof(gfx_band) + i]) {
                    printf("band overrun in %s frame %d\n", CK_CLIPS[c].name, f);
                    return 1;
                }
        }
    }
    // 4. Every clip-to-clip transition: both clips' props can be up at once (the list's real peak).
    for (int a = 0; a < CLIP_COUNT; a++)
        for (int b = 0; b < CLIP_COUNT; b++) {
            rig_init(a * 31 + b + 1);
            rig_play(CK_CLIPS[a].name);
            for (int f = 0; f < 180; f++) {
                if (f == 90) rig_play(CK_CLIPS[b].name);
                if (f == 110) rig_tap();
                rig_tick(1 / 30.0f);
                if (s_np > maxp) maxp = s_np;
                if (s_nc > maxc) maxc = s_nc;
                if (s_ns > maxs) maxs = s_ns;
                if (gfx_dropped()) { printf("display list full: %s -> %s\n", CK_CLIPS[a].name, CK_CLIPS[b].name); return 1; }
            }
        }
    printf("display list peak: %d/%d points, %d/%d contours, %d/%d shapes\n", maxp, MAXP, maxc, MAXC, maxs, MAXS);
    // 5. Rough speed of one full frame on this PC.
    rig_init(7);
    clock_t t0 = clock();
    for (int i = 0; i < 200; i++) { rig_tick(1 / 30.0f); gfx_render(RIG_BG_TOP, RIG_BG_BOTTOM, flush); }
    printf("host: %.2f ms per frame\n", 1000.0 * (clock() - t0) / CLOCKS_PER_SEC / 200);
    printf(bad ? "selfcheck FAILED (%d oracle mismatches)\n" : "selfcheck done\n", bad);
    return bad != 0;
}

static void write_ppm(const char* path, const uint8_t* rgb, int w, int h)
{
    FILE* f = fopen(path, "wb");
    if (!f) { perror(path); exit(1); }
    fprintf(f, "P6 %d %d 255\n", w, h);
    fwrite(rgb, 3, (size_t)w * h, f);
    fclose(f);
}

int main(int argc, char** argv)
{
    if (argc == 5 && !strcmp(argv[1], "still")) {
        rig_still(argv[2], (float)atof(argv[3]));
        gfx_render(RIG_BG_TOP, RIG_BG_BOTTOM, flush);
        write_ppm(argv[4], &s_img[0][0][0], GFX_W, GFX_H);
        return 0;
    }
    if (argc == 3 && !strcmp(argv[1], "sheet")) {
        const int cols = 6, rows = (CLIP_COUNT + cols - 1) / cols;
        uint8_t* sheet = calloc((size_t)cols * rows * GFX_W * GFX_H, 3);
        for (int c = 0; c < CLIP_COUNT; c++) {
            rig_still(CK_CLIPS[c].name, CK_CLIPS[c].length * 0.4f);
            gfx_render(RIG_BG_TOP, RIG_BG_BOTTOM, flush);
            int ox = (c % cols) * GFX_W, oy = (c / cols) * GFX_H;
            for (int y = 0; y < GFX_H; y++) memcpy(sheet + (((size_t)(oy + y) * cols * GFX_W) + ox) * 3, s_img[y], GFX_W * 3);
        }
        write_ppm(argv[2], sheet, cols * GFX_W, rows * GFX_H);
        return 0;
    }
    return selfcheck();
}
