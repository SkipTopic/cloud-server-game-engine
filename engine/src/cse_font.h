#ifndef CSE_FONT_H
#define CSE_FONT_H

#include "cse_common.h"
#include "cse_overlay.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum CseFontFace {
    CSE_FACE_BODY = 0,
    CSE_FACE_DISPLAY = 1,
    CSE_FACE_COUNT = 2
} CseFontFace;

typedef enum CseTextAlign {
    CSE_ALIGN_LEFT = 0,
    CSE_ALIGN_CENTER,
    CSE_ALIGN_RIGHT
} CseTextAlign;

typedef struct CseFonts CseFonts;

CseResult cse_fonts_init(CseFonts **out, const char *bodyTtfPath, const char *displayTtfPath, char *err, size_t errCap);
void cse_fonts_shutdown(CseFonts *fonts);

float cse_fonts_ascent(CseFonts *fonts, CseFontFace face, int px);
float cse_fonts_line_height(CseFonts *fonts, CseFontFace face, int px);
float cse_fonts_width(CseFonts *fonts, CseFontFace face, int px, const char *text);
void cse_fonts_draw(CseOverlay *overlay, CseFonts *fonts, CseFontFace face, int px, float x, float baselineTopY,
                    CseColor color, CseTextAlign align, const char *text);
int cse_fonts_draw_wrapped(CseOverlay *overlay, CseFonts *fonts, CseFontFace face, int px, float x, float y, float maxWidth,
                           float lineHeight, int maxLines, CseColor color, CseTextAlign align, const char *text);
bool cse_fonts_glyph_has_pixels(CseFonts *fonts, CseFontFace face, int px, uint32_t codepoint, uint32_t *pixelsOut);
void cse_fonts_prewarm(CseFonts *fonts, CseFontFace face, int px, const char *text);

#ifdef __cplusplus
}
#endif

#endif
