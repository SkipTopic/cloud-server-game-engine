#include "raylib.h"
#include "cse_soft.h"

#if defined(_WIN32)

#include "cse_image.h"

#include <emmintrin.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void rgb565_to_bgra_sse2(const uint16_t *src, uint8_t *dst, size_t count)
{
    const __m128i zero = _mm_setzero_si128();
    const __m128i mask5 = _mm_set1_epi32(0x1F);
    const __m128i mask6 = _mm_set1_epi32(0x3F);
    const __m128i alpha = _mm_set1_epi32((int)0xFF000000u);
    size_t i = 0;
    for (; i + 8 <= count; i += 8) {
        const __m128i packed = _mm_loadu_si128((const __m128i *)(src + i));
        __m128i lo = _mm_unpacklo_epi16(packed, zero);
        __m128i hi = _mm_unpackhi_epi16(packed, zero);
        __m128i values[2] = { lo, hi };
        for (int half = 0; half < 2; half++) {
            const __m128i v = values[half];
            const __m128i b5 = _mm_and_si128(v, mask5);
            const __m128i g6 = _mm_and_si128(_mm_srli_epi32(v, 5), mask6);
            const __m128i r5 = _mm_and_si128(_mm_srli_epi32(v, 11), mask5);
            const __m128i b8 = _mm_or_si128(_mm_slli_epi32(b5, 3), _mm_srli_epi32(b5, 2));
            const __m128i g8 = _mm_or_si128(_mm_slli_epi32(g6, 2), _mm_srli_epi32(g6, 4));
            const __m128i r8 = _mm_or_si128(_mm_slli_epi32(r5, 3), _mm_srli_epi32(r5, 2));
            const __m128i bgra = _mm_or_si128(alpha, _mm_or_si128(b8, _mm_or_si128(_mm_slli_epi32(g8, 8), _mm_slli_epi32(r8, 16))));
            _mm_storeu_si128((__m128i *)(dst + (i + (size_t)half * 4) * 4), bgra);
        }
    }
    for (; i < count; i++) {
        const uint32_t c = src[i];
        const uint32_t r5 = (c >> 11) & 0x1Fu;
        const uint32_t g6 = (c >> 5) & 0x3Fu;
        const uint32_t b5 = c & 0x1Fu;
        dst[i * 4 + 0] = (uint8_t)((b5 << 3) | (b5 >> 2));
        dst[i * 4 + 1] = (uint8_t)((g6 << 2) | (g6 >> 4));
        dst[i * 4 + 2] = (uint8_t)((r5 << 3) | (r5 >> 2));
        dst[i * 4 + 3] = 0xFFu;
    }
}

static void soft_present_callback(void *userData)
{
    CseSoft *soft = (CseSoft *)userData;
    if (soft != NULL) (void)cse_soft_present(soft);
}

bool cse_soft_init(CseSoft *soft, int width, int height)
{
    if (soft == NULL || width <= 0 || height <= 0) return false;
    memset(soft, 0, sizeof(*soft));
    if (!cse_raster_init(&soft->raster, width, height)) return false;
    soft->width = width;
    soft->height = height;
    soft->hwnd = (HWND)GetWindowHandle();
    if (soft->hwnd == NULL || !IsWindow(soft->hwnd)) {
        cse_raster_shutdown(&soft->raster);
        return false;
    }
    HDC windowDC = GetDC(soft->hwnd);
    if (windowDC == NULL) {
        cse_raster_shutdown(&soft->raster);
        return false;
    }
    soft->memoryDC = CreateCompatibleDC(windowDC);
    ReleaseDC(soft->hwnd, windowDC);
    if (soft->memoryDC == NULL) {
        cse_raster_shutdown(&soft->raster);
        return false;
    }
    BITMAPINFO bmi;
    memset(&bmi, 0, sizeof(bmi));
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = width;
    bmi.bmiHeader.biHeight = -height;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    void *bits = NULL;
    soft->bitmap = CreateDIBSection(soft->memoryDC, &bmi, DIB_RGB_COLORS, &bits, NULL, 0);
    if (soft->bitmap == NULL || bits == NULL) {
        DeleteDC(soft->memoryDC);
        cse_raster_shutdown(&soft->raster);
        return false;
    }
    soft->dibBits = (uint8_t *)bits;
    soft->previousBitmap = SelectObject(soft->memoryDC, soft->bitmap);
    soft->initialized = true;
    SetSoftwareRendererPresenter(soft_present_callback, soft);
    soft->presenterRegistered = true;
    // Paint once so a freshly created window has a defined framebuffer.
    const size_t count = (size_t)width * (size_t)height;
    memset(soft->raster.color, 0, count * 2u);
    rgb565_to_bgra_sse2(soft->raster.color, soft->dibBits, count);
    return true;
}

void cse_soft_shutdown(CseSoft *soft)
{
    if (soft == NULL) return;
    if (soft->presenterRegistered) {
        SetSoftwareRendererPresenter(NULL, NULL);
        soft->presenterRegistered = false;
    }
    if (soft->memoryDC != NULL) {
        if (soft->previousBitmap != NULL) SelectObject(soft->memoryDC, soft->previousBitmap);
        DeleteDC(soft->memoryDC);
        soft->memoryDC = NULL;
    }
    if (soft->bitmap != NULL) {
        DeleteObject(soft->bitmap);
        soft->bitmap = NULL;
    }
    cse_raster_shutdown(&soft->raster);
    soft->dibBits = NULL;
    soft->previousBitmap = NULL;
    soft->initialized = false;
}

void cse_soft_begin_frame(CseSoft *soft, const uint16_t *background565)
{
    if (soft == NULL || !soft->initialized) return;
    cse_raster_begin_frame(&soft->raster, background565);
}

void cse_soft_draw_tris(CseSoft *soft, const CseScreenTri *tris, int count)
{
    if (soft == NULL || !soft->initialized) return;
    cse_raster_draw_tris(&soft->raster, tris, count);
}

void cse_soft_blend_overlay(CseSoft *soft, const CseOverlay *overlay)
{
    if (soft == NULL || !soft->initialized || overlay == NULL) return;
    if (overlay->width != soft->width || overlay->height != soft->height) return;
    cse_ov_composite_rgb565(overlay, soft->raster.color);
}

bool cse_soft_present(CseSoft *soft)
{
    if (soft == NULL || !soft->initialized) return false;
    const uint64_t t0 = cse_time_ns();
    const size_t count = (size_t)soft->width * (size_t)soft->height;
    rgb565_to_bgra_sse2(soft->raster.color, soft->dibBits, count);
    const uint64_t t1 = cse_time_ns();
    bool ok = false;
    HDC targetDC = GetDC(soft->hwnd);
    if (targetDC != NULL) {
        if (IsWindowVisible(soft->hwnd) && !IsIconic(soft->hwnd)) {
            ok = BitBlt(targetDC, 0, 0, soft->width, soft->height, soft->memoryDC, 0, 0, SRCCOPY) != 0;
        }
        ReleaseDC(soft->hwnd, targetDC);
    }
    const uint64_t t2 = cse_time_ns();
    soft->lastConvertNs = t1 - t0;
    soft->lastBlitNs = t2 - t1;
    soft->lastPresentNs = t2 - t0;
    soft->lastPresentOk = ok;
    if (ok) soft->framesPresented++;
    return ok;
}

bool cse_soft_save_png(CseSoft *soft, const char *path, char *err, size_t errCap)
{
    if (soft == NULL || !soft->initialized || path == NULL) {
        cse_set_error(err, errCap, "soft screenshot: invalid argument");
        return false;
    }
    const size_t count = (size_t)soft->width * (size_t)soft->height;
    uint8_t *rgba = (uint8_t *)malloc(count * 4u);
    if (rgba == NULL) {
        cse_set_error(err, errCap, "soft screenshot: out of memory");
        return false;
    }
    for (size_t i = 0; i < count; i++) {
        rgba[i * 4 + 0] = soft->dibBits[i * 4 + 2];
        rgba[i * 4 + 1] = soft->dibBits[i * 4 + 1];
        rgba[i * 4 + 2] = soft->dibBits[i * 4 + 0];
        rgba[i * 4 + 3] = 255u;
    }
    const bool ok = cse_write_png_rgba(path, soft->width, soft->height, rgba, err, errCap);
    free(rgba);
    return ok;
}

#endif
