/*
 * cse_common + cse_math tests: colour packing, RGB565 round-trips and blending,
 * hex parsing, UTF-8 encode/decode boundaries, error helpers, clock, matrices
 * and camera projection/unprojection.
 */
#include "cse_common.h"
#include "cse_math.h"
#include "test_util.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static void test_result_and_error_helpers(void)
{
    test_section("result strings and cse_set_error");
    struct { CseResult r; const char *s; } names[] = {
        { CSE_OK, "ok" },
        { CSE_ERR_INVALID_ARG, "invalid argument" },
        { CSE_ERR_IO, "I/O error" },
        { CSE_ERR_PARSE, "parse error" },
        { CSE_ERR_OOM, "out of memory" },
        { CSE_ERR_FORMAT, "invalid format" },
        { CSE_ERR_CHECKSUM, "checksum mismatch" },
        { CSE_ERR_VERSION, "unsupported version" },
        { CSE_ERR_RANGE, "value out of range" },
        { CSE_ERR_UNSUPPORTED, "unsupported operation" },
        { CSE_ERR_AUDIO, "audio error" },
        { CSE_ERR_RENDER, "render error" }
    };
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        TEST_CHECK_STR(cse_result_string(names[i].r), names[i].s, "result string for enum %d", (int)names[i].r);
    }
    TEST_CHECK_STR(cse_result_string((CseResult)12345), "unknown error", "unknown result code uses generic text");

    char buf[8];
    memset(buf, 'x', sizeof(buf));
    cse_set_error(buf, sizeof(buf), "abcdefghijklmnop");
    TEST_CHECK_STR(buf, "abcdefg", "cse_set_error truncates to capacity-1 and NUL terminates");
    TEST_CHECK_INT((int)strlen(buf), 7, "truncated error length is 7");
    cse_set_error(buf, 1, "hello");
    TEST_CHECK(buf[0] == '\0', "capacity 1 writes an empty string");
    cse_set_error(NULL, 0, "ignored %d", 42);
    TEST_CHECK(1, "cse_set_error(NULL, 0, ...) is a safe no-op");
    cse_set_error(buf, sizeof(buf), "%s=%d", "val", 42);
    TEST_CHECK_STR(buf, "val=42", "cse_set_error formats printf-style");
}

static void test_colors(void)
{
    test_section("cse_rgb, hex colour parsing and RGB565 conversion");
    TEST_CHECK(cse_rgb(0x12, 0x34, 0x56) == 0x123456u, "cse_rgb packs 0xRRGGBB");
    TEST_CHECK(cse_rgb(255, 255, 255) == 0xFFFFFFu, "white packs to 0xFFFFFF");
    TEST_CHECK(cse_rgb(0, 0, 0) == 0u, "black packs to 0");

    uint32_t rgb = 0;
    TEST_CHECK(cse_parse_hex_color("#FF0080", &rgb) && rgb == 0xFF0080u, "#FF0080 parses to 0xFF0080");
    rgb = 0;
    TEST_CHECK(cse_parse_hex_color("ff0080", &rgb) && rgb == 0xFF0080u, "hex without '#' is accepted");
    rgb = 0;
    TEST_CHECK(cse_parse_hex_color("#AbCdEf", &rgb) && rgb == 0xABCDEFu, "mixed-case hex digits are accepted");
    rgb = 0x123456;
    TEST_CHECK(cse_parse_hex_color("#000000", &rgb) && rgb == 0u, "#000000 parses to black");
    rgb = 0;
    TEST_CHECK(cse_parse_hex_color("#FFFFFF", &rgb) && rgb == 0xFFFFFFu, "#FFFFFF parses to white");

    const char *badHex[] = { "", "#", "#FFF", "#12345", "#1234567", "#GG0000", "#12345G", "0x123456",
                             " #123456", "#123456 ", "123456\n", "#12 456" };
    for (size_t i = 0; i < sizeof(badHex) / sizeof(badHex[0]); i++) {
        rgb = 0xCAFEBABEu;
        const bool ok = cse_parse_hex_color(badHex[i], &rgb);
        TEST_CHECK(!ok && rgb == 0xCAFEBABEu, "rejects invalid colour \"%s\" and leaves output untouched", badHex[i]);
    }
    TEST_CHECK(!cse_parse_hex_color(NULL, &rgb), "parse_hex_color(NULL) returns false");
    TEST_CHECK(!cse_parse_hex_color("#123456", NULL), "parse_hex_color(out=NULL) returns false");

    TEST_CHECK(cse_rgb565_from_rgb(0xFF0000u) == 0xF800u, "RGB565 red is 0xF800");
    TEST_CHECK(cse_rgb565_from_rgb(0x00FF00u) == 0x07E0u, "RGB565 green is 0x07E0");
    TEST_CHECK(cse_rgb565_from_rgb(0x0000FFu) == 0x001Fu, "RGB565 blue is 0x001F");
    TEST_CHECK(cse_rgb565_from_rgb(0xFFFFFFu) == 0xFFFFu, "RGB565 white is 0xFFFF");
    TEST_CHECK(cse_rgb565_from_rgb(0x000000u) == 0x0000u, "RGB565 black is 0");
    TEST_CHECK(cse_rgb_from_rgb565(0xF800u) == 0xFF0000u, "decode 0xF800 -> 0xFF0000");
    TEST_CHECK(cse_rgb_from_rgb565(0x07E0u) == 0x00FF00u, "decode 0x07E0 -> 0x00FF00");
    TEST_CHECK(cse_rgb_from_rgb565(0x001Fu) == 0x0000FFu, "decode 0x001F -> 0x0000FF");
    TEST_CHECK(cse_rgb_from_rgb565(0xFFFFu) == 0xFFFFFFu, "decode 0xFFFF -> white");
    TEST_CHECK(cse_rgb_from_rgb565(0x0000u) == 0u, "decode 0x0000 -> black");

    /* Every possible 16-bit colour must survive decode-then-encode unchanged. */
    int roundtripFailures = 0;
    uint16_t firstBadCode = 0;
    for (uint32_t c = 0; c < 65536u; c++) {
        const uint32_t expanded = cse_rgb_from_rgb565((uint16_t)c);
        const uint16_t again = cse_rgb565_from_rgb(expanded);
        if (again != (uint16_t)c) {
            if (roundtripFailures == 0) firstBadCode = (uint16_t)c;
            roundtripFailures++;
        }
    }
    TEST_CHECK_INT(roundtripFailures, 0, "encode(decode(c)) == c for all 65536 RGB565 codes");
    if (roundtripFailures > 0) printf("         first failing code 0x%04X\n", firstBadCode);

    /* 8-bit grays: channel error stays within one 5-bit/6-bit quantisation step. */
    int grayMaxError = 0;
    int grayReencodeFailures = 0;
    for (int v = 0; v < 256; v++) {
        const uint32_t in = cse_rgb((uint8_t)v, (uint8_t)v, (uint8_t)v);
        const uint16_t c = cse_rgb565_from_rgb(in);
        const uint32_t out = cse_rgb_from_rgb565(c);
        const int dr = (int)((in >> 16) & 255) - (int)((out >> 16) & 255);
        const int dg = (int)((in >> 8) & 255) - (int)((out >> 8) & 255);
        const int db = (int)(in & 255) - (int)(out & 255);
        const int e = abs(dr) > abs(dg) ? abs(dr) : abs(dg);
        const int worst = e > abs(db) ? e : abs(db);
        if (worst > grayMaxError) grayMaxError = worst;
        if (cse_rgb565_from_rgb(out) != c) grayReencodeFailures++;
    }
    TEST_CHECK(grayMaxError <= 8, "gray round-trip max channel error <= 8 (measured %d)", grayMaxError);
    TEST_CHECK_INT(grayReencodeFailures, 0, "gray values re-encode to the same RGB565 code");

    /* Alpha blending: 0 and >=255 are exact special cases; 128 over known backgrounds. */
    TEST_CHECK_INT(cse_rgb565_blend(0x1234u, 0xFF0000u, 0u), 0x1234u, "blend alpha=0 returns dst unchanged");
    TEST_CHECK_INT(cse_rgb565_blend(0x1234u, 0x36E4D2u, 255u), cse_rgb565_from_rgb(0x36E4D2u), "blend alpha=255 writes opaque src");
    TEST_CHECK_INT(cse_rgb565_blend(0x1234u, 0x36E4D2u, 1000u), cse_rgb565_from_rgb(0x36E4D2u), "blend alpha>255 is clamped to opaque");
    TEST_CHECK_INT(cse_rgb565_blend(0x0000u, 0xFFFFFFu, 128u), 0x8410u, "50%% white over black -> 0x8410");
    TEST_CHECK_INT(cse_rgb565_blend(0xF800u, 0xFFFFFFu, 128u), 0xFC10u, "50%% white over red -> 0xFC10");
    TEST_CHECK_INT(cse_rgb565_blend(0x001Fu, 0xFF0000u, 128u), 0x800Fu, "50%% red over blue -> 0x800F");
    const uint16_t over = cse_rgb565_blend(0x0000u, 0xFFFFFFu, 128u);
    const uint32_t overRgb = cse_rgb_from_rgb565(over);
    TEST_CHECK(((overRgb >> 16) & 255) >= 120 && ((overRgb >> 16) & 255) <= 136, "50%% blend channel lands near 128");
}

static void test_utf8(void)
{
    test_section("UTF-8 encoding and decoding boundaries");
    char out[5];
    memset(out, 0xAA, sizeof(out));
    TEST_CHECK_INT(cse_utf8_encode(0u, out), 1, "encode U+0000 consumes one byte");
    TEST_CHECK(out[0] == '\0', "encode U+0000 writes NUL");

    struct EncCase { uint32_t cp; int n; unsigned char bytes[4]; } cases[] = {
        { 'A', 1, { 0x41, 0, 0, 0 } },
        { 0x7F, 1, { 0x7F, 0, 0, 0 } },
        { 0x80, 2, { 0xC2, 0x80, 0, 0 } },
        { 0xE9, 2, { 0xC3, 0xA9, 0, 0 } },
        { 0x7FF, 2, { 0xDF, 0xBF, 0, 0 } },
        { 0x800, 3, { 0xE0, 0xA0, 0x80, 0 } },
        { 0x4E2D, 3, { 0xE4, 0xB8, 0xAD, 0 } },
        { 0xD7FF, 3, { 0xED, 0x9F, 0xBF, 0 } },
        { 0xE000, 3, { 0xEE, 0x80, 0x80, 0 } },
        { 0xFFFD, 3, { 0xEF, 0xBF, 0xBD, 0 } },
        { 0xFFFF, 3, { 0xEF, 0xBF, 0xBF, 0 } },
        { 0x10000, 4, { 0xF0, 0x90, 0x80, 0x80 } },
        { 0x1F600, 4, { 0xF0, 0x9F, 0x98, 0x80 } },
        { 0x10FFFF, 4, { 0xF4, 0x8F, 0xBF, 0xBF } }
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        memset(out, 0xAA, sizeof(out));
        const int n = cse_utf8_encode(cases[i].cp, out);
        const bool matches = n == cases[i].n && memcmp(out, cases[i].bytes, (size_t)cases[i].n) == 0 &&
                             out[cases[i].n] == '\0';
        TEST_CHECK(matches, "encode U+%04X -> %d byte(s) expected sequence", (unsigned)cases[i].cp, cases[i].n);
        uint32_t decoded = 0;
        const int back = cse_utf8_next(out, &decoded);
        TEST_CHECK(back == cases[i].n && decoded == cases[i].cp, "decode round-trip U+%04X", (unsigned)cases[i].cp);
    }

    const uint32_t invalidEncode[] = { 0x110000u, 0xFFFFFFFFu, 0xD800u, 0xDBFFu, 0xDC00u, 0xDFFFu };
    for (size_t i = 0; i < sizeof(invalidEncode) / sizeof(invalidEncode[0]); i++) {
        memset(out, 0x55, sizeof(out));
        TEST_CHECK_INT(cse_utf8_encode(invalidEncode[i], out), 0, "encode rejects invalid codepoint U+%04X",
                       (unsigned)invalidEncode[i]);
    }

    /* ASCII fast path for every 7-bit value. */
    int asciiFailures = 0;
    for (uint32_t cp = 1; cp < 0x80; cp++) {
        const char s[2] = { (char)cp, '\0' };
        uint32_t decoded = 0;
        if (cse_utf8_next(s, &decoded) != 1 || decoded != cp) asciiFailures++;
    }
    TEST_CHECK_INT(asciiFailures, 0, "all 127 non-NUL ASCII bytes decode as themselves");

    const char *text = "A\xC3\xA9\xE4\xB8\xAD\xF0\x9F\x98\x80";
    const uint32_t expectCp[] = { 'A', 0xE9u, 0x4E2Du, 0x1F600u };
    const int expectLen[] = { 1, 2, 3, 4 };
    const char *cur = text;
    int total = 0;
    bool walkOk = true;
    for (int i = 0; i < 4; i++) {
        uint32_t cp = 0;
        const int n = cse_utf8_next(cur, &cp);
        if (n != expectLen[i] || cp != expectCp[i]) walkOk = false;
        if (n <= 0) break;
        total += n;
        cur += n;
    }
    TEST_CHECK(walkOk && total == 10, "mixed 1/2/3/4-byte UTF-8 walk yields A, U+00E9, U+4E2D, U+1F600");
    uint32_t endCp = 0xDEADBEEFu;
    TEST_CHECK_INT(cse_utf8_next(cur, &endCp), 0, "walk stops with 0 at the NUL terminator");
    TEST_CHECK(endCp == 0xDEADBEEFu, "terminator does not modify the codepoint output");
    TEST_CHECK_INT(cse_utf8_next("", &endCp), 0, "empty string returns 0");
    TEST_CHECK_INT(cse_utf8_next(NULL, &endCp), 0, "NULL string returns 0");
    TEST_CHECK(cse_utf8_next("Az", NULL) == 1, "NULL codepoint output is accepted");

    struct BadSeq { const char *label; const char *bytes; } badSeq[] = {
        { "lone continuation 0x80", "\x80" },
        { "lone continuation 0xBF", "\xBF" },
        { "overlong C0 AF", "\xC0\xAF" },
        { "overlong C1 BF", "\xC1\xBF" },
        { "truncated C2", "\xC2" },
        { "C2 followed by ASCII", "\xC2\x41" },
        { "overlong E0 80 AF", "\xE0\x80\xAF" },
        { "overlong E0 9F BF", "\xE0\x9F\xBF" },
        { "truncated E4 B8", "\xE4\xB8" },
        { "surrogate ED A0 80 (U+D800)", "\xED\xA0\x80" },
        { "surrogate ED BF BF (U+DFFF)", "\xED\xBF\xBF" },
        { "overlong F0 80 80 80", "\xF0\x80\x80\x80" },
        { "overlong F0 8F BF BF", "\xF0\x8F\xBF\xBF" },
        { "truncated F0 9F 98", "\xF0\x9F\x98" },
        { "F0 9F 98 followed by ASCII", "\xF0\x9F\x98\x41" },
        { "above U+10FFFF: F4 90 80 80", "\xF4\x90\x80\x80" },
        { "invalid lead F5", "\xF5\x80\x80\x80" },
        { "invalid lead F8", "\xF8\x88\x80\x80\x80" },
        { "invalid lead FE", "\xFE" },
        { "invalid lead FF", "\xFF" }
    };
    for (size_t i = 0; i < sizeof(badSeq) / sizeof(badSeq[0]); i++) {
        uint32_t cp = 0;
        const int n = cse_utf8_next(badSeq[i].bytes, &cp);
        TEST_CHECK(n == -1, "%s: rejected with -1", badSeq[i].label);
        if (n != -1) printf("         returned %d, cp=U+%04X\n", n, (unsigned)cp);
    }
}

static void test_clock(void)
{
    test_section("monotonic clock and sleep");
    const uint64_t t0 = cse_time_ns();
    uint64_t spin = 0;
    for (int i = 0; i < 100000; i++) spin += (uint64_t)i;
    const uint64_t t1 = cse_time_ns();
    TEST_CHECK(t1 >= t0, "cse_time_ns is non-decreasing (spin=%llu)", (unsigned long long)spin);
    cse_sleep_ms(30);
    const uint64_t t2 = cse_time_ns();
    const double elapsedMs = (double)(t2 - t1) / 1.0e6;
    TEST_CHECK(elapsedMs >= 20.0 && elapsedMs < 5000.0, "cse_sleep_ms(30) elapsed %.2f ms is within [20, 5000)", elapsedMs);
    const uint64_t t3 = cse_time_ns();
    cse_sleep_ms(0);
    cse_sleep_ms(-50);
    const uint64_t t4 = cse_time_ns();
    TEST_CHECK(t4 >= t3 && (double)(t4 - t3) / 1.0e6 < 500.0, "non-positive cse_sleep_ms returns promptly");
}

static bool near3(CseVec3 v, float x, float y, float z, float eps)
{
    return fabsf(v.x - x) <= eps && fabsf(v.y - y) <= eps && fabsf(v.z - z) <= eps;
}

static void test_math_and_camera(void)
{
    test_section("matrix helpers and camera projection");
    const CseMat4 id = cse_mat4_identity();
    TEST_CHECK(near3(cse_mat4_transform_point(id, cse_v3(1, 2, 3)), 1, 2, 3, 1e-6f), "identity matrix leaves points unchanged");
    TEST_CHECK(near3(cse_mat4_transform_direction(id, cse_v3(4, 5, 6)), 4, 5, 6, 1e-6f), "identity matrix leaves directions unchanged");
    TEST_CHECK(near3(cse_mat4_transform_point(cse_mat4_translate(10, -20, 30), cse_v3(1, 2, 3)), 11, -18, 33, 1e-5f),
               "translation matrix adds (10,-20,30)");
    TEST_CHECK(near3(cse_mat4_transform_point(cse_mat4_scale(2, 3, 4), cse_v3(1, 2, 3)), 2, 6, 12, 1e-5f),
               "scale matrix multiplies each axis");
    TEST_CHECK(near3(cse_mat4_transform_direction(cse_mat4_translate(5, 6, 7), cse_v3(1, 1, 1)), 1, 1, 1, 1e-6f),
               "translation does not affect directions");
    TEST_CHECK(near3(cse_mat4_transform_direction(cse_mat4_scale(2, 3, 4), cse_v3(1, 1, 1)), 2, 3, 4, 1e-6f),
               "scale affects directions");

    const float halfPi = 1.5707963267948966f;
    TEST_CHECK(near3(cse_mat4_transform_point(cse_mat4_rotate_z(halfPi), cse_v3(1, 0, 0)), 0, 1, 0, 1e-5f),
               "rotate_z(+90deg) maps +X to +Y");
    TEST_CHECK(near3(cse_mat4_transform_point(cse_mat4_rotate_x(halfPi), cse_v3(0, 1, 0)), 0, 0, 1, 1e-5f),
               "rotate_x(+90deg) maps +Y to +Z");
    TEST_CHECK(near3(cse_mat4_transform_point(cse_mat4_rotate_y(halfPi), cse_v3(0, 0, 1)), 1, 0, 0, 1e-5f),
               "rotate_y(+90deg) maps +Z to +X");
    const CseMat4 ts = cse_mat4_mul(cse_mat4_translate(1, 2, 3), cse_mat4_scale(2, 2, 2));
    TEST_CHECK(near3(cse_mat4_transform_point(ts, cse_v3(1, 1, 1)), 3, 4, 5, 1e-5f),
               "mul(translate, scale) applies scale first, then translation");
    const CseMat4 pivot = cse_mat4_about_pivot(1, 0, 0, cse_mat4_rotate_z(halfPi));
    TEST_CHECK(near3(cse_mat4_transform_point(pivot, cse_v3(2, 0, 0)), 1, 1, 0, 1e-5f),
               "about_pivot rotates around the supplied pivot");
    TEST_CHECK(near3(cse_mat4_transform_point(pivot, cse_v3(1, 0, 0)), 1, 0, 0, 1e-5f),
               "about_pivot leaves the pivot fixed");

    TEST_CHECK(fabsf(cse_v3_len(cse_v3_cross(cse_v3(1, 0, 0), cse_v3(0, 1, 0))) - 1.0f) < 1e-6f, "cross product length is 1");
    TEST_CHECK(near3(cse_v3_cross(cse_v3(1, 0, 0), cse_v3(0, 1, 0)), 0, 0, 1, 1e-6f), "X cross Y = Z");
    TEST_CHECK(near3(cse_v3_normalize(cse_v3(0, 0, 0)), 0, 1, 0, 1e-6f), "normalize(zero) falls back to +Y");
    TEST_CHECK(near3(cse_v3_normalize(cse_v3(3, 4, 0)), 0.6f, 0.8f, 0, 1e-6f), "normalize(3,4,0) = (0.6,0.8,0)");

    CseCameraDef def;
    memset(&def, 0, sizeof(def));
    def.yawDeg = 45.0f;
    def.pitchDeg = 38.0f;
    def.scale = 50.0f;
    def.originX = 480.0f;
    def.originY = 274.0f;
    def.arenaRadius = 6.4f;
    def.depthScale = 0.015625f;
    CseCamera cam;
    cse_camera_init(&cam, &def, 960, 540);
    TEST_CHECK(cam.width == 960 && cam.height == 540, "camera keeps logical size");
    TEST_CHECK(fabsf(cam.sinYaw - 0.70710678f) < 1e-4f && fabsf(cam.cosYaw - 0.70710678f) < 1e-4f, "camera caches sin/cos yaw");
    TEST_CHECK(fabsf(cse_v3_len(cam.viewToCamera) - 1.0f) < 1e-4f, "viewToCamera is a unit vector");
    TEST_CHECK(cam.viewToCamera.y > 0.5f, "viewToCamera points up toward the elevated camera");

    float sx = 0, sy = 0, depth = 0;
    cse_camera_project(&cam, 0, 0, 0, &sx, &sy, &depth);
    TEST_CHECK(fabsf(sx - 480.0f) < 1e-3f && fabsf(sy - 274.0f) < 1e-3f && fabsf(depth - 0.5f) < 1e-6f,
               "world origin projects to the camera origin at depth 0.5");
    float wx = 99, wz = 99;
    TEST_CHECK(cse_camera_unproject_ground(&cam, 480.0f, 274.0f, &wx, &wz) && fabsf(wx) < 1e-4f && fabsf(wz) < 1e-4f,
               "unproject(origin) returns world (0,0)");
    const float pts[4][2] = { { 1.5f, 2.5f }, { -3.0f, -4.0f }, { 4.2f, -1.1f }, { -0.7f, 5.3f } };
    bool roundtripOk = true;
    for (int i = 0; i < 4; i++) {
        cse_camera_project(&cam, pts[i][0], 0.0f, pts[i][1], &sx, &sy, &depth);
        float ux = 0, uz = 0;
        if (!cse_camera_unproject_ground(&cam, sx, sy, &ux, &uz)) roundtripOk = false;
        if (fabsf(ux - pts[i][0]) > 1e-3f || fabsf(uz - pts[i][1]) > 1e-3f) roundtripOk = false;
    }
    TEST_CHECK(roundtripOk, "project -> unproject round-trips four ground points");
    cse_camera_project(&cam, 0, 1, 0, &sx, &sy, &depth);
    TEST_CHECK(sy < 274.0f && depth < 0.5f, "a point one unit up projects higher on screen and nearer");
    cse_camera_project(&cam, 0, 0, 0, NULL, NULL, NULL);
    TEST_CHECK(1, "project accepts NULL output pointers");
    const float expectedPpu = 50.0f * sqrtf(0.5f * (1.0f + sinf(38.0f * CSE_DEG2RAD) * sinf(38.0f * CSE_DEG2RAD)));
    TEST_CHECK_NEAR(cse_camera_ground_pixels_per_unit(&cam), expectedPpu, 1e-4, "ground pixels-per-unit matches the documented formula");
    CseCamera flatCam;
    def.scale = 0.0f;
    cse_camera_init(&flatCam, &def, 960, 540);
    TEST_CHECK(!cse_camera_unproject_ground(&flatCam, 1, 1, &wx, &wz), "unproject fails when scale is zero");
}

int main(void)
{
    if (test_env_init() != 0) return 2;
    test_begin("cse_test_common");
    test_result_and_error_helpers();
    test_colors();
    test_utf8();
    test_clock();
    test_math_and_camera();
    return test_summary();
}
