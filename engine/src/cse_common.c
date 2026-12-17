#include "cse_common.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <time.h>
#endif

static FILE *g_logFile = NULL;

const char *cse_result_string(CseResult result)
{
    switch (result) {
        case CSE_OK: return "ok";
        case CSE_ERR_INVALID_ARG: return "invalid argument";
        case CSE_ERR_IO: return "I/O error";
        case CSE_ERR_PARSE: return "parse error";
        case CSE_ERR_OOM: return "out of memory";
        case CSE_ERR_FORMAT: return "invalid format";
        case CSE_ERR_CHECKSUM: return "checksum mismatch";
        case CSE_ERR_VERSION: return "unsupported version";
        case CSE_ERR_RANGE: return "value out of range";
        case CSE_ERR_UNSUPPORTED: return "unsupported operation";
        case CSE_ERR_AUDIO: return "audio error";
        case CSE_ERR_RENDER: return "render error";
        default: return "unknown error";
    }
}

void cse_set_error(char *err, size_t errCap, const char *fmt, ...)
{
    if (err == NULL || errCap == 0) return;
    va_list args;
    va_start(args, fmt);
    vsnprintf(err, errCap, fmt, args);
    va_end(args);
    err[errCap - 1] = '\0';
}

uint64_t cse_time_ns(void)
{
#if defined(_WIN32)
    static LARGE_INTEGER frequency = { 0 };
    LARGE_INTEGER counter;
    if (frequency.QuadPart == 0) QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&counter);
    // Split the multiply to avoid 32-bit overflow while retaining sub-microsecond precision.
    uint64_t sec = (uint64_t)(counter.QuadPart / frequency.QuadPart);
    uint64_t rem = (uint64_t)(counter.QuadPart % frequency.QuadPart);
    return sec * 1000000000ull + (rem * 1000000000ull) / (uint64_t)frequency.QuadPart;
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
#endif
}

void cse_sleep_ms(int ms)
{
    if (ms <= 0) return;
#if defined(_WIN32)
    Sleep((DWORD)ms);
#else
    struct timespec req = { ms / 1000, (long)(ms % 1000) * 1000000L };
    nanosleep(&req, NULL);
#endif
}

void cse_log_set_file(const char *path)
{
    if (g_logFile != NULL) {
        fclose(g_logFile);
        g_logFile = NULL;
    }
    if (path != NULL && path[0] != '\0') g_logFile = fopen(path, "w");
}

void cse_log_close(void)
{
    if (g_logFile != NULL) {
        fclose(g_logFile);
        g_logFile = NULL;
    }
}

void cse_log_write(const char *level, const char *fmt, ...)
{
    char message[1024];
    va_list args;
    va_start(args, fmt);
    vsnprintf(message, sizeof(message), fmt, args);
    va_end(args);
    const double t = (double)cse_time_ns() / 1.0e9;
    fprintf(stderr, "[%9.3f] [%s] %s\n", t, level, message);
    fflush(stderr);
    if (g_logFile != NULL) {
        fprintf(g_logFile, "[%9.3f] [%s] %s\n", t, level, message);
        fflush(g_logFile);
    }
}

uint32_t cse_rgb(uint8_t r, uint8_t g, uint8_t b)
{
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
}

static int hex_value(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool cse_parse_hex_color(const char *text, uint32_t *rgbOut)
{
    if (text == NULL || rgbOut == NULL) return false;
    if (text[0] == '#') text++;
    int digits[6];
    for (int i = 0; i < 6; i++) {
        digits[i] = hex_value(text[i]);
        if (digits[i] < 0) return false;
    }
    if (text[6] != '\0') return false;
    *rgbOut = ((uint32_t)(digits[0] * 16 + digits[1]) << 16) |
              ((uint32_t)(digits[2] * 16 + digits[3]) << 8) |
              (uint32_t)(digits[4] * 16 + digits[5]);
    return true;
}

uint16_t cse_rgb565_from_rgb(uint32_t rgb)
{
    const uint32_t r = (rgb >> 16) & 0xFFu;
    const uint32_t g = (rgb >> 8) & 0xFFu;
    const uint32_t b = rgb & 0xFFu;
    return (uint16_t)(((r & 0xF8u) << 8) | ((g & 0xFCu) << 3) | (b >> 3));
}

uint32_t cse_rgb_from_rgb565(uint16_t c)
{
    const uint32_t r = ((c >> 11) & 0x1Fu) * 255u / 31u;
    const uint32_t g = ((c >> 5) & 0x3Fu) * 255u / 63u;
    const uint32_t b = (c & 0x1Fu) * 255u / 31u;
    return (r << 16) | (g << 8) | b;
}

uint16_t cse_rgb565_blend(uint16_t dst, uint32_t rgb, uint32_t alpha)
{
    if (alpha == 0) return dst;
    if (alpha >= 255) return cse_rgb565_from_rgb(rgb);
    const uint32_t inv = 255u - alpha;
    const uint32_t dr = ((dst >> 11) & 0x1Fu) * 255u / 31u;
    const uint32_t dg = ((dst >> 5) & 0x3Fu) * 255u / 63u;
    const uint32_t db = (dst & 0x1Fu) * 255u / 31u;
    const uint32_t sr = (rgb >> 16) & 0xFFu;
    const uint32_t sg = (rgb >> 8) & 0xFFu;
    const uint32_t sb = rgb & 0xFFu;
    const uint32_t r = (sr * alpha + dr * inv + 127u) / 255u;
    const uint32_t g = (sg * alpha + dg * inv + 127u) / 255u;
    const uint32_t b = (sb * alpha + db * inv + 127u) / 255u;
    return (uint16_t)(((r & 0xF8u) << 8) | ((g & 0xFCu) << 3) | (b >> 3));
}

int cse_utf8_next(const char *s, uint32_t *codepoint)
{
    if (s == NULL || s[0] == '\0') return 0;
    const unsigned char *p = (const unsigned char *)s;
    uint32_t cp;
    int extra;
    if (p[0] < 0x80) {
        if (codepoint != NULL) *codepoint = p[0];
        return 1;
    } else if ((p[0] & 0xE0) == 0xC0) {
        cp = p[0] & 0x1Fu;
        extra = 1;
        if (cp < 2) return -1;
    } else if ((p[0] & 0xF0) == 0xE0) {
        cp = p[0] & 0x0Fu;
        extra = 2;
    } else if ((p[0] & 0xF8) == 0xF0) {
        cp = p[0] & 0x07u;
        extra = 3;
    } else {
        return -1;
    }
    for (int i = 1; i <= extra; i++) {
        if ((p[i] & 0xC0) != 0x80) return -1;
        cp = (cp << 6) | (uint32_t)(p[i] & 0x3F);
    }
    if ((extra == 2 && cp < 0x800) || (extra == 3 && cp < 0x10000) ||
        cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return -1;
    if (codepoint != NULL) *codepoint = cp;
    return extra + 1;
}

int cse_utf8_encode(uint32_t cp, char out[5])
{
    if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return 0;
    if (cp < 0x80) {
        out[0] = (char)cp;
        out[1] = '\0';
        return 1;
    } else if (cp < 0x800) {
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        out[2] = '\0';
        return 2;
    } else if (cp < 0x10000) {
        out[0] = (char)(0xE0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        out[3] = '\0';
        return 3;
    }
    out[0] = (char)(0xF0 | (cp >> 18));
    out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
    out[3] = (char)(0x80 | (cp & 0x3F));
    out[4] = '\0';
    return 4;
}
