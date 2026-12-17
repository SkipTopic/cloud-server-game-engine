#ifndef CSE_SOFT_H
#define CSE_SOFT_H

#include "cse_common.h"
#include "cse_overlay.h"
#include "cse_raster.h"

#if defined(_WIN32)
// Move Win32 symbols that collide with raylib's public API out of the way.
#define CloseWindow CloseWindowWin32
#define Rectangle RectangleWin32
#define ShowCursor ShowCursorWin32
#define DrawTextA DrawTextAWin32
#define DrawTextW DrawTextWin32
#define DrawTextExA DrawTextExAWin32
#define DrawTextExW DrawTextExWin32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct CseSoft {
    CseRaster raster;
    int width;
    int height;
    HWND hwnd;
    HDC memoryDC;
    HBITMAP bitmap;
    HGDIOBJ previousBitmap;
    uint8_t *dibBits;      // 32-bit BGRA, top-down
    bool initialized;
    bool presenterRegistered;
    bool lastPresentOk;
    uint64_t framesPresented;
    uint64_t lastConvertNs;
    uint64_t lastBlitNs;
    uint64_t lastPresentNs;
} CseSoft;

bool cse_soft_init(CseSoft *soft, int width, int height);
void cse_soft_shutdown(CseSoft *soft);
void cse_soft_begin_frame(CseSoft *soft, const uint16_t *background565);
void cse_soft_draw_tris(CseSoft *soft, const CseScreenTri *tris, int count);
void cse_soft_blend_overlay(CseSoft *soft, const CseOverlay *overlay);
bool cse_soft_present(CseSoft *soft);
bool cse_soft_save_png(CseSoft *soft, const char *path, char *err, size_t errCap);

#ifdef __cplusplus
}
#endif

#endif
#endif
