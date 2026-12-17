/*
 * cse_overlay tests: premultiplied RGBA output of fills, rounded rectangles,
 * strokes, primitives, coverage blending, mask blending, composite_over
 * (SSE body + scalar tail + row range) and composite_rgb565.
 */
#include "cse_overlay.h"
#include "test_util.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static CseColor get_px(const CseOverlay *ov, int x, int y)
{
    CseColor c = { 0, 0, 0, 0 };
    if (ov == NULL || ov->pixels == NULL || x < 0 || y < 0 || x >= ov->width || y >= ov->height) return c;
    const unsigned char *p = (const unsigned char *)(ov->pixels + (size_t)y * (size_t)ov->width + (size_t)x);
    c.r = p[0];
    c.g = p[1];
    c.b = p[2];
    c.a = p[3];
    return c;
}

static void put_px(CseOverlay *ov, int x, int y, unsigned char r, unsigned char g, unsigned char b, unsigned char a)
{
    unsigned char *p = (unsigned char *)(ov->pixels + (size_t)y * (size_t)ov->width + (size_t)x);
    p[0] = r;
    p[1] = g;
    p[2] = b;
    p[3] = a;
}

static bool is_rgba(CseColor c, int r, int g, int b, int a)
{
    return c.r == r && c.g == g && c.b == b && c.a == a;
}

static int count_alpha(const CseOverlay *ov, bool partialOnly)
{
    int count = 0;
    if (ov == NULL || ov->pixels == NULL) return 0;
    for (int i = 0; i < ov->width * ov->height; i++) {
        const unsigned char *p = (const unsigned char *)(ov->pixels + i);
        if (partialOnly ? (p[3] > 0 && p[3] < 255) : (p[3] > 0)) count++;
    }
    return count;
}

static int count_rgb_nonzero(const CseOverlay *ov)
{
    int count = 0;
    if (ov == NULL || ov->pixels == NULL) return 0;
    for (int i = 0; i < ov->width * ov->height; i++) {
        const unsigned char *p = (const unsigned char *)(ov->pixels + i);
        if (p[0] != 0 || p[1] != 0 || p[2] != 0) count++;
    }
    return count;
}

static bool all_alpha_zero(const CseOverlay *ov, int x0, int y0, int x1, int y1)
{
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++)
            if (get_px(ov, x, y).a != 0) return false;
    return true;
}

static void test_init_and_clear(void)
{
    test_section("init / clear / shutdown");
    CseOverlay ov;
    TEST_CHECK(cse_ov_init(&ov, 16, 16), "cse_ov_init(16x16) succeeds");
    TEST_CHECK(ov.pixels != NULL && ov.width == 16 && ov.height == 16, "overlay dimensions and pixel buffer are set");
    TEST_CHECK_INT(count_alpha(&ov, false), 0, "fresh overlay is fully transparent");
    TEST_CHECK_INT(count_rgb_nonzero(&ov), 0, "fresh overlay has zero RGB bytes");

    CseOverlay bad;
    memset(&bad, 0xA5, sizeof(bad));
    TEST_CHECK(!cse_ov_init(&bad, 0, 16), "init rejects width 0");
    TEST_CHECK(!cse_ov_init(&bad, 16, 0), "init rejects height 0");
    TEST_CHECK(!cse_ov_init(&bad, -4, 4), "init rejects negative width");
    TEST_CHECK(!cse_ov_init(NULL, 16, 16), "init rejects NULL overlay");

    cse_ov_fill_rect(&ov, 0, 0, 16, 16, cse_color(255, 128, 64, 255));
    TEST_CHECK_INT(count_alpha(&ov, false), 256, "opaque fill covers all 256 pixels");
    cse_ov_clear(&ov);
    TEST_CHECK_INT(count_alpha(&ov, false), 0, "clear makes every pixel transparent again");
    TEST_CHECK_INT(count_rgb_nonzero(&ov), 0, "clear zeroes RGB bytes too");

    cse_ov_shutdown(&ov);
    TEST_CHECK(ov.pixels == NULL && ov.width == 0 && ov.height == 0, "shutdown releases and zeroes the overlay");
    cse_ov_shutdown(&ov);
    cse_ov_clear(&ov);
    cse_ov_shutdown(NULL);
    cse_ov_clear(NULL);
    cse_ov_fill_rect(NULL, 0, 0, 10, 10, cse_color(255, 255, 255, 255));
    TEST_CHECK(1, "NULL overlay and double shutdown are safe no-ops");
}

static void test_fill_rect_and_blend_pixel(void)
{
    test_section("fill_rect (opaque / alpha / fractional / clipping) and blend_pixel");
    CseOverlay ov;
    TEST_CHECK(cse_ov_init(&ov, 16, 16), "init 16x16 overlay");

    cse_ov_fill_rect(&ov, 2, 3, 5, 4, cse_color(255, 128, 64, 255));
    TEST_CHECK_INT(count_alpha(&ov, false), 20, "opaque 5x4 rectangle covers exactly 20 pixels");
    TEST_CHECK(is_rgba(get_px(&ov, 2, 3), 255, 128, 64, 255), "top-left pixel has exact RGBA colour and alpha 255");
    TEST_CHECK(is_rgba(get_px(&ov, 6, 6), 255, 128, 64, 255), "bottom-right pixel (6,6) has exact RGBA colour and alpha 255");
    TEST_CHECK(get_px(&ov, 1, 3).a == 0 && get_px(&ov, 7, 3).a == 0 && get_px(&ov, 2, 2).a == 0 && get_px(&ov, 2, 7).a == 0,
               "pixels outside the rectangle are untouched");
    TEST_CHECK_INT(count_alpha(&ov, true), 0, "integer-aligned opaque rect produces no partial-alpha pixels");

    /* Fractional 1x1 rect at (0.5,0.5): 4 pixels at 25% coverage -> 64/255 premultiplied. */
    cse_ov_clear(&ov);
    cse_ov_fill_rect(&ov, 0.5f, 0.5f, 1.0f, 1.0f, cse_color(255, 255, 255, 255));
    TEST_CHECK_INT(count_alpha(&ov, false), 4, "fractional 1x1 rect at (0.5,0.5) touches exactly 4 pixels");
    bool fractionalOk = true;
    for (int y = 0; y < 2; y++)
        for (int x = 0; x < 2; x++)
            if (!is_rgba(get_px(&ov, x, y), 64, 64, 64, 64)) fractionalOk = false;
    TEST_CHECK(fractionalOk, "each covered pixel is premultiplied (64,64,64,64) for 25%% white coverage");
    TEST_CHECK(get_px(&ov, 2, 0).a == 0 && get_px(&ov, 0, 2).a == 0, "fractional rect leaves adjacent pixels clear");
    TEST_CHECK(count_alpha(&ov, true) == 4, "fractional rect produces partial-alpha pixels");

    /* Alpha fill over transparent: straight alpha input becomes premultiplied 128. */
    cse_ov_clear(&ov);
    cse_ov_fill_rect(&ov, 0, 0, 4, 4, cse_color(255, 255, 255, 128));
    TEST_CHECK_INT(count_alpha(&ov, false), 16, "50%% alpha white 4x4 fills 16 pixels");
    TEST_CHECK(is_rgba(get_px(&ov, 0, 0), 128, 128, 128, 128), "alpha=128 white over transparent -> (128,128,128,128)");
    TEST_CHECK(is_rgba(get_px(&ov, 3, 3), 128, 128, 128, 128), "last pixel of the alpha-filled rect matches");
    TEST_CHECK(get_px(&ov, 4, 0).a == 0 && get_px(&ov, 0, 4).a == 0, "alpha fill stays inside its rectangle");

    /* Clipping on all four sides. */
    cse_ov_clear(&ov);
    cse_ov_fill_rect(&ov, -4, -4, 8, 8, cse_color(255, 0, 0, 255));
    cse_ov_fill_rect(&ov, 12, 12, 100, 100, cse_color(0, 0, 255, 255));
    TEST_CHECK(is_rgba(get_px(&ov, 0, 0), 255, 0, 0, 255) && is_rgba(get_px(&ov, 3, 3), 255, 0, 0, 255),
               "top-left clipped rect fills only (0..3, 0..3)");
    TEST_CHECK(is_rgba(get_px(&ov, 12, 12), 0, 0, 255, 255) && is_rgba(get_px(&ov, 15, 15), 0, 0, 255, 255),
               "bottom-right clipped rect fills only (12..15, 12..15)");
    TEST_CHECK(get_px(&ov, 4, 0).a == 0 && get_px(&ov, 0, 4).a == 0 && get_px(&ov, 11, 12).a == 0 && get_px(&ov, 12, 11).a == 0,
               "clipping leaves the boundary pixels outside both rects untouched");
    TEST_CHECK_INT(count_alpha(&ov, false), 32, "two clipped 4x4 corners cover exactly 32 pixels");
    cse_ov_fill_rect(&ov, -100, -100, 50, 50, cse_color(0, 255, 0, 255));
    cse_ov_fill_rect(&ov, 20, 20, 5, 5, cse_color(0, 255, 0, 255));
    TEST_CHECK_INT(count_alpha(&ov, false), 32, "fully off-canvas rectangles draw nothing");

    /* No-ops. */
    cse_ov_fill_rect(&ov, 0, 0, 16, 16, cse_color(10, 20, 30, 0));
    cse_ov_fill_rect(&ov, 0, 0, 0, 16, cse_color(10, 20, 30, 255));
    cse_ov_fill_rect(&ov, 0, 0, 16, -1, cse_color(10, 20, 30, 255));
    TEST_CHECK_INT(count_alpha(&ov, false), 32, "zero alpha / zero or negative size are no-ops");

    /* Straight-alpha source over an opaque destination yields premultiplied output. */
    cse_ov_clear(&ov);
    cse_ov_fill_rect(&ov, 0, 0, 4, 4, cse_color(200, 100, 50, 255));
    cse_ov_fill_rect(&ov, 2, 2, 4, 4, cse_color(100, 150, 200, 128));
    TEST_CHECK(is_rgba(get_px(&ov, 3, 3), 150, 125, 125, 255), "blend (100,150,200,128) over (200,100,50) -> (150,125,125,255)");
    TEST_CHECK(is_rgba(get_px(&ov, 0, 0), 200, 100, 50, 255), "untouched part of the opaque rect stays exact");
    TEST_CHECK(is_rgba(get_px(&ov, 5, 5), 50, 75, 100, 128), "semi-transparent rect over transparent -> premultiplied (50,75,100,128)");

    /* blend_pixel coverage semantics. */
    cse_ov_clear(&ov);
    cse_ov_blend_pixel(&ov, 1, 1, cse_color(255, 255, 255, 255), 128);
    TEST_CHECK(is_rgba(get_px(&ov, 1, 1), 128, 128, 128, 128), "white coverage 128 -> (128,128,128,128)");
    TEST_CHECK(get_px(&ov, 0, 1).a == 0 && get_px(&ov, 1, 0).a == 0, "blend_pixel touches only the target pixel");
    cse_ov_blend_pixel(&ov, 1, 1, cse_color(255, 0, 0, 255), 0);
    TEST_CHECK(is_rgba(get_px(&ov, 1, 1), 128, 128, 128, 128), "coverage 0 leaves the pixel unchanged");
    cse_ov_blend_pixel(&ov, 1, 1, cse_color(255, 0, 0, 0), 255);
    TEST_CHECK(is_rgba(get_px(&ov, 1, 1), 128, 128, 128, 128), "colour alpha 0 leaves the pixel unchanged");
    cse_ov_blend_pixel(&ov, 2, 2, cse_color(10, 20, 30, 255), 1000);
    TEST_CHECK(is_rgba(get_px(&ov, 2, 2), 10, 20, 30, 255), "coverage > 255 is clamped to opaque");
    cse_ov_blend_pixel(&ov, -1, 0, cse_color(255, 255, 255, 255), 255);
    cse_ov_blend_pixel(&ov, 0, -1, cse_color(255, 255, 255, 255), 255);
    cse_ov_blend_pixel(&ov, 16, 0, cse_color(255, 255, 255, 255), 255);
    cse_ov_blend_pixel(&ov, 0, 16, cse_color(255, 255, 255, 255), 255);
    TEST_CHECK_INT(count_alpha(&ov, false), 2, "out-of-bounds blend_pixel calls draw nothing");
    cse_ov_blend_pixel(&ov, 3, 3, cse_color(0, 255, 0, 128), 255);
    TEST_CHECK(is_rgba(get_px(&ov, 3, 3), 0, 128, 0, 128), "green alpha 128 over transparent -> (0,128,0,128)");

    cse_ov_shutdown(&ov);
}

static void test_round_rects_and_primitives(void)
{
    test_section("rounded rect, stroke, circle, ring, line, diamond, glow");
    CseOverlay ov;
    TEST_CHECK(cse_ov_init(&ov, 64, 48), "init 64x48 overlay");

    /* Filled rounded rect (opaque): transparent corners, opaque interior, antialiased edge. */
    cse_ov_fill_round_rect(&ov, 4, 4, 56, 40, 12, cse_color(20, 48, 90, 255));
    TEST_CHECK(is_rgba(get_px(&ov, 32, 24), 20, 48, 90, 255), "rounded rect centre is opaque exact colour");
    TEST_CHECK(get_px(&ov, 4, 4).a == 0, "rounded corner pixel (4,4) stays transparent");
    TEST_CHECK(get_px(&ov, 59, 4).a == 0 && get_px(&ov, 4, 43).a == 0 && get_px(&ov, 59, 43).a == 0,
               "all four corner pixels stay transparent");
    TEST_CHECK(get_px(&ov, 3, 24).a == 0 && get_px(&ov, 60, 24).a == 0 && get_px(&ov, 32, 3).a == 0 && get_px(&ov, 32, 44).a == 0,
               "pixels just outside the rounded rect bounds remain clear");
    const int rrAlpha = count_alpha(&ov, false);
    const int rrPartial = count_alpha(&ov, true);
    TEST_CHECK(rrAlpha > 1800, "rounded rect fills a large opaque interior (%d alpha pixels)", rrAlpha);
    TEST_CHECK(rrPartial > 50, "rounded rect edge is antialiased (%d partial-alpha pixels)", rrPartial);
    bool boundsOk = true;
    for (int y = 0; y < 48; y++)
        for (int x = 0; x < 64; x++)
            if (get_px(&ov, x, y).a != 0 && (x < 4 || x >= 60 || y < 4 || y >= 44)) boundsOk = false;
    TEST_CHECK(boundsOk, "rounded rect never draws outside its integer bounding box");
    bool straightAlphaOk = true;
    for (int y = 0; y < 48; y++)
        for (int x = 0; x < 64; x++) {
            const CseColor c = get_px(&ov, x, y);
            if (c.a == 0) continue;
            if (c.a == 255 && !(c.r == 20 && c.g == 48 && c.b == 90)) straightAlphaOk = false;
            if (c.r > 20 || c.g > 48 || c.b > 90) straightAlphaOk = false; /* premultiplied <= straight colour */
        }
    TEST_CHECK(straightAlphaOk, "rounded rect pixels are premultiplied with the requested colour");

    /* radius 0 falls back to an exact rectangle. */
    cse_ov_clear(&ov);
    cse_ov_fill_round_rect(&ov, 2, 2, 4, 4, 0.0f, cse_color(255, 128, 64, 255));
    TEST_CHECK_INT(count_alpha(&ov, false), 16, "radius 0 rounded rect is an exact 4x4 rectangle");
    TEST_CHECK(is_rgba(get_px(&ov, 2, 2), 255, 128, 64, 255) && is_rgba(get_px(&ov, 5, 5), 255, 128, 64, 255),
               "radius-0 rect corners are filled with the exact colour");
    TEST_CHECK(get_px(&ov, 1, 2).a == 0 && get_px(&ov, 6, 2).a == 0 && get_px(&ov, 2, 1).a == 0 && get_px(&ov, 2, 6).a == 0,
               "radius-0 rect does not bleed outside its bounds");

    /* Oversized radius clamps to half the short side (a circle). */
    cse_ov_clear(&ov);
    cse_ov_fill_round_rect(&ov, 2, 2, 20, 20, 100.0f, cse_color(0, 255, 0, 255));
    TEST_CHECK(get_px(&ov, 2, 2).a == 0, "oversized radius leaves the corner clear");
    TEST_CHECK(is_rgba(get_px(&ov, 12, 12), 0, 255, 0, 255), "oversized radius still fills the centre");
    TEST_CHECK(count_alpha(&ov, false) > 250 && count_alpha(&ov, false) < 360,
               "clamped radius behaves like an inscribed circle (%d alpha pixels)", count_alpha(&ov, false));

    /* Stroke: only the border should be painted. */
    cse_ov_clear(&ov);
    cse_ov_stroke_round_rect(&ov, 8, 8, 48, 32, 10, 2.0f, cse_color(255, 0, 0, 255));
    TEST_CHECK(is_rgba(get_px(&ov, 32, 8), 255, 0, 0, 255) && is_rgba(get_px(&ov, 32, 9), 255, 0, 0, 255),
               "top border at (32,8) and (32,9) is opaque red");
    TEST_CHECK(get_px(&ov, 32, 10).a == 0, "pixel just inside the top border stays clear");
    TEST_CHECK(is_rgba(get_px(&ov, 8, 24), 255, 0, 0, 255) && is_rgba(get_px(&ov, 9, 24), 255, 0, 0, 255),
               "left border at (8,24) and (9,24) is opaque red");
    TEST_CHECK(get_px(&ov, 10, 24).a == 0, "pixel just inside the left border stays clear");
    TEST_CHECK(get_px(&ov, 32, 24).a == 0, "stroke centre is fully transparent");
    const int strokeAlpha = count_alpha(&ov, false);
    TEST_CHECK(strokeAlpha > 200 && strokeAlpha < 700, "stroke paints a ring-like border (%d alpha pixels)", strokeAlpha);
    cse_ov_stroke_round_rect(&ov, 8, 8, 48, 32, 10, 0.0f, cse_color(255, 0, 0, 255));
    cse_ov_stroke_round_rect(&ov, 8, 8, 0, 32, 10, 2.0f, cse_color(255, 0, 0, 255));
    TEST_CHECK_INT(count_alpha(&ov, false), strokeAlpha, "zero thickness / zero width stroke draws nothing");

    /* Circle. */
    cse_ov_clear(&ov);
    cse_ov_fill_circle(&ov, 32, 24, 10, cse_color(0, 255, 0, 255));
    TEST_CHECK(is_rgba(get_px(&ov, 32, 24), 0, 255, 0, 255), "circle centre is opaque green");
    TEST_CHECK(get_px(&ov, 0, 0).a == 0 && get_px(&ov, 63, 47).a == 0, "circle far corners stay clear");
    TEST_CHECK(get_px(&ov, 41, 24).a > 200 && get_px(&ov, 41, 24).a < 255, "circle edge at r=9.5 is partially covered");
    TEST_CHECK(get_px(&ov, 42, 24).a == 0, "pixel outside circle radius stays clear");
    const int circleAlpha = count_alpha(&ov, false);
    TEST_CHECK(circleAlpha > 280 && circleAlpha < 360, "circle covers pi*r^2 pixels (%d, expected ~314)", circleAlpha);

    /* Ring (full circle). */
    cse_ov_clear(&ov);
    cse_ov_draw_ring(&ov, 32, 24, 10, 2, 0, 360, cse_color(0, 0, 255, 255));
    TEST_CHECK(get_px(&ov, 32, 24).a == 0, "ring centre is transparent");
    TEST_CHECK(get_px(&ov, 42, 24).a > 200, "ring right edge has blue coverage");
    TEST_CHECK(get_px(&ov, 42, 24).b == 255 || get_px(&ov, 42, 24).r == 0, "ring edge is blue");
    const int ringAlpha = count_alpha(&ov, false);
    TEST_CHECK(ringAlpha > 60 && ringAlpha < 230, "full ring is a thin annulus (%d alpha pixels)", ringAlpha);

    /* Line. */
    cse_ov_clear(&ov);
    cse_ov_draw_line(&ov, 4, 24, 60, 24, 2.0f, cse_color(255, 255, 255, 255));
    TEST_CHECK(is_rgba(get_px(&ov, 32, 24), 255, 255, 255, 255), "line centre pixel is opaque white");
    TEST_CHECK(is_rgba(get_px(&ov, 32, 23), 255, 255, 255, 255), "2px line also fully covers the row above its centre");
    TEST_CHECK(get_px(&ov, 32, 22).a == 0 && get_px(&ov, 32, 25).a == 0, "rows outside a 2px line stay clear");
    TEST_CHECK(count_alpha(&ov, false) > 80 && count_alpha(&ov, false) < 260, "horizontal line covers roughly length*thickness pixels (%d)",
               count_alpha(&ov, false));
    cse_ov_clear(&ov);
    cse_ov_draw_line(&ov, 4, 24, 60, 24, 1.0f, cse_color(255, 255, 255, 255));
    TEST_CHECK(is_rgba(get_px(&ov, 32, 24), 128, 128, 128, 128), "1px line lands between pixel centres and has alpha 128");
    TEST_CHECK(get_px(&ov, 32, 23).a == 0 && get_px(&ov, 32, 25).a == 0, "1px line does not spill into neighbour rows");

    /* Diamond. */
    cse_ov_clear(&ov);
    cse_ov_fill_diamond(&ov, 32, 24, 10, 12, cse_color(255, 255, 0, 255));
    TEST_CHECK(is_rgba(get_px(&ov, 32, 24), 255, 255, 0, 255), "diamond centre is opaque yellow");
    TEST_CHECK(get_px(&ov, 32, 10).a == 0 && get_px(&ov, 0, 0).a == 0, "diamond outside its radii stays clear");
    TEST_CHECK(count_alpha(&ov, false) > 120, "diamond has a filled interior (%d alpha pixels)", count_alpha(&ov, false));

    /* Glow (falloff). */
    cse_ov_clear(&ov);
    cse_ov_fill_glow(&ov, 32, 24, 10, cse_color(255, 255, 255, 255));
    const CseColor glowCenter = get_px(&ov, 32, 24);
    TEST_CHECK(glowCenter.a > 180 && glowCenter.a < 255, "glow centre is bright but not fully opaque (alpha=%d)", glowCenter.a);
    TEST_CHECK(glowCenter.r == glowCenter.a && glowCenter.g == glowCenter.a, "glow stays premultiplied white");
    TEST_CHECK(get_px(&ov, 32, 17).a < glowCenter.a && get_px(&ov, 32, 17).a > 0, "glow fades away from the centre");
    TEST_CHECK(get_px(&ov, 32, 8).a == 0 && get_px(&ov, 0, 0).a == 0, "glow is bounded by its radius");
    TEST_CHECK(count_alpha(&ov, true) > 100, "glow is built from partial-alpha pixels");

    /* alpha=0 colours are no-ops for every primitive. */
    cse_ov_clear(&ov);
    const CseColor invisible = cse_color(255, 255, 255, 0);
    cse_ov_fill_round_rect(&ov, 2, 2, 20, 20, 5, invisible);
    cse_ov_stroke_round_rect(&ov, 2, 2, 20, 20, 5, 2, invisible);
    cse_ov_fill_circle(&ov, 20, 20, 10, invisible);
    cse_ov_draw_ring(&ov, 20, 20, 10, 2, 0, 360, invisible);
    cse_ov_draw_line(&ov, 0, 0, 30, 30, 2, invisible);
    cse_ov_fill_diamond(&ov, 20, 20, 10, 10, invisible);
    cse_ov_fill_glow(&ov, 20, 20, 10, invisible);
    TEST_CHECK_INT(count_alpha(&ov, false), 0, "fully transparent colours draw nothing");

    cse_ov_shutdown(&ov);
}

static void test_blend_mask(void)
{
    test_section("cse_ov_blend_mask");
    CseOverlay ov;
    TEST_CHECK(cse_ov_init(&ov, 4, 2), "init 4x2 overlay");
    const unsigned char mask[2][3] = {
        { 255, 0, 128 },
        { 64, 0, 0 }
    };
    cse_ov_blend_mask(&ov, 1, 0, 3, 2, 3, mask[0], cse_color(255, 255, 255, 255));
    TEST_CHECK(is_rgba(get_px(&ov, 1, 0), 255, 255, 255, 255), "mask coverage 255 -> fully opaque white");
    TEST_CHECK(get_px(&ov, 2, 0).a == 0, "mask coverage 0 -> pixel untouched");
    TEST_CHECK(is_rgba(get_px(&ov, 3, 0), 128, 128, 128, 128), "mask coverage 128 -> premultiplied (128,128,128,128)");
    TEST_CHECK(is_rgba(get_px(&ov, 1, 1), 64, 64, 64, 64), "mask coverage 64 -> premultiplied (64,64,64,64)");
    TEST_CHECK(get_px(&ov, 2, 1).a == 0 && get_px(&ov, 3, 1).a == 0 && get_px(&ov, 0, 0).a == 0 && get_px(&ov, 0, 1).a == 0,
               "mask writes only inside x=1..3 and leaves column 0 clear");
    TEST_CHECK_INT(count_alpha(&ov, false), 3, "mask blend touches exactly 3 pixels");

    /* Negative placement clips per pixel. */
    cse_ov_clear(&ov);
    const unsigned char clipMask[3] = { 255, 0, 128 };
    cse_ov_blend_mask(&ov, -2, 0, 3, 1, 3, clipMask, cse_color(255, 255, 255, 255));
    TEST_CHECK(is_rgba(get_px(&ov, 0, 0), 128, 128, 128, 128), "mask at x=-2 shifts coverage 128 into column 0");
    TEST_CHECK(get_px(&ov, 1, 0).a == 0 && get_px(&ov, 0, 1).a == 0, "clipped mask leaves other pixels clear");

    /* Coloured mask with alpha: alpha is colour.a * coverage, RGB is premultiplied. */
    cse_ov_clear(&ov);
    const unsigned char one[1] = { 255 };
    cse_ov_blend_mask(&ov, 0, 0, 1, 1, 1, one, cse_color(200, 100, 50, 128));
    TEST_CHECK(is_rgba(get_px(&ov, 0, 0), 100, 50, 25, 128), "mask with colour alpha 128 -> premultiplied (100,50,25,128)");

    cse_ov_blend_mask(&ov, 0, 0, 1, 1, 1, NULL, cse_color(255, 255, 255, 255));
    cse_ov_blend_mask(NULL, 0, 0, 1, 1, 1, one, cse_color(255, 255, 255, 255));
    cse_ov_blend_mask(&ov, 0, 0, 1, 1, 1, one, cse_color(255, 255, 255, 0));
    TEST_CHECK(is_rgba(get_px(&ov, 0, 0), 100, 50, 25, 128), "NULL mask / NULL overlay / alpha 0 are no-ops");
    cse_ov_shutdown(&ov);
}

static void fill_overlay(CseOverlay *ov, unsigned char r, unsigned char g, unsigned char b, unsigned char a)
{
    for (int y = 0; y < ov->height; y++)
        for (int x = 0; x < ov->width; x++) put_px(ov, x, y, r, g, b, a);
}

static void test_composite_over(void)
{
    test_section("cse_ov_composite_over and composite_over_rows");
    /* 4 pixels -> exercises the SSE path (count >= 4). */
    CseOverlay src, dst;
    TEST_CHECK(cse_ov_init(&src, 4, 1) && cse_ov_init(&dst, 4, 1), "init 4x1 src/dst");
    put_px(&src, 0, 0, 0, 0, 0, 0);
    put_px(&src, 1, 0, 200, 100, 50, 255);
    put_px(&src, 2, 0, 100, 50, 25, 128);
    put_px(&src, 3, 0, 30, 60, 90, 64);
    put_px(&dst, 0, 0, 10, 20, 30, 40);
    put_px(&dst, 1, 0, 10, 20, 30, 40);
    put_px(&dst, 2, 0, 100, 100, 100, 200);
    put_px(&dst, 3, 0, 200, 150, 100, 255);
    cse_ov_composite_over(&src, &dst);
    TEST_CHECK(is_rgba(get_px(&dst, 0, 0), 10, 20, 30, 40), "over: transparent src leaves dst unchanged");
    TEST_CHECK(is_rgba(get_px(&dst, 1, 0), 200, 100, 50, 255), "over: opaque src replaces dst");
    TEST_CHECK(is_rgba(get_px(&dst, 2, 0), 150, 100, 75, 228), "over: a=128 src over (100,100,100,200) -> (150,100,75,228)");
    TEST_CHECK(is_rgba(get_px(&dst, 3, 0), 180, 172, 165, 255), "over: a=64 src over (200,150,100,255) -> (180,172,165,255)");
    TEST_CHECK(is_rgba(get_px(&src, 2, 0), 100, 50, 25, 128), "composite_over does not modify the source");

    cse_ov_shutdown(&src);
    cse_ov_shutdown(&dst);

    /* 3 pixels -> exercises the scalar tail. */
    TEST_CHECK(cse_ov_init(&src, 3, 1) && cse_ov_init(&dst, 3, 1), "init 3x1 src/dst");
    put_px(&src, 0, 0, 0, 0, 0, 0);
    put_px(&src, 1, 0, 200, 100, 50, 255);
    put_px(&src, 2, 0, 100, 50, 25, 128);
    put_px(&dst, 0, 0, 10, 20, 30, 40);
    put_px(&dst, 1, 0, 10, 20, 30, 40);
    put_px(&dst, 2, 0, 100, 100, 100, 200);
    cse_ov_composite_over(&src, &dst);
    TEST_CHECK(is_rgba(get_px(&dst, 0, 0), 10, 20, 30, 40), "scalar tail: transparent src leaves dst unchanged");
    TEST_CHECK(is_rgba(get_px(&dst, 1, 0), 200, 100, 50, 255), "scalar tail: opaque src replaces dst");
    TEST_CHECK(is_rgba(get_px(&dst, 2, 0), 150, 100, 75, 228), "scalar tail: a=128 src blends identically to SSE path");
    cse_ov_shutdown(&src);
    cse_ov_shutdown(&dst);

    /* Size mismatch and NULL guards. */
    CseOverlay a4, b3;
    TEST_CHECK(cse_ov_init(&a4, 4, 1) && cse_ov_init(&b3, 3, 1), "init mismatched overlays");
    fill_overlay(&a4, 100, 50, 25, 128);
    fill_overlay(&b3, 100, 100, 100, 200);
    cse_ov_composite_over(&a4, &b3);
    TEST_CHECK(is_rgba(get_px(&b3, 0, 0), 100, 100, 100, 200), "composite_over ignores mismatched dimensions");
    cse_ov_composite_over(NULL, &b3);
    cse_ov_composite_over(&a4, NULL);
    cse_ov_composite_over(&a4, &b3);
    cse_ov_shutdown(&a4);
    cse_ov_shutdown(&b3);

    /* Row-limited composite. */
    CseOverlay rowsSrc, rowsDst;
    TEST_CHECK(cse_ov_init(&rowsSrc, 4, 4) && cse_ov_init(&rowsDst, 4, 4), "init 4x4 src/dst for row compositing");
    fill_overlay(&rowsSrc, 100, 50, 25, 128);
    fill_overlay(&rowsDst, 100, 100, 100, 200);
    cse_ov_composite_over_rows(&rowsSrc, &rowsDst, 1, 3);
    bool rowsOk = true;
    for (int y = 0; y < 4; y++)
        for (int x = 0; x < 4; x++) {
            const bool affected = (y == 1 || y == 2);
            if (affected ? !is_rgba(get_px(&rowsDst, x, y), 150, 100, 75, 228) : !is_rgba(get_px(&rowsDst, x, y), 100, 100, 100, 200))
                rowsOk = false;
        }
    TEST_CHECK(rowsOk, "composite_over_rows(1,3) modifies rows 1 and 2 only");

    fill_overlay(&rowsDst, 100, 100, 100, 200);
    cse_ov_composite_over_rows(&rowsSrc, &rowsDst, -5, 2);
    rowsOk = true;
    for (int y = 0; y < 4; y++)
        for (int x = 0; x < 4; x++) {
            const bool affected = (y < 2);
            if (affected ? !is_rgba(get_px(&rowsDst, x, y), 150, 100, 75, 228) : !is_rgba(get_px(&rowsDst, x, y), 100, 100, 100, 200))
                rowsOk = false;
        }
    TEST_CHECK(rowsOk, "composite_over_rows(-5,2) clips yStart to 0 and modifies rows 0..1");

    fill_overlay(&rowsDst, 100, 100, 100, 200);
    cse_ov_composite_over_rows(&rowsSrc, &rowsDst, 2, 1000);
    rowsOk = true;
    for (int y = 0; y < 4; y++)
        for (int x = 0; x < 4; x++) {
            const bool affected = (y >= 2);
            if (affected ? !is_rgba(get_px(&rowsDst, x, y), 150, 100, 75, 228) : !is_rgba(get_px(&rowsDst, x, y), 100, 100, 100, 200))
                rowsOk = false;
        }
    TEST_CHECK(rowsOk, "composite_over_rows(2,1000) clips yEnd to height and modifies rows 2..3");

    fill_overlay(&rowsDst, 100, 100, 100, 200);
    cse_ov_composite_over_rows(&rowsSrc, &rowsDst, 3, 3);
    cse_ov_composite_over_rows(&rowsSrc, &rowsDst, 5, 9);
    cse_ov_composite_over_rows(&rowsSrc, &rowsDst, 2, 1);
    cse_ov_composite_over_rows(NULL, &rowsDst, 0, 4);
    cse_ov_composite_over_rows(&rowsSrc, NULL, 0, 4);
    bool unchanged = true;
    for (int y = 0; y < 4; y++)
        for (int x = 0; x < 4; x++)
            if (!is_rgba(get_px(&rowsDst, x, y), 100, 100, 100, 200)) unchanged = false;
    TEST_CHECK(unchanged, "empty / reversed / out-of-range row ranges and NULL arguments are no-ops");
    cse_ov_shutdown(&rowsSrc);
    cse_ov_shutdown(&rowsDst);
}

static void test_composite_rgb565(void)
{
    test_section("cse_ov_composite_rgb565");
    /* 5 pixels: pixels 0..3 go through the SIMD path, pixel 4 through the scalar tail. */
    CseOverlay src;
    TEST_CHECK(cse_ov_init(&src, 5, 1), "init 5x1 overlay");
    put_px(&src, 0, 0, 99, 88, 77, 0);
    put_px(&src, 1, 0, 10, 200, 100, 255);
    put_px(&src, 2, 0, 64, 64, 64, 128);
    put_px(&src, 3, 0, 128, 64, 32, 128);
    put_px(&src, 4, 0, 255, 0, 128, 255);
    uint16_t dst[5] = { 0x1234u, 0x0000u, 0xFFFFu, 0xF800u, 0x07E0u };
    const uint16_t expected[5] = { 0x1234u, 0x0E4Cu, 0xBDF7u, 0xFA04u, 0xF810u };
    cse_ov_composite_rgb565(&src, dst);
    for (int i = 0; i < 5; i++) {
        TEST_CHECK_INT(dst[i], expected[i], "rgb565 composite pixel %d (expected 0x%04X)", i, (unsigned)expected[i]);
    }

    /* 3 pixels: entirely scalar path. */
    CseOverlay scalar;
    TEST_CHECK(cse_ov_init(&scalar, 3, 1), "init 3x1 overlay");
    put_px(&scalar, 0, 0, 0, 0, 0, 0);
    put_px(&scalar, 1, 0, 10, 200, 100, 255);
    put_px(&scalar, 2, 0, 64, 64, 64, 128);
    uint16_t dst3[3] = { 0x1234u, 0x0000u, 0xFFFFu };
    const uint16_t expected3[3] = { 0x1234u, 0x0E4Cu, 0xBDF7u };
    cse_ov_composite_rgb565(&scalar, dst3);
    for (int i = 0; i < 3; i++) {
        TEST_CHECK_INT(dst3[i], expected3[i], "scalar rgb565 composite pixel %d (expected 0x%04X)", i, (unsigned)expected3[i]);
    }
    cse_ov_shutdown(&scalar);

    /* Opaque primaries map to canonical RGB565 values. */
    CseOverlay prim;
    TEST_CHECK(cse_ov_init(&prim, 4, 1), "init 4x1 primary overlay");
    put_px(&prim, 0, 0, 255, 0, 0, 255);
    put_px(&prim, 1, 0, 0, 255, 0, 255);
    put_px(&prim, 2, 0, 0, 0, 255, 255);
    put_px(&prim, 3, 0, 255, 255, 255, 255);
    uint16_t primDst[4] = { 0, 0, 0, 0 };
    cse_ov_composite_rgb565(&prim, primDst);
    TEST_CHECK_INT(primDst[0], 0xF800u, "opaque red -> 0xF800");
    TEST_CHECK_INT(primDst[1], 0x07E0u, "opaque green -> 0x07E0");
    TEST_CHECK_INT(primDst[2], 0x001Fu, "opaque blue -> 0x001F");
    TEST_CHECK_INT(primDst[3], 0xFFFFu, "opaque white -> 0xFFFF");
    cse_ov_shutdown(&prim);

    /* All-transparent overlay leaves a 2-row buffer untouched. */
    CseOverlay empty;
    TEST_CHECK(cse_ov_init(&empty, 8, 2), "init 8x2 transparent overlay");
    uint16_t kept[16];
    for (int i = 0; i < 16; i++) kept[i] = (uint16_t)(0x1000u + (unsigned)i * 0x0111u);
    uint16_t before[16];
    memcpy(before, kept, sizeof(kept));
    cse_ov_composite_rgb565(&empty, kept);
    TEST_CHECK(memcmp(before, kept, sizeof(kept)) == 0, "transparent overlay leaves RGB565 destination identical");
    cse_ov_composite_rgb565(NULL, kept);
    cse_ov_composite_rgb565(&src, NULL);
    cse_ov_composite_rgb565(&empty, kept);
    TEST_CHECK(memcmp(before, kept, sizeof(kept)) == 0, "NULL overlay/dst arguments are safe no-ops");
    cse_ov_shutdown(&empty);
    cse_ov_shutdown(&src);
}

int main(void)
{
    if (test_env_init() != 0) return 2;
    test_begin("cse_test_overlay");
    test_init_and_clear();
    test_fill_rect_and_blend_pixel();
    test_round_rects_and_primitives();
    test_blend_mask();
    test_composite_over();
    test_composite_rgb565();
    return test_summary();
}
