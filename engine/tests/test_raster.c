/*
 * cse_raster tests: exact coverage/depth/statistics for known triangles,
 * z-buffered occlusion independent of draw order, full/partial/off-canvas
 * clipping, degenerate & non-finite triangles, and per-frame reset of depth,
 * colour background and statistics.
 *
 * Geometry used below (32x32 canvas, pixel centres at x+0.5,y+0.5):
 *   FAR  triangle (0,0)-(32,0)-(0,32), z=0.75, RED   -> 528 covered pixels, depth 0xC000
 *   NEAR triangle (4,4)-(20,4)-(4,20), z=0.25, GREEN -> 136 covered pixels, depth 0x4000
 * Both triangles are aligned to the 1/16-pixel grid so the expected counts are exact.
 */
#include "cse_raster.h"
#include "test_util.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define CANVAS_W 32
#define CANVAS_H 32
#define CANVAS_N (CANVAS_W * CANVAS_H)

static const uint16_t COLOR_BG = 0x1234u;
static const uint16_t COLOR_BG2 = 0x4321u;

static CseScreenTri make_tri(float x0, float y0, float z0, float x1, float y1, float z1, float x2, float y2, float z2,
                             uint16_t color)
{
    CseScreenTri t;
    t.x0 = x0; t.y0 = y0; t.z0 = z0;
    t.x1 = x1; t.y1 = y1; t.z1 = z1;
    t.x2 = x2; t.y2 = y2; t.z2 = z2;
    t.color = color;
    t.reserved = 0;
    return t;
}

static bool stats_are(const CseRaster *r, uint64_t submitted, uint64_t rasterized, uint64_t tested, uint64_t inside,
                      uint64_t shaded)
{
    return r->stats.trianglesSubmitted == submitted && r->stats.trianglesRasterized == rasterized &&
           r->stats.pixelsTested == tested && r->stats.pixelsInside == inside && r->stats.pixelsShaded == shaded;
}

static int count_color(const CseRaster *r, uint16_t color)
{
    int n = 0;
    for (int i = 0; i < CANVAS_N; i++) if (r->color[i] == color) n++;
    return n;
}

static int count_depth(const CseRaster *r, uint16_t depth)
{
    int n = 0;
    for (int i = 0; i < CANVAS_N; i++) if (r->depth[i] == depth) n++;
    return n;
}

static void test_init_and_frame_reset(const CseRaster *unused)
{
    (void)unused;
    test_section("init, begin_frame background/depth/stats reset");
    CseRaster r;
    TEST_CHECK(cse_raster_init(&r, CANVAS_W, CANVAS_H), "cse_raster_init(32x32) succeeds");
    TEST_CHECK(r.width == CANVAS_W && r.height == CANVAS_H && r.color != NULL && r.depth != NULL, "raster buffers and dimensions are set");
    int colorZero = 0, depthFar = 0;
    for (int i = 0; i < CANVAS_N; i++) {
        if (r.color[i] == 0) colorZero++;
        if (r.depth[i] == 0xFFFFu) depthFar++;
    }
    TEST_CHECK_INT(colorZero, CANVAS_N, "fresh colour buffer is zero-filled");
    TEST_CHECK_INT(depthFar, CANVAS_N, "fresh depth buffer is cleared to 0xFFFF (far)");
    TEST_CHECK(stats_are(&r, 0, 0, 0, 0, 0), "fresh raster statistics are zero");

    uint16_t bg[CANVAS_N];
    for (int i = 0; i < CANVAS_N; i++) bg[i] = COLOR_BG;
    cse_raster_begin_frame(&r, bg);
    int bgCount = 0;
    for (int i = 0; i < CANVAS_N; i++) if (r.color[i] == COLOR_BG) bgCount++;
    TEST_CHECK_INT(bgCount, CANVAS_N, "begin_frame copies the RGB565 background into the colour buffer");
    TEST_CHECK_INT(count_depth(&r, 0xFFFFu), CANVAS_N, "begin_frame resets every depth sample to 0xFFFF");
    TEST_CHECK(stats_are(&r, 0, 0, 0, 0, 0), "begin_frame resets all statistics");

    CseRaster bad;
    TEST_CHECK(!cse_raster_init(&bad, 0, 8), "init rejects width 0");
    TEST_CHECK(!cse_raster_init(&bad, 8, 0), "init rejects height 0");
    TEST_CHECK(!cse_raster_init(&bad, -8, 8), "init rejects negative width");
    TEST_CHECK(!cse_raster_init(NULL, 8, 8), "init rejects NULL raster");

    CseRasterStats st;
    memset(&st, 0xA5, sizeof(st));
    cse_raster_stats_reset(&st);
    TEST_CHECK(st.trianglesSubmitted == 0 && st.trianglesRasterized == 0 && st.pixelsTested == 0 && st.pixelsInside == 0 &&
                   st.pixelsShaded == 0,
               "cse_raster_stats_reset zeroes every counter");
    cse_raster_stats_reset(NULL);
    TEST_CHECK(1, "cse_raster_stats_reset(NULL) is a safe no-op");

    cse_raster_shutdown(&r);
    TEST_CHECK(r.color == NULL && r.depth == NULL && r.width == 0 && r.height == 0, "shutdown frees buffers and zeroes the struct");
    cse_raster_shutdown(&r);
    cse_raster_shutdown(NULL);
    cse_raster_begin_frame(NULL, bg);
    cse_raster_draw_tris(NULL, &(CseScreenTri){ 0 }, 1);
    TEST_CHECK(1, "double shutdown and NULL raster calls are safe no-ops");
}

static void test_coverage_and_depth(void)
{
    test_section("known triangle coverage, depth and stats (painter order)");
    CseRaster r;
    TEST_CHECK(cse_raster_init(&r, CANVAS_W, CANVAS_H), "init 32x32 raster");
    uint16_t bg[CANVAS_N];
    for (int i = 0; i < CANVAS_N; i++) bg[i] = COLOR_BG;
    cse_raster_begin_frame(&r, bg);

    const uint16_t RED = cse_rgb565_from_rgb(0xFF0000u);
    const uint16_t GREEN = cse_rgb565_from_rgb(0x00FF00u);
    const CseScreenTri farTri = make_tri(0, 0, 0.75f, 32, 0, 0.75f, 0, 32, 0.75f, RED);
    const CseScreenTri nearTri = make_tri(4, 4, 0.25f, 20, 4, 0.25f, 4, 20, 0.25f, GREEN);

    cse_raster_draw_tris(&r, &farTri, 1);
    TEST_CHECK(stats_are(&r, 1, 1, 1024, 528, 528), "FAR triangle: submitted=1 rasterized=1 tested=1024 inside=528 shaded=528 (got %llu/%llu/%llu/%llu/%llu)",
               (unsigned long long)r.stats.trianglesSubmitted, (unsigned long long)r.stats.trianglesRasterized,
               (unsigned long long)r.stats.pixelsTested, (unsigned long long)r.stats.pixelsInside,
               (unsigned long long)r.stats.pixelsShaded);
    TEST_CHECK(r.color[0] == RED && r.color[31] == RED && r.color[31 * CANVAS_W] == RED,
               "FAR covers (0,0), (31,0) and (0,31) (boundary pixel centres x+y=31 included)");
    TEST_CHECK(r.color[30 * CANVAS_W + 1] == RED, "FAR covers (1,30) on the hypotenuse boundary");
    TEST_CHECK(r.color[31 * CANVAS_W + 31] == COLOR_BG && r.color[1 * CANVAS_W + 31] == COLOR_BG,
               "FAR leaves (31,31) and (31,1) on the background");
    TEST_CHECK_INT(count_color(&r, RED), 528, "exactly 528 pixels were painted RED");
    TEST_CHECK_INT(count_depth(&r, 0xC000u), 528, "exactly 528 depth samples were written as 0xC000");
    TEST_CHECK_INT(count_depth(&r, 0xFFFFu), CANVAS_N - 528, "remaining depth samples stay 0xFFFF");
    TEST_CHECK(r.depth[0] == 0xC000u && r.depth[31 * CANVAS_W + 31] == 0xFFFFu, "depth at (0,0)=0xC000 and at (31,31)=0xFFFF");

    cse_raster_draw_tris(&r, &nearTri, 1);
    TEST_CHECK(stats_are(&r, 2, 2, 1280, 664, 664), "after NEAR: submitted=2 rasterized=2 tested=1280 inside=664 shaded=664 (got %llu/%llu/%llu/%llu/%llu)",
               (unsigned long long)r.stats.trianglesSubmitted, (unsigned long long)r.stats.trianglesRasterized,
               (unsigned long long)r.stats.pixelsTested, (unsigned long long)r.stats.pixelsInside,
               (unsigned long long)r.stats.pixelsShaded);
    TEST_CHECK(r.color[8 * CANVAS_W + 8] == GREEN, "overlap pixel (8,8) is GREEN (near triangle wins)");
    TEST_CHECK(r.color[4 * CANVAS_W + 4] == GREEN, "NEAR triangle corner (4,4) is GREEN");
    TEST_CHECK(r.depth[8 * CANVAS_W + 8] == 0x4000u, "near depth at (8,8) is 0x4000");
    TEST_CHECK(r.depth[8 * CANVAS_W + 8] < r.depth[0], "near depth 0x4000 < far depth 0xC000");
    TEST_CHECK(r.color[8 * CANVAS_W + 20] == RED, "pixel (20,8) lies outside NEAR and keeps FAR RED");
    TEST_CHECK(r.color[8 * CANVAS_W + 20] == RED && r.depth[8 * CANVAS_W + 20] == 0xC000u, "far region outside NEAR is still RED at depth 0xC000");
    TEST_CHECK(r.color[0] == RED && r.depth[0] == 0xC000u, "far-only corner (0,0) remains RED at depth 0xC000");
    TEST_CHECK(r.color[25 * CANVAS_W + 25] == COLOR_BG && r.depth[25 * CANVAS_W + 25] == 0xFFFFu, "(25,25) outside both triangles stays background/far");
    TEST_CHECK_INT(count_color(&r, GREEN), 136, "exactly 136 pixels were painted GREEN");
    TEST_CHECK_INT(count_color(&r, RED), 528 - 136, "392 FAR pixels were not overdrawn by NEAR");
    TEST_CHECK_INT(count_color(&r, COLOR_BG), CANVAS_N - 528, "496 background pixels remain");
    TEST_CHECK_INT(count_depth(&r, 0x4000u), 136, "136 depth samples hold the near value 0x4000");
    TEST_CHECK_INT(count_depth(&r, 0xC000u), 528 - 136, "392 depth samples hold the far value 0xC000");
    TEST_CHECK_INT(count_depth(&r, 0xFFFFu), CANVAS_N - 528, "496 depth samples remain 0xFFFF");

    /* A triangle completely outside the canvas is submitted but never rasterized. */
    const CseScreenTri offTri = make_tri(40, 40, 0.10f, 60, 40, 0.10f, 40, 60, 0.10f, cse_rgb565_from_rgb(0x0000FFu));
    cse_raster_draw_tris(&r, &offTri, 1);
    TEST_CHECK(stats_are(&r, 3, 2, 1280, 664, 664), "off-canvas triangle: submitted +1, rasterized/tested/inside/shaded unchanged");

    /* Non-finite and degenerate triangles are dropped after submission. */
    const CseScreenTri nanTri = make_tri(NAN, NAN, NAN, 1, 1, 1, 2, 2, 2, RED);
    const CseScreenTri infTri = make_tri(0, 0, 0, INFINITY, 0, 0, 0, 10, 0, RED);
    const CseScreenTri degenerate = make_tri(2, 2, 0.1f, 8, 8, 0.1f, 14, 14, 0.1f, RED);
    const CseScreenTri zeroArea = make_tri(5, 5, 0.1f, 5, 5, 0.1f, 5, 5, 0.1f, RED);
    cse_raster_draw_tris(&r, &nanTri, 1);
    cse_raster_draw_tris(&r, &infTri, 1);
    cse_raster_draw_tris(&r, &degenerate, 1);
    cse_raster_draw_tris(&r, &zeroArea, 1);
    TEST_CHECK(stats_are(&r, 7, 2, 1280, 664, 664), "NaN/inf/zero-area triangles increment only trianglesSubmitted");
    TEST_CHECK_INT(count_color(&r, RED) + count_color(&r, GREEN), 528, "rejected triangles leave the framebuffer untouched");
    TEST_CHECK_INT(count_depth(&r, 0xFFFFu), CANVAS_N - 528, "rejected triangles leave depth untouched");

    /* A batch call adds all submitted triangles at once. */
    const CseScreenTri batch[2] = { farTri, nearTri };
    cse_raster_draw_tris(&r, batch, 2);
    TEST_CHECK(stats_are(&r, 9, 4, 1280 + 1024 + 256, 664 + 528 + 136, 664),
               "batch re-draw at equal depth: +2 submitted/rasterized, +1280 tested, +664 inside, +0 shaded (strict '<' depth test)");
    cse_raster_draw_tris(&r, batch, 0);
    cse_raster_draw_tris(&r, NULL, 2);
    TEST_CHECK(stats_are(&r, 9, 4, 1280 + 1024 + 256, 664 + 528 + 136, 664), "count=0 or tris=NULL does not change any counter");
    TEST_CHECK_INT(count_color(&r, RED) + count_color(&r, GREEN), 528, "equal-depth re-draw does not change framebuffer contents");

    cse_raster_shutdown(&r);
}

static void test_reverse_order(void)
{
    test_section("depth test is independent of triangle draw order");
    CseRaster r;
    TEST_CHECK(cse_raster_init(&r, CANVAS_W, CANVAS_H), "init 32x32 raster");
    uint16_t bg[CANVAS_N];
    for (int i = 0; i < CANVAS_N; i++) bg[i] = COLOR_BG;
    cse_raster_begin_frame(&r, bg);
    const uint16_t RED = cse_rgb565_from_rgb(0xFF0000u);
    const uint16_t GREEN = cse_rgb565_from_rgb(0x00FF00u);
    const CseScreenTri farTri = make_tri(0, 0, 0.75f, 32, 0, 0.75f, 0, 32, 0.75f, RED);
    const CseScreenTri nearTri = make_tri(4, 4, 0.25f, 20, 4, 0.25f, 4, 20, 0.25f, GREEN);

    cse_raster_draw_tris(&r, &nearTri, 1);
    TEST_CHECK(stats_are(&r, 1, 1, 256, 136, 136), "NEAR first: submitted=1 rasterized=1 tested=256 inside=136 shaded=136");
    TEST_CHECK(r.color[8 * CANVAS_W + 8] == GREEN && r.depth[8 * CANVAS_W + 8] == 0x4000u, "NEAR first: (8,8) green at depth 0x4000");

    cse_raster_draw_tris(&r, &farTri, 1);
    TEST_CHECK(stats_are(&r, 2, 2, 1280, 664, 528), "FAR second: inside counts both (664) but only 392 farther pixels shade (total shaded 528)");
    TEST_CHECK(r.color[8 * CANVAS_W + 8] == GREEN, "FAR drawn later cannot overwrite nearer GREEN at (8,8)");
    TEST_CHECK(r.color[0] == RED && r.color[8 * CANVAS_W + 20] == RED, "FAR paints the uncovered region RED");
    TEST_CHECK(r.depth[8 * CANVAS_W + 8] == 0x4000u && r.depth[0] == 0xC000u, "depth values match the forward-order result");
    TEST_CHECK_INT(count_color(&r, GREEN), 136, "reverse order still leaves 136 GREEN pixels");
    TEST_CHECK_INT(count_color(&r, RED), 392, "reverse order still leaves 392 RED pixels");
    TEST_CHECK_INT(count_depth(&r, 0xFFFFu), CANVAS_N - 528, "reverse order still leaves 496 far depth samples");
    cse_raster_shutdown(&r);
}

static void test_frame_reset(void)
{
    test_section("begin_frame resets depth, statistics and (optionally) colour");
    CseRaster r;
    TEST_CHECK(cse_raster_init(&r, CANVAS_W, CANVAS_H), "init 32x32 raster");
    uint16_t bg[CANVAS_N], bg2[CANVAS_N];
    for (int i = 0; i < CANVAS_N; i++) { bg[i] = COLOR_BG; bg2[i] = COLOR_BG2; }
    const uint16_t RED = cse_rgb565_from_rgb(0xFF0000u);
    const uint16_t GREEN = cse_rgb565_from_rgb(0x00FF00u);
    const CseScreenTri farTri = make_tri(0, 0, 0.75f, 32, 0, 0.75f, 0, 32, 0.75f, RED);
    const CseScreenTri nearTri = make_tri(4, 4, 0.25f, 20, 4, 0.25f, 4, 20, 0.25f, GREEN);

    /* Frame 1: near triangle leaves GREEN at (8,8) with depth 0x4000. */
    cse_raster_begin_frame(&r, bg);
    cse_raster_draw_tris(&r, &nearTri, 1);
    TEST_CHECK(r.color[8 * CANVAS_W + 8] == GREEN && r.depth[8 * CANVAS_W + 8] == 0x4000u && r.stats.pixelsShaded == 136,
               "frame 1 state: GREEN at (8,8), depth 0x4000, 136 shaded");

    /* Frame 2: reset and draw only the FAR triangle -> it must now shade over the old GREEN. */
    cse_raster_begin_frame(&r, bg2);
    TEST_CHECK(stats_are(&r, 0, 0, 0, 0, 0), "begin_frame zeroes every statistic for the new frame");
    TEST_CHECK_INT(count_depth(&r, 0xFFFFu), CANVAS_N, "begin_frame resets all depth samples to 0xFFFF");
    TEST_CHECK(r.color[8 * CANVAS_W + 8] == COLOR_BG2 && r.color[0] == COLOR_BG2, "begin_frame replaces the colour buffer with the new background");
    TEST_CHECK_INT(count_color(&r, GREEN) + count_color(&r, RED), 0, "previous frame's triangles are gone from the colour buffer");
    cse_raster_draw_tris(&r, &farTri, 1);
    TEST_CHECK(stats_are(&r, 1, 1, 1024, 528, 528), "frame 2 FAR triangle stats start from zero (1/1/1024/528/528)");
    TEST_CHECK(r.color[8 * CANVAS_W + 8] == RED && r.depth[8 * CANVAS_W + 8] == 0xC000u,
               "frame 2 FAR triangle overwrites (8,8): RED at depth 0xC000 (depth was reset)");
    TEST_CHECK_INT(count_color(&r, GREEN), 0, "no GREEN pixels carried over into frame 2");
    TEST_CHECK_INT(count_color(&r, RED), 528, "frame 2 contains exactly 528 RED pixels");
    TEST_CHECK(r.color[31 * CANVAS_W + 31] == COLOR_BG2 && r.depth[31 * CANVAS_W + 31] == 0xFFFFu, "frame 2 background shows through outside the triangle");

    /* begin_frame(NULL): retain the colour buffer, but reset depth and stats. */
    cse_raster_begin_frame(&r, NULL);
    TEST_CHECK(r.color[8 * CANVAS_W + 8] == RED && r.color[31 * CANVAS_W + 31] == COLOR_BG2, "begin_frame(NULL) keeps the colour buffer");
    TEST_CHECK_INT(count_depth(&r, 0xFFFFu), CANVAS_N, "begin_frame(NULL) still clears depth to 0xFFFF");
    TEST_CHECK(stats_are(&r, 0, 0, 0, 0, 0), "begin_frame(NULL) still zeroes statistics");
    cse_raster_draw_tris(&r, &nearTri, 1);
    TEST_CHECK(r.color[8 * CANVAS_W + 8] == GREEN && r.depth[8 * CANVAS_W + 8] == 0x4000u, "drawing after begin_frame(NULL) works on the retained colour buffer");
    TEST_CHECK_INT(count_color(&r, RED), 528 - 136, "only the 136 NEAR pixels replace RED; the rest of the old frame remains");
    cse_raster_shutdown(&r);
}

static void test_clipping(void)
{
    test_section("canvas boundary clipping");
    CseRaster r;
    TEST_CHECK(cse_raster_init(&r, CANVAS_W, CANVAS_H), "init 32x32 raster");
    uint16_t bg[CANVAS_N];
    for (int i = 0; i < CANVAS_N; i++) bg[i] = COLOR_BG;
    const uint16_t GREEN = cse_rgb565_from_rgb(0x00FF00u);
    const uint16_t RED = cse_rgb565_from_rgb(0xFF0000u);
    const uint16_t MAGENTA = cse_rgb565_from_rgb(0xFF00FFu);

    cse_raster_begin_frame(&r, bg);

    /* Triangle whose visible portion lies entirely above/left of the pixel centres
     * inside the canvas: bbox is clipped to 16x16 -> 256 tested pixels, none inside. */
    const CseScreenTri cornerOnly = make_tri(-16, -16, 0.5f, 16, -16, 0.5f, -16, 16, 0.5f, MAGENTA);
    cse_raster_draw_tris(&r, &cornerOnly, 1);
    TEST_CHECK(stats_are(&r, 1, 1, 256, 0, 0), "partially off-canvas triangle clips its bbox to 16x16 (tested=256) with 0 inside pixels");
    TEST_CHECK_INT(count_color(&r, MAGENTA), 0, "no pixel is painted by the clipped corner triangle");
    TEST_CHECK_INT(count_depth(&r, 0xFFFFu), CANVAS_N, "depth stays 0xFFFF after a zero-coverage clipped triangle");

    /* Huge triangle: bbox covers the whole canvas and every pixel centre is inside. */
    const CseScreenTri huge = make_tri(-10, -10, 0.5f, 100, -10, 0.5f, -10, 100, 0.5f, MAGENTA);
    cse_raster_draw_tris(&r, &huge, 1);
    TEST_CHECK(stats_are(&r, 2, 2, 1280, 1024, 1024), "oversized triangle: tested +1024, inside +1024, shaded +1024 (bbox clipped, no overflow)");
    TEST_CHECK_INT(count_color(&r, MAGENTA), CANVAS_N, "oversized triangle fills every canvas pixel MAGENTA");
    TEST_CHECK_INT(count_depth(&r, 0x8000u), CANVAS_N, "z=0.5 writes depth 0x8000 everywhere");
    TEST_CHECK(r.color[0] == MAGENTA && r.color[CANVAS_N - 1] == MAGENTA && r.depth[0] == 0x8000u && r.depth[CANVAS_N - 1] == 0x8000u,
               "canvas corners are covered with z=0.5 depth");

    /* Occlusion on top of the full-canvas triangle. */
    const CseScreenTri nearTri = make_tri(4, 4, 0.25f, 20, 4, 0.25f, 4, 20, 0.25f, GREEN);
    cse_raster_draw_tris(&r, &nearTri, 1);
    TEST_CHECK(stats_are(&r, 3, 3, 1536, 1160, 1160), "NEAR over full MAGENTA: submitted=3 rasterized=3 tested=1536 inside=1160 shaded=1160");
    TEST_CHECK(r.color[8 * CANVAS_W + 8] == GREEN && r.depth[8 * CANVAS_W + 8] == 0x4000u, "NEAR z=0.25 shades over z=0.5 MAGENTA");
    TEST_CHECK(r.color[0] == MAGENTA && r.depth[0] == 0x8000u, "MAGENTA remains outside NEAR at depth 0x8000");

    /* A FAR triangle drawn afterwards over the nearer region must be rejected pixel by pixel. */
    const CseScreenTri farTri = make_tri(4, 4, 0.75f, 20, 4, 0.75f, 4, 20, 0.75f, RED);
    cse_raster_draw_tris(&r, &farTri, 1);
    TEST_CHECK(stats_are(&r, 4, 4, 1792, 1296, 1160), "FAR over NEAR region: inside +136 but shaded +0 (all 136 fail the depth test)");
    TEST_CHECK(r.color[8 * CANVAS_W + 8] == GREEN && r.depth[8 * CANVAS_W + 8] == 0x4000u, "FAR drawn later cannot replace the nearer GREEN");
    TEST_CHECK_INT(count_color(&r, RED), 0, "no RED pixel is written by the rejected FAR triangle");
    TEST_CHECK_INT(count_color(&r, MAGENTA), CANVAS_N - 136, "the remaining 888 MAGENTA pixels are untouched");
    TEST_CHECK_INT(count_depth(&r, 0x8000u), CANVAS_N - 136, "888 depth samples stay at 0x8000");
    TEST_CHECK_INT(count_depth(&r, 0x4000u), 136, "136 depth samples stay at 0x4000");
    cse_raster_shutdown(&r);
}

int main(void)
{
    if (test_env_init() != 0) return 2;
    test_begin("cse_test_raster");
    test_init_and_frame_reset(NULL);
    test_coverage_and_depth();
    test_reverse_order();
    test_frame_reset();
    test_clipping();
    return test_summary();
}
