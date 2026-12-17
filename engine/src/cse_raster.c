#include "cse_raster.h"

#include <math.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

bool cse_raster_init(CseRaster *raster, int width, int height)
{
    if (raster == NULL || width <= 0 || height <= 0) return false;
    memset(raster, 0, sizeof(*raster));
    const size_t count = (size_t)width * (size_t)height;
    raster->color = (uint16_t *)malloc(count * sizeof(uint16_t));
    raster->depth = (uint16_t *)malloc(count * sizeof(uint16_t));
    if (raster->color == NULL || raster->depth == NULL) {
        free(raster->color);
        free(raster->depth);
        memset(raster, 0, sizeof(*raster));
        return false;
    }
    raster->width = width;
    raster->height = height;
    memset(raster->color, 0, count * sizeof(uint16_t));
    memset(raster->depth, 0xFF, count * sizeof(uint16_t));
    return true;
}

void cse_raster_shutdown(CseRaster *raster)
{
    if (raster == NULL) return;
    free(raster->color);
    free(raster->depth);
    memset(raster, 0, sizeof(*raster));
}

void cse_raster_stats_reset(CseRasterStats *stats)
{
    if (stats != NULL) memset(stats, 0, sizeof(*stats));
}

void cse_raster_begin_frame(CseRaster *raster, const uint16_t *background565)
{
    if (raster == NULL || raster->color == NULL || raster->depth == NULL) return;
    const size_t count = (size_t)raster->width * (size_t)raster->height;
    if (background565 != NULL) memcpy(raster->color, background565, count * sizeof(uint16_t));
    memset(raster->depth, 0xFF, count * sizeof(uint16_t));
    cse_raster_stats_reset(&raster->stats);
}

typedef struct RasterVertex {
    float x, y, z;
} RasterVertex;

static inline void swap_vertex(RasterVertex *a, RasterVertex *b)
{
    const RasterVertex tmp = *a;
    *a = *b;
    *b = tmp;
}

// Fixed-point half-space rasterizer (4 fractional subpixel bits, flat RGB565 color, D16 depth).
// The overwhelming majority of triangles in the demo are small character facets, so per-triangle
// setup and row bookkeeping dominate. This formulation computes one edge/z setup per triangle
// and keeps the inner loop to integer adds, a sign test and a depth compare.
static inline void raster_triangle(CseRaster *raster, const CseScreenTri *tri)
{
    RasterVertex v0 = { tri->x0, tri->y0, tri->z0 };
    RasterVertex v1 = { tri->x1, tri->y1, tri->z1 };
    RasterVertex v2 = { tri->x2, tri->y2, tri->z2 };
    if (!isfinite(v0.x) || !isfinite(v0.y) || !isfinite(v0.z) ||
        !isfinite(v1.x) || !isfinite(v1.y) || !isfinite(v1.z) ||
        !isfinite(v2.x) || !isfinite(v2.y) || !isfinite(v2.z)) return;
    const float minX = fminf(v0.x, fminf(v1.x, v2.x));
    const float maxX = fmaxf(v0.x, fmaxf(v1.x, v2.x));
    if (maxX <= 0.0f || minX >= (float)raster->width) return;
    const float minY = fminf(v0.y, fminf(v1.y, v2.y));
    const float maxY = fmaxf(v0.y, fmaxf(v1.y, v2.y));
    if (maxY <= 0.0f || minY >= (float)raster->height) return;

    // Quantize positions to 1/16 pixel. Shared vertices quantize identically, so adjacent
    // triangles meet without cracks.
    int32_t X0 = (int32_t)lrintf(v0.x * 16.0f), Y0 = (int32_t)lrintf(v0.y * 16.0f);
    int32_t X1 = (int32_t)lrintf(v1.x * 16.0f), Y1 = (int32_t)lrintf(v1.y * 16.0f);
    int32_t X2 = (int32_t)lrintf(v2.x * 16.0f), Y2 = (int32_t)lrintf(v2.y * 16.0f);
    int64_t area64 = (int64_t)(X1 - X0) * (int64_t)(Y2 - Y0) - (int64_t)(X2 - X0) * (int64_t)(Y1 - Y0);
    if (area64 == 0) return;
    if (area64 < 0) {
        swap_vertex(&v1, &v2);
        int32_t tmp = X1; X1 = X2; X2 = tmp;
        tmp = Y1; Y1 = Y2; Y2 = tmp;
        area64 = -area64;
    }
    // Reject absurdly large triangles that could overflow 32-bit edge accumulators.
    if (area64 > 0x7FFF0000ll) return;
    const double invArea = 1.0 / (double)area64;
    // Edge functions E_i(x,y) = A_i*x + B_i*y + C_i in subpixel coordinates; non-negative inside.
    const int32_t A0 = -(Y2 - Y1), B0 = (X2 - X1);
    const int32_t A1 = -(Y0 - Y2), B1 = (X0 - X2);
    const int32_t A2 = -(Y1 - Y0), B2 = (X1 - X0);
    const int64_t C0 = (int64_t)(Y2 - Y1) * X1 - (int64_t)(X2 - X1) * Y1;
    const int64_t C1 = (int64_t)(Y0 - Y2) * X2 - (int64_t)(X0 - X2) * Y2;
    const int64_t C2 = (int64_t)(Y1 - Y0) * X0 - (int64_t)(X1 - X0) * Y0;

    int px0 = (int)floorf(minX), px1 = (int)ceilf(maxX);
    int py0 = (int)floorf(minY), py1 = (int)ceilf(maxY);
    if (px0 < 0) px0 = 0;
    if (py0 < 0) py0 = 0;
    if (px1 > raster->width) px1 = raster->width;
    if (py1 > raster->height) py1 = raster->height;
    if (px0 >= px1 || py0 >= py1) return;

    const int32_t sx = px0 * 16 + 8, sy = py0 * 16 + 8;
    int32_t eRow0 = (int32_t)((int64_t)A0 * sx + (int64_t)B0 * sy + C0);
    int32_t eRow1 = (int32_t)((int64_t)A1 * sx + (int64_t)B1 * sy + C1);
    int32_t eRow2 = (int32_t)((int64_t)A2 * sx + (int64_t)B2 * sy + C2);
    const int32_t dx0 = A0 * 16, dx1 = A1 * 16, dx2 = A2 * 16;
    const int32_t dy0 = B0 * 16, dy1 = B1 * 16, dy2 = B2 * 16;

    // Depth: z(x,y) = z0 + dzdx*(x - X0/16) + dzdy*(y - Y0/16), converted once to Q32 fixed point.
    const double dzdx = ((double)(v1.z - v0.z) * (double)(Y2 - Y0) - (double)(v2.z - v0.z) * (double)(Y1 - Y0)) * 16.0 * invArea;
    const double dzdy = ((double)(v2.z - v0.z) * (double)(X1 - X0) - (double)(v1.z - v0.z) * (double)(X2 - X0)) * 16.0 * invArea;
    const double zAtStart = (double)v0.z + dzdx * ((double)px0 + 0.5 - (double)X0 / 16.0) + dzdy * ((double)py0 + 0.5 - (double)Y0 / 16.0);
    const double zClamped = CSE_CLAMP(zAtStart, 0.0, 0.99998);
    uint32_t zRow = (uint32_t)(uint64_t)llround(zClamped * 4294967296.0);
    const int32_t dzq = (int32_t)llround(CSE_CLAMP(dzdx, -0.3, 0.3) * 4294967296.0);
    const uint32_t dzdyq = (uint32_t)(int64_t)llround(CSE_CLAMP(dzdy, -0.3, 0.3) * 4294967296.0);
    const int width = raster->width;
    uint16_t *color = raster->color;
    uint16_t *depth = raster->depth;
    const uint16_t triColor = tri->color;
    uint64_t insideCount = 0, shadedCount = 0, testedCount = 0;
    const int pixelsPerRow = px1 - px0;
    for (int py = py0; py < py1; py++) {
        int32_t e0 = eRow0, e1 = eRow1, e2 = eRow2;
        uint32_t zq = zRow;
        size_t index = (size_t)py * (size_t)width + (size_t)px0;
        for (int x = 0; x < pixelsPerRow; x++, index++, e0 += dx0, e1 += dx1, e2 += dx2, zq += (uint32_t)dzq) {
            testedCount++;
            // All three edge functions non-negative => pixel centre lies inside the triangle.
            if ((e0 | e1 | e2) >= 0) {
                insideCount++;
                const uint16_t zi = (uint16_t)(zq >> 16);
                if (zi < depth[index]) {
                    depth[index] = zi;
                    color[index] = triColor;
                    shadedCount++;
                }
            }
        }
        eRow0 += dy0; eRow1 += dy1; eRow2 += dy2;
        zRow += dzdyq;
    }
    raster->stats.trianglesRasterized++;
    raster->stats.pixelsInside += insideCount;
    raster->stats.pixelsTested += testedCount;
    raster->stats.pixelsShaded += shadedCount;
}

void cse_raster_draw_tris(CseRaster *raster, const CseScreenTri *tris, int count)
{
    if (raster == NULL || tris == NULL || count <= 0 || raster->color == NULL || raster->depth == NULL) return;
    raster->stats.trianglesSubmitted += (uint64_t)count;
    for (int i = 0; i < count; i++) raster_triangle(raster, &tris[i]);
}
