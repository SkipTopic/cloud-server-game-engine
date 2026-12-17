#include "cse_math.h"

#include <string.h>

CseMat4 cse_mat4_identity(void)
{
    CseMat4 r;
    memset(&r, 0, sizeof(r));
    r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1.0f;
    return r;
}

CseMat4 cse_mat4_mul(CseMat4 left, CseMat4 right)
{
    CseMat4 r;
    for (int c = 0; c < 4; c++) {
        for (int row = 0; row < 4; row++) {
            float sum = 0.0f;
            for (int k = 0; k < 4; k++) sum += left.m[k * 4 + row] * right.m[c * 4 + k];
            r.m[c * 4 + row] = sum;
        }
    }
    return r;
}

CseMat4 cse_mat4_translate(float x, float y, float z)
{
    CseMat4 r = cse_mat4_identity();
    r.m[12] = x;
    r.m[13] = y;
    r.m[14] = z;
    return r;
}

CseMat4 cse_mat4_scale(float x, float y, float z)
{
    CseMat4 r = cse_mat4_identity();
    r.m[0] = x;
    r.m[5] = y;
    r.m[10] = z;
    return r;
}

CseMat4 cse_mat4_rotate_x(float radians)
{
    CseMat4 r = cse_mat4_identity();
    const float c = cosf(radians), s = sinf(radians);
    r.m[5] = c;  r.m[9] = -s;
    r.m[6] = s;  r.m[10] = c;
    return r;
}

CseMat4 cse_mat4_rotate_y(float radians)
{
    CseMat4 r = cse_mat4_identity();
    const float c = cosf(radians), s = sinf(radians);
    r.m[0] = c;   r.m[8] = s;
    r.m[2] = -s;  r.m[10] = c;
    return r;
}

CseMat4 cse_mat4_rotate_z(float radians)
{
    CseMat4 r = cse_mat4_identity();
    const float c = cosf(radians), s = sinf(radians);
    r.m[0] = c;  r.m[4] = -s;
    r.m[1] = s;  r.m[5] = c;
    return r;
}

CseMat4 cse_mat4_about_pivot(float px, float py, float pz, CseMat4 rotation)
{
    return cse_mat4_mul(cse_mat4_translate(px, py, pz),
           cse_mat4_mul(rotation, cse_mat4_translate(-px, -py, -pz)));
}

CseVec3 cse_mat4_transform_point(CseMat4 m, CseVec3 p)
{
    return cse_v3(
        m.m[0] * p.x + m.m[4] * p.y + m.m[8] * p.z + m.m[12],
        m.m[1] * p.x + m.m[5] * p.y + m.m[9] * p.z + m.m[13],
        m.m[2] * p.x + m.m[6] * p.y + m.m[10] * p.z + m.m[14]);
}

CseVec3 cse_mat4_transform_direction(CseMat4 m, CseVec3 d)
{
    return cse_v3(
        m.m[0] * d.x + m.m[4] * d.y + m.m[8] * d.z,
        m.m[1] * d.x + m.m[5] * d.y + m.m[9] * d.z,
        m.m[2] * d.x + m.m[6] * d.y + m.m[10] * d.z);
}

void cse_camera_init(CseCamera *camera, const CseCameraDef *def, int width, int height)
{
    memset(camera, 0, sizeof(*camera));
    camera->def = *def;
    camera->width = width;
    camera->height = height;
    camera->sinYaw = sinf(def->yawDeg * CSE_DEG2RAD);
    camera->cosYaw = cosf(def->yawDeg * CSE_DEG2RAD);
    camera->sinPitch = sinf(def->pitchDeg * CSE_DEG2RAD);
    camera->cosPitch = cosf(def->pitchDeg * CSE_DEG2RAD);
    camera->viewToCamera = cse_v3(camera->sinYaw * camera->cosPitch, camera->sinPitch,
                                  camera->cosYaw * camera->cosPitch);
}

void cse_camera_project(const CseCamera *camera, float x, float y, float z, float *sx, float *sy, float *depth)
{
    const float u = x * camera->cosYaw - z * camera->sinYaw;
    const float v = x * camera->sinYaw + z * camera->cosYaw;
    if (sx != NULL) *sx = camera->def.originX + camera->def.scale * u;
    if (sy != NULL) *sy = camera->def.originY + camera->def.scale * (camera->sinPitch * v - camera->cosPitch * y);
    if (depth != NULL) {
        const float viewDepth = -(v * camera->cosPitch + y * camera->sinPitch);
        *depth = 0.5f + viewDepth * camera->def.depthScale;
    }
}

bool cse_camera_unproject_ground(const CseCamera *camera, float sx, float sy, float *wx, float *wz)
{
    if (camera->def.scale <= 0.0f || camera->sinPitch <= 0.0001f) return false;
    const float u = (sx - camera->def.originX) / camera->def.scale;
    const float v = (sy - camera->def.originY) / (camera->def.scale * camera->sinPitch);
    if (wx != NULL) *wx = u * camera->cosYaw + v * camera->sinYaw;
    if (wz != NULL) *wz = -u * camera->sinYaw + v * camera->cosYaw;
    return true;
}

float cse_camera_ground_pixels_per_unit(const CseCamera *camera)
{
    // Geometric mean of the two principal ground scales; good enough for anti-aliasing widths.
    return camera->def.scale * sqrtf(0.5f * (1.0f + camera->sinPitch * camera->sinPitch));
}
