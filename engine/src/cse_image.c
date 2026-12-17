#include "cse_image.h"

#include <stdio.h>
#include <stdlib.h>

#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

bool cse_write_png_rgba(const char *path, int width, int height, const uint8_t *rgba, char *err, size_t errCap)
{
    if (path == NULL || rgba == NULL || width <= 0 || height <= 0) {
        cse_set_error(err, errCap, "PNG: invalid argument");
        return false;
    }
    if (stbi_write_png(path, width, height, 4, rgba, width * 4) == 0) {
        cse_set_error(err, errCap, "PNG: cannot write '%s'", path);
        return false;
    }
    return true;
}

bool cse_write_png_rgb565(const char *path, int width, int height, const uint16_t *rgb565, char *err, size_t errCap)
{
    if (path == NULL || rgb565 == NULL || width <= 0 || height <= 0) {
        cse_set_error(err, errCap, "PNG: invalid argument");
        return false;
    }
    const size_t count = (size_t)width * (size_t)height;
    uint8_t *rgba = (uint8_t *)malloc(count * 4u);
    if (rgba == NULL) {
        cse_set_error(err, errCap, "PNG: out of memory");
        return false;
    }
    for (size_t i = 0; i < count; i++) {
        const uint16_t c = rgb565[i];
        const uint32_t r5 = (c >> 11) & 0x1Fu;
        const uint32_t g6 = (c >> 5) & 0x3Fu;
        const uint32_t b5 = c & 0x1Fu;
        rgba[i * 4 + 0] = (uint8_t)((r5 << 3) | (r5 >> 2));
        rgba[i * 4 + 1] = (uint8_t)((g6 << 2) | (g6 >> 4));
        rgba[i * 4 + 2] = (uint8_t)((b5 << 3) | (b5 >> 2));
        rgba[i * 4 + 3] = 255u;
    }
    const bool ok = cse_write_png_rgba(path, width, height, rgba, err, errCap);
    free(rgba);
    return ok;
}
