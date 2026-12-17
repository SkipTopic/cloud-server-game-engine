#include "cse_overlay.h"
#include "cse_math.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#if defined(_M_X64) || defined(_M_IX86) || defined(__SSE2__)
#include <emmintrin.h>
#define CSE_OVERLAY_SSE2 1
#endif

static inline uint32_t div255(uint32_t x)
{
    x += 128u;
    return (x + (x >> 8)) >> 8;
}

bool cse_ov_init(CseOverlay *overlay, int width, int height)
{
    if (overlay == NULL || width <= 0 || height <= 0) return false;
    memset(overlay, 0, sizeof(*overlay));
    overlay->pixels = (uint32_t *)calloc((size_t)width * (size_t)height, sizeof(uint32_t));
    if (overlay->pixels == NULL) return false;
    overlay->width = width;
    overlay->height = height;
    return true;
}

void cse_ov_shutdown(CseOverlay *overlay)
{
    if (overlay == NULL) return;
    free(overlay->pixels);
    overlay->pixels = NULL;
    overlay->width = overlay->height = 0;
}

void cse_ov_clear(CseOverlay *overlay)
{
    if (overlay == NULL || overlay->pixels == NULL) return;
    memset(overlay->pixels, 0, (size_t)overlay->width * (size_t)overlay->height * 4u);
}

static inline void blend_bytes(uint8_t *dst, uint8_t r, uint8_t g, uint8_t b, uint32_t alpha)
{
    if (alpha == 0) return;
    if (alpha > 255u) alpha = 255u;
    if (alpha == 255u) {
        dst[0] = r; dst[1] = g; dst[2] = b; dst[3] = 255u;
        return;
    }
    const uint32_t inv = 255u - alpha;
    const uint32_t sr = (uint32_t)r * alpha;
    const uint32_t sg = (uint32_t)g * alpha;
    const uint32_t sb = (uint32_t)b * alpha;
    dst[0] = (uint8_t)div255(sr + dst[0] * inv);
    dst[1] = (uint8_t)div255(sg + dst[1] * inv);
    dst[2] = (uint8_t)div255(sb + dst[2] * inv);
    dst[3] = (uint8_t)div255(alpha * 255u + dst[3] * inv);
}

void cse_ov_blend_pixel(CseOverlay *overlay, int x, int y, CseColor color, uint32_t coverage)
{
    if (overlay == NULL || overlay->pixels == NULL) return;
    if (x < 0 || y < 0 || x >= overlay->width || y >= overlay->height) return;
    if (coverage == 0 || color.a == 0) return;
    if (coverage > 255u) coverage = 255u;
    const uint32_t alpha = div255((uint32_t)color.a * coverage);
    uint8_t *dst = (uint8_t *)(overlay->pixels + (size_t)y * (size_t)overlay->width + (size_t)x);
    blend_bytes(dst, color.r, color.g, color.b, alpha);
}

static inline uint32_t float_coverage(float value)
{
    if (value <= 0.0f) return 0;
    if (value >= 1.0f) return 255u;
    return (uint32_t)(value * 255.0f + 0.5f);
}

static void fill_span(CseOverlay *overlay, int y, int x0, int x1, CseColor color)
{
    if (y < 0 || y >= overlay->height) return;
    if (x0 < 0) x0 = 0;
    if (x1 > overlay->width) x1 = overlay->width;
    if (x0 >= x1) return;
    const uint32_t alpha = color.a;
    uint8_t *dst = (uint8_t *)(overlay->pixels + (size_t)y * (size_t)overlay->width + (size_t)x0);
    if (alpha == 255u) {
        for (int x = x0; x < x1; x++, dst += 4) {
            dst[0] = color.r; dst[1] = color.g; dst[2] = color.b; dst[3] = 255u;
        }
    } else if (alpha > 0) {
        for (int x = x0; x < x1; x++, dst += 4) blend_bytes(dst, color.r, color.g, color.b, alpha);
    }
}

void cse_ov_fill_rect(CseOverlay *overlay, float x, float y, float width, float height, CseColor color)
{
    if (overlay == NULL || overlay->pixels == NULL || width <= 0.0f || height <= 0.0f || color.a == 0) return;
    const float x0 = fmaxf(x, 0.0f), y0 = fmaxf(y, 0.0f);
    const float x1 = fminf(x + width, (float)overlay->width), y1 = fminf(y + height, (float)overlay->height);
    if (x0 >= x1 || y0 >= y1) return;
    const int iy0 = (int)floorf(y0), iy1 = (int)ceilf(y1), ix0 = (int)floorf(x0), ix1 = (int)ceilf(x1);
    const int fullX0 = (int)ceilf(x0), fullX1 = (int)floorf(x1);
    const int fullY0 = (int)ceilf(y0), fullY1 = (int)floorf(y1);
    // Full-coverage middle rows.
    for (int py = fullY0; py < fullY1; py++) fill_span(overlay, py, fullX0, fullX1, color);
    // Top and bottom fractional rows.
    for (int py = iy0; py < iy1; py++) {
        if (py >= fullY0 && py < fullY1) continue;
        if (py < 0 || py >= overlay->height) continue;
        const float cy = fminf((float)(py + 1), y1) - fmaxf((float)py, y0);
        if (cy <= 0.0f) continue;
        for (int px = ix0; px < ix1; px++) {
            if (px < 0 || px >= overlay->width) continue;
            const float cx = fminf((float)(px + 1), x1) - fmaxf((float)px, x0);
            if (cx > 0.0f) cse_ov_blend_pixel(overlay, px, py, color, float_coverage(cx * cy));
        }
    }
    // Left/right fractional columns on full rows.
    for (int py = fullY0; py < fullY1; py++) {
        for (int px = ix0; px < ix1; px++) {
            if (px >= fullX0 && px < fullX1) continue;
            if (px < 0 || px >= overlay->width) continue;
            const float cx = fminf((float)(px + 1), x1) - fmaxf((float)px, x0);
            if (cx > 0.0f) cse_ov_blend_pixel(overlay, px, py, color, float_coverage(cx));
        }
    }
}

void cse_ov_fill_round_rect(CseOverlay *overlay, float x, float y, float width, float height, float radius, CseColor color)
{
    if (overlay == NULL || overlay->pixels == NULL || width <= 0.0f || height <= 0.0f || color.a == 0) return;
    radius = fminf(radius, 0.5f * fminf(width, height));
    if (radius <= 0.5f) {
        cse_ov_fill_rect(overlay, x, y, width, height, color);
        return;
    }
    const float left = x, top = y, right = x + width, bottom = y + height;
    const float cx = x + width * 0.5f, cy = y + height * 0.5f;
    const float halfW = width * 0.5f, halfH = height * 0.5f;
    const int y0 = CSE_MAX(0, (int)floorf(top));
    const int y1 = CSE_MIN(overlay->height, (int)ceilf(bottom));
    for (int py = y0; py < y1; py++) {
        const float pyc = (float)py + 0.5f;
        const float dyEdge = fabsf(pyc - cy) - (halfH - radius);
        const float corner = (dyEdge > 0.0f) ? sqrtf(fmaxf(radius * radius - dyEdge * dyEdge, 0.0f)) : radius;
        const float halfSpan = halfW - radius + corner;
        const float sx0 = cx - halfSpan, sx1 = cx + halfSpan;
        const float yCover = fminf((float)(py + 1), bottom) - fmaxf((float)py, top);
        if (yCover <= 0.0f) continue;
        const int ix0 = CSE_MAX(0, (int)floorf(sx0));
        const int ix1 = CSE_MIN(overlay->width, (int)ceilf(sx1));
        // The scanline's right edge is rounded; antialias it as a subpixel span intersect.
        const float yc = fminf(1.0f, yCover);
        const int fullStart = (int)ceilf(sx0);
        const int fullEnd = (int)floorf(sx1);
        if (yc >= 0.999f) {
            fill_span(overlay, py, fullStart, fullEnd, color);
        } else {
            for (int px = fullStart; px < fullEnd; px++) cse_ov_blend_pixel(overlay, px, py, color, float_coverage(yc));
        }
        for (int px = ix0; px < ix1; px++) {
            if (px >= fullStart && px < fullEnd) continue;
            if (px < 0 || px >= overlay->width) continue;
            const float edgeCover = fminf((float)(px + 1), sx1) - fmaxf((float)px, sx0);
            if (edgeCover > 0.0f) cse_ov_blend_pixel(overlay, px, py, color, float_coverage(edgeCover * yc));
        }
    }
}

void cse_ov_stroke_round_rect(CseOverlay *overlay, float x, float y, float width, float height, float radius, float thickness, CseColor color)
{
    if (overlay == NULL || overlay->pixels == NULL || width <= 0.0f || height <= 0.0f || thickness <= 0.0f || color.a == 0) return;
    radius = fminf(radius, 0.5f * fminf(width, height));
    const float halfT = thickness * 0.5f;
    const float cx = x + width * 0.5f, cy = y + height * 0.5f;
    const float halfW = width * 0.5f - halfT, halfH = height * 0.5f - halfT;
    const float r = fmaxf(radius - halfT, 0.0f);
    const int ix0 = CSE_MAX(0, (int)floorf(x - 1.0f));
    const int iy0 = CSE_MAX(0, (int)floorf(y - 1.0f));
    const int ix1 = CSE_MIN(overlay->width, (int)ceilf(x + width + 1.0f));
    const int iy1 = CSE_MIN(overlay->height, (int)ceilf(y + height + 1.0f));
    for (int py = iy0; py < iy1; py++) {
        const float qy = fabsf((float)py + 0.5f - cy) - (halfH - r);
        for (int px = ix0; px < ix1; px++) {
            const float qx = fabsf((float)px + 0.5f - cx) - (halfW - r);
            const float ox = fmaxf(qx, 0.0f), oy = fmaxf(qy, 0.0f);
            const float dist = sqrtf(ox * ox + oy * oy) + fminf(fmaxf(qx, qy), 0.0f) - r;
            const float coverage = CSE_CLAMP(halfT - fabsf(dist) + 0.5f, 0.0f, 1.0f);
            if (coverage > 0.0f) cse_ov_blend_pixel(overlay, px, py, color, float_coverage(coverage));
        }
    }
}

void cse_ov_fill_circle(CseOverlay *overlay, float cx, float cy, float radius, CseColor color)
{
    if (overlay == NULL || overlay->pixels == NULL || radius <= 0.0f || color.a == 0) return;
    const int x0 = CSE_MAX(0, (int)floorf(cx - radius - 1.0f));
    const int y0 = CSE_MAX(0, (int)floorf(cy - radius - 1.0f));
    const int x1 = CSE_MIN(overlay->width, (int)ceilf(cx + radius + 1.0f));
    const int y1 = CSE_MIN(overlay->height, (int)ceilf(cy + radius + 1.0f));
    for (int py = y0; py < y1; py++) {
        const float dy = (float)py + 0.5f - cy;
        for (int px = x0; px < x1; px++) {
            const float dx = (float)px + 0.5f - cx;
            const float coverage = CSE_CLAMP(radius - sqrtf(dx * dx + dy * dy) + 0.5f, 0.0f, 1.0f);
            if (coverage > 0.0f) cse_ov_blend_pixel(overlay, px, py, color, float_coverage(coverage));
        }
    }
}

void cse_ov_draw_ring(CseOverlay *overlay, float cx, float cy, float radius, float thickness, float startDeg, float endDeg, CseColor color)
{
    if (overlay == NULL || overlay->pixels == NULL || radius <= 0.0f || thickness <= 0.0f || color.a == 0) return;
    const float outer = radius + thickness * 0.5f + 1.0f;
    const int x0 = CSE_MAX(0, (int)floorf(cx - outer));
    const int y0 = CSE_MAX(0, (int)floorf(cy - outer));
    const int x1 = CSE_MIN(overlay->width, (int)ceilf(cx + outer));
    const int y1 = CSE_MIN(overlay->height, (int)ceilf(cy + outer));
    const float halfT = thickness * 0.5f;
    const bool fullCircle = fabsf(endDeg - startDeg) >= 359.9f || endDeg < startDeg;
    const float start = fmodf(startDeg + 3600.0f, 360.0f), end = start + fmodf(endDeg - startDeg + 3600.0f, 360.0f);
    for (int py = y0; py < y1; py++) {
        const float dy = (float)py + 0.5f - cy;
        for (int px = x0; px < x1; px++) {
            const float dx = (float)px + 0.5f - cx;
            const float dist = sqrtf(dx * dx + dy * dy);
            float coverage = CSE_CLAMP(halfT - fabsf(dist - radius) + 0.5f, 0.0f, 1.0f);
            if (coverage <= 0.0f) continue;
            if (!fullCircle) {
                float angle = atan2f(dy, dx) * (180.0f / CSE_PI);
                angle = fmodf(angle + 3600.0f, 360.0f);
                if (angle < start || angle > end) coverage = 0.0f;
            }
            if (coverage > 0.0f) cse_ov_blend_pixel(overlay, px, py, color, float_coverage(coverage));
        }
    }
}

void cse_ov_fill_diamond(CseOverlay *overlay, float cx, float cy, float rx, float ry, CseColor color)
{
    if (overlay == NULL || overlay->pixels == NULL || rx <= 0.0f || ry <= 0.0f || color.a == 0) return;
    const int x0 = CSE_MAX(0, (int)floorf(cx - rx - 1.0f));
    const int y0 = CSE_MAX(0, (int)floorf(cy - ry - 1.0f));
    const int x1 = CSE_MIN(overlay->width, (int)ceilf(cx + rx + 1.0f));
    const int y1 = CSE_MIN(overlay->height, (int)ceilf(cy + ry + 1.0f));
    for (int py = y0; py < y1; py++) {
        for (int px = x0; px < x1; px++) {
            const float dx = fabsf((float)px + 0.5f - cx) / rx;
            const float dy = fabsf((float)py + 0.5f - cy) / ry;
            // Approximate signed distance to a diamond edge (gradient magnitude varies).
            const float d = (dx + dy - 1.0f) * fminf(rx, ry) * 0.70710678f;
            const float cov = CSE_CLAMP(0.5f - d * 1.15f, 0.0f, 1.0f);
            if (cov > 0.0f) cse_ov_blend_pixel(overlay, px, py, color, float_coverage(cov));
        }
    }
}

void cse_ov_draw_line(CseOverlay *overlay, float x0f, float y0f, float x1f, float y1f, float thickness, CseColor color)
{
    if (overlay == NULL || overlay->pixels == NULL || thickness <= 0.0f || color.a == 0) return;
    const float halfT = thickness * 0.5f;
    const int ix0 = CSE_MAX(0, (int)floorf(fminf(x0f, x1f) - halfT - 1.0f));
    const int iy0 = CSE_MAX(0, (int)floorf(fminf(y0f, y1f) - halfT - 1.0f));
    const int ix1 = CSE_MIN(overlay->width, (int)ceilf(fmaxf(x0f, x1f) + halfT + 1.0f));
    const int iy1 = CSE_MIN(overlay->height, (int)ceilf(fmaxf(y0f, y1f) + halfT + 1.0f));
    const float vx = x1f - x0f, vy = y1f - y0f;
    const float len2 = vx * vx + vy * vy;
    for (int py = iy0; py < iy1; py++) {
        for (int px = ix0; px < ix1; px++) {
            const float wx = (float)px + 0.5f - x0f, wy = (float)py + 0.5f - y0f;
            float t = (len2 > 1e-6f) ? (wx * vx + wy * vy) / len2 : 0.0f;
            t = CSE_CLAMP(t, 0.0f, 1.0f);
            const float dx = wx - vx * t, dy = wy - vy * t;
            const float cov = CSE_CLAMP(halfT - sqrtf(dx * dx + dy * dy) + 0.5f, 0.0f, 1.0f);
            if (cov > 0.0f) cse_ov_blend_pixel(overlay, px, py, color, float_coverage(cov));
        }
    }
}

void cse_ov_fill_glow(CseOverlay *overlay, float cx, float cy, float radius, CseColor color)
{
    if (overlay == NULL || overlay->pixels == NULL || radius <= 0.0f || color.a == 0) return;
    const int x0 = CSE_MAX(0, (int)floorf(cx - radius));
    const int y0 = CSE_MAX(0, (int)floorf(cy - radius));
    const int x1 = CSE_MIN(overlay->width, (int)ceilf(cx + radius));
    const int y1 = CSE_MIN(overlay->height, (int)ceilf(cy + radius));
    const float invR = 1.0f / radius;
    for (int py = y0; py < y1; py++) {
        for (int px = x0; px < x1; px++) {
            const float dx = ((float)px + 0.5f - cx) * invR;
            const float dy = ((float)py + 0.5f - cy) * invR;
            const float d = sqrtf(dx * dx + dy * dy);
            if (d >= 1.0f) continue;
            const float falloff = (1.0f - d) * (1.0f - d);
            cse_ov_blend_pixel(overlay, px, py, color, float_coverage(falloff));
        }
    }
}

void cse_ov_blend_mask(CseOverlay *overlay, int x, int y, int width, int height, int pitch,
                       const uint8_t *coverage, CseColor color)
{
    if (overlay == NULL || overlay->pixels == NULL || coverage == NULL || color.a == 0) return;
    for (int row = 0; row < height; row++) {
        const int py = y + row;
        if (py < 0 || py >= overlay->height) continue;
        const uint8_t *src = coverage + (size_t)row * (size_t)pitch;
        for (int col = 0; col < width; col++) {
            const int px = x + col;
            if (px < 0 || px >= overlay->width) continue;
            const uint32_t cov = src[col];
            if (cov == 0) continue;
            const uint32_t alpha = div255((uint32_t)color.a * cov);
            uint8_t *dst = (uint8_t *)(overlay->pixels + (size_t)py * (size_t)overlay->width + (size_t)px);
            blend_bytes(dst, color.r, color.g, color.b, alpha);
        }
    }
}

void cse_ov_composite_rgb565(const CseOverlay *overlay, uint16_t *dst)
{
    if (overlay == NULL || overlay->pixels == NULL || dst == NULL) return;
    const size_t count = (size_t)overlay->width * (size_t)overlay->height;
    const uint8_t *src = (const uint8_t *)overlay->pixels;
#if defined(CSE_OVERLAY_SSE2)
    static uint32_t lut[65536];
    static bool lutReady = false;
    if (!lutReady) {
        for (uint32_t c = 0; c < 65536u; c++) {
            const uint32_t r5 = (c >> 11) & 31u, g6 = (c >> 5) & 63u, b5 = c & 31u;
            const uint32_t r = (r5 << 3) | (r5 >> 2);
            const uint32_t g = (g6 << 2) | (g6 >> 4);
            const uint32_t b = (b5 << 3) | (b5 >> 2);
            lut[c] = r | (g << 8) | (b << 16); // RGBA byte order, alpha byte zero
        }
        lutReady = true;
    }
    const __m128i zero = _mm_setzero_si128();
    const __m128i alphaMask = _mm_set1_epi32((int)0xFF000000u);
    const __m128i magic0101 = _mm_set1_epi16(0x0101);
    const __m128i c128 = _mm_set1_epi16(128);
    size_t i = 0;
    for (; i + 4 <= count; i += 4, src += 16) {
        const __m128i sv = _mm_loadu_si128((const __m128i *)src);
        if (_mm_movemask_epi8(_mm_cmpeq_epi8(_mm_and_si128(sv, alphaMask), zero)) == 0xFFFF) continue;
        const __m128i dv = _mm_set_epi32((int)lut[dst[i + 3]], (int)lut[dst[i + 2]], (int)lut[dst[i + 1]], (int)lut[dst[i]]);
        __m128i a32 = _mm_srli_epi32(sv, 24);
        __m128i a16bytes = _mm_mullo_epi16(a32, magic0101);
        a16bytes = _mm_or_si128(a16bytes, _mm_slli_epi32(a16bytes, 16));
        const __m128i invBytes = _mm_xor_si128(a16bytes, _mm_set1_epi16(-1));
        const __m128i sLo = _mm_unpacklo_epi8(sv, zero);
        const __m128i sHi = _mm_unpackhi_epi8(sv, zero);
        const __m128i dLo = _mm_unpacklo_epi8(dv, zero);
        const __m128i dHi = _mm_unpackhi_epi8(dv, zero);
        const __m128i iLo = _mm_unpacklo_epi8(invBytes, zero);
        const __m128i iHi = _mm_unpackhi_epi8(invBytes, zero);
        __m128i pLo = _mm_mullo_epi16(dLo, iLo);
        pLo = _mm_add_epi16(pLo, _mm_srli_epi16(pLo, 8));
        pLo = _mm_srli_epi16(_mm_add_epi16(pLo, c128), 8);
        __m128i oLo = _mm_add_epi16(sLo, pLo);
        __m128i pHi = _mm_mullo_epi16(dHi, iHi);
        pHi = _mm_add_epi16(pHi, _mm_srli_epi16(pHi, 8));
        pHi = _mm_srli_epi16(_mm_add_epi16(pHi, c128), 8);
        __m128i oHi = _mm_add_epi16(sHi, pHi);
        __m128i packed = _mm_packus_epi16(oLo, oHi);
        uint8_t tmp[16];
        _mm_storeu_si128((__m128i *)tmp, packed);
        for (int k = 0; k < 4; k++) {
            const uint32_t r = tmp[k * 4 + 0] & 0xF8u;
            const uint32_t g = tmp[k * 4 + 1] & 0xFCu;
            const uint32_t b = tmp[k * 4 + 2] >> 3;
            dst[i + (size_t)k] = (uint16_t)((r << 8) | (g << 3) | b);
        }
    }
    for (; i < count; i++, src += 4) {
#else
    for (size_t i = 0; i < count; i++, src += 4) {
#endif
        const uint32_t a = src[3];
        if (a == 0) continue;
        const uint16_t d = dst[i];
        if (a == 255u) {
            const uint32_t r = (uint32_t)src[0] & 0xF8u;
            const uint32_t g = (uint32_t)src[1] & 0xFCu;
            const uint32_t b = (uint32_t)src[2] >> 3;
            dst[i] = (uint16_t)((r << 8) | (g << 3) | b);
            continue;
        }
        const uint32_t inv = 255u - a;
        const uint32_t dr = ((d >> 11) & 0x1Fu) * 255u / 31u;
        const uint32_t dg = ((d >> 5) & 0x3Fu) * 255u / 63u;
        const uint32_t db = (d & 0x1Fu) * 255u / 31u;
        const uint32_t r = (uint32_t)src[0] + div255(dr * inv);
        const uint32_t g = (uint32_t)src[1] + div255(dg * inv);
        const uint32_t b = (uint32_t)src[2] + div255(db * inv);
        dst[i] = (uint16_t)(((r & 0xF8u) << 8) | ((g & 0xFCu) << 3) | (b >> 3));
    }
}

static void composite_over_pixels(const uint8_t *s, uint8_t *d, size_t count)
{
#if defined(CSE_OVERLAY_SSE2)
    const __m128i zero = _mm_setzero_si128();
    const __m128i alphaMask = _mm_set1_epi32((int)0xFF000000u);
    const __m128i magic0101 = _mm_set1_epi16(0x0101);
    const __m128i c128 = _mm_set1_epi16(128);
    size_t i = 0;
    for (; i + 4 <= count; i += 4, s += 16, d += 16) {
        const __m128i sv = _mm_loadu_si128((const __m128i *)s);
        // Fast path: 4 fully transparent source pixels (the common case outside UI panels).
        if (_mm_movemask_epi8(_mm_cmpeq_epi8(_mm_and_si128(sv, alphaMask), zero)) == 0xFFFF) continue;
        const __m128i dv = _mm_loadu_si128((const __m128i *)d);
        __m128i a32 = _mm_srli_epi32(sv, 24);
        __m128i a16bytes = _mm_mullo_epi16(a32, magic0101);
        a16bytes = _mm_or_si128(a16bytes, _mm_slli_epi32(a16bytes, 16));
        const __m128i invBytes = _mm_xor_si128(a16bytes, _mm_set1_epi16(-1));
        const __m128i sLo = _mm_unpacklo_epi8(sv, zero);
        const __m128i sHi = _mm_unpackhi_epi8(sv, zero);
        const __m128i dLo = _mm_unpacklo_epi8(dv, zero);
        const __m128i dHi = _mm_unpackhi_epi8(dv, zero);
        const __m128i iLo = _mm_unpacklo_epi8(invBytes, zero);
        const __m128i iHi = _mm_unpackhi_epi8(invBytes, zero);
        __m128i pLo = _mm_mullo_epi16(dLo, iLo);
        pLo = _mm_add_epi16(pLo, _mm_srli_epi16(pLo, 8));
        pLo = _mm_srli_epi16(_mm_add_epi16(pLo, c128), 8);
        __m128i oLo = _mm_add_epi16(sLo, pLo);
        __m128i pHi = _mm_mullo_epi16(dHi, iHi);
        pHi = _mm_add_epi16(pHi, _mm_srli_epi16(pHi, 8));
        pHi = _mm_srli_epi16(_mm_add_epi16(pHi, c128), 8);
        __m128i oHi = _mm_add_epi16(sHi, pHi);
        _mm_storeu_si128((__m128i *)d, _mm_packus_epi16(oLo, oHi));
    }
    for (; i < count; i++, s += 4, d += 4) {
#else
    for (size_t i = 0; i < count; i++, s += 4, d += 4) {
#endif
        const uint32_t a = s[3];
        if (a == 0) continue;
        if (a == 255u) {
            d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; d[3] = 255u;
            continue;
        }
        const uint32_t inv = 255u - a;
        d[0] = (uint8_t)(s[0] + div255(d[0] * inv));
        d[1] = (uint8_t)(s[1] + div255(d[1] * inv));
        d[2] = (uint8_t)(s[2] + div255(d[2] * inv));
        d[3] = (uint8_t)(a + div255(d[3] * inv));
    }
}

void cse_ov_composite_over(const CseOverlay *src, CseOverlay *dst)
{
    if (src == NULL || dst == NULL || src->pixels == NULL || dst->pixels == NULL) return;
    if (src->width != dst->width || src->height != dst->height) return;
    composite_over_pixels((const uint8_t *)src->pixels, (uint8_t *)dst->pixels,
                          (size_t)src->width * (size_t)src->height);
}

void cse_ov_composite_over_rows(const CseOverlay *src, CseOverlay *dst, int yStart, int yEnd)
{
    if (src == NULL || dst == NULL || src->pixels == NULL || dst->pixels == NULL) return;
    if (src->width != dst->width || src->height != dst->height) return;
    if (yStart < 0) yStart = 0;
    if (yEnd > src->height) yEnd = src->height;
    if (yStart >= yEnd) return;
    const size_t stride = (size_t)src->width * 4u;
    composite_over_pixels((const uint8_t *)src->pixels + (size_t)yStart * stride,
                          (uint8_t *)dst->pixels + (size_t)yStart * stride, (size_t)(yEnd - yStart) * (size_t)src->width);
}
