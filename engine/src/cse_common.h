#ifndef CSE_COMMON_H
#define CSE_COMMON_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CSE_ENGINE_NAME            "CSE"
#define CSE_ENGINE_DISPLAY_NAME    "Cloud-Software Engine"
#define CSE_ENGINE_VERSION         "0.1.0"
#define CSE_ARRAY_LEN(a)           ((int)(sizeof(a) / sizeof((a)[0])))
#define CSE_MIN(a, b)              (((a) < (b)) ? (a) : (b))
#define CSE_MAX(a, b)              (((a) > (b)) ? (a) : (b))
#define CSE_CLAMP(v, lo, hi)       (((v) < (lo)) ? (lo) : (((v) > (hi)) ? (hi) : (v)))

typedef enum CseResult {
    CSE_OK = 0,
    CSE_ERR_INVALID_ARG = -1,
    CSE_ERR_IO = -2,
    CSE_ERR_PARSE = -3,
    CSE_ERR_OOM = -4,
    CSE_ERR_FORMAT = -5,
    CSE_ERR_CHECKSUM = -6,
    CSE_ERR_VERSION = -7,
    CSE_ERR_RANGE = -8,
    CSE_ERR_UNSUPPORTED = -9,
    CSE_ERR_AUDIO = -10,
    CSE_ERR_RENDER = -11
} CseResult;

typedef struct CseColor {
    uint8_t r;
    uint8_t g;
    uint8_t b;
    uint8_t a;
} CseColor;

const char *cse_result_string(CseResult result);
void cse_set_error(char *err, size_t errCap, const char *fmt, ...);

// Monotonic high-resolution clock in nanoseconds (Windows QPC / POSIX CLOCK_MONOTONIC).
uint64_t cse_time_ns(void);
void cse_sleep_ms(int ms);

// Logging: stderr plus an optional log file. Logging never allocates on the hot path.
void cse_log_set_file(const char *path);
void cse_log_close(void);
void cse_log_write(const char *level, const char *fmt, ...);
#define CSE_LOG_INFO(...)  cse_log_write("INFO", __VA_ARGS__)
#define CSE_LOG_WARN(...)  cse_log_write("WARN", __VA_ARGS__)
#define CSE_LOG_ERROR(...) cse_log_write("ERROR", __VA_ARGS__)

// Colors are expressed as straight 8-bit channels. Packed RGB is 0x00RRGGBB.
uint32_t cse_rgb(uint8_t r, uint8_t g, uint8_t b);
bool cse_parse_hex_color(const char *text, uint32_t *rgbOut);
uint16_t cse_rgb565_from_rgb(uint32_t rgb);
uint32_t cse_rgb_from_rgb565(uint16_t c);
uint16_t cse_rgb565_blend(uint16_t dst, uint32_t rgb, uint32_t alpha);

// UTF-8 helpers. Returns the number of bytes consumed, 0 on terminator, -1 on malformed input.
int cse_utf8_next(const char *s, uint32_t *codepoint);
int cse_utf8_encode(uint32_t cp, char out[5]);

#ifdef __cplusplus
}
#endif

#endif
