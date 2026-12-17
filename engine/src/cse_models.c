#include "cse_mesh.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

typedef struct ModelBuilder {
    CseCharacterModel *model;
    bool failed;
} ModelBuilder;

static CseVec3 V(float x, float y, float z) { return cse_v3(x, y, z); }
static CseMat4 I4(void) { return cse_mat4_identity(); }
static CseMat4 T4(float x, float y, float z) { return cse_mat4_translate(x, y, z); }
static CseMat4 RX(float r) { return cse_mat4_rotate_x(r); }
static CseMat4 RZ(float r) { return cse_mat4_rotate_z(r); }

static uint32_t mixc(uint32_t a, uint32_t b, float t)
{
    t = CSE_CLAMP(t, 0.0f, 1.0f);
    const float inv = 1.0f - t;
    const uint32_t r = (uint32_t)((float)((a >> 16) & 255) * inv + (float)((b >> 16) & 255) * t + 0.5f);
    const uint32_t g = (uint32_t)((float)((a >> 8) & 255) * inv + (float)((b >> 8) & 255) * t + 0.5f);
    const uint32_t bl = (uint32_t)((float)(a & 255) * inv + (float)(b & 255) * t + 0.5f);
    return (r << 16) | (g << 8) | bl;
}

static uint32_t lightenc(uint32_t c, float t) { return mixc(c, 0xFFFFFFu, t); }
static uint32_t darkenc(uint32_t c, float t) { return mixc(c, 0x090B20u, t); }

static CseVec3 key_light(void)
{
    const float x = -0.36f, y = 0.82f, z = 0.45f;
    const float inv = 1.0f / sqrtf(x * x + y * y + z * z);
    return V(x * inv, y * inv, z * inv);
}

static bool mb_reserve_vertices(ModelBuilder *mb, int extra)
{
    CseSkinnedMesh *m = &mb->model->mesh;
    if (m->vertexCount + extra > 65535) { mb->failed = true; return false; }
    if (m->vertexCount + extra <= m->vertexCapacity) return true;
    int next = (m->vertexCapacity == 0) ? 512 : m->vertexCapacity * 2;
    while (next < m->vertexCount + extra) next *= 2;
    CseSkinVertex *grown = (CseSkinVertex *)realloc(m->vertices, (size_t)next * sizeof(CseSkinVertex));
    if (grown == NULL) { mb->failed = true; return false; }
    m->vertices = grown;
    m->vertexCapacity = next;
    return true;
}

static bool mb_reserve_faces(ModelBuilder *mb, int extra)
{
    CseSkinnedMesh *m = &mb->model->mesh;
    if (m->faceCount + extra <= m->faceCapacity) return true;
    int next = (m->faceCapacity == 0) ? 512 : m->faceCapacity * 2;
    while (next < m->faceCount + extra) next *= 2;
    CseTriIndex *grown = (CseTriIndex *)realloc(m->faces, (size_t)next * sizeof(CseTriIndex));
    if (grown == NULL) { mb->failed = true; return false; }
    m->faces = grown;
    m->faceCapacity = next;
    return true;
}

static void mb_add_face(ModelBuilder *mb, int bone0, int bone1, float weight1,
                        CseVec3 p0, CseVec3 p1, CseVec3 p2, uint32_t color)
{
    if (mb->failed) return;
    CseSkinnedMesh *m = &mb->model->mesh;
    if (!mb_reserve_vertices(mb, 3) || !mb_reserve_faces(mb, 1)) return;
    const int base = m->vertexCount;
    const CseVec3 pts[3] = { p0, p1, p2 };
    for (int i = 0; i < 3; i++) {
        CseSkinVertex *v = &m->vertices[base + i];
        memset(v, 0, sizeof(*v));
        v->x = pts[i].x; v->y = pts[i].y; v->z = pts[i].z;
        v->r = (uint8_t)((color >> 16) & 255);
        v->g = (uint8_t)((color >> 8) & 255);
        v->b = (uint8_t)(color & 255);
        v->bone0 = (uint8_t)bone0;
        v->bone1 = (bone1 >= 0) ? (uint8_t)bone1 : CSE_NO_BONE;
        v->bone1Weight = (bone1 >= 0) ? weight1 : 0.0f;
    }
    m->vertexCount += 3;
    CseTriIndex *face = &m->faces[m->faceCount++];
    face->a = (uint16_t)(base + 0);
    face->b = (uint16_t)(base + 1);
    face->c = (uint16_t)(base + 2);
}

static void mb_face(ModelBuilder *mb, int bone, int bone1, float w1, CseMat4 part, CseVec3 localCenter,
                    CseVec3 a, CseVec3 b, CseVec3 c, uint32_t baseColor)
{
    if (mb->failed) return;
    CseVec3 localNormal = cse_v3_cross(cse_v3_sub(b, a), cse_v3_sub(c, a));
    if (cse_v3_len(localNormal) < 1e-7f) return;
    const CseVec3 centroid = cse_v3_scale(cse_v3_add(cse_v3_add(a, b), c), 1.0f / 3.0f);
    if (cse_v3_dot(localNormal, cse_v3_sub(centroid, localCenter)) < 0.0f) {
        const CseVec3 tmp = b; b = c; c = tmp;
    }
    const CseVec3 pa = cse_mat4_transform_point(part, a);
    const CseVec3 pb = cse_mat4_transform_point(part, b);
    const CseVec3 pc = cse_mat4_transform_point(part, c);
    CseVec3 n = cse_v3_cross(cse_v3_sub(pb, pa), cse_v3_sub(pc, pa));
    const float nl = cse_v3_len(n);
    if (nl < 1e-7f) return;
    n = cse_v3_scale(n, 1.0f / nl);
    const float ndl = fmaxf(0.0f, cse_v3_dot(n, key_light()));
    const float bright = CSE_CLAMP(0.64f + 0.48f * ndl + 0.07f * (n.y * 0.5f + 0.5f), 0.54f, 1.16f);
    const int r = CSE_MIN(255, (int)((float)((baseColor >> 16) & 255) * bright + 0.5f));
    const int g = CSE_MIN(255, (int)((float)((baseColor >> 8) & 255) * bright + 0.5f));
    const int bl = CSE_MIN(255, (int)((float)(baseColor & 255) * bright + 0.5f));
    mb_add_face(mb, bone, bone1, w1, pa, pb, pc, ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)bl);
}

static void mb_box(ModelBuilder *mb, int bone, CseMat4 part, CseVec3 center, CseVec3 size, uint32_t color)
{
    const CseVec3 h = cse_v3_scale(size, 0.5f);
    CseVec3 v[8];
    for (int i = 0; i < 8; i++) {
        v[i] = V(center.x + ((i & 1) ? h.x : -h.x), center.y + ((i & 2) ? h.y : -h.y), center.z + ((i & 4) ? h.z : -h.z));
    }
    const int faces[6][4] = { {0,1,3,2},{4,6,7,5},{0,4,5,1},{2,3,7,6},{0,2,6,4},{1,5,7,3} };
    for (int f = 0; f < 6; f++) {
        const CseVec3 a = v[faces[f][0]], b = v[faces[f][1]], c = v[faces[f][2]], d = v[faces[f][3]];
        mb_face(mb, bone, -1, 0.0f, part, center, a, b, c, color);
        mb_face(mb, bone, -1, 0.0f, part, center, a, c, d, color);
    }
}

static void mb_sphere(ModelBuilder *mb, int bone, CseMat4 part, CseVec3 center, CseVec3 radii,
                      int segments, int rings, uint32_t color)
{
    if (segments < 3) segments = 3;
    if (rings < 2) rings = 2;
    const CseVec3 localCenter = center;
    CseVec3 prev[65], cur[65];
    if (segments > 64) segments = 64;
    for (int iy = 0; iy <= rings; iy++) {
        const float lat = -CSE_PI * 0.5f + CSE_PI * (float)iy / (float)rings;
        const float cl = cosf(lat), sl = sinf(lat);
        for (int ix = 0; ix <= segments; ix++) {
            const float lon = 2.0f * CSE_PI * (float)(ix % segments) / (float)segments;
            cur[ix] = V(center.x + radii.x * cl * cosf(lon), center.y + radii.y * sl, center.z + radii.z * cl * sinf(lon));
        }
        if (iy > 0) {
            for (int ix = 0; ix < segments; ix++) {
                const CseVec3 a = prev[ix], b = cur[ix], c = cur[ix + 1], d = prev[ix + 1];
                mb_face(mb, bone, -1, 0.0f, part, localCenter, a, b, c, color);
                mb_face(mb, bone, -1, 0.0f, part, localCenter, a, c, d, color);
            }
        }
        memcpy(prev, cur, sizeof(CseVec3) * (size_t)(segments + 1));
    }
}

static void mb_frustum(ModelBuilder *mb, int bone, CseMat4 part, CseVec3 baseCenter, float rBottom, float rTop,
                       float height, int segments, uint32_t sideColor, uint32_t capColor)
{
    if (segments < 3) segments = 3;
    if (segments > 32) segments = 32;
    const CseVec3 localCenter = V(baseCenter.x, baseCenter.y + height * 0.5f, baseCenter.z);
    CseVec3 bottom[33], top[33];
    for (int i = 0; i < segments; i++) {
        const float a = 2.0f * CSE_PI * (float)i / (float)segments;
        const float cx = cosf(a), sz = sinf(a);
        bottom[i] = V(baseCenter.x + cx * rBottom, baseCenter.y, baseCenter.z + sz * rBottom);
        top[i] = V(baseCenter.x + cx * rTop, baseCenter.y + height, baseCenter.z + sz * rTop);
    }
    if (sideColor != 0 && height > 1e-5f) {
        for (int i = 0; i < segments; i++) {
            const int j = (i + 1) % segments;
            if (rTop > 1e-4f) {
                mb_face(mb, bone, -1, 0.0f, part, localCenter, bottom[i], bottom[j], top[j], sideColor);
                mb_face(mb, bone, -1, 0.0f, part, localCenter, bottom[i], top[j], top[i], sideColor);
            } else {
                mb_face(mb, bone, -1, 0.0f, part, localCenter, bottom[i], bottom[j], top[i], sideColor);
            }
        }
    }
    if (capColor != 0) {
        if (rBottom > 1e-4f) {
            for (int i = 0; i < segments; i++) {
                mb_face(mb, bone, -1, 0.0f, part, localCenter, baseCenter, bottom[(i + 1) % segments], bottom[i], capColor);
            }
        }
        if (rTop > 1e-4f) {
            const CseVec3 topCenter = V(baseCenter.x, baseCenter.y + height, baseCenter.z);
            for (int i = 0; i < segments; i++) {
                mb_face(mb, bone, -1, 0.0f, part, localCenter, topCenter, top[i], top[(i + 1) % segments], capColor);
            }
        }
    }
}

static void mb_octa(ModelBuilder *mb, int bone, CseMat4 part, CseVec3 center, CseVec3 radii, uint32_t color)
{
    const CseVec3 v[6] = {
        V(center.x + radii.x, center.y, center.z), V(center.x - radii.x, center.y, center.z),
        V(center.x, center.y + radii.y, center.z), V(center.x, center.y - radii.y, center.z),
        V(center.x, center.y, center.z + radii.z), V(center.x, center.y, center.z - radii.z)
    };
    const int faces[8][3] = { {0,2,4},{0,4,3},{0,3,5},{0,5,2},{1,4,2},{1,3,4},{1,5,3},{1,2,5} };
    for (int i = 0; i < 8; i++) {
        mb_face(mb, bone, -1, 0.0f, part, center, v[faces[i][0]], v[faces[i][1]], v[faces[i][2]], color);
    }
}

static void mb_cloth(ModelBuilder *mb, int bone, float xCenter, float topY, float bottomY, float topWidth, float bottomWidth,
                     float zTop, float zBottom, uint32_t color, int cols, int rows)
{
    if (cols < 1 || cols > 12 || rows < 1 || rows > 12) return;
    CseVec3 grid[13][13];
    for (int r = 0; r <= rows; r++) {
        const float v = (float)r / (float)rows;
        const float y = topY + (bottomY - topY) * v;
        const float half = 0.5f * (topWidth + (bottomWidth - topWidth) * v);
        for (int c = 0; c <= cols; c++) {
            const float u = (float)c / (float)cols;
            const float x = xCenter + (u - 0.5f) * 2.0f * half;
            const float z = zTop + (zBottom - zTop) * v - 0.035f * sinf(v * CSE_PI) + 0.025f * (u - 0.5f) * sinf(v * 4.0f);
            grid[r][c] = V(x, y, z);
        }
    }
    const float zMid = 0.5f * (zTop + zBottom);
    const CseVec3 backCenter = V(xCenter, 0.5f * (topY + bottomY), zMid - 1.0f);
    const CseVec3 frontCenter = V(xCenter, 0.5f * (topY + bottomY), zMid + 1.0f);
    for (int r = 0; r < rows; r++) {
        for (int c = 0; c < cols; c++) {
            const CseVec3 a = grid[r][c], b = grid[r + 1][c], cc = grid[r + 1][c + 1], d = grid[r][c + 1];
            mb_face(mb, bone, -1, 0.0f, I4(), backCenter, a, b, cc, color);
            mb_face(mb, bone, -1, 0.0f, I4(), backCenter, a, cc, d, color);
            mb_face(mb, bone, -1, 0.0f, I4(), frontCenter, a, cc, b, color);
            mb_face(mb, bone, -1, 0.0f, I4(), frontCenter, a, d, cc, color);
        }
    }
}

static CseVec3 build_arm(ModelBuilder *mb, int bone, CseVec3 pivot, float restRz, float restRx,
                         uint32_t sleeve, uint32_t cuff, uint32_t handColor, float rTop, float rBottom,
                         float length, float handRadius)
{
    const CseMat4 part = cse_mat4_mul(T4(pivot.x, pivot.y, pivot.z), cse_mat4_mul(RZ(restRz), RX(restRx)));
    mb_frustum(mb, bone, part, V(0, -length, 0), rBottom, rTop, length, 7, sleeve, sleeve);
    const float rAtCuff = rBottom + (rTop - rBottom) * 0.13f;
    mb_frustum(mb, bone, part, V(0, -length * 0.88f, 0), rAtCuff + 0.024f, rAtCuff + 0.018f, 0.075f, 7, cuff, cuff);
    mb_sphere(mb, bone, part, V(0, -length - 0.055f, 0), V(handRadius, handRadius * 0.94f, handRadius), 7, 4, handColor);
    return cse_mat4_transform_point(part, V(0, -length - 0.055f, 0));
}

static void add_blade(ModelBuilder *mb, int bone, CseMat4 handPart, float length, float width,
                      uint32_t blade, uint32_t guard, uint32_t grip)
{
    // Local coordinates: hand at (0,0,0), blade pointing up along +Y.
    mb_octa(mb, bone, handPart, V(0, -0.09f, 0), V(0.07f, 0.055f, 0.07f), guard);
    mb_frustum(mb, bone, handPart, V(0, -0.095f, 0), 0.04f, 0.04f, 0.19f, 6, grip, grip);
    mb_box(mb, bone, handPart, V(0, 0.115f, 0), V(0.32f, 0.065f, 0.10f), guard);
    const float bladeCenter = 0.145f + length * 0.5f;
    mb_box(mb, bone, handPart, V(0, bladeCenter, 0), V(width, length, 0.052f), blade);
    mb_box(mb, bone, handPart, V(0, bladeCenter, 0.033f), V(width * 0.36f, length * 0.93f, 0.018f), lightenc(blade, 0.55f));
    mb_octa(mb, bone, handPart, V(0, 0.145f + length + 0.085f, 0), V(width * 0.72f, 0.14f, 0.045f), lightenc(blade, 0.22f));
    mb_octa(mb, bone, handPart, V(0, 0.115f, 0.055f), V(0.065f, 0.06f, 0.035f), lightenc(guard, 0.35f));
}

static void standard_pivots(CseCharacterModel *m)
{
    m->pivots[0] = V(0, 0, 0);
    m->pivots[1] = V(0, 0.52f, 0);
    m->pivots[2] = V(0, 1.10f, 0);
    m->pivots[3] = V(-0.42f, 0.98f, 0);
    m->pivots[4] = V(0.42f, 0.98f, 0);
    m->pivots[5] = V(-0.19f, 0.46f, 0);
    m->pivots[6] = V(0.19f, 0.46f, 0);
    m->pivots[7] = V(0.50f, 0.58f, 0.08f);
    m->pivots[8] = V(0, 0.98f, -0.18f);
    m->boneCount = CSE_MAX_BONES;
}

static void add_face(ModelBuilder *mb, int bone, const CseVec3 *eyePos, float eyeRx, float eyeRy, float eyeZ,
                     float eyeSpacing, uint32_t eyeColor, uint32_t irisColor, uint32_t skin, float faceZ)
{
    const uint32_t eyelid = 0x1A1D3B;
    for (int side = -1; side <= 1; side += 2) {
        const CseVec3 ec = V((float)side * eyeSpacing, eyePos->y, eyeZ);
        mb_sphere(mb, bone, I4(), ec, V(eyeRx, eyeRy, 0.046f), 7, 3, eyelid);
        if (irisColor != 0) {
            mb_sphere(mb, bone, I4(), V(ec.x, ec.y - eyeRy * 0.16f, ec.z + 0.030f), V(eyeRx * 0.66f, eyeRy * 0.66f, 0.024f), 6, 2, irisColor);
        }
        mb_octa(mb, bone, I4(), V(ec.x - (float)side * eyeRx * 0.25f, ec.y + eyeRy * 0.32f, ec.z + 0.050f),
                V(eyeRx * 0.31f, eyeRy * 0.32f, 0.018f), 0xFFFFFFu);
        mb_octa(mb, bone, I4(), V(ec.x + (float)side * eyeRx * 0.22f, ec.y - eyeRy * 0.35f, ec.z + 0.047f),
                V(eyeRx * 0.15f, eyeRy * 0.15f, 0.013f), 0xE8FAFFu);
        mb_octa(mb, bone, I4(), V((float)side * (eyeSpacing + eyeRx * 1.35f), ec.y - eyeRy * 1.22f, faceZ - 0.055f),
                V(eyeRx * 0.72f, eyeRy * 0.34f, 0.024f), 0xFF9DB8u);
    }
    (void)skin;
}

static void build_hero(CseCharacterModel *m, uint32_t accent)
{
    ModelBuilder mb = { m, false };
    standard_pivots(m);
    const uint32_t navy = 0x2E417D, navyLight = 0x3F58A0, navyDark = 0x222C55, boot = 0x242A52;
    const uint32_t skin = 0xFFD7B8, hair = 0x252653, gold = 0xFFD36A, steel = 0xDCEBFF;
    const uint32_t accentDark = mixc(accent, 0x1A2148, 0.48f);
    const uint32_t accentLight = lightenc(accent, 0.28f);

    for (int side = -1; side <= 1; side += 2) {
        const int bone = side < 0 ? 5 : 6;
        const CseVec3 hip = m->pivots[bone];
        const CseMat4 legPart = cse_mat4_mul(T4(hip.x, hip.y, hip.z), RZ((float)side * 0.025f));
        mb_frustum(&mb, bone, legPart, V(0, -0.43f, 0), 0.105f, 0.135f, 0.43f, 7, navy, navyDark);
        mb_box(&mb, bone, legPart, V(0, -0.36f, 0.07f), V(0.23f, 0.17f, 0.34f), boot);
        mb_box(&mb, bone, legPart, V(0, -0.302f, 0.115f), V(0.21f, 0.052f, 0.15f), accent);
        mb_octa(&mb, bone, legPart, V(0, -0.25f, 0.135f), V(0.15f, 0.065f, 0.12f), accentDark);
    }
    // Tunic, trim, belt, chest gem.
    mb_frustum(&mb, 1, I4(), V(0, 0.37f, 0), 0.35f, 0.275f, 0.27f, 9, navyLight, navyDark);
    mb_frustum(&mb, 1, I4(), V(0, 0.36f, 0), 0.358f, 0.35f, 0.065f, 9, accent, accent);
    mb_frustum(&mb, 1, I4(), V(0, 0.57f, 0), 0.275f, 0.31f, 0.43f, 9, navy, navyDark);
    mb_frustum(&mb, 1, I4(), V(0, 0.60f, 0), 0.313f, 0.313f, 0.065f, 9, 0x202646, 0x202646);
    mb_octa(&mb, 1, I4(), V(0, 0.633f, 0.303f), V(0.07f, 0.06f, 0.035f), gold);
    mb_octa(&mb, 1, I4(), V(0, 0.86f, 0.282f), V(0.108f, 0.14f, 0.048f), accentDark);
    mb_octa(&mb, 1, I4(), V(0, 0.86f, 0.322f), V(0.055f, 0.08f, 0.025f), accentLight);
    mb_frustum(&mb, 1, I4(), V(0, 1.015f, 0), 0.35f, 0.30f, 0.115f, 9, accent, accentDark);
    mb_frustum(&mb, 1, I4(), V(0, 1.075f, 0), 0.315f, 0.28f, 0.052f, 9, accentLight, accent);

    // Head and hair.
    mb_sphere(&mb, 2, I4(), V(0, 1.49f, 0), V(0.49f, 0.46f, 0.45f), 11, 6, skin);
    mb_sphere(&mb, 2, I4(), V(0, 1.645f, -0.075f), V(0.525f, 0.385f, 0.48f), 11, 5, hair);
    mb_sphere(&mb, 2, I4(), V(0, 1.42f, -0.275f), V(0.43f, 0.34f, 0.25f), 9, 4, hair);
    mb_octa(&mb, 2, I4(), V(0.0f, 1.835f, 0.315f), V(0.18f, 0.225f, 0.115f), hair);
    mb_octa(&mb, 2, I4(), V(-0.24f, 1.785f, 0.30f), V(0.135f, 0.20f, 0.105f), hair);
    mb_octa(&mb, 2, I4(), V(0.24f, 1.785f, 0.30f), V(0.135f, 0.20f, 0.105f), hair);
    mb_octa(&mb, 2, I4(), V(-0.43f, 1.38f, 0.08f), V(0.105f, 0.25f, 0.15f), hair);
    mb_octa(&mb, 2, I4(), V(0.43f, 1.38f, 0.08f), V(0.105f, 0.25f, 0.15f), hair);
    mb_octa(&mb, 2, I4(), V(0, 1.23f, -0.33f), V(0.22f, 0.235f, 0.145f), darkenc(hair, 0.15f));
    const CseMat4 ahoge = cse_mat4_mul(T4(0.04f, 1.95f, -0.03f), cse_mat4_mul(RZ(-0.30f), RX(-0.12f)));
    mb_frustum(&mb, 2, ahoge, V(0, 0, 0), 0.067f, 0.012f, 0.30f, 6, hair, 0);
    // Gold circlet gem.
    mb_octa(&mb, 2, I4(), V(0, 1.72f, 0.428f), V(0.07f, 0.088f, 0.037f), gold);
    mb_octa(&mb, 2, I4(), V(0, 1.72f, 0.459f), V(0.035f, 0.052f, 0.018f), accentLight);
    mb_octa(&mb, 2, I4(), V(-0.16f, 1.744f, 0.38f), V(0.09f, 0.048f, 0.03f), gold);
    mb_octa(&mb, 2, I4(), V(0.16f, 1.744f, 0.38f), V(0.09f, 0.048f, 0.03f), gold);
    const CseVec3 eyePos = V(0, 1.47f, 0.405f);
    add_face(&mb, 2, &eyePos, 0.086f, 0.122f, 0.408f, 0.175f, 0x1B1E3B, accentLight, skin, 0.40f);
    mb_octa(&mb, 2, I4(), V(0, 1.345f, 0.426f), V(0.052f, 0.022f, 0.02f), 0x7C3D5A);

    const CseVec3 handL = build_arm(&mb, 3, m->pivots[3], -0.24f, -0.12f, navy, accent, skin, 0.115f, 0.09f, 0.39f, 0.102f);
    const CseVec3 handR = build_arm(&mb, 4, m->pivots[4], 0.24f, -0.12f, navy, accent, skin, 0.115f, 0.09f, 0.39f, 0.102f);
    (void)handL;

    // Cape: layered fabric and emblem.
    mb_cloth(&mb, 8, 0, 1.0f, 0.18f, 0.68f, 0.56f, -0.22f, -0.39f, accentDark, 4, 5);
    mb_cloth(&mb, 8, 0, 0.95f, 0.25f, 0.38f, 0.30f, -0.205f, -0.34f, mixc(accent, accentDark, 0.35f), 2, 4);
    mb_octa(&mb, 8, I4(), V(0, 0.60f, -0.415f), V(0.08f, 0.115f, 0.028f), gold);
    mb_octa(&mb, 8, I4(), V(0, 0.60f, -0.44f), V(0.04f, 0.07f, 0.02f), accentLight);

    m->pivots[7] = handR;
    const CseMat4 swordPart = cse_mat4_mul(T4(handR.x, handR.y, handR.z), cse_mat4_mul(RZ(-0.08f), RX(0.10f)));
    add_blade(&mb, 7, swordPart, 0.78f, 0.105f, steel, gold, 0x2B3159);
}

static void build_mage(CseCharacterModel *m, uint32_t accent)
{
    ModelBuilder mb = { m, false };
    standard_pivots(m);
    const uint32_t accentMid = mixc(accent, 0x261D5C, 0.34f), accentDark = mixc(accent, 0x181433, 0.58f);
    const uint32_t accentLight = lightenc(accent, 0.35f);
    const uint32_t skin = 0xFFD9BC, hair = 0x28274F, gold = 0xFFD36A, goldLight = 0xFFF0B5, white = 0xE9ECFF;
    const uint32_t wood = 0x5B4256, leather = 0x473657;
    for (int side = -1; side <= 1; side += 2) {
        const int bone = side < 0 ? 5 : 6;
        const CseVec3 hip = m->pivots[bone];
        const CseMat4 legPart = T4(hip.x, hip.y, hip.z);
        mb_frustum(&mb, bone, legPart, V(0, -0.40f, 0), 0.10f, 0.125f, 0.40f, 7, accentDark, accentDark);
        mb_box(&mb, bone, legPart, V(0, -0.365f, 0.08f), V(0.23f, 0.17f, 0.33f), leather);
        mb_box(&mb, bone, legPart, V(0, -0.302f, 0.13f), V(0.21f, 0.052f, 0.15f), gold);
    }
    mb_frustum(&mb, 1, I4(), V(0, 0.045f, 0), 0.45f, 0.25f, 0.66f, 10, accentMid, accentDark);
    mb_frustum(&mb, 1, I4(), V(0, 0.035f, 0), 0.462f, 0.448f, 0.07f, 10, gold, gold);
    mb_octa(&mb, 1, I4(), V(-0.23f, 0.29f, 0.37f), V(0.06f, 0.085f, 0.03f), goldLight);
    mb_octa(&mb, 1, I4(), V(0.23f, 0.29f, 0.37f), V(0.06f, 0.085f, 0.03f), goldLight);
    mb_octa(&mb, 1, I4(), V(0, 0.20f, 0.432f), V(0.072f, 0.095f, 0.03f), accentLight);
    mb_frustum(&mb, 1, I4(), V(0, 0.61f, 0), 0.255f, 0.29f, 0.39f, 9, accentDark, accentDark);
    mb_frustum(&mb, 1, I4(), V(0, 0.68f, 0), 0.297f, 0.297f, 0.07f, 9, gold, gold);
    mb_octa(&mb, 1, I4(), V(0, 0.715f, 0.29f), V(0.075f, 0.078f, 0.035f), darkenc(accent, 0.5f));
    mb_octa(&mb, 1, I4(), V(0, 0.715f, 0.322f), V(0.045f, 0.05f, 0.02f), goldLight);
    // Shoulder cowl.
    mb_frustum(&mb, 1, I4(), V(0, 0.985f, 0), 0.34f, 0.285f, 0.13f, 9, accent, accentDark);
    mb_frustum(&mb, 1, I4(), V(0, 1.018f, 0), 0.33f, 0.322f, 0.035f, 9, gold, gold);

    // Head, hair, beard, spectacles.
    mb_sphere(&mb, 2, I4(), V(0, 1.44f, 0), V(0.43f, 0.40f, 0.41f), 11, 6, skin);
    mb_sphere(&mb, 2, I4(), V(0, 1.51f, -0.10f), V(0.455f, 0.42f, 0.43f), 10, 5, hair);
    mb_octa(&mb, 2, I4(), V(-0.38f, 1.33f, 0.10f), V(0.11f, 0.22f, 0.14f), hair);
    mb_octa(&mb, 2, I4(), V(0.38f, 1.33f, 0.10f), V(0.11f, 0.22f, 0.14f), hair);
    mb_octa(&mb, 2, I4(), V(0, 1.075f, 0.325f), V(0.15f, 0.23f, 0.10f), white);
    mb_octa(&mb, 2, I4(), V(-0.125f, 1.13f, 0.28f), V(0.085f, 0.16f, 0.075f), white);
    mb_octa(&mb, 2, I4(), V(0.125f, 1.13f, 0.28f), V(0.085f, 0.16f, 0.075f), white);
    for (int side = -1; side <= 1; side += 2) {
        const float x = (float)side * 0.17f;
        mb_sphere(&mb, 2, I4(), V(x, 1.462f, 0.392f), V(0.122f, 0.128f, 0.036f), 9, 3, gold);
        mb_sphere(&mb, 2, I4(), V(x, 1.462f, 0.421f), V(0.089f, 0.103f, 0.034f), 8, 4, 0x1A1C3A);
        mb_sphere(&mb, 2, I4(), V(x, 1.447f, 0.449f), V(0.058f, 0.068f, 0.023f), 7, 3, accentLight);
        mb_sphere(&mb, 2, I4(), V(x - (float)side * 0.029f, 1.491f, 0.466f), V(0.025f, 0.03f, 0.014f), 6, 2, 0xFFFFFFu);
        mb_sphere(&mb, 2, I4(), V((float)side * 0.285f, 1.335f, 0.345f), V(0.065f, 0.04f, 0.025f), 6, 2, 0xFF9DB8u);
    }
    mb_box(&mb, 2, I4(), V(0, 1.47f, 0.436f), V(0.085f, 0.028f, 0.028f), gold);
    mb_octa(&mb, 2, I4(), V(0, 1.29f, 0.41f), V(0.038f, 0.02f, 0.018f), 0x7C3D5A);

    // Tall hat.
    const CseMat4 hat = cse_mat4_mul(T4(0, 1.72f, -0.015f), cse_mat4_mul(RZ(-0.10f), RX(-0.08f)));
    mb_frustum(&mb, 2, hat, V(0, 0, 0), 0.59f, 0.55f, 0.065f, 11, accentDark, accentDark);
    mb_frustum(&mb, 2, hat, V(0, 0.04f, 0), 0.385f, 0.012f, 0.70f, 10, accentMid, 0);
    mb_frustum(&mb, 2, hat, V(0, 0.068f, 0), 0.397f, 0.362f, 0.105f, 10, gold, gold);
    mb_octa(&mb, 2, hat, V(0, 0.285f, 0.252f), V(0.078f, 0.088f, 0.04f), goldLight);
    mb_octa(&mb, 2, hat, V(-0.095f, 0.48f, 0.10f), V(0.05f, 0.06f, 0.03f), goldLight);
    mb_octa(&mb, 2, hat, V(0.085f, 0.56f, 0.052f), V(0.04f, 0.05f, 0.027f), goldLight);
    mb_octa(&mb, 2, hat, V(0, 0.755f, 0), V(0.04f, 0.10f, 0.04f), goldLight);

    const CseVec3 handL = build_arm(&mb, 3, m->pivots[3], -0.28f, -0.18f, accentMid, gold, skin, 0.14f, 0.185f, 0.36f, 0.10f);
    const CseVec3 handR = build_arm(&mb, 4, m->pivots[4], 0.25f, -0.30f, accentMid, gold, skin, 0.14f, 0.185f, 0.36f, 0.10f);
    // Arcane orb floating over the left palm.
    const CseVec3 orb = V(handL.x + 0.01f, handL.y + 0.14f, handL.z + 0.17f);
    mb_sphere(&mb, 3, I4(), orb, V(0.112f, 0.112f, 0.112f), 9, 5, accentLight);
    mb_octa(&mb, 3, I4(), V(orb.x, orb.y, orb.z + 0.104f), V(0.043f, 0.058f, 0.022f), 0xFFF7D6u);

    mb_cloth(&mb, 8, 0, 1.0f, 0.07f, 0.70f, 0.92f, -0.20f, -0.40f, accentDark, 4, 6);
    mb_cloth(&mb, 8, 0, 0.98f, 0.12f, 0.34f, 0.46f, -0.225f, -0.425f, accent, 2, 5);
    mb_octa(&mb, 8, I4(), V(0, 0.64f, -0.425f), V(0.075f, 0.11f, 0.028f), gold);

    // Staff.
    m->pivots[7] = handR;
    const CseMat4 staffPart = cse_mat4_mul(T4(handR.x, handR.y, handR.z), cse_mat4_mul(RZ(0.03f), RX(-0.05f)));
    mb_frustum(&mb, 7, staffPart, V(0, -0.34f, 0), 0.038f, 0.036f, 1.92f, 7, wood, wood);
    mb_frustum(&mb, 7, staffPart, V(0, -0.27f, 0), 0.058f, 0.05f, 0.075f, 7, gold, gold);
    mb_frustum(&mb, 7, staffPart, V(0, 0.94f, 0), 0.055f, 0.048f, 0.07f, 7, gold, gold);
    mb_octa(&mb, 7, staffPart, V(0, 1.58f, 0), V(0.17f, 0.13f, 0.17f), gold);
    mb_octa(&mb, 7, staffPart, V(0, 1.79f, 0), V(0.15f, 0.245f, 0.15f), accentLight);
    mb_octa(&mb, 7, staffPart, V(-0.19f, 1.69f, 0.02f), V(0.055f, 0.09f, 0.055f), goldLight);
    mb_octa(&mb, 7, staffPart, V(0.18f, 1.71f, 0.015f), V(0.05f, 0.085f, 0.05f), goldLight);
}

static void build_knight(CseCharacterModel *m, uint32_t accent)
{
    ModelBuilder mb = { m, false };
    standard_pivots(m);
    const uint32_t steel = mixc(accent, 0xDDE8FF, 0.56f), steelDark = mixc(accent, 0x232A52, 0.52f);
    const uint32_t accentDark = mixc(accent, 0x181C3A, 0.52f), accentLight = lightenc(accent, 0.28f);
    const uint32_t gold = 0xFFD36A, skin = 0xFFD8BA, plume = mixc(accent, 0xFF8C6A, 0.38f);
    for (int side = -1; side <= 1; side += 2) {
        const int bone = side < 0 ? 5 : 6;
        const CseVec3 hip = m->pivots[bone];
        const CseMat4 legPart = cse_mat4_mul(T4(hip.x, hip.y, hip.z), RZ((float)side * 0.035f));
        mb_frustum(&mb, bone, legPart, V(0, -0.43f, 0), 0.125f, 0.15f, 0.43f, 7, steelDark, steelDark);
        mb_sphere(&mb, bone, legPart, V(0, -0.175f, 0.10f), V(0.15f, 0.11f, 0.145f), 7, 4, gold);
        mb_box(&mb, bone, legPart, V(0, -0.36f, 0.075f), V(0.24f, 0.18f, 0.35f), steelDark);
        mb_box(&mb, bone, legPart, V(0, -0.303f, 0.145f), V(0.20f, 0.058f, 0.15f), accent);
    }
    mb_frustum(&mb, 1, I4(), V(0, 0.395f, 0), 0.36f, 0.295f, 0.225f, 9, accentDark, accentDark);
    mb_octa(&mb, 1, I4(), V(0, 0.50f, 0.29f), V(0.16f, 0.20f, 0.055f), steel);
    mb_octa(&mb, 1, I4(), V(-0.205f, 0.51f, 0.235f), V(0.125f, 0.17f, 0.05f), steel);
    mb_octa(&mb, 1, I4(), V(0.205f, 0.51f, 0.235f), V(0.125f, 0.17f, 0.05f), steel);
    mb_sphere(&mb, 1, I4(), V(0, 0.86f, 0), V(0.385f, 0.35f, 0.31f), 9, 5, steel);
    mb_frustum(&mb, 1, I4(), V(0, 0.60f, 0), 0.316f, 0.316f, 0.075f, 9, gold, gold);
    mb_octa(&mb, 1, I4(), V(0, 0.64f, 0.307f), V(0.09f, 0.08f, 0.04f), accentDark);
    mb_octa(&mb, 1, I4(), V(0, 0.64f, 0.345f), V(0.048f, 0.048f, 0.022f), lightenc(accent, 0.45f));
    mb_octa(&mb, 1, I4(), V(0, 0.88f, 0.293f), V(0.14f, 0.17f, 0.058f), accentDark);
    mb_octa(&mb, 1, I4(), V(0, 0.88f, 0.342f), V(0.085f, 0.108f, 0.034f), gold);
    mb_frustum(&mb, 1, I4(), V(0, 1.01f, 0), 0.30f, 0.235f, 0.135f, 9, accentDark, accentDark);
    mb_frustum(&mb, 1, I4(), V(0, 1.03f, 0), 0.292f, 0.28f, 0.045f, 9, gold, gold);
    // Arms: left holds the shield forward; right is ready to swing.
    const CseVec3 handL = build_arm(&mb, 3, m->pivots[3], -0.20f, -1.00f, accentDark, gold, steel, 0.12f, 0.145f, 0.36f, 0.145f);
    const CseVec3 handR = build_arm(&mb, 4, m->pivots[4], 0.26f, -0.38f, accentDark, gold, steel, 0.12f, 0.145f, 0.36f, 0.145f);
    for (int side = -1; side <= 1; side += 2) {
        const int bone = side < 0 ? 3 : 4;
        const CseVec3 pivot = m->pivots[bone];
        mb_sphere(&mb, bone, I4(), V(pivot.x + (float)side * 0.035f, pivot.y + 0.005f, 0), V(0.265f, 0.195f, 0.27f), 8, 4, steel);
        mb_octa(&mb, bone, I4(), V(pivot.x + (float)side * 0.10f, pivot.y + 0.065f, 0.215f), V(0.075f, 0.078f, 0.035f), gold);
    }
    // Shield on left arm.
    {
        const CseVec3 sc = V(handL.x - 0.035f, handL.y + 0.10f, handL.z + 0.105f);
        const CseMat4 shieldPart = cse_mat4_mul(T4(sc.x, sc.y, sc.z), RX(CSE_PI * 0.5f));
        mb_frustum(&mb, 3, shieldPart, V(0, -0.048f, 0), 0.385f, 0.385f, 0.096f, 10, gold, gold);
        const CseMat4 shieldInner = cse_mat4_mul(T4(sc.x, sc.y, sc.z + 0.033f), RX(CSE_PI * 0.5f));
        mb_frustum(&mb, 3, shieldInner, V(0, -0.04f, 0), 0.31f, 0.31f, 0.08f, 10, accentDark, accentDark);
        mb_octa(&mb, 3, I4(), V(sc.x, sc.y, sc.z + 0.115f), V(0.115f, 0.155f, 0.055f), accent);
        mb_octa(&mb, 3, I4(), V(sc.x, sc.y, sc.z + 0.15f), V(0.055f, 0.08f, 0.028f), lightenc(accent, 0.55f));
    }
    // Head, helmet, plume.
    mb_sphere(&mb, 2, I4(), V(0, 1.47f, 0), V(0.45f, 0.42f, 0.43f), 11, 6, skin);
    mb_sphere(&mb, 2, I4(), V(0, 1.64f, -0.035f), V(0.49f, 0.36f, 0.475f), 10, 5, steel);
    mb_box(&mb, 2, I4(), V(-0.36f, 1.41f, 0.15f), V(0.135f, 0.29f, 0.22f), steelDark);
    mb_box(&mb, 2, I4(), V(0.36f, 1.41f, 0.15f), V(0.135f, 0.29f, 0.22f), steelDark);
    mb_box(&mb, 2, I4(), V(0, 1.70f, 0.315f), V(0.57f, 0.066f, 0.17f), gold);
    mb_octa(&mb, 2, I4(), V(0, 1.63f, 0.415f), V(0.06f, 0.13f, 0.052f), gold);
    mb_octa(&mb, 2, I4(), V(0, 1.905f, -0.04f), V(0.115f, 0.075f, 0.115f), gold);
    const CseMat4 plumePart = cse_mat4_mul(T4(0, 1.94f, -0.04f), cse_mat4_mul(RX(-0.40f), RZ(-0.06f)));
    mb_frustum(&mb, 2, plumePart, V(0, 0, 0), 0.17f, 0.02f, 0.43f, 8, plume, 0);
    const CseMat4 plumePart2 = cse_mat4_mul(T4(0.07f, 1.93f, -0.09f), cse_mat4_mul(RX(-0.62f), RZ(-0.20f)));
    mb_frustum(&mb, 2, plumePart2, V(0, 0, 0), 0.125f, 0.015f, 0.38f, 7, accent, 0);
    const CseVec3 eyePos = V(0, 1.48f, 0.404f);
    add_face(&mb, 2, &eyePos, 0.08f, 0.105f, 0.407f, 0.17f, 0x1B1E3B, accentLight, skin, 0.40f);
    for (int side = -1; side <= 1; side += 2) {
        const CseMat4 brow = cse_mat4_mul(T4((float)side * 0.17f, 1.607f, 0.415f), RZ((float)side * 0.16f));
        mb_box(&mb, 2, brow, V(0, 0, 0), V(0.155f, 0.036f, 0.036f), 0x24274A);
    }
    mb_octa(&mb, 2, I4(), V(0, 1.342f, 0.425f), V(0.052f, 0.022f, 0.02f), 0x7C3D5A);

    mb_cloth(&mb, 8, 0, 1.0f, 0.25f, 0.68f, 0.58f, -0.225f, -0.385f, accentDark, 4, 4);
    mb_cloth(&mb, 8, 0, 0.97f, 0.29f, 0.18f, 0.20f, -0.235f, -0.39f, gold, 1, 3);

    m->pivots[7] = handR;
    const CseMat4 swordPart = cse_mat4_mul(T4(handR.x, handR.y, handR.z), cse_mat4_mul(RZ(-0.08f), RX(0.12f)));
    add_blade(&mb, 7, swordPart, 0.80f, 0.115f, 0xDDEBFFu, gold, 0x343354u);
}

static void build_rogue(CseCharacterModel *m, uint32_t accent)
{
    ModelBuilder mb = { m, false };
    standard_pivots(m);
    const uint32_t hood = mixc(accent, 0x17203B, 0.60f), accentDark = mixc(accent, 0x10172B, 0.68f);
    const uint32_t accentLight = lightenc(accent, 0.30f);
    const uint32_t leather = 0x3E365C, leatherLight = 0x55476D, gold = 0xFFD36A, skin = 0xFFD7B9;
    const uint32_t hair = 0x212449, steel = 0xDCEBFF, clothPants = 0x273454;
    for (int side = -1; side <= 1; side += 2) {
        const int bone = side < 0 ? 5 : 6;
        const CseVec3 hip = m->pivots[bone];
        const CseMat4 legPart = T4(hip.x, hip.y, hip.z);
        mb_frustum(&mb, bone, legPart, V(0, -0.43f, 0), 0.085f, 0.108f, 0.43f, 7, clothPants, clothPants);
        mb_box(&mb, bone, legPart, V(0, -0.362f, 0.075f), V(0.20f, 0.17f, 0.32f), leather);
        mb_box(&mb, bone, legPart, V(0, -0.288f, 0.105f), V(0.195f, 0.052f, 0.15f), accent);
    }
    mb_frustum(&mb, 1, I4(), V(0, 0.49f, 0), 0.24f, 0.27f, 0.48f, 9, leather, leather);
    mb_frustum(&mb, 1, I4(), V(0, 0.575f, 0), 0.278f, 0.278f, 0.075f, 9, 0x2C2848, 0x2C2848);
    mb_octa(&mb, 1, I4(), V(0, 0.612f, 0.275f), V(0.075f, 0.07f, 0.035f), gold);
    mb_octa(&mb, 1, I4(), V(0, 0.612f, 0.308f), V(0.038f, 0.04f, 0.02f), accentLight);
    const CseMat4 sash = cse_mat4_mul(T4(0, 0.835f, 0.255f), RZ(0.55f));
    mb_box(&mb, 1, sash, V(0, 0, 0), V(0.105f, 0.64f, 0.055f), accent);
    mb_box(&mb, 1, sash, V(0, 0.0f, 0.032f), V(0.04f, 0.50f, 0.018f), accentLight);
    mb_box(&mb, 1, I4(), V(0.265f, 0.545f, 0.055f), V(0.16f, 0.20f, 0.16f), leatherLight);
    mb_octa(&mb, 1, I4(), V(0.265f, 0.54f, 0.142f), V(0.055f, 0.06f, 0.03f), gold);
    mb_octa(&mb, 1, I4(), V(0, 0.96f, 0.25f), V(0.08f, 0.09f, 0.04f), gold);
    mb_octa(&mb, 1, I4(), V(0, 0.96f, 0.288f), V(0.045f, 0.055f, 0.022f), accentLight);
    mb_frustum(&mb, 1, I4(), V(0, 0.975f, 0), 0.345f, 0.285f, 0.135f, 9, accent, accentDark);
    mb_frustum(&mb, 1, I4(), V(0, 1.03f, 0), 0.32f, 0.30f, 0.04f, 9, accentLight, accentLight);

    const CseVec3 handL = build_arm(&mb, 3, m->pivots[3], -0.22f, -0.62f, leather, accent, skin, 0.105f, 0.085f, 0.38f, 0.10f);
    const CseVec3 handR = build_arm(&mb, 4, m->pivots[4], 0.26f, -0.20f, leather, accent, skin, 0.105f, 0.085f, 0.38f, 0.10f);

    mb_cloth(&mb, 8, 0, 0.98f, 0.42f, 0.58f, 0.44f, -0.20f, -0.31f, hood, 3, 4);
    mb_cloth(&mb, 8, 0.25f, 1.02f, 0.36f, 0.25f, 0.15f, -0.105f, -0.32f, accent, 2, 4);
    mb_cloth(&mb, 8, -0.25f, 1.0f, 0.47f, 0.18f, 0.11f, -0.11f, -0.30f, accentDark, 2, 3);

    // Hooded head.
    mb_sphere(&mb, 2, I4(), V(0, 1.43f, 0), V(0.43f, 0.41f, 0.42f), 11, 6, skin);
    mb_sphere(&mb, 2, I4(), V(0, 1.53f, -0.105f), V(0.525f, 0.46f, 0.475f), 11, 5, hood);
    mb_octa(&mb, 2, I4(), V(-0.39f, 1.42f, 0.105f), V(0.11f, 0.26f, 0.165f), accentDark);
    mb_octa(&mb, 2, I4(), V(0.39f, 1.42f, 0.105f), V(0.11f, 0.26f, 0.165f), accentDark);
    mb_octa(&mb, 2, I4(), V(0.0f, 1.91f, -0.255f), V(0.19f, 0.25f, 0.21f), hood);
    mb_octa(&mb, 2, I4(), V(0.04f, 2.08f, -0.33f), V(0.09f, 0.13f, 0.10f), accentDark);
    mb_octa(&mb, 2, I4(), V(0, 1.80f, 0.265f), V(0.07f, 0.085f, 0.045f), gold);
    mb_octa(&mb, 2, I4(), V(0, 1.80f, 0.30f), V(0.037f, 0.052f, 0.022f), accentLight);
    mb_octa(&mb, 2, I4(), V(0.02f, 1.755f, 0.295f), V(0.175f, 0.11f, 0.082f), hair);
    mb_octa(&mb, 2, I4(), V(-0.225f, 1.72f, 0.29f), V(0.11f, 0.13f, 0.078f), hair);
    mb_octa(&mb, 2, I4(), V(0.225f, 1.72f, 0.29f), V(0.11f, 0.13f, 0.078f), hair);
    const CseVec3 eyePos = V(0, 1.44f, 0.40f);
    add_face(&mb, 2, &eyePos, 0.079f, 0.103f, 0.403f, 0.17f, 0x1A1D3A, accentLight, skin, 0.39f);
    mb_octa(&mb, 2, I4(), V(0, 1.32f, 0.415f), V(0.055f, 0.021f, 0.02f), 0x6C3455);
    mb_octa(&mb, 2, I4(), V(0.046f, 1.305f, 0.423f), V(0.018f, 0.036f, 0.015f), 0xFFFFFFu);

    // Twin daggers.
    m->pivots[7] = handR;
    const CseMat4 daggerR = cse_mat4_mul(T4(handR.x, handR.y, handR.z), cse_mat4_mul(RZ(-0.12f), RX(0.12f)));
    add_blade(&mb, 7, daggerR, 0.36f, 0.085f, steel, gold, 0x2B2B4C);
    const CseMat4 daggerL = cse_mat4_mul(T4(handL.x, handL.y, handL.z), cse_mat4_mul(RZ(0.20f), RX(0.10f)));
    add_blade(&mb, 3, daggerL, 0.35f, 0.08f, steel, gold, 0x2B2B4C);
}

static void build_slime(CseCharacterModel *m, uint32_t accent)
{
    ModelBuilder mb = { m, false };
    standard_pivots(m);
    m->pivots[0] = V(0, 0, 0);
    m->pivots[1] = V(0, 0.26f, 0);
    m->pivots[2] = V(0, 0.62f, 0);
    m->pivots[3] = V(-0.36f, 0.48f, 0.08f);
    m->pivots[4] = V(0.36f, 0.48f, 0.08f);
    m->pivots[5] = V(0, 0.10f, 0);
    m->pivots[6] = V(0, 0.10f, 0);
    m->pivots[7] = m->pivots[4];
    m->pivots[8] = V(0, 0.5f, -0.1f);
    const uint32_t dark = mixc(accent, 0x151B40, 0.26f), light = lightenc(accent, 0.38f);
    const uint32_t belly = lightenc(accent, 0.58f), pink = 0xFF9EBE;
    mb_sphere(&mb, 1, I4(), V(-0.39f, 0.215f, 0.12f), V(0.255f, 0.195f, 0.25f), 9, 4, dark);
    mb_sphere(&mb, 1, I4(), V(0.38f, 0.22f, 0.10f), V(0.26f, 0.20f, 0.25f), 9, 4, dark);
    mb_sphere(&mb, 1, I4(), V(0, 0.54f, 0), V(0.585f, 0.48f, 0.54f), 11, 6, accent);
    mb_sphere(&mb, 1, I4(), V(0, 0.43f, 0.32f), V(0.32f, 0.27f, 0.27f), 10, 5, belly);
    mb_sphere(&mb, 2, I4(), V(0.05f, 0.935f, -0.075f), V(0.235f, 0.19f, 0.215f), 9, 4, light);
    // Eyes and expression on head bone.
    for (int side = -1; side <= 1; side += 2) {
        const float x = (float)side * 0.185f;
        mb_sphere(&mb, 2, I4(), V(x, 0.66f, 0.483f), V(0.086f, 0.122f, 0.048f), 7, 3, 0x172040);
        mb_sphere(&mb, 2, I4(), V(x, 0.638f, 0.511f), V(0.046f, 0.059f, 0.022f), 6, 2, lightenc(accent, 0.66f));
        mb_octa(&mb, 2, I4(), V(x - (float)side * 0.027f, 0.70f, 0.526f), V(0.033f, 0.043f, 0.018f), 0xFFFFFFu);
        mb_octa(&mb, 2, I4(), V(x + (float)side * 0.02f, 0.619f, 0.525f), V(0.016f, 0.02f, 0.011f), 0xF2FCFFu);
        mb_octa(&mb, 2, I4(), V((float)side * 0.37f, 0.525f, 0.43f), V(0.08f, 0.045f, 0.026f), pink);
    }
    mb_octa(&mb, 2, I4(), V(0, 0.505f, 0.586f), V(0.052f, 0.033f, 0.022f), 0x5B2A51u);
    // Tiny bubbles floating around the slime.
    mb_sphere(&mb, 2, I4(), V(-0.47f, 1.01f, -0.04f), V(0.09f, 0.11f, 0.09f), 7, 3, light);
    mb_sphere(&mb, 2, I4(), V(0.46f, 1.09f, 0.0f), V(0.065f, 0.08f, 0.065f), 7, 3, belly);
    mb_sphere(&mb, 2, I4(), V(0.29f, 1.19f, -0.03f), V(0.045f, 0.055f, 0.045f), 6, 3, light);
    // Sprout.
    const uint32_t gold = 0xFFD36A, leaf = lightenc(mixc(accent, 0x4CD98A, 0.45f), 0.16f);
    mb_frustum(&mb, 2, I4(), V(0.05f, 1.04f, -0.02f), 0.036f, 0.028f, 0.17f, 6, gold, 0);
    mb_octa(&mb, 2, cse_mat4_mul(T4(0.05f, 1.20f, -0.02f), RZ(0.48f)), V(-0.12f, 0, 0), V(0.145f, 0.065f, 0.045f), leaf);
    mb_octa(&mb, 2, cse_mat4_mul(T4(0.05f, 1.20f, -0.02f), RZ(-0.48f)), V(0.12f, 0, 0), V(0.145f, 0.065f, 0.045f), leaf);
    // Stubby arms.
    for (int side = -1; side <= 1; side += 2) {
        const int bone = side < 0 ? 3 : 4;
        mb_sphere(&mb, bone, I4(), V((float)side * 0.54f, 0.445f, 0.12f), V(0.15f, 0.125f, 0.135f), 8, 4, accent);
    }
}

static void build_golem(CseCharacterModel *m, uint32_t accent)
{
    ModelBuilder mb = { m, false };
    standard_pivots(m);
    m->pivots[0] = V(0, 0, 0);
    m->pivots[1] = V(0, 0.58f, 0);
    m->pivots[2] = V(0, 1.24f, 0);
    m->pivots[3] = V(-0.62f, 1.08f, 0);
    m->pivots[4] = V(0.62f, 1.08f, 0);
    m->pivots[5] = V(-0.27f, 0.50f, 0);
    m->pivots[6] = V(0.27f, 0.50f, 0);
    m->pivots[7] = V(0.68f, 0.72f, 0.10f);
    m->pivots[8] = V(0, 1.02f, -0.22f);
    const uint32_t stone = mixc(0x56537A, accent, 0.12f), stoneDark = mixc(0x302F55, accent, 0.08f);
    const uint32_t stoneLight = mixc(stone, 0xCDD6F5, 0.22f), gold = 0xFFD36A;
    const uint32_t core = lightenc(accent, 0.25f), coreHot = lightenc(accent, 0.68f);
    for (int side = -1; side <= 1; side += 2) {
        const int bone = side < 0 ? 5 : 6;
        const CseVec3 hip = m->pivots[bone];
        const CseMat4 legPart = T4(hip.x, hip.y, hip.z);
        mb_frustum(&mb, bone, legPart, V(0, -0.45f, 0), 0.16f, 0.22f, 0.45f, 7, stoneDark, stoneDark);
        mb_box(&mb, bone, legPart, V(0, -0.40f, 0.09f), V(0.35f, 0.22f, 0.43f), stone);
        mb_octa(&mb, bone, legPart, V(0, -0.37f, 0.30f), V(0.10f, 0.075f, 0.035f), accent);
    }
    mb_sphere(&mb, 1, I4(), V(0, 0.87f, 0), V(0.54f, 0.48f, 0.40f), 9, 5, stone);
    mb_sphere(&mb, 1, I4(), V(0, 1.12f, -0.18f), V(0.42f, 0.30f, 0.28f), 8, 4, stoneDark);
    mb_frustum(&mb, 1, I4(), V(0, 0.50f, 0), 0.34f, 0.40f, 0.14f, 8, stoneDark, stoneDark);
    mb_box(&mb, 1, I4(), V(0, 0.575f, 0.355f), V(0.56f, 0.075f, 0.085f), gold);
    // Layered rune core.
    mb_octa(&mb, 1, I4(), V(0, 0.90f, 0.34f), V(0.27f, 0.30f, 0.08f), gold);
    mb_octa(&mb, 1, I4(), V(0, 0.90f, 0.36f), V(0.222f, 0.255f, 0.075f), stoneDark);
    mb_octa(&mb, 1, I4(), V(0, 0.90f, 0.388f), V(0.155f, 0.20f, 0.10f), core);
    mb_octa(&mb, 1, I4(), V(0, 0.90f, 0.458f), V(0.075f, 0.11f, 0.04f), coreHot);
    // Floating rune shards around shoulders/back.
    mb_octa(&mb, 1, I4(), V(-0.49f, 1.55f, -0.22f), V(0.095f, 0.16f, 0.08f), core);
    mb_octa(&mb, 1, I4(), V(0.48f, 1.55f, -0.22f), V(0.095f, 0.16f, 0.08f), core);
    mb_octa(&mb, 1, I4(), V(0.02f, 1.85f, -0.15f), V(0.11f, 0.18f, 0.09f), accent);
    mb_octa(&mb, 1, I4(), V(-0.30f, 1.77f, -0.24f), V(0.07f, 0.11f, 0.06f), gold);

    CseVec3 handR = m->pivots[7];
    for (int side = -1; side <= 1; side += 2) {
        const int bone = side < 0 ? 3 : 4;
        const CseVec3 pivot = m->pivots[bone];
        mb_sphere(&mb, bone, I4(), V(pivot.x + (float)side * 0.035f, pivot.y + 0.015f, 0), V(0.31f, 0.27f, 0.31f), 8, 4, stoneDark);
        mb_octa(&mb, bone, I4(), V(pivot.x + (float)side * 0.13f, pivot.y + 0.04f, 0.255f), V(0.085f, 0.11f, 0.045f), core);
        const CseMat4 armPart = cse_mat4_mul(T4(pivot.x, pivot.y, pivot.z), cse_mat4_mul(RZ((float)side * 0.12f), RX(side > 0 ? -0.14f : 0.04f)));
        mb_frustum(&mb, bone, armPart, V(0, -0.50f, 0), 0.17f, 0.215f, 0.50f, 8, stone, stoneDark);
        mb_frustum(&mb, bone, armPart, V(0, -0.36f, 0), 0.226f, 0.226f, 0.082f, 8, gold, gold);
        mb_sphere(&mb, bone, armPart, V(0, -0.55f, 0), V(0.25f, 0.22f, 0.25f), 8, 4, stoneDark);
        mb_octa(&mb, bone, armPart, V(0, -0.55f, 0.235f), V(0.10f, 0.085f, 0.04f), accent);
        if (side > 0) handR = cse_mat4_transform_point(armPart, V(0, -0.57f, 0));
    }

    // Head.
    mb_sphere(&mb, 2, I4(), V(0, 1.48f, 0.03f), V(0.33f, 0.28f, 0.30f), 8, 5, stoneLight);
    mb_box(&mb, 2, I4(), V(0, 1.63f, 0.21f), V(0.48f, 0.095f, 0.25f), stoneDark);
    mb_octa(&mb, 2, I4(), V(-0.24f, 1.77f, 0.0f), V(0.11f, 0.17f, 0.13f), stoneDark);
    mb_octa(&mb, 2, I4(), V(0.24f, 1.77f, 0.0f), V(0.11f, 0.17f, 0.13f), stoneDark);
    for (int side = -1; side <= 1; side += 2) {
        mb_sphere(&mb, 2, I4(), V((float)side * 0.13f, 1.495f, 0.292f), V(0.064f, 0.078f, 0.036f), 7, 3, coreHot);
        mb_octa(&mb, 2, I4(), V((float)side * 0.13f - (float)side * 0.014f, 1.51f, 0.326f), V(0.022f, 0.03f, 0.015f), 0xFFFFFFu);
    }
    mb_box(&mb, 2, I4(), V(0, 1.375f, 0.292f), V(0.26f, 0.05f, 0.06f), 0x1A1B36u);
    mb_octa(&mb, 2, I4(), V(0, 1.655f, 0.228f), V(0.075f, 0.085f, 0.04f), accent);

    // Rune hammer attached to the right hand.
    m->pivots[7] = handR;
    const CseMat4 hammerPart = cse_mat4_mul(T4(handR.x, handR.y, handR.z), cse_mat4_mul(RZ(-0.05f), RX(-0.15f)));
    mb_octa(&mb, 7, hammerPart, V(0, -0.20f, 0), V(0.075f, 0.065f, 0.075f), gold);
    mb_frustum(&mb, 7, hammerPart, V(0, -0.18f, 0), 0.048f, 0.048f, 1.04f, 7, 0x4D3B59u, 0x4D3B59u);
    mb_frustum(&mb, 7, hammerPart, V(0, 0.22f, 0), 0.06f, 0.06f, 0.075f, 7, gold, gold);
    mb_box(&mb, 7, hammerPart, V(0, 0.82f, 0), V(0.55f, 0.33f, 0.36f), stoneLight);
    mb_box(&mb, 7, hammerPart, V(0, 0.82f, 0), V(0.575f, 0.085f, 0.385f), gold);
    mb_octa(&mb, 7, hammerPart, V(0, 0.82f, 0.195f), V(0.18f, 0.13f, 0.035f), core);
    mb_octa(&mb, 7, hammerPart, V(0, 0.82f, -0.195f), V(0.18f, 0.13f, 0.035f), core);
}

bool cse_model_build(CseCharacterModel *model, const CseActorDef *actor)
{
    if (model == NULL || actor == NULL) return false;
    memset(model, 0, sizeof(*model));
    model->style = cse_anim_style_from_name(actor->anim);
    model->boneCount = CSE_MAX_BONES;
    standard_pivots(model);
    switch (model->style) {
        case CSE_ANIM_CAST: build_mage(model, actor->color ? actor->color : 0x8F7DFF); break;
        case CSE_ANIM_GUARD: build_knight(model, actor->color ? actor->color : 0xFF9F68); break;
        case CSE_ANIM_SCOUT: build_rogue(model, actor->color ? actor->color : 0x50E38A); break;
        case CSE_ANIM_SLIME: build_slime(model, actor->color ? actor->color : 0x7DF4D1); break;
        case CSE_ANIM_GOLEM: build_golem(model, actor->color ? actor->color : 0xFFC857); break;
        case CSE_ANIM_HERO:
        default: build_hero(model, actor->color ? actor->color : 0x36E4D2); break;
    }
    return model->mesh.vertexCount > 0 && model->mesh.faceCount > 0;
}
