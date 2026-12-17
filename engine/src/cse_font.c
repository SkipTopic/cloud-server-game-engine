#include "cse_font.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"

#define CSE_GLYPH_CACHE_SIZE 2048

typedef struct CseGlyphSlot {
    uint32_t codepoint;
    uint16_t px;
    uint8_t valid;
    uint8_t reserved;
    int width;
    int height;
    int xoff;
    int yoff;
    float advance;
    uint8_t *bitmap;
} CseGlyphSlot;

typedef struct CseFontFaceData {
    uint8_t *ttf;
    size_t ttfSize;
    stbtt_fontinfo info;
    bool ready;
    CseGlyphSlot cache[CSE_GLYPH_CACHE_SIZE];
} CseFontFaceData;

struct CseFonts {
    CseFontFaceData faces[CSE_FACE_COUNT];
};

static bool load_ttf(const char *path, uint8_t **outData, size_t *outSize, char *err, size_t errCap)
{
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        cse_set_error(err, errCap, "cannot open font '%s'", path);
        return false;
    }
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        cse_set_error(err, errCap, "cannot seek font '%s'", path);
        return false;
    }
    const long size = ftell(file);
    if (size <= 0 || size > 64 * 1024 * 1024) {
        fclose(file);
        cse_set_error(err, errCap, "invalid font size for '%s'", path);
        return false;
    }
    rewind(file);
    uint8_t *data = (uint8_t *)malloc((size_t)size);
    if (data == NULL) {
        fclose(file);
        cse_set_error(err, errCap, "out of memory loading font '%s'", path);
        return false;
    }
    if (fread(data, 1, (size_t)size, file) != (size_t)size) {
        free(data);
        fclose(file);
        cse_set_error(err, errCap, "short read on font '%s'", path);
        return false;
    }
    fclose(file);
    *outData = data;
    *outSize = (size_t)size;
    return true;
}

static void face_shutdown(CseFontFaceData *face)
{
    for (int i = 0; i < CSE_GLYPH_CACHE_SIZE; i++) free(face->cache[i].bitmap);
    free(face->ttf);
    memset(face, 0, sizeof(*face));
}

CseResult cse_fonts_init(CseFonts **out, const char *bodyTtfPath, const char *displayTtfPath, char *err, size_t errCap)
{
    if (out != NULL) *out = NULL;
    if (out == NULL || bodyTtfPath == NULL || displayTtfPath == NULL) {
        cse_set_error(err, errCap, "fonts: invalid argument");
        return CSE_ERR_INVALID_ARG;
    }
    CseFonts *fonts = (CseFonts *)calloc(1, sizeof(CseFonts));
    if (fonts == NULL) {
        cse_set_error(err, errCap, "fonts: out of memory");
        return CSE_ERR_OOM;
    }
    const char *paths[CSE_FACE_COUNT] = { bodyTtfPath, displayTtfPath };
    for (int i = 0; i < CSE_FACE_COUNT; i++) {
        CseFontFaceData *face = &fonts->faces[i];
        if (!load_ttf(paths[i], &face->ttf, &face->ttfSize, err, errCap)) {
            cse_fonts_shutdown(fonts);
            return CSE_ERR_IO;
        }
        if (!stbtt_InitFont(&face->info, face->ttf, stbtt_GetFontOffsetForIndex(face->ttf, 0))) {
            cse_set_error(err, errCap, "fonts: invalid TrueType data in '%s'", paths[i]);
            cse_fonts_shutdown(fonts);
            return CSE_ERR_FORMAT;
        }
        face->ready = true;
    }
    *out = fonts;
    return CSE_OK;
}

void cse_fonts_shutdown(CseFonts *fonts)
{
    if (fonts == NULL) return;
    for (int i = 0; i < CSE_FACE_COUNT; i++) face_shutdown(&fonts->faces[i]);
    free(fonts);
}

static float face_scale(CseFontFaceData *face, int px)
{
    const float safePx = (float)CSE_CLAMP(px, 6, 160);
    return stbtt_ScaleForPixelHeight(&face->info, safePx);
}

static void face_metrics(CseFontFaceData *face, int px, float *ascent, float *descent, float *lineGap)
{
    int a = 0, d = 0, g = 0;
    const float scale = face_scale(face, px);
    stbtt_GetFontVMetrics(&face->info, &a, &d, &g);
    if (ascent != NULL) *ascent = (float)a * scale;
    if (descent != NULL) *descent = (float)d * scale;
    if (lineGap != NULL) *lineGap = (float)g * scale;
}

float cse_fonts_ascent(CseFonts *fonts, CseFontFace face, int px)
{
    if (fonts == NULL || face < 0 || face >= CSE_FACE_COUNT) return 0.0f;
    float ascent = 0.0f;
    face_metrics(&fonts->faces[face], px, &ascent, NULL, NULL);
    return ascent;
}

float cse_fonts_line_height(CseFonts *fonts, CseFontFace face, int px)
{
    if (fonts == NULL || face < 0 || face >= CSE_FACE_COUNT) return 0.0f;
    float ascent = 0.0f, descent = 0.0f;
    face_metrics(&fonts->faces[face], px, &ascent, &descent, NULL);
    return ascent - descent;
}

static CseGlyphSlot *get_glyph(CseFontFaceData *face, uint32_t cp, int px)
{
    px = CSE_CLAMP(px, 6, 160);
    uint32_t hash = cp * 2654435761u ^ (uint32_t)px * 2246822519u;
    CseGlyphSlot *slot = &face->cache[hash & (CSE_GLYPH_CACHE_SIZE - 1)];
    if (slot->valid && slot->codepoint == cp && slot->px == (uint16_t)px) return slot;
    free(slot->bitmap);
    memset(slot, 0, sizeof(*slot));
    slot->codepoint = cp;
    slot->px = (uint16_t)px;
    slot->valid = 1;
    const float scale = face_scale(face, px);
    if (cp == ' ' || cp == '\t' || cp == '\r' || cp == '\n') {
        int adv = 0, lsb = 0;
        stbtt_GetCodepointHMetrics(&face->info, ' ', &adv, &lsb);
        slot->advance = (float)adv * scale * (cp == '\t' ? 4.0f : 1.0f);
        return slot;
    }
    uint32_t renderCp = cp;
    if (stbtt_FindGlyphIndex(&face->info, (int)cp) == 0) renderCp = '?';
    int adv = 0, lsb = 0;
    stbtt_GetCodepointHMetrics(&face->info, (int)renderCp, &adv, &lsb);
    slot->advance = (float)adv * scale;
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    stbtt_GetCodepointBitmapBox(&face->info, (int)renderCp, scale, scale, &x0, &y0, &x1, &y1);
    slot->width = x1 - x0;
    slot->height = y1 - y0;
    slot->xoff = x0;
    slot->yoff = y0;
    if (slot->width > 0 && slot->height > 0) {
        slot->bitmap = (uint8_t *)calloc((size_t)slot->width * (size_t)slot->height, 1);
        if (slot->bitmap != NULL) {
            stbtt_MakeCodepointBitmap(&face->info, slot->bitmap, slot->width, slot->height, slot->width,
                                      scale, scale, (int)renderCp);
        }
    }
    return slot;
}

static float kerning(CseFontFaceData *face, uint32_t prev, uint32_t cp, int px)
{
    if (prev == 0 || cp == 0) return 0.0f;
    return (float)stbtt_GetCodepointKernAdvance(&face->info, (int)prev, (int)cp) * face_scale(face, px);
}

float cse_fonts_width(CseFonts *fonts, CseFontFace face, int px, const char *text)
{
    if (fonts == NULL || face < 0 || face >= CSE_FACE_COUNT || text == NULL) return 0.0f;
    CseFontFaceData *fd = &fonts->faces[face];
    const float scale = face_scale(fd, px);
    float width = 0.0f;
    uint32_t prev = 0;
    const char *cursor = text;
    for (;;) {
        uint32_t cp = 0;
        const int n = cse_utf8_next(cursor, &cp);
        if (n <= 0) break;
        cursor += n;
        if (cp == '\n' || cp == '\r') {
            prev = 0;
            continue;
        }
        if (prev != 0) width += kerning(fd, prev, cp, px);
        uint32_t renderCp = cp;
        if (cp != ' ' && cp != '\t' && stbtt_FindGlyphIndex(&fd->info, (int)cp) == 0) renderCp = '?';
        int adv = 0, lsb = 0;
        stbtt_GetCodepointHMetrics(&fd->info, (int)renderCp, &adv, &lsb);
        width += (float)adv * scale * (cp == '\t' ? 4.0f : 1.0f);
        prev = cp;
    }
    return width;
}

void cse_fonts_draw(CseOverlay *overlay, CseFonts *fonts, CseFontFace face, int px, float x, float topY,
                    CseColor color, CseTextAlign align, const char *text)
{
    if (overlay == NULL || fonts == NULL || face < 0 || face >= CSE_FACE_COUNT || text == NULL || color.a == 0) return;
    CseFontFaceData *fd = &fonts->faces[face];
    float ascent = 0.0f;
    face_metrics(fd, px, &ascent, NULL, NULL);
    const float width = cse_fonts_width(fonts, face, px, text);
    float penX = x;
    if (align == CSE_ALIGN_CENTER) penX -= width * 0.5f;
    else if (align == CSE_ALIGN_RIGHT) penX -= width;
    const float baseline = topY + ascent;
    uint32_t prev = 0;
    const char *cursor = text;
    for (;;) {
        uint32_t cp = 0;
        const int n = cse_utf8_next(cursor, &cp);
        if (n <= 0) break;
        cursor += n;
        if (cp == '\n' || cp == '\r') {
            prev = 0;
            continue;
        }
        if (prev != 0) penX += kerning(fd, prev, cp, px);
        CseGlyphSlot *glyph = get_glyph(fd, cp, px);
        if (glyph->bitmap != NULL) {
            const int gx = (int)lroundf(penX + (float)glyph->xoff);
            const int gy = (int)lroundf(baseline + (float)glyph->yoff);
            cse_ov_blend_mask(overlay, gx, gy, glyph->width, glyph->height, glyph->width, glyph->bitmap, color);
        }
        penX += glyph->advance;
        prev = cp;
    }
}

int cse_fonts_draw_wrapped(CseOverlay *overlay, CseFonts *fonts, CseFontFace face, int px, float x, float y, float maxWidth,
                           float lineHeight, int maxLines, CseColor color, CseTextAlign align, const char *text)
{
    if (fonts == NULL || text == NULL || maxLines <= 0 || maxWidth <= 0.0f) return 0;
    CseFontFaceData *fd = &fonts->faces[face];
    const float scale = face_scale(fd, px);
    const float lineH = (lineHeight > 0.0f) ? lineHeight : cse_fonts_line_height(fonts, face, px) * 1.25f;
    int lines = 0;
    char line[1024];
    size_t lineLen = 0;
    float lineWidth = 0.0f;
    uint32_t prev = 0;
    const char *cursor = text;
    for (;;) {
        uint32_t cp = 0;
        const int n = cse_utf8_next(cursor, &cp);
        if (n < 0) {
            cursor++;
            continue;
        }
        if (n == 0) {
            if (lineLen > 0 && lines < maxLines) {
                line[lineLen] = '\0';
                cse_fonts_draw(overlay, fonts, face, px, x, y + (float)lines * lineH, color, align, line);
                lines++;
            }
            break;
        }
        cursor += n;
        if (cp == '\r') continue;
        if (cp == '\n') {
            if (lines < maxLines) {
                line[lineLen] = '\0';
                cse_fonts_draw(overlay, fonts, face, px, x, y + (float)lines * lineH, color, align, line);
                lines++;
            }
            lineLen = 0;
            lineWidth = 0.0f;
            prev = 0;
            if (lines >= maxLines) break;
            continue;
        }
        // Keep whitespace at the start of a wrapped line trimmed.
        if (lineLen == 0 && (cp == ' ' || cp == '\t')) {
            prev = 0;
            continue;
        }
        uint32_t renderCp = cp;
        if (cp != ' ' && cp != '\t' && stbtt_FindGlyphIndex(&fd->info, (int)cp) == 0) renderCp = '?';
        int adv = 0, lsb = 0;
        stbtt_GetCodepointHMetrics(&fd->info, (int)renderCp, &adv, &lsb);
        float step = (float)adv * scale * (cp == '\t' ? 4.0f : 1.0f);
        if (prev != 0) step += kerning(fd, prev, cp, px);
        char encoded[5];
        const int encodedLen = cse_utf8_encode(cp, encoded);
        if (lineLen > 0 && lineWidth + step > maxWidth) {
            if (lines < maxLines) {
                line[lineLen] = '\0';
                cse_fonts_draw(overlay, fonts, face, px, x, y + (float)lines * lineH, color, align, line);
                lines++;
            }
            lineLen = 0;
            lineWidth = 0.0f;
            prev = 0;
            if (lines >= maxLines) break;
            if (cp == ' ' || cp == '\t') continue;
            step = (float)adv * scale * (cp == '\t' ? 4.0f : 1.0f);
        }
        if (lineLen + (size_t)encodedLen + 1 >= sizeof(line)) {
            if (lines < maxLines) {
                line[lineLen] = '\0';
                cse_fonts_draw(overlay, fonts, face, px, x, y + (float)lines * lineH, color, align, line);
                lines++;
            }
            lineLen = 0;
            lineWidth = 0.0f;
            prev = 0;
            if (lines >= maxLines) break;
        }
        memcpy(line + lineLen, encoded, (size_t)encodedLen);
        lineLen += (size_t)encodedLen;
        lineWidth += step;
        prev = cp;
    }
    return lines;
}

bool cse_fonts_glyph_has_pixels(CseFonts *fonts, CseFontFace face, int px, uint32_t codepoint, uint32_t *pixelsOut)
{
    if (fonts == NULL || face < 0 || face >= CSE_FACE_COUNT) return false;
    CseGlyphSlot *glyph = get_glyph(&fonts->faces[face], codepoint, px);
    uint32_t count = 0;
    if (glyph->bitmap != NULL) {
        const int size = glyph->width * glyph->height;
        for (int i = 0; i < size; i++) {
            if (glyph->bitmap[i] != 0) count++;
        }
    }
    if (pixelsOut != NULL) *pixelsOut = count;
    return count > 0;
}

void cse_fonts_prewarm(CseFonts *fonts, CseFontFace face, int px, const char *text)
{
    if (fonts == NULL || face < 0 || face >= CSE_FACE_COUNT || text == NULL) return;
    CseFontFaceData *fd = &fonts->faces[face];
    const char *cursor = text;
    for (;;) {
        uint32_t cp = 0;
        const int n = cse_utf8_next(cursor, &cp);
        if (n <= 0) break;
        cursor += n;
        if (cp >= 0x20) (void)get_glyph(fd, cp, px);
    }
}
