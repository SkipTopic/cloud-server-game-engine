#ifndef CSE_IMAGE_H
#define CSE_IMAGE_H

#include "cse_common.h"

#ifdef __cplusplus
extern "C" {
#endif

bool cse_write_png_rgba(const char *path, int width, int height, const uint8_t *rgba, char *err, size_t errCap);
bool cse_write_png_rgb565(const char *path, int width, int height, const uint16_t *rgb565, char *err, size_t errCap);

#ifdef __cplusplus
}
#endif

#endif
