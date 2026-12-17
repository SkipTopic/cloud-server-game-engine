#ifndef CSE_RASTER_H
#define CSE_RASTER_H

#include "cse_common.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct CseScreenTri {
    float x0, y0, z0;
    float x1, y1, z1;
    float x2, y2, z2;
    uint16_t color;       // RGB565
    uint16_t reserved;
} CseScreenTri;

typedef struct CseRasterStats {
    uint64_t trianglesSubmitted;
    uint64_t trianglesRasterized;
    uint64_t pixelsTested;
    uint64_t pixelsInside;
    uint64_t pixelsShaded;
} CseRasterStats;

typedef struct CseRaster {
    int width;
    int height;
    uint16_t *color;      // RGB565
    uint16_t *depth;      // D16, zero is near, 0xFFFF is far
    CseRasterStats stats;
} CseRaster;

bool cse_raster_init(CseRaster *raster, int width, int height);
void cse_raster_shutdown(CseRaster *raster);
void cse_raster_begin_frame(CseRaster *raster, const uint16_t *background565);
void cse_raster_draw_tris(CseRaster *raster, const CseScreenTri *tris, int count);
void cse_raster_stats_reset(CseRasterStats *stats);

#ifdef __cplusplus
}
#endif

#endif
