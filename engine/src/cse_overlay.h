#ifndef CSE_OVERLAY_H
#define CSE_OVERLAY_H

#include "cse_common.h"

#ifdef __cplusplus
extern "C" {
#endif

// RGBA8888 overlay, 4 bytes per pixel in R,G,B,A memory order, premultiplied alpha.
typedef struct CseOverlay {
    int width;
    int height;
    uint32_t *pixels;
} CseOverlay;

static inline CseColor cse_color(uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
    CseColor c = { r, g, b, a };
    return c;
}

static inline CseColor cse_color_rgb(uint32_t rgb, uint8_t a)
{
    CseColor c = { (uint8_t)((rgb >> 16) & 0xFFu), (uint8_t)((rgb >> 8) & 0xFFu), (uint8_t)(rgb & 0xFFu), a };
    return c;
}

bool cse_ov_init(CseOverlay *overlay, int width, int height);
void cse_ov_shutdown(CseOverlay *overlay);
void cse_ov_clear(CseOverlay *overlay);

void cse_ov_blend_pixel(CseOverlay *overlay, int x, int y, CseColor color, uint32_t coverage);
void cse_ov_fill_rect(CseOverlay *overlay, float x, float y, float width, float height, CseColor color);
void cse_ov_fill_round_rect(CseOverlay *overlay, float x, float y, float width, float height, float radius, CseColor color);
void cse_ov_stroke_round_rect(CseOverlay *overlay, float x, float y, float width, float height, float radius, float thickness, CseColor color);
void cse_ov_fill_circle(CseOverlay *overlay, float cx, float cy, float radius, CseColor color);
void cse_ov_draw_ring(CseOverlay *overlay, float cx, float cy, float radius, float thickness, float startDeg, float endDeg, CseColor color);
void cse_ov_fill_diamond(CseOverlay *overlay, float cx, float cy, float rx, float ry, CseColor color);
void cse_ov_draw_line(CseOverlay *overlay, float x0, float y0, float x1, float y1, float thickness, CseColor color);
// Additive-looking highlight with straight alpha semantics; useful for particle glows.
void cse_ov_fill_glow(CseOverlay *overlay, float cx, float cy, float radius, CseColor color);

// Blend an 8-bit coverage mask (e.g. a glyph bitmap) using a straight RGBA color.
void cse_ov_blend_mask(CseOverlay *overlay, int x, int y, int width, int height, int pitch,
                       const uint8_t *coverage, CseColor color);

// Composite the premultiplied overlay over a canonical RGB565 buffer.
void cse_ov_composite_rgb565(const CseOverlay *overlay, uint16_t *dst);
// Composite premultiplied `src` over premultiplied `dst` in place (both same size).
void cse_ov_composite_over(const CseOverlay *src, CseOverlay *dst);
// Same as above, limited to rows [yStart, yEnd).
void cse_ov_composite_over_rows(const CseOverlay *src, CseOverlay *dst, int yStart, int yEnd);

#ifdef __cplusplus
}
#endif

#endif
