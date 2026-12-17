/*
 * cse_font tests with the two real TTF resources:
 *   resources/fonts/NotoSansSC-VF.ttf           (CSE_FACE_BODY)
 *   resources/fonts/ZCOOLKuaiLe-Regular.ttf     (CSE_FACE_DISPLAY)
 * Checks loading/error paths, metrics, glyph rasterisation of "破裂的世界"
 * for both faces, alpha pixels / premultiplied output of cse_fonts_draw,
 * text alignment and cse_fonts_draw_wrapped.
 */
#include "cse_font.h"
#include "cse_overlay.h"
#include "test_util.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define BODY_TTF    "resources/fonts/NotoSansSC-VF.ttf"
#define DISPLAY_TTF "resources/fonts/ZCOOLKuaiLe-Regular.ttf"
#define SAMPLE_TEXT "破裂的世界"
#define SAMPLE_CODEPOINTS 5

typedef struct TextStats {
    int alphaPixels;
    int partialPixels;
    int opaquePixels;
    int minX, minY, maxX, maxY;
    bool premultipliedWhiteOk;
} TextStats;

static TextStats measure_text(const CseOverlay *ov)
{
    TextStats s;
    memset(&s, 0, sizeof(s));
    s.minX = ov->width;
    s.minY = ov->height;
    s.maxX = -1;
    s.maxY = -1;
    s.premultipliedWhiteOk = true;
    for (int y = 0; y < ov->height; y++) {
        for (int x = 0; x < ov->width; x++) {
            const unsigned char *p = (const unsigned char *)(ov->pixels + (size_t)y * (size_t)ov->width + (size_t)x);
            if (p[3] == 0) continue;
            s.alphaPixels++;
            if (p[3] == 255) s.opaquePixels++; else s.partialPixels++;
            if (x < s.minX) s.minX = x;
            if (x > s.maxX) s.maxX = x;
            if (y < s.minY) s.minY = y;
            if (y > s.maxY) s.maxY = y;
            /* White text on a transparent premultiplied target must yield r=g=b=a. */
            if (!(p[0] == p[3] && p[1] == p[3] && p[2] == p[3])) s.premultipliedWhiteOk = false;
        }
    }
    return s;
}

static void test_init_errors(void)
{
    test_section("font loading and error paths");
    CseFonts *bad = (CseFonts *)0x1;
    char err[256] = { 0 };
    TEST_CHECK_INT(cse_fonts_init(NULL, BODY_TTF, DISPLAY_TTF, err, sizeof(err)), CSE_ERR_INVALID_ARG, "init(out=NULL) -> INVALID_ARG");
    bad = (CseFonts *)0x1;
    TEST_CHECK_INT(cse_fonts_init(&bad, NULL, DISPLAY_TTF, err, sizeof(err)), CSE_ERR_INVALID_ARG, "init(body=NULL) -> INVALID_ARG");
    TEST_CHECK(bad == NULL, "failed init resets *out to NULL");
    bad = (CseFonts *)0x1;
    err[0] = '\0';
    TEST_CHECK_INT(cse_fonts_init(&bad, "resources/fonts/does_not_exist.ttf", DISPLAY_TTF, err, sizeof(err)), CSE_ERR_IO,
                   "missing body TTF -> CSE_ERR_IO");
    TEST_CHECK(bad == NULL && err[0] != '\0', "missing body TTF leaves *out NULL and reports an error (\"%s\")", err);
    bad = (CseFonts *)0x1;
    err[0] = '\0';
    TEST_CHECK_INT(cse_fonts_init(&bad, BODY_TTF, "resources/fonts/missing_display.ttf", err, sizeof(err)), CSE_ERR_IO,
                   "missing display TTF -> CSE_ERR_IO");
    TEST_CHECK(bad == NULL && err[0] != '\0', "missing display TTF leaves *out NULL and reports an error");
    cse_fonts_shutdown(NULL);
    TEST_CHECK(1, "cse_fonts_shutdown(NULL) is a safe no-op");
}

static void test_real_fonts(void)
{
    test_section("two real fonts: metrics, widths and glyph pixels for 破裂的世界");
    CseFonts *fonts = NULL;
    char err[256] = { 0 };
    const CseResult r = cse_fonts_init(&fonts, BODY_TTF, DISPLAY_TTF, err, sizeof(err));
    TEST_CHECK(r == CSE_OK && fonts != NULL, "cse_fonts_init loads NotoSansSC-VF + ZCOOLKuaiLe-Regular (err=\"%s\")", err);
    if (fonts == NULL) return;

    uint32_t codepoints[SAMPLE_CODEPOINTS] = { 0 };
    int cpCount = 0;
    const char *cursor = SAMPLE_TEXT;
    for (;;) {
        uint32_t cp = 0;
        const int n = cse_utf8_next(cursor, &cp);
        if (n <= 0) break;
        cursor += n;
        if (cpCount < SAMPLE_CODEPOINTS) codepoints[cpCount] = cp;
        cpCount++;
    }
    TEST_CHECK_INT(cpCount, SAMPLE_CODEPOINTS, "sample text has five codepoints");
    const char *faceNames[2] = { "body (NotoSansSC-VF)", "display (ZCOOLKuaiLe-Regular)" };

    for (int face = 0; face < CSE_FACE_COUNT; face++) {
        const char *fn = faceNames[face];
        const float ascent = cse_fonts_ascent(fonts, (CseFontFace)face, 32);
        const float lineHeight = cse_fonts_line_height(fonts, (CseFontFace)face, 32);
        TEST_CHECK(ascent > 10.0f && ascent < 64.0f, "%s: ascent at 32px is plausible (%.2f px)", fn, ascent);
        TEST_CHECK(lineHeight > ascent, "%s: line height (%.2f) exceeds ascent (%.2f)", fn, lineHeight, ascent);

        const float width32 = cse_fonts_width(fonts, (CseFontFace)face, 32, SAMPLE_TEXT);
        const float width64 = cse_fonts_width(fonts, (CseFontFace)face, 64, SAMPLE_TEXT);
        const float width16 = cse_fonts_width(fonts, (CseFontFace)face, 16, SAMPLE_TEXT);
        TEST_CHECK(width32 > 0.0f, "%s: width(\"破裂的世界\", 32px) = %.2f > 0", fn, width32);
        TEST_CHECK(width32 > 80.0f, "%s: five CJK glyphs at 32px are wider than 80px (%.2f)", fn, width32);
        TEST_CHECK(width64 > width32 * 1.5f, "%s: 64px text is much wider than 32px text (%.2f vs %.2f)", fn, width64, width32);
        TEST_CHECK(width16 > 0.0f && width16 < width32, "%s: 16px text is narrower than 32px text (%.2f)", fn, width16);
        TEST_CHECK(cse_fonts_width(fonts, (CseFontFace)face, 32, "") == 0.0f, "%s: empty string has zero width", fn);
        if (face == CSE_FACE_BODY) {
            TEST_CHECK(width32 > 100.0f, "%s: title width at 32px exceeds 100px (matches selftest expectation)", fn);
        }

        int totalPixels = 0;
        bool allNonEmpty = true;
        for (int i = 0; i < cpCount && i < SAMPLE_CODEPOINTS; i++) {
            uint32_t pixels = 0;
            const bool has = cse_fonts_glyph_has_pixels(fonts, (CseFontFace)face, 32, codepoints[i], &pixels);
            const bool ok = has && pixels > 0;
            if (!ok) allNonEmpty = false;
            TEST_CHECK(ok, "%s: glyph U+%04X ('%s' char %d) rasterises to %u pixels", fn, (unsigned)codepoints[i], SAMPLE_TEXT,
                       i + 1, (unsigned)pixels);
            totalPixels += (int)pixels;
        }
        TEST_CHECK(allNonEmpty && totalPixels > 100, "%s: all five glyphs have pixels, total %d", fn, totalPixels);

        uint32_t spacePixels = 12345;
        const bool spaceHas = cse_fonts_glyph_has_pixels(fonts, (CseFontFace)face, 32, ' ', &spacePixels);
        TEST_CHECK(!spaceHas && spacePixels == 0, "%s: space has no bitmap pixels", fn);
        uint32_t aPixels = 0;
        TEST_CHECK(cse_fonts_glyph_has_pixels(fonts, (CseFontFace)face, 32, 'A', &aPixels) && aPixels > 0,
                   "%s: ASCII 'A' rasterises (%u pixels)", fn, (unsigned)aPixels);
        uint32_t zeroPixels = 777;
        TEST_CHECK(cse_fonts_glyph_has_pixels(fonts, (CseFontFace)face, 32, 'A', NULL) && zeroPixels == 777,
                   "%s: pixelsOut is optional", fn);
    }

    TEST_CHECK(cse_fonts_ascent(fonts, (CseFontFace)99, 32) == 0.0f, "ascent for invalid face returns 0");
    TEST_CHECK(cse_fonts_line_height(fonts, (CseFontFace)-1, 32) == 0.0f, "line height for invalid face returns 0");
    TEST_CHECK(cse_fonts_width(fonts, (CseFontFace)99, 32, SAMPLE_TEXT) == 0.0f, "width for invalid face returns 0");
    TEST_CHECK(cse_fonts_width(fonts, CSE_FACE_BODY, 32, NULL) == 0.0f, "width(NULL text) returns 0");
    TEST_CHECK(!cse_fonts_glyph_has_pixels(fonts, (CseFontFace)99, 32, 'A', NULL), "glyph check for invalid face returns false");
    TEST_CHECK(!cse_fonts_glyph_has_pixels(NULL, CSE_FACE_BODY, 32, 'A', NULL), "glyph check for NULL fonts returns false");
    cse_fonts_shutdown(fonts);
}

static void test_draw_alpha_and_align(void)
{
    test_section("cse_fonts_draw: alpha pixels, premultiplied white, alignment");
    CseFonts *fonts = NULL;
    char err[256] = { 0 };
    if (cse_fonts_init(&fonts, BODY_TTF, DISPLAY_TTF, err, sizeof(err)) != CSE_OK || fonts == NULL) {
        TEST_CHECK(0, "fonts failed to load for draw test: %s", err);
        return;
    }

    CseOverlay ov;
    TEST_CHECK(cse_ov_init(&ov, 260, 72), "init 260x72 text overlay");
    cse_fonts_draw(&ov, fonts, CSE_FACE_BODY, 32, 12, 8, cse_color(255, 255, 255, 255), CSE_ALIGN_LEFT, SAMPLE_TEXT);
    TextStats s = measure_text(&ov);
    TEST_CHECK(s.alphaPixels > 300, "drawing \"破裂的世界\" at 32px paints %d alpha pixels", s.alphaPixels);
    TEST_CHECK(s.partialPixels > 100, "glyph edges include antialiased partial-alpha pixels (%d)", s.partialPixels);
    TEST_CHECK(s.opaquePixels > 0, "glyph interiors include opaque pixels (%d)", s.opaquePixels);
    TEST_CHECK(s.premultipliedWhiteOk, "every white glyph pixel satisfies r=g=b=alpha (premultiplied)");
    TEST_CHECK(s.minX >= 6 && s.minX < 40, "text left edge starts near x=12 (bbox minX=%d)", s.minX);
    TEST_CHECK(s.maxX > 100 && s.maxX < 240, "text right edge fits the five glyph advances (bbox maxX=%d)", s.maxX);
    TEST_CHECK(s.minY >= 0 && s.minY < 40, "text top sits inside the overlay (bbox minY=%d)", s.minY);
    TEST_CHECK(s.maxY > s.minY + 16 && s.maxY < 72, "text bottom sits inside the overlay (bbox maxY=%d)", s.maxY);

    /* Alpha 0 or empty text draws nothing. */
    cse_ov_clear(&ov);
    cse_fonts_draw(&ov, fonts, CSE_FACE_BODY, 32, 12, 8, cse_color(255, 255, 255, 0), CSE_ALIGN_LEFT, SAMPLE_TEXT);
    cse_fonts_draw(&ov, fonts, CSE_FACE_BODY, 32, 12, 8, cse_color(255, 255, 255, 255), CSE_ALIGN_LEFT, "");
    cse_fonts_draw(&ov, fonts, CSE_FACE_BODY, 32, 12, 8, cse_color(255, 255, 255, 255), CSE_ALIGN_LEFT, NULL);
    cse_fonts_draw(NULL, fonts, CSE_FACE_BODY, 32, 12, 8, cse_color(255, 255, 255, 255), CSE_ALIGN_LEFT, SAMPLE_TEXT);
    cse_fonts_draw(&ov, NULL, CSE_FACE_BODY, 32, 12, 8, cse_color(255, 255, 255, 255), CSE_ALIGN_LEFT, SAMPLE_TEXT);
    TEST_CHECK_INT(measure_text(&ov).alphaPixels, 0, "transparent colour / empty text / NULL overlay or fonts draw nothing");
    cse_ov_shutdown(&ov);

    /* Same text at the same px must paint the same number of pixels in every alignment. */
    CseOverlay left, center, right;
    TEST_CHECK(cse_ov_init(&left, 300, 64) && cse_ov_init(&center, 300, 64) && cse_ov_init(&right, 300, 64),
               "init three 300x64 alignment overlays");
    const CseColor white = cse_color(255, 255, 255, 255);
    cse_fonts_draw(&left, fonts, CSE_FACE_BODY, 28, 100.0f, 8.0f, white, CSE_ALIGN_LEFT, SAMPLE_TEXT);
    cse_fonts_draw(&center, fonts, CSE_FACE_BODY, 28, 150.0f, 8.0f, white, CSE_ALIGN_CENTER, SAMPLE_TEXT);
    cse_fonts_draw(&right, fonts, CSE_FACE_BODY, 28, 200.0f, 8.0f, white, CSE_ALIGN_RIGHT, SAMPLE_TEXT);
    const TextStats ls = measure_text(&left);
    const TextStats cs = measure_text(&center);
    const TextStats rs = measure_text(&right);
    TEST_CHECK(ls.alphaPixels > 200 && ls.alphaPixels == cs.alphaPixels && cs.alphaPixels == rs.alphaPixels,
               "left/center/right alignment paint identical glyph pixels (%d/%d/%d)", ls.alphaPixels, cs.alphaPixels, rs.alphaPixels);
    const float w28 = cse_fonts_width(fonts, CSE_FACE_BODY, 28, SAMPLE_TEXT);
    TEST_CHECK(w28 > 60.0f, "28px sample text is wide enough for alignment checks (%.1f px)", (double)w28);
    TEST_CHECK(fabsf((float)ls.minX - 100.0f) <= 3.0f, "left-aligned text starts at x=100 (bbox minX=%d)", ls.minX);
    TEST_CHECK(fabsf(((float)cs.minX + (float)cs.maxX) * 0.5f - 150.0f) <= 4.0f,
               "centered text has its bbox centred around x=150 (bbox %d..%d, width %.1f)", cs.minX, cs.maxX, (double)w28);
    TEST_CHECK(fabsf((float)rs.maxX - 200.0f) <= 4.0f, "right-aligned text ends near x=200 (bbox maxX=%d)", rs.maxX);
    TEST_CHECK(rs.minX > ls.minX && rs.maxX > ls.maxX,
               "right-aligned text is shifted right relative to left-aligned text (left %d..%d, right %d..%d)",
               ls.minX, ls.maxX, rs.minX, rs.maxX);
    TEST_CHECK(ls.premultipliedWhiteOk && cs.premultipliedWhiteOk && rs.premultipliedWhiteOk, "all alignments stay premultiplied");
    cse_ov_shutdown(&left);
    cse_ov_shutdown(&center);
    cse_ov_shutdown(&right);

    /* Non-white colour: output must be a premultiplied version of the requested colour. */
    CseOverlay colored;
    TEST_CHECK(cse_ov_init(&colored, 220, 72), "init 220x72 coloured overlay");
    cse_fonts_draw(&colored, fonts, CSE_FACE_BODY, 32, 8, 8, cse_color(200, 100, 50, 255), CSE_ALIGN_LEFT, SAMPLE_TEXT);
    bool colorOk = true;
    int coloredCount = 0;
    for (int i = 0; i < colored.width * colored.height; i++) {
        const unsigned char *p = (const unsigned char *)(colored.pixels + i);
        if (p[3] == 0) continue;
        coloredCount++;
        if (p[0] > 200 || p[1] > 100 || p[2] > 50) colorOk = false;
        if (p[3] == 255 && !(p[0] == 200 && p[1] == 100 && p[2] == 50)) colorOk = false;
    }
    TEST_CHECK(coloredCount > 300 && colorOk, "coloured text (%d pixels) is premultiplied with the requested RGB channels", coloredCount);
    cse_ov_shutdown(&colored);

    cse_fonts_shutdown(fonts);
}

static void test_wrapped_and_prewarm(void)
{
    test_section("cse_fonts_draw_wrapped and cse_fonts_prewarm");
    CseFonts *fonts = NULL;
    char err[256] = { 0 };
    if (cse_fonts_init(&fonts, BODY_TTF, DISPLAY_TTF, err, sizeof(err)) != CSE_OK || fonts == NULL) {
        TEST_CHECK(0, "fonts failed to load for wrapped test: %s", err);
        return;
    }
    const char *longText =
        "欢迎来到裂隙观测台。这里是 CSE 引擎的技术演示：低模、蒙皮、预警区与中文界面都由同一套引擎驱动。";
    const CseColor white = cse_color(255, 255, 255, 255);

    CseOverlay ov;
    TEST_CHECK(cse_ov_init(&ov, 240, 160), "init 240x160 wrapped-text overlay");
    const int lines3 = cse_fonts_draw_wrapped(&ov, fonts, CSE_FACE_BODY, 18, 10.0f, 8.0f, 120.0f, 22.0f, 3, white,
                                             CSE_ALIGN_LEFT, longText);
    TEST_CHECK_INT(lines3, 3, "long Chinese paragraph wraps and is capped at maxLines=3");
    TextStats wrapped = measure_text(&ov);
    TEST_CHECK(wrapped.alphaPixels > 300, "wrapped text paints %d alpha pixels", wrapped.alphaPixels);
    TEST_CHECK(wrapped.partialPixels > 50, "wrapped text keeps antialiased partial-alpha pixels (%d)", wrapped.partialPixels);
    TEST_CHECK(wrapped.premultipliedWhiteOk, "wrapped white text stays premultiplied");
    TEST_CHECK(wrapped.minX >= 6 && wrapped.maxX <= 140, "wrapped lines stay within the 120px wrap width near x=10 (bbox %d..%d)",
               wrapped.minX, wrapped.maxX);
    TEST_CHECK(wrapped.minY >= 0 && wrapped.maxY < 160, "wrapped lines stay inside the overlay (bbox y %d..%d)", wrapped.minY, wrapped.maxY);

    CseOverlay oneLine;
    TEST_CHECK(cse_ov_init(&oneLine, 240, 80), "init 240x80 overlay");
    const int lines1 = cse_fonts_draw_wrapped(&oneLine, fonts, CSE_FACE_BODY, 18, 10.0f, 8.0f, 120.0f, 22.0f, 1, white,
                                             CSE_ALIGN_LEFT, longText);
    TEST_CHECK_INT(lines1, 1, "maxLines=1 returns exactly one line");
    TextStats oneStats = measure_text(&oneLine);
    TEST_CHECK(oneStats.alphaPixels > 50 && oneStats.maxY < 80, "single wrapped line paints alpha pixels and stays in bounds");
    TEST_CHECK(oneStats.alphaPixels < wrapped.alphaPixels, "one line paints fewer pixels than three lines");
    cse_ov_shutdown(&oneLine);

    cse_ov_clear(&ov);
    const int emptyLines = cse_fonts_draw_wrapped(&ov, fonts, CSE_FACE_BODY, 18, 10.0f, 8.0f, 120.0f, 22.0f, 3, white,
                                                 CSE_ALIGN_LEFT, "");
    TEST_CHECK_INT(emptyLines, 0, "empty text produces zero wrapped lines");
    TEST_CHECK_INT(measure_text(&ov).alphaPixels, 0, "empty wrapped text paints nothing");
    const int nullOverlayLines = cse_fonts_draw_wrapped(NULL, fonts, CSE_FACE_BODY, 18, 10.0f, 8.0f, 120.0f, 22.0f, 3, white,
                                                       CSE_ALIGN_LEFT, longText);
    TEST_CHECK(nullOverlayLines >= 0 && nullOverlayLines <= 3, "NULL overlay is tolerated and reports at most maxLines (%d)", nullOverlayLines);
    TEST_CHECK_INT(cse_fonts_draw_wrapped(&ov, fonts, CSE_FACE_BODY, 18, 10.0f, 8.0f, 120.0f, 22.0f, 0, white, CSE_ALIGN_LEFT, longText),
                   0, "maxLines<=0 returns zero lines");
    TEST_CHECK_INT(cse_fonts_draw_wrapped(&ov, fonts, CSE_FACE_BODY, 18, 10.0f, 8.0f, 0.0f, 22.0f, 3, white, CSE_ALIGN_LEFT, longText),
                   0, "maxWidth<=0 returns zero lines");
    cse_ov_shutdown(&ov);

    /* Explicit newlines are honoured even in short text. */
    CseOverlay nl;
    TEST_CHECK(cse_ov_init(&nl, 200, 100), "init 200x100 overlay");
    const int nlLines = cse_fonts_draw_wrapped(&nl, fonts, CSE_FACE_BODY, 18, 10.0f, 8.0f, 180.0f, 22.0f, 4, white,
                                              CSE_ALIGN_LEFT, "第一行\n第二行\n\n第三行");
    TEST_CHECK(nlLines == 3 || nlLines == 4, "explicit newlines produce 3-4 lines (got %d)", nlLines);
    TEST_CHECK(measure_text(&nl).alphaPixels > 100, "explicit-newline text paints pixels");
    cse_ov_shutdown(&nl);

    /* Prewarm is a cache hint: after prewarming, glyphs are still reported with pixels. */
    cse_fonts_prewarm(fonts, CSE_FACE_DISPLAY, 24, SAMPLE_TEXT "0123456789");
    cse_fonts_prewarm(fonts, CSE_FACE_BODY, 15, "自检 存档 读档");
    cse_fonts_prewarm(fonts, (CseFontFace)99, 24, "ignored");
    cse_fonts_prewarm(fonts, CSE_FACE_BODY, 24, NULL);
    cse_fonts_prewarm(NULL, CSE_FACE_BODY, 24, SAMPLE_TEXT);
    uint32_t pixels = 0;
    TEST_CHECK(cse_fonts_glyph_has_pixels(fonts, CSE_FACE_DISPLAY, 24, 0x7834u, &pixels) && pixels > 0,
               "prewarmed display glyph U+7834 still has %u pixels", (unsigned)pixels);
    cse_fonts_shutdown(fonts);
}

int main(void)
{
    if (test_env_init() != 0) return 2;
    test_begin("cse_test_font");
    test_init_errors();
    test_real_fonts();
    test_draw_alpha_and_align();
    test_wrapped_and_prewarm();
    return test_summary();
}
