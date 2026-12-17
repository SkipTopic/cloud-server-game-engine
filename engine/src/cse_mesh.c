#include "cse_mesh.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static inline float clamp01f(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }
static inline float smooth01(float e0, float e1, float x)
{
    const float t = clamp01f((x - e0) / (e1 - e0));
    return t * t * (3.0f - 2.0f * t);
}

bool cse_batch_init(CseTriBatch *batch, int initialCapacity)
{
    if (batch == NULL || initialCapacity < 16) return false;
    memset(batch, 0, sizeof(*batch));
    batch->items = (CseScreenTri *)malloc((size_t)initialCapacity * sizeof(CseScreenTri));
    if (batch->items == NULL) return false;
    batch->capacity = initialCapacity;
    batch->count = 0;
    return true;
}

void cse_batch_clear(CseTriBatch *batch)
{
    if (batch != NULL) batch->count = 0;
}

void cse_batch_free(CseTriBatch *batch)
{
    if (batch == NULL) return;
    free(batch->items);
    memset(batch, 0, sizeof(*batch));
}

bool cse_batch_push(CseTriBatch *batch, const CseScreenTri *tri)
{
    if (batch == NULL || tri == NULL) return false;
    if (batch->count >= batch->capacity) {
        const int next = (batch->capacity <= 0) ? 1024 : batch->capacity * 2;
        CseScreenTri *grown = (CseScreenTri *)realloc(batch->items, (size_t)next * sizeof(CseScreenTri));
        if (grown == NULL) return false;
        batch->items = grown;
        batch->capacity = next;
    }
    batch->items[batch->count++] = *tri;
    return true;
}

CseAnimStyle cse_anim_style_from_name(const char *name)
{
    if (name == NULL) return CSE_ANIM_HERO;
    if (strcmp(name, "hero") == 0) return CSE_ANIM_HERO;
    if (strcmp(name, "loop_cast") == 0) return CSE_ANIM_CAST;
    if (strcmp(name, "loop_guard") == 0) return CSE_ANIM_GUARD;
    if (strcmp(name, "loop_scout") == 0) return CSE_ANIM_SCOUT;
    if (strcmp(name, "loop_slime") == 0) return CSE_ANIM_SLIME;
    if (strcmp(name, "loop_golem") == 0) return CSE_ANIM_GOLEM;
    return CSE_ANIM_HERO;
}

void cse_model_destroy(CseCharacterModel *model)
{
    if (model == NULL) return;
    free(model->mesh.vertices);
    free(model->mesh.faces);
    memset(model, 0, sizeof(*model));
}

static inline CseVec3 shade_light(void)
{
    const float x = -0.36f, y = 0.82f, z = 0.45f;
    const float inv = 1.0f / sqrtf(x * x + y * y + z * z);
    return cse_v3(x * inv, y * inv, z * inv);
}

void cse_model_emit(const CseCharacterModel *model, const CseMat4 bones[CSE_MAX_BONES],
                    const CseCamera *camera, CseTriBatch *batch)
{
    if (model == NULL || bones == NULL || camera == NULL || batch == NULL) return;
    const CseSkinnedMesh *mesh = &model->mesh;
    for (int f = 0; f < mesh->faceCount; f++) {
        const CseTriIndex idx = mesh->faces[f];
        const CseSkinVertex *va = &mesh->vertices[idx.a];
        const CseSkinVertex *vb = &mesh->vertices[idx.b];
        const CseSkinVertex *vc = &mesh->vertices[idx.c];
        const CseSkinVertex *src[3] = { va, vb, vc };
        CseVec3 p[3];
        for (int k = 0; k < 3; k++) {
            const CseSkinVertex *v = src[k];
            const CseVec3 local = cse_v3(v->x, v->y, v->z);
            p[k] = cse_mat4_transform_point(bones[v->bone0], local);
            if (v->bone1 != CSE_NO_BONE && v->bone1Weight > 0.001f) {
                const CseVec3 other = cse_mat4_transform_point(bones[v->bone1], local);
                const float w = clamp01f(v->bone1Weight);
                p[k] = cse_v3(p[k].x + (other.x - p[k].x) * w,
                              p[k].y + (other.y - p[k].y) * w,
                              p[k].z + (other.z - p[k].z) * w);
            }
        }
        const CseVec3 normal = cse_v3_cross(cse_v3_sub(p[1], p[0]), cse_v3_sub(p[2], p[0]));
        if (cse_v3_dot(normal, camera->viewToCamera) <= 0.0f) continue;
        float sx[3], sy[3], sz[3];
        float minX = 1e9f, maxX = -1e9f, minY = 1e9f, maxY = -1e9f;
        for (int k = 0; k < 3; k++) {
            cse_camera_project(camera, p[k].x, p[k].y, p[k].z, &sx[k], &sy[k], &sz[k]);
            minX = fminf(minX, sx[k]); maxX = fmaxf(maxX, sx[k]);
            minY = fminf(minY, sy[k]); maxY = fmaxf(maxY, sy[k]);
        }
        if (maxX < 0.0f || minX > (float)camera->width || maxY < 0.0f || minY > (float)camera->height) continue;
        CseScreenTri tri;
        tri.x0 = sx[0]; tri.y0 = sy[0]; tri.z0 = sz[0];
        tri.x1 = sx[1]; tri.y1 = sy[1]; tri.z1 = sz[1];
        tri.x2 = sx[2]; tri.y2 = sy[2]; tri.z2 = sz[2];
        tri.color = cse_rgb565_from_rgb(((uint32_t)va->r << 16) | ((uint32_t)va->g << 8) | va->b);
        tri.reserved = 0;
        if (!cse_batch_push(batch, &tri)) return;
    }
}

void cse_model_pose(const CseCharacterModel *model, const CsePoseInput *in, CseMat4 bones[CSE_MAX_BONES])
{
    if (model == NULL || in == NULL || bones == NULL) return;
    const float t = in->time;
    const float ph = in->phase;
    const float move = clamp01f(in->moveSpeed);
    const float atk = clamp01f(in->attackPhase);
    float bob = 0.0f;
    float torsoX = 0.0f, torsoY = 0.0f, torsoZ = 0.0f;
    float headX = 0.0f, headY = 0.0f, headZ = 0.0f;
    float armLx = 0.0f, armLz = 0.0f, armRx = 0.0f, armRz = 0.0f;
    float legLx = 0.0f, legRx = 0.0f;
    float weaponX = 0.0f, weaponZ = 0.0f;
    float capeX = 0.0f, capeZ = 0.0f;
    float rootSx = 1.0f, rootSy = 1.0f, rootSz = 1.0f;

    switch (model->style) {
        case CSE_ANIM_HERO: {
            const float breath = sinf(t * 2.2f + ph);
            const float walk = move;
            const float sw = sinf(t * 9.0f + ph) * walk;
            bob = (walk > 0.05f ? fabsf(sinf(t * 9.0f + ph)) * 0.055f * walk : 0.025f * breath);
            torsoX = 0.07f * walk + 0.025f * breath;
            torsoZ = 0.035f * sinf(t * 2.2f + ph + 0.5f) * (0.5f + 0.5f * walk);
            headX = -0.025f * breath;
            headZ = 0.03f * sinf(t * 1.7f + ph);
            headY = 0.06f * sinf(t * 0.9f + ph);
            legLx = sw * 0.60f;
            legRx = -sw * 0.60f;
            armLx = -sw * 0.42f + 0.05f * breath;
            armRx = sw * 0.42f + 0.06f * breath;
            armLz = -0.06f;
            armRz = 0.05f;
            capeX = 0.10f * walk + 0.055f * sinf(t * 3.1f + ph);
            capeZ = 0.08f * sinf(t * 2.3f + ph) * (0.35f + walk);
            if (atk > 0.0f) {
                const float windup = smooth01(0.0f, 0.20f, atk) * (1.0f - smooth01(0.20f, 0.38f, atk));
                const float swing = smooth01(0.20f, 0.46f, atk) * (1.0f - smooth01(0.64f, 0.97f, atk));
                armRx += -0.30f - 1.75f * windup + 2.15f * swing;
                armRz += 0.25f + 0.42f * swing - 0.18f * windup;
                armLx += -0.22f * swing - 0.10f * windup;
                armLz += -0.10f * swing;
                torsoY += -0.38f * windup + 0.56f * swing;
                torsoX += -0.10f * windup + 0.20f * swing;
                headY += 0.26f * swing - 0.12f * windup;
                weaponX += -0.25f * windup + 0.45f * swing;
                weaponZ += -0.30f * swing;
                capeX += 0.12f * windup + 0.22f * swing;
                bob += 0.045f * sinf(atk * CSE_PI);
            }
        } break;
        case CSE_ANIM_CAST: {
            const float c = fmodf(t + ph * 0.8f, 2.8f) / 2.8f;
            const float cast = smooth01(0.04f, 0.27f, c) * (1.0f - smooth01(0.55f, 0.88f, c));
            bob = 0.028f * sinf(t * 2.0f + ph) + 0.05f * cast;
            torsoX = -0.07f * cast + 0.03f * sinf(t * 1.7f + ph);
            torsoZ = 0.05f * sinf(t * 1.3f + ph);
            torsoY = 0.08f * sinf(t * 1.1f + ph) + 0.14f * cast;
            headX = -0.07f * cast + 0.035f * sinf(t * 1.9f + ph);
            headZ = 0.06f * sinf(t * 1.0f + ph);
            armRx = -0.08f - 1.95f * cast + 0.08f * sinf(t * 2.3f + ph);
            armRz = 0.10f + 0.30f * cast;
            armLx = -0.35f * cast + 0.12f * sinf(t * 1.7f + ph);
            armLz = -0.18f - 0.28f * cast;
            weaponX = sinf(t * 2.6f + ph) * 0.16f + cast * 0.55f;
            weaponZ = 0.30f * sinf(t * 1.5f + ph) * cast;
            capeX = 0.06f * sinf(t * 2.2f + ph);
            capeZ = 0.055f * sinf(t * 1.8f + ph);
            legLx = 0.04f * sinf(t * 1.4f + ph);
            legRx = -legLx;
        } break;
        case CSE_ANIM_GUARD: {
            const float sway = sinf(t * 1.8f + ph);
            const float beat = sinf(t * 2.4f + ph);
            bob = 0.035f * fabsf(beat);
            torsoX = 0.06f + 0.025f * sway;
            torsoY = 0.07f * sway;
            torsoZ = 0.03f * beat;
            headX = -0.035f * sway;
            headY = 0.10f * sway + 0.04f * beat;
            armLx = -0.10f + 0.09f * sinf(t * 2.4f + ph + 0.7f);
            armLz = -0.02f - 0.06f * beat;
            armRx = -0.12f + 0.10f * sinf(t * 2.4f + ph + 0.8f);
            armRz = 0.04f + 0.05f * sway;
            weaponX = -0.05f + 0.10f * beat;
            weaponZ = 0.05f * sway;
            legLx = 0.06f * beat;
            legRx = -0.06f * beat;
            capeX = 0.07f + 0.04f * sinf(t * 2.0f + ph);
            capeZ = 0.045f * sway;
        } break;
        case CSE_ANIM_SCOUT: {
            const float step = sinf(t * 3.0f + ph);
            const float bounce = sinf(t * 6.0f + ph);
            bob = 0.035f * fabsf(step);
            torsoX = 0.19f + 0.025f * bounce;
            torsoY = 0.22f * step + 0.12f * sinf(t * 1.5f + ph);
            torsoZ = 0.08f * step;
            headY = -0.18f * step + 0.12f * sinf(t * 1.2f + ph);
            headX = -0.06f - 0.02f * bounce;
            headZ = 0.04f * step;
            armLx = -0.35f * step + 0.08f * bounce;
            armLz = -0.10f - 0.12f * step;
            armRx = 0.42f * step - 0.08f * bounce;
            armRz = 0.10f + 0.10f * step;
            weaponX = 0.25f * step;
            weaponZ = -0.18f * step;
            legLx = 0.35f * step;
            legRx = -0.30f * step;
            capeX = 0.18f + 0.08f * sinf(t * 4.2f + ph);
            capeZ = 0.15f * sinf(t * 2.8f + ph);
        } break;
        case CSE_ANIM_SLIME: {
            const float q = sinf(t * 3.0f + ph);
            const float air = fabsf(q);
            bob = 0.19f * air;
            rootSy = 1.0f + 0.12f * q;
            rootSx = 1.0f - 0.065f * q;
            rootSz = 1.0f - 0.065f * q;
            torsoZ = 0.09f * sinf(t * 1.5f + ph);
            torsoX = 0.05f * sinf(t * 1.8f + ph);
            headY = 0.10f * sinf(t * 1.2f + ph);
            headZ = -0.12f * torsoZ;
            armLx = 0.25f * sinf(t * 3.0f + ph) * (0.3f + air);
            armRx = -armLx;
            armLz = -0.25f * air;
            armRz = 0.25f * air;
            capeX = 0.04f * sinf(t * 2.4f + ph);
        } break;
        case CSE_ANIM_GOLEM: {
            const float slow = sinf(t * 1.5f + ph);
            const float drift = sinf(t * 0.8f + ph);
            bob = 0.10f + 0.085f * slow;
            torsoX = 0.035f + 0.028f * slow;
            torsoY = 0.11f * drift;
            torsoZ = 0.05f * sinf(t * 0.9f + ph);
            headX = 0.035f * sinf(t * 1.5f + ph + 0.6f);
            headY = -0.15f * drift;
            headZ = 0.05f * sinf(t * 0.9f + ph);
            armLx = 0.15f * sinf(t * 1.5f + ph + 1.6f);
            armLz = -0.05f - 0.055f * slow;
            armRx = -0.17f * sinf(t * 1.5f + ph + 1.6f);
            armRz = 0.05f + 0.035f * slow;
            weaponX = 0.08f * sinf(t * 1.5f + ph + 0.4f);
            weaponZ = 0.06f * drift;
            legLx = 0.09f * sinf(t * 1.5f + ph + 1.0f);
            legRx = -0.07f * sinf(t * 1.5f + ph + 1.0f);
            capeX = 0.035f * sinf(t * 1.2f + ph);
        } break;
        default:
            break;
    }

    const float yaw = in->yawRad;
    const CseMat4 root = cse_mat4_mul(
        cse_mat4_translate(in->worldX, bob, in->worldZ),
        cse_mat4_mul(cse_mat4_rotate_y(yaw),
                     cse_mat4_scale(in->scale * rootSx, in->scale * rootSy, in->scale * rootSz)));
    const CseVec3 *p = model->pivots;
    bones[0] = root;
    bones[1] = cse_mat4_mul(root, cse_mat4_about_pivot(p[1].x, p[1].y, p[1].z,
                  cse_mat4_mul(cse_mat4_rotate_x(torsoX), cse_mat4_mul(cse_mat4_rotate_y(torsoY), cse_mat4_rotate_z(torsoZ)))));
    bones[2] = cse_mat4_mul(bones[1], cse_mat4_about_pivot(p[2].x, p[2].y, p[2].z,
                  cse_mat4_mul(cse_mat4_rotate_x(headX), cse_mat4_mul(cse_mat4_rotate_y(headY), cse_mat4_rotate_z(headZ)))));
    bones[3] = cse_mat4_mul(bones[1], cse_mat4_about_pivot(p[3].x, p[3].y, p[3].z,
                  cse_mat4_mul(cse_mat4_rotate_x(armLx), cse_mat4_rotate_z(armLz))));
    bones[4] = cse_mat4_mul(bones[1], cse_mat4_about_pivot(p[4].x, p[4].y, p[4].z,
                  cse_mat4_mul(cse_mat4_rotate_x(armRx), cse_mat4_rotate_z(armRz))));
    bones[5] = cse_mat4_mul(root, cse_mat4_about_pivot(p[5].x, p[5].y, p[5].z, cse_mat4_rotate_x(legLx)));
    bones[6] = cse_mat4_mul(root, cse_mat4_about_pivot(p[6].x, p[6].y, p[6].z, cse_mat4_rotate_x(legRx)));
    bones[7] = cse_mat4_mul(bones[4], cse_mat4_about_pivot(p[7].x, p[7].y, p[7].z,
                  cse_mat4_mul(cse_mat4_rotate_x(weaponX), cse_mat4_rotate_z(weaponZ))));
    bones[8] = cse_mat4_mul(bones[1], cse_mat4_about_pivot(p[8].x, p[8].y, p[8].z,
                  cse_mat4_mul(cse_mat4_rotate_x(capeX), cse_mat4_rotate_z(capeZ))));
}

static uint32_t lighten_rgb(uint32_t c, float amount)
{
    const float inv = 1.0f - clamp01f(amount);
    const float r = ((c >> 16) & 255) * inv + 255.0f * amount;
    const float g = ((c >> 8) & 255) * inv + 255.0f * amount;
    const float b = (c & 255) * inv + 255.0f * amount;
    return ((uint32_t)CSE_MIN(255, (int)(r + 0.5f)) << 16) |
           ((uint32_t)CSE_MIN(255, (int)(g + 0.5f)) << 8) |
           (uint32_t)CSE_MIN(255, (int)(b + 0.5f));
}

static uint32_t crystal_facet_color(uint32_t base, int facet, float light)
{
    uint32_t c = base;
    if ((facet % 5) == 0) c = lighten_rgb(base, 0.36f);
    else if ((facet % 5) == 2) c = lighten_rgb(base, 0.18f);
    return c;
}

static void emit_prop_triangle(CseTriBatch *batch, const CseCamera *camera, CseVec3 localCenter,
                               CseVec3 la, CseVec3 lb, CseVec3 lc, CseMat4 transform,
                               uint32_t color, bool doubleSided)
{
    CseVec3 n = cse_v3_cross(cse_v3_sub(lb, la), cse_v3_sub(lc, la));
    const CseVec3 centroid = cse_v3_scale(cse_v3_add(cse_v3_add(la, lb), lc), 1.0f / 3.0f);
    if (!doubleSided && cse_v3_dot(n, cse_v3_sub(centroid, localCenter)) < 0.0f) {
        const CseVec3 tmp = lb; lb = lc; lc = tmp;
    }
    const CseVec3 a = cse_mat4_transform_point(transform, la);
    const CseVec3 b = cse_mat4_transform_point(transform, lb);
    const CseVec3 c = cse_mat4_transform_point(transform, lc);
    cse_emit_world_triangle(batch, camera, a, b, c, color, doubleSided, true);
}

static void prop_crystal(CseTriBatch *batch, const CseCamera *camera, const CsePropDef *prop, float time)
{
    const uint32_t color = prop->color ? prop->color : 0x62E8FFu;
    const float bob = sinf(time * 1.7f + prop->phase) * 0.085f;
    const float spin = time * 0.55f + prop->phase * 0.3f;
    const CseMat4 transform = cse_mat4_mul(
        cse_mat4_translate(prop->x, prop->y + bob, prop->z),
        cse_mat4_mul(cse_mat4_rotate_y(spin), cse_mat4_scale(prop->scale, prop->scale, prop->scale)));
    CseVec3 ring[6];
    for (int i = 0; i < 6; i++) {
        const float a = (float)i * (2.0f * CSE_PI / 6.0f);
        const float r = 0.20f * (0.88f + 0.12f * cosf(a * 3.0f + prop->phase));
        ring[i] = cse_v3(cosf(a) * r, 0.03f * sinf(a * 2.0f + prop->phase), sinf(a) * r);
    }
    const CseVec3 top = cse_v3(0.03f, 0.48f, 0.0f);
    const CseVec3 bottom = cse_v3(-0.02f, -0.52f, 0.01f);
    const CseVec3 center = cse_v3(0, 0, 0);
    for (int i = 0; i < 6; i++) {
        const CseVec3 a = ring[i], b = ring[(i + 1) % 6];
        emit_prop_triangle(batch, camera, center, a, b, top, transform, crystal_facet_color(color, i, 1.0f), false);
        emit_prop_triangle(batch, camera, center, b, a, bottom, transform, crystal_facet_color(lighten_rgb(color, 0.07f), i + 2, 1.0f), false);
    }
    // A small satellite shard drifting around each big crystal.
    const float sa = time * 0.9f + prop->phase;
    const CseVec3 shardCenter = cse_v3(cosf(sa) * 0.38f, 0.12f + 0.12f * sinf(time * 2.0f + prop->phase), sinf(sa) * 0.38f);
    const CseVec3 tips[6] = {
        { shardCenter.x, shardCenter.y + 0.14f, shardCenter.z }, { shardCenter.x, shardCenter.y - 0.11f, shardCenter.z },
        { shardCenter.x + 0.065f, shardCenter.y, shardCenter.z }, { shardCenter.x, shardCenter.y, shardCenter.z + 0.065f },
        { shardCenter.x - 0.065f, shardCenter.y, shardCenter.z }, { shardCenter.x, shardCenter.y, shardCenter.z - 0.065f }
    };
    const int faces[8][3] = { {0,2,3},{0,3,4},{0,4,5},{0,5,2},{1,3,2},{1,4,3},{1,5,4},{1,2,5} };
    for (int i = 0; i < 8; i++) {
        emit_prop_triangle(batch, camera, shardCenter, tips[faces[i][0]], tips[faces[i][1]], tips[faces[i][2]],
                           transform, crystal_facet_color(lighten_rgb(color, 0.25f), i, 1.0f), false);
    }
}

static void prop_box(CseTriBatch *batch, const CseCamera *camera, CseMat4 transform, CseVec3 center, CseVec3 size, uint32_t color, bool doubleSided)
{
    const CseVec3 h = cse_v3_scale(size, 0.5f);
    CseVec3 v[8];
    for (int i = 0; i < 8; i++) {
        v[i] = cse_v3(center.x + ((i & 1) ? h.x : -h.x),
                      center.y + ((i & 2) ? h.y : -h.y),
                      center.z + ((i & 4) ? h.z : -h.z));
    }
    const int faces[6][4] = { {0,1,3,2},{4,6,7,5},{0,4,5,1},{2,3,7,6},{0,2,6,4},{1,5,7,3} };
    for (int f = 0; f < 6; f++) {
        const CseVec3 a = v[faces[f][0]], b = v[faces[f][1]], c = v[faces[f][2]], d = v[faces[f][3]];
        emit_prop_triangle(batch, camera, center, a, b, c, transform, color, doubleSided);
        emit_prop_triangle(batch, camera, center, a, c, d, transform, color, doubleSided);
    }
}

static void prop_octa(CseTriBatch *batch, const CseCamera *camera, CseMat4 transform, CseVec3 center, CseVec3 radii, uint32_t color)
{
    const CseVec3 v[6] = {
        { center.x + radii.x, center.y, center.z }, { center.x - radii.x, center.y, center.z },
        { center.x, center.y + radii.y, center.z }, { center.x, center.y - radii.y, center.z },
        { center.x, center.y, center.z + radii.z }, { center.x, center.y, center.z - radii.z }
    };
    const int faces[8][3] = { {0,2,4},{0,4,3},{0,3,5},{0,5,2},{1,4,2},{1,3,4},{1,5,3},{1,2,5} };
    for (int i = 0; i < 8; i++) {
        emit_prop_triangle(batch, camera, center, v[faces[i][0]], v[faces[i][1]], v[faces[i][2]], transform, color, false);
    }
}

static void prop_banner(CseTriBatch *batch, const CseCamera *camera, const CsePropDef *prop, float time)
{
    const uint32_t accent = prop->color ? prop->color : 0x35D8EAu;
    const uint32_t gold = 0xFFD36Au;
    const float s = prop->scale;
    const CseMat4 transform = cse_mat4_mul(
        cse_mat4_translate(prop->x, prop->y, prop->z),
        cse_mat4_mul(cse_mat4_rotate_y(prop->rotDeg * CSE_DEG2RAD), cse_mat4_scale(s, s, s)));
    prop_box(batch, camera, transform, cse_v3(0, 1.02f, 0), cse_v3(0.065f, 2.04f, 0.065f), 0x323A66u, false);
    prop_octa(batch, camera, transform, cse_v3(0, 2.14f, 0), cse_v3(0.11f, 0.16f, 0.11f), gold);
    prop_box(batch, camera, transform, cse_v3(0, 0.06f, 0), cse_v3(0.23f, 0.12f, 0.23f), 0x242A4Du, false);
    prop_box(batch, camera, transform, cse_v3(0.28f, 1.94f, 0), cse_v3(0.62f, 0.055f, 0.055f), 0x4A568Eu, false);

    const int cols = 5, rows = 4;
    const float width = 0.62f, height = 0.88f, topY = 1.92f;
    CseVec3 grid[6][5];
    for (int r = 0; r <= rows; r++) {
        const float v = (float)r / (float)rows;
        for (int c = 0; c <= cols; c++) {
            const float u = (float)c / (float)cols;
            const float wave = sinf(time * 2.6f + prop->phase + u * 4.1f + v * 2.6f) * (0.035f + 0.075f * u);
            const float curl = 0.06f * u * u * sinf(time * 1.8f + prop->phase);
            grid[r][c] = cse_v3(0.04f + u * width, topY - v * height - 0.045f * u * u, wave + curl);
        }
    }
    for (int r = 0; r < rows; r++) {
        for (int c = 0; c < cols; c++) {
            const uint32_t color = (r == rows - 1) ? gold : ((r == 0 && c == cols - 1) ? lighten_rgb(accent, 0.16f) : accent);
            const CseVec3 a = grid[r][c], b = grid[r + 1][c], cc = grid[r + 1][c + 1], d = grid[r][c + 1];
            const CseVec3 localCenter = cse_v3(0.28f, 1.4f, -1.0f);
            emit_prop_triangle(batch, camera, localCenter, a, b, cc, transform, color, true);
            emit_prop_triangle(batch, camera, localCenter, a, cc, d, transform, color, true);
        }
    }
    // Embroidered diamond ridge on the cloth face.
    const CseVec3 emblem = cse_v3(0.38f, 1.39f, 0.105f + 0.04f * sinf(time * 2.6f + prop->phase + 2.6f));
    emit_prop_triangle(batch, camera, cse_v3(0.28f, 1.4f, -1.0f), emblem, cse_v3(emblem.x + 0.10f, emblem.y, emblem.z + 0.02f), cse_v3(emblem.x, emblem.y + 0.18f, emblem.z + 0.02f), transform, gold, true);
    emit_prop_triangle(batch, camera, cse_v3(0.28f, 1.4f, -1.0f), emblem, cse_v3(emblem.x, emblem.y + 0.18f, emblem.z + 0.02f), cse_v3(emblem.x - 0.10f, emblem.y, emblem.z + 0.02f), transform, gold, true);
    emit_prop_triangle(batch, camera, cse_v3(0.28f, 1.4f, -1.0f), emblem, cse_v3(emblem.x - 0.10f, emblem.y, emblem.z + 0.02f), cse_v3(emblem.x, emblem.y - 0.18f, emblem.z + 0.02f), transform, gold, true);
    emit_prop_triangle(batch, camera, cse_v3(0.28f, 1.4f, -1.0f), emblem, cse_v3(emblem.x, emblem.y - 0.18f, emblem.z + 0.02f), cse_v3(emblem.x + 0.10f, emblem.y, emblem.z + 0.02f), transform, gold, true);
}

void cse_prop_emit(const CsePropDef *prop, const CseCamera *camera, float time, CseTriBatch *batch)
{
    if (prop == NULL || camera == NULL || batch == NULL) return;
    if (strcmp(prop->kind, "crystal") == 0) {
        prop_crystal(batch, camera, prop, time);
    } else if (strcmp(prop->kind, "banner") == 0) {
        prop_banner(batch, camera, prop, time);
    }
}

void cse_emit_world_triangle(CseTriBatch *batch, const CseCamera *camera, CseVec3 p0, CseVec3 p1, CseVec3 p2,
                             uint32_t color, bool doubleSided, bool useBakedShade)
{
    if (batch == NULL || camera == NULL) return;
    CseVec3 normal = cse_v3_cross(cse_v3_sub(p1, p0), cse_v3_sub(p2, p0));
    const float len = cse_v3_len(normal);
    if (len < 1e-7f) return;
    normal = cse_v3_scale(normal, 1.0f / len);
    const float facing = cse_v3_dot(normal, camera->viewToCamera);
    if (!doubleSided && facing <= 0.0f) return;
    if (useBakedShade) {
        const float ndl = fabsf(cse_v3_dot(normal, shade_light()));
        const float bright = 0.68f + 0.42f * ndl + 0.08f * fabsf(normal.y);
        const int r = CSE_MIN(255, (int)((float)((color >> 16) & 255) * bright + 0.5f));
        const int g = CSE_MIN(255, (int)((float)((color >> 8) & 255) * bright + 0.5f));
        const int b = CSE_MIN(255, (int)((float)(color & 255) * bright + 0.5f));
        color = ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
    }
    float sx[3], sy[3], sz[3];
    const CseVec3 pts[3] = { p0, p1, p2 };
    float minX = 1e9f, maxX = -1e9f, minY = 1e9f, maxY = -1e9f;
    for (int i = 0; i < 3; i++) {
        cse_camera_project(camera, pts[i].x, pts[i].y, pts[i].z, &sx[i], &sy[i], &sz[i]);
        minX = fminf(minX, sx[i]); maxX = fmaxf(maxX, sx[i]);
        minY = fminf(minY, sy[i]); maxY = fmaxf(maxY, sy[i]);
    }
    if (maxX < 0.0f || minX > (float)camera->width || maxY < 0.0f || minY > (float)camera->height) return;
    CseScreenTri tri;
    tri.x0 = sx[0]; tri.y0 = sy[0]; tri.z0 = sz[0];
    tri.x1 = sx[1]; tri.y1 = sy[1]; tri.z1 = sz[1];
    tri.x2 = sx[2]; tri.y2 = sy[2]; tri.z2 = sz[2];
    tri.color = cse_rgb565_from_rgb(color);
    tri.reserved = 0;
    (void)cse_batch_push(batch, &tri);
}
