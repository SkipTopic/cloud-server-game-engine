#include "cse_backdrop.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static inline float clamp01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }
static inline float smoothstep(float e0, float e1, float x)
{
    const float t = clamp01((x - e0) / (e1 - e0));
    return t * t * (3.0f - 2.0f * t);
}

static inline float mixf(float a, float b, float t) { return a + (b - a) * t; }

static uint32_t mix_rgb(uint32_t a, uint32_t b, float t)
{
    t = clamp01(t);
    const float inv = 1.0f - t;
    const uint32_t r = (uint32_t)(((a >> 16) & 0xFF) * inv + ((b >> 16) & 0xFF) * t + 0.5f);
    const uint32_t g = (uint32_t)(((a >> 8) & 0xFF) * inv + ((b >> 8) & 0xFF) * t + 0.5f);
    const uint32_t bl = (uint32_t)((a & 0xFF) * inv + (b & 0xFF) * t + 0.5f);
    return (r << 16) | (g << 8) | bl;
}

static uint32_t scale_rgb(uint32_t c, float factor)
{
    const int r = CSE_MIN(255, (int)((float)((c >> 16) & 255) * factor + 0.5f));
    const int g = CSE_MIN(255, (int)((float)((c >> 8) & 255) * factor + 0.5f));
    const int b = CSE_MIN(255, (int)((float)(c & 255) * factor + 0.5f));
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

static uint32_t add_rgb(uint32_t a, uint32_t b, float scale)
{
    const int r = CSE_MIN(255, (int)(((a >> 16) & 255) + ((b >> 16) & 255) * scale));
    const int g = CSE_MIN(255, (int)(((a >> 8) & 255) + ((b >> 8) & 255) * scale));
    const int bl = CSE_MIN(255, (int)((a & 255) + (b & 255) * scale));
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)bl;
}

static inline uint32_t hash_u32(uint32_t x)
{
    x ^= x >> 16;
    x *= 0x7FEB352Du;
    x ^= x >> 15;
    x *= 0x846CA68Bu;
    x ^= x >> 16;
    return x;
}

static inline float hash_f(int a, int b, int seed)
{
    const uint32_t h = hash_u32((uint32_t)a * 0x9E3779B1u ^ (uint32_t)b * 0x85EBCA77u ^ (uint32_t)seed * 0xC2B2AE3Du);
    return (float)(h & 0xFFFFFFu) / 16777216.0f;
}

static float distance_to_segment(float px, float pz, float ax, float az, float bx, float bz)
{
    const float vx = bx - ax, vz = bz - az;
    const float wx = px - ax, wz = pz - az;
    const float len2 = vx * vx + vz * vz;
    float t = (len2 > 1e-8f) ? (wx * vx + wz * vz) / len2 : 0.0f;
    t = CSE_CLAMP(t, 0.0f, 1.0f);
    const float dx = wx - vx * t, dz = wz - vz * t;
    return sqrtf(dx * dx + dz * dz);
}

static void draw_distant_island(uint32_t *rgb, int width, int height, float cx, float cy, float w, float h,
                                float haze, uint32_t rock, uint32_t top, uint32_t rim)
{
    const int x0 = CSE_MAX(0, (int)floorf(cx - w * 0.7f) - 6);
    const int x1 = CSE_MIN(width, (int)ceilf(cx + w * 0.7f) + 6);
    const int y0 = CSE_MAX(0, (int)floorf(cy - h * 0.35f) - 6);
    const int y1 = CSE_MIN(height, (int)ceilf(cy + h * 1.25f) + 6);
    const float rx = w * 0.5f, ry = fmaxf(h * 0.20f, 3.0f);
    for (int py = y0; py < y1; py++) {
        for (int px = x0; px < x1; px++) {
            const float dx = ((float)px + 0.5f - cx) / rx;
            const float dy = ((float)py + 0.5f - cy) / ry;
            const float ellipse = dx * dx + dy * dy;
            uint32_t color = 0;
            float alpha = 0.0f;
            if (ellipse <= 1.0f + 1.0f / rx) {
                const float aa = clamp01((1.0f - ellipse) * rx * 0.55f + 0.5f);
                const float edge = smoothstep(0.78f, 1.0f, ellipse);
                const float lit = clamp01(0.25f + (dx * 0.35f + dy * 0.5f) * -0.6f + 0.35f);
                color = mix_rgb(top, rim, lit * 0.35f + edge * 0.25f);
                alpha = aa;
            } else if (py >= cy && py <= cy + h) {
                const float t = (float)(py - cy) / h;
                const float taper = powf(1.0f - t, 0.72f);
                const float half = rx * taper * (0.92f + 0.08f * sinf((float)py * 0.23f + cx));
                const float dist = fabsf((float)px + 0.5f - cx - w * 0.04f * t);
                if (t >= 0.0f && t <= 1.0f && dist < half + 1.0f) {
                    const float aa = clamp01(half - dist + 0.5f);
                    const float facets = 0.70f + 0.25f * sinf((float)px * 0.31f + cx) * cosf((float)py * 0.17f);
                    const float strata = 0.85f + 0.15f * sinf(t * 28.0f + cx * 0.2f);
                    const float sideShadow = clamp01(0.45f + 0.5f * (-(float)(px - cx) / fmaxf(rx, 1.0f)));
                    uint32_t base = mix_rgb(rock, top, sideShadow * 0.35f * (1.0f - t));
                    color = scale_rgb(base, facets * strata * (0.62f + 0.38f * (1.0f - t)));
                    // Edge highlight near the silhouette.
                    const float edge = smoothstep(half - 1.8f, half, dist);
                    color = mix_rgb(color, rim, edge * 0.28f * (1.0f - t * 0.5f));
                    alpha = aa;
                }
            }
            if (alpha > 0.0f) {
                const size_t index = (size_t)py * (size_t)width + (size_t)px;
                rgb[index] = mix_rgb(rgb[index], color, alpha * (1.0f - haze * 0.45f));
            }
        }
    }
}

static void draw_rift_glow(uint32_t *rgb, int width, int height, float cx, float cy, float scale, uint32_t color)
{
    // A broad luminous aurora arc behind the arena in the upper sky.
    const float c1x = cx - 150.0f * scale, c1y = cy - 210.0f * scale;
    const float c2x = cx + 150.0f * scale;
    for (int py = 0; py < (int)(cy - 20.0f * scale) && py < height; py++) {
        for (int px = 0; px < width; px++) {
            const float fx = (float)px, fy = (float)py;
            float best = 0.0f;
            // Three overlapping tapered ribbons.
            for (int k = 0; k < 3; k++) {
                const float amp = (34.0f + 11.0f * k) * scale;
                const float centerY = c1y + 58.0f * scale + (float)k * 13.0f * scale + amp * sinf((fx - c1x) / (180.0f * scale) + 0.4f * k);
                const float env = smoothstep(c1x - 140.0f * scale, c1x + 60.0f * scale, fx) * (1.0f - smoothstep(c2x - 70.0f * scale, c2x + 150.0f * scale, fx));
                const float d = fabsf(fy - centerY) / ((9.0f + 6.0f * k) * scale);
                const float g = expf(-d * d * 1.8f) * env;
                best = fmaxf(best, g);
            }
            if (best > 0.003f) {
                const float edgeFade = 1.0f - smoothstep(cy - 160.0f * scale, cy - 25.0f * scale, fy);
                const size_t idx = (size_t)py * (size_t)width + (size_t)px;
                rgb[idx] = add_rgb(rgb[idx], color, best * 0.42f * edgeFade);
            }
        }
    }
}

bool cse_backdrop_build(CseBackdrop *backdrop, const CseSceneConfig *scene, const CseCamera *camera)
{
    if (backdrop == NULL || scene == NULL || camera == NULL) return false;
    memset(backdrop, 0, sizeof(*backdrop));
    const int w = camera->width, h = camera->height;
    const size_t count = (size_t)w * (size_t)h;
    uint32_t *rgb = (uint32_t *)malloc(count * sizeof(uint32_t));
    backdrop->pixels = (uint16_t *)malloc(count * sizeof(uint16_t));
    if (rgb == NULL || backdrop->pixels == NULL) {
        free(rgb);
        free(backdrop->pixels);
        memset(backdrop, 0, sizeof(*backdrop));
        return false;
    }
    backdrop->width = w;
    backdrop->height = h;
    const CsePalette *pal = &scene->palette;
    const float cx = camera->def.originX;
    const float cy = camera->def.originY;
    const float scale = camera->def.scale;
    const float arenaR = camera->def.arenaRadius;

    // 1) Deep sky-to-abyss gradient with a soft violet halo around the floating arena.
    for (int py = 0; py < h; py++) {
        const float v = (float)py / (float)(h > 1 ? h - 1 : 1);
        const float grad = powf(v, 1.35f);
        for (int px = 0; px < w; px++) {
            const float dx = ((float)px - cx) / (float)w;
            const float dy = ((float)py - cy) / (float)h;
            const float radial = expf(-(dx * dx * 2.2f + dy * dy * 2.8f));
            const float wave1 = 0.5f + 0.5f * sinf((float)px * 0.0068f + sinf((float)py * 0.0102f) * 2.0f);
            const float wave2 = 0.5f + 0.5f * sinf((float)py * 0.0135f - (float)px * 0.0047f + 1.3f);
            const float nebula = smoothstep(0.48f, 0.92f, wave1 * wave2 * 1.5f + radial * 0.28f);
            uint32_t c = mix_rgb(pal->skyTop, pal->skyBottom, clamp01(grad * 0.72f + radial * 0.30f));
            c = mix_rgb(c, pal->nebula, nebula * 0.30f + radial * 0.10f);
            rgb[(size_t)py * (size_t)w + (size_t)px] = c;
        }
    }

    // 2) Aurora ribbons and distant floating debris behind the platform.
    draw_rift_glow(rgb, w, h, cx, cy, scale / 50.0f, pal->runeGlow);
    const float iss = scale / 50.0f;
    draw_distant_island(rgb, w, h, cx - 300.0f * iss, cy - 170.0f * iss, 96.0f * iss, 58.0f * iss, 0.85f, pal->rockDark, pal->rockLight, pal->rune);
    draw_distant_island(rgb, w, h, cx + 305.0f * iss, cy - 120.0f * iss, 118.0f * iss, 72.0f * iss, 0.82f, pal->rockDark, pal->rockLight, pal->rim);
    draw_distant_island(rgb, w, h, cx + 360.0f * iss, cy + 60.0f * iss, 78.0f * iss, 52.0f * iss, 0.88f, pal->rockDark, pal->rockLight, pal->rune);
    draw_distant_island(rgb, w, h, cx - 365.0f * iss, cy + 80.0f * iss, 82.0f * iss, 46.0f * iss, 0.88f, pal->rockDark, pal->rockLight, pal->rim);
    draw_distant_island(rgb, w, h, cx + 40.0f * iss, cy - 235.0f * iss, 62.0f * iss, 36.0f * iss, 0.90f, pal->rockDark, pal->rockLight, pal->runeGlow);

    // 3) Stars, brighter in the upper sky.
    uint32_t starState = 0x5EED1234u;
    for (int i = 0; i < 260; i++) {
        starState = hash_u32(starState + 0x9E3779B9u);
        const int sx = (int)(starState % (uint32_t)w);
        starState = hash_u32(starState + 0x7F4A7C15u);
        const int sy = (int)(starState % (uint32_t)(h * 82 / 100));
        const float b = 0.15f + 0.55f * (float)((starState >> 8) & 255u) / 255.0f;
        const uint32_t tint = (i % 9 == 0) ? 0xFFE6B8u : ((i % 5 == 0) ? 0xB8E8FFu : 0xE8ECFFu);
        const size_t idx = (size_t)sy * (size_t)w + (size_t)sx;
        rgb[idx] = mix_rgb(rgb[idx], tint, b);
        if ((i % 11) == 0 && sx > 0 && sx + 1 < w && sy > 0 && sy + 1 < h) {
            rgb[idx - 1] = mix_rgb(rgb[idx - 1], tint, b * 0.35f);
            rgb[idx + 1] = mix_rgb(rgb[idx + 1], tint, b * 0.35f);
            rgb[idx - w] = mix_rgb(rgb[idx - w], tint, b * 0.35f);
            rgb[idx + w] = mix_rgb(rgb[idx + w], tint, b * 0.35f);
        }
    }

    // 4) Fractured platform boundary table: 128 angular bins.
    enum { BOUNDARY_BINS = 128 };
    float boundary[BOUNDARY_BINS];
    for (int i = 0; i < BOUNDARY_BINS; i++) {
        const float r = hash_f(i, 17, 3);
        float rr = arenaR * (0.968f + 0.040f * r);
        if ((i % 9 == 2) || (i % 13 == 5)) rr = arenaR * (0.865f + 0.035f * r);
        boundary[i] = rr;
    }
    // Smooth angular bites a little so edges read as broken slabs rather than noise.
    for (int pass = 0; pass < 1; pass++) {
        float smoothed[BOUNDARY_BINS];
        for (int i = 0; i < BOUNDARY_BINS; i++) {
            const float a = boundary[(i + BOUNDARY_BINS - 1) % BOUNDARY_BINS];
            const float b = boundary[i];
            const float c = boundary[(i + 1) % BOUNDARY_BINS];
            smoothed[i] = (a + b * 2.0f + c) * 0.25f;
        }
        memcpy(boundary, smoothed, sizeof(boundary));
    }
    const float twoPi = 2.0f * CSE_PI;
    const float boundaryScale = (float)BOUNDARY_BINS / twoPi;

    // Procedural cracks on the outer floor ring.
    typedef struct Crack { float ax, az, bx, bz, width; } Crack;
    Crack cracks[18];
    int crackCount = 0;
    for (int i = 0; i < 9; i++) {
        const float a = hash_f(i, 31, 9) * twoPi;
        const float r0 = arenaR - 0.35f - hash_f(i, 33, 9) * 0.55f;
        const float r1 = r0 - 0.45f - hash_f(i, 35, 9) * 0.45f;
        const float a1 = a + (hash_f(i, 37, 9) - 0.5f) * 0.24f;
        const float rMid = r0 - (r0 - r1) * 0.52f;
        cracks[crackCount].ax = cosf(a) * r0; cracks[crackCount].az = sinf(a) * r0;
        cracks[crackCount].bx = cosf(a1) * rMid; cracks[crackCount].bz = sinf(a1) * rMid;
        cracks[crackCount].width = 0.020f + 0.018f * hash_f(i, 39, 9);
        crackCount++;
        if (i < 5) {
            const float a2 = a1 + (hash_f(i, 41, 9) - 0.5f) * 0.3f;
            cracks[crackCount].ax = cosf(a1) * rMid; cracks[crackCount].az = sinf(a1) * rMid;
            cracks[crackCount].bx = cosf(a2) * r1; cracks[crackCount].bz = sinf(a2) * r1;
            cracks[crackCount].width = 0.016f + 0.012f * hash_f(i, 43, 9);
            crackCount++;
        }
    }

    const float cliffStep = 0.11f;
    const float cliffHeight = 1.05f;
    for (int py = 0; py < h; py++) {
        for (int px = 0; px < w; px++) {
            const size_t idx = (size_t)py * (size_t)w + (size_t)px;
            uint32_t current = rgb[idx];
            const float sx = (float)px + 0.5f, sy = (float)py + 0.5f;
            float x = 0.0f, z = 0.0f;
            cse_camera_unproject_ground(camera, sx, sy, &x, &z);
            float r = sqrtf(x * x + z * z);
            float angle = atan2f(z, x);
            if (angle < 0.0f) angle += twoPi;
            const float bf = angle * boundaryScale;
            const int bi = ((int)bf) % BOUNDARY_BINS;
            const float bt = bf - floorf(bf);
            const float rb = mixf(boundary[bi], boundary[(bi + 1) % BOUNDARY_BINS], bt);

            // Top surface of the floating observatory floor.
            if (r <= rb) {
                // Tile cell: 1.0 world unit, with an offset so the arena centre is a tile corner.
                const float tx = x + 0.5f, tz = z + 0.5f;
                const int ix = (int)floorf(tx), iz = (int)floorf(tz);
                const float fx = tx - floorf(tx), fz = tz - floorf(tz);
                const float edgeDist = fminf(fminf(fx, 1.0f - fx), fminf(fz, 1.0f - fz));
                const float tileRand = hash_f(ix, iz, 11);
                const float tileRand2 = hash_f(ix, iz, 23);
                const float radial = clamp01(r / rb);
                const float ringShade = 0.5f + 0.5f * cosf((radial - 0.36f) * CSE_PI * 2.0f);
                uint32_t base;
                if (tileRand < 0.34f) base = mix_rgb(pal->stoneDark, pal->stoneMid, 0.25f + tileRand2 * 0.55f);
                else if (tileRand < 0.78f) base = mix_rgb(pal->stoneMid, pal->stoneLight, 0.12f + tileRand2 * 0.48f);
                else base = mix_rgb(pal->stoneDark, pal->stoneMid, 0.15f + tileRand2 * 0.45f);
                base = scale_rgb(base, 0.92f + 0.16f * ringShade + 0.07f * (hash_f((int)(x * 11.0f), (int)(z * 11.0f), 5) - 0.5f));
                // Subtle inner bevel highlight and dark seams.
                const float seamCov = 1.0f - smoothstep(0.018f, 0.045f, edgeDist);
                base = mix_rgb(base, pal->seam, seamCov * 0.88f);
                if (edgeDist > 0.045f && edgeDist < 0.075f) {
                    const float bevel = (1.0f - (edgeDist - 0.045f) / 0.03f);
                    const float lightSide = clamp01(0.5f + 0.5f * (fz - 0.5f));
                    base = mix_rgb(base, pal->rim, bevel * 0.12f * (0.4f + lightSide));
                }
                // Tile corner studs for a crafted mosaic feel.
                if (edgeDist < 0.075f && edgeDist > 0.045f && fabsf(fx - 0.5f) < 0.06f && fabsf(fz - 0.5f) < 0.06f) {
                    base = mix_rgb(base, pal->rune, 0.22f);
                }

                // Cracks on outer ring.
                float crackD = 100.0f;
                float crackW = 0.03f;
                for (int i = 0; i < crackCount; i++) {
                    const float d = distance_to_segment(x, z, cracks[i].ax, cracks[i].az, cracks[i].bx, cracks[i].bz);
                    if (d < crackD) {
                        crackD = d;
                        crackW = cracks[i].width;
                    }
                }
                if (crackD < 0.085f) {
                    const float dark = 1.0f - smoothstep(crackW, crackW + 0.025f, crackD);
                    base = mix_rgb(base, pal->crack, dark * 0.86f);
                    const float rimCov = (1.0f - smoothstep(0.065f, 0.095f, crackD)) * smoothstep(0.04f, 0.065f, crackD);
                    base = add_rgb(base, pal->runeGlow, rimCov * 0.18f);
                }

                // Fractured energy circles (rune rings) at r = 2.72 and r = 4.78.
                const float ringR[2] = { 2.72f, 4.78f };
                for (int k = 0; k < 2; k++) {
                    const float dr = fabsf(r - ringR[k]);
                    const float thickness = (k == 0) ? 0.045f : 0.036f;
                    if (dr < 0.24f) {
                        const float glow = expf(-(dr * dr) / (k == 0 ? 0.016f : 0.010f));
                        base = add_rgb(base, pal->runeGlow, glow * (k == 0 ? 0.22f : 0.15f));
                    }
                    if (dr < thickness + 0.02f) {
                        // Dashed energy line with longer solid arcs on the inner circle.
                        const float dashFreq = (k == 0) ? 14.0f : 22.0f;
                        const float dash = 0.5f + 0.5f * sinf(angle * dashFreq + (k == 0 ? 0.4f : 1.1f));
                        const float dashMask = (k == 0) ? smoothstep(0.18f, 0.32f, dash) : smoothstep(0.46f, 0.58f, dash);
                        const float lineCov = (1.0f - smoothstep(thickness, thickness + 0.016f, dr)) * dashMask;
                        base = mix_rgb(base, pal->rune, lineCov * (k == 0 ? 0.88f : 0.58f));
                    }
                    // Radial ticks around the inner ring.
                    if (k == 0) {
                        const float tickPhase = fmodf((angle + 0.13f) * 24.0f / twoPi, 1.0f);
                        const float tick = 1.0f - smoothstep(0.0f, 0.14f, fminf(tickPhase, 1.0f - tickPhase));
                        const float tickBand = smoothstep(2.32f, 2.37f, r) * (1.0f - smoothstep(2.61f, 2.66f, r));
                        base = mix_rgb(base, pal->rune, tick * tickBand * 0.38f);
                    }
                }

                // Eight small diamonds inlaid at r = 3.68 between the rings.
                const float sector = twoPi / 8.0f;
                float a8 = angle + sector * 0.5f;
                a8 -= floorf(a8 / sector) * sector;
                a8 -= sector * 0.5f;
                const float dx8 = r * cosf(a8) - 3.72f, dz8 = r * sinf(a8);
                const float diamond = fabsf(dx8) + fabsf(dz8);
                if (diamond < 0.17f) {
                    const float cov = 1.0f - smoothstep(0.11f, 0.17f, diamond);
                    base = mix_rgb(base, (diamond < 0.065f) ? 0xFFE6A8u : pal->rune, cov * 0.80f);
                }
                // Inner central sigil: thin circle and four directions.
                const float central = fabsf(r - 1.05f);
                if (central < 0.045f) {
                    const float cov = 1.0f - smoothstep(0.016f, 0.04f, central);
                    base = mix_rgb(base, pal->rune, cov * 0.55f);
                }
                const float crossBand = (fabsf(x) < 0.028f || fabsf(z) < 0.028f) && r < 1.0f && r > 0.2f;
                if (crossBand) base = mix_rgb(base, pal->runeGlow, 0.55f);
                const float centerGlow = expf(-(r * r) / 0.68f);
                base = add_rgb(base, pal->runeGlow, centerGlow * 0.11f);

                // Outer rim wall top + luminous lip.
                const float rimDist = rb - r;
                if (rimDist < 0.16f) {
                    const float rimMix = 1.0f - rimDist / 0.16f;
                    base = mix_rgb(base, pal->rim, smoothstep(0.02f, 0.12f, rimMix) * 0.42f);
                }
                if (rimDist < 0.045f) {
                    const float lip = 1.0f - smoothstep(0.012f, 0.045f, rimDist);
                    base = add_rgb(base, pal->runeGlow, lip * 0.50f);
                }
                current = base;
            } else {
                // Front-facing cliff of the floating platform. Test descending layers.
                bool cliff = false;
                float hitH = 0.0f;
                for (float hh = cliffStep; hh <= cliffHeight + 0.001f; hh += cliffStep) {
                    float cxw = 0.0f, czw = 0.0f;
                    cse_camera_unproject_ground(camera, sx, sy - scale * camera->cosPitch * hh, &cxw, &czw);
                    const float rr = sqrtf(cxw * cxw + czw * czw);
                    float aa = atan2f(czw, cxw);
                    if (aa < 0.0f) aa += twoPi;
                    const float bff = aa * boundaryScale;
                    const int bii = ((int)bff) % BOUNDARY_BINS;
                    const float bt2 = bff - floorf(bff);
                    const float rbb = mixf(boundary[bii], boundary[(bii + 1) % BOUNDARY_BINS], bt2);
                    const float taper = 1.0f - 0.26f * (hh / cliffHeight) * (hh / cliffHeight);
                    if (rr < rbb * taper) {
                        cliff = true;
                        hitH = hh;
                        break;
                    }
                }
                if (cliff) {
                    const float tH = clamp01(hitH / cliffHeight);
                    const float facet = 0.72f + 0.28f * sinf(x * 4.6f + z * 2.3f + floorf(hitH * 18.0f) * 1.7f);
                    const float strata = 0.82f + 0.18f * sinf(hitH * 54.0f + angle * 7.0f);
                    const float radialFacing = 0.55f + 0.45f * clamp01(cosf(angle - 0.75f) * 0.5f + 0.5f);
                    uint32_t rock = mix_rgb(pal->rockDark, pal->rockLight, 0.24f + 0.42f * (1.0f - tH));
                    rock = scale_rgb(rock, facet * strata * (0.58f + 0.45f * radialFacing));
                    if (tH < 0.17f) {
                        rock = mix_rgb(rock, pal->rim, (1.0f - tH / 0.17f) * 0.25f);
                    }
                    if (hash_f(px * 3 + 1, py * 5 + 2, 27) < 0.035f) rock = add_rgb(rock, pal->rune, 0.24f);
                    current = rock;
                }
            }
            rgb[idx] = current;
            const uint32_t r5 = ((current >> 16) & 0xFFu) >> 3;
            const uint32_t g6 = ((current >> 8) & 0xFFu) >> 2;
            const uint32_t b5 = (current & 0xFFu) >> 3;
            backdrop->pixels[idx] = (uint16_t)((r5 << 11) | (g6 << 5) | b5);
        }
    }
    free(rgb);
    return true;
}

void cse_backdrop_shutdown(CseBackdrop *backdrop)
{
    if (backdrop == NULL) return;
    free(backdrop->pixels);
    backdrop->pixels = NULL;
    backdrop->width = backdrop->height = 0;
}
