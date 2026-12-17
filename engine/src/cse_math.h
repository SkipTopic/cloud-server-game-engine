#ifndef CSE_MATH_H
#define CSE_MATH_H

#include <math.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef CSE_PI
#define CSE_PI 3.14159265358979323846f
#endif
#define CSE_DEG2RAD (CSE_PI / 180.0f)

typedef struct CseVec2 {
    float x, y;
} CseVec2;

typedef struct CseVec3 {
    float x, y, z;
} CseVec3;

// Column-major 4x4 matrix, compatible with the usual OpenGL layout.
typedef struct CseMat4 {
    float m[16];
} CseMat4;

static inline CseVec3 cse_v3(float x, float y, float z)
{
    CseVec3 v = { x, y, z };
    return v;
}

static inline CseVec3 cse_v3_add(CseVec3 a, CseVec3 b) { return cse_v3(a.x + b.x, a.y + b.y, a.z + b.z); }
static inline CseVec3 cse_v3_sub(CseVec3 a, CseVec3 b) { return cse_v3(a.x - b.x, a.y - b.y, a.z - b.z); }
static inline CseVec3 cse_v3_scale(CseVec3 v, float s) { return cse_v3(v.x * s, v.y * s, v.z * s); }
static inline float cse_v3_dot(CseVec3 a, CseVec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline CseVec3 cse_v3_cross(CseVec3 a, CseVec3 b)
{
    return cse_v3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}
static inline float cse_v3_len(CseVec3 v) { return sqrtf(cse_v3_dot(v, v)); }
static inline CseVec3 cse_v3_normalize(CseVec3 v)
{
    const float len = cse_v3_len(v);
    return (len > 1e-8f) ? cse_v3_scale(v, 1.0f / len) : cse_v3(0.0f, 1.0f, 0.0f);
}

CseMat4 cse_mat4_identity(void);
CseMat4 cse_mat4_mul(CseMat4 left, CseMat4 right);
CseMat4 cse_mat4_translate(float x, float y, float z);
CseMat4 cse_mat4_scale(float x, float y, float z);
CseMat4 cse_mat4_rotate_x(float radians);
CseMat4 cse_mat4_rotate_y(float radians);
CseMat4 cse_mat4_rotate_z(float radians);
CseMat4 cse_mat4_about_pivot(float px, float py, float pz, CseMat4 rotation);
CseVec3 cse_mat4_transform_point(CseMat4 m, CseVec3 p);
CseVec3 cse_mat4_transform_direction(CseMat4 m, CseVec3 d);

typedef struct CseCameraDef {
    float yawDeg;
    float pitchDeg;
    float scale;        // Logical screen pixels per world unit
    float originX;
    float originY;
    float arenaRadius;
    float depthScale;
} CseCameraDef;

typedef struct CseCamera {
    CseCameraDef def;
    int width;
    int height;
    float sinYaw, cosYaw;
    float sinPitch, cosPitch;
    CseVec3 viewToCamera; // Unit vector from scene towards camera
} CseCamera;

void cse_camera_init(CseCamera *camera, const CseCameraDef *def, int width, int height);
void cse_camera_project(const CseCamera *camera, float x, float y, float z, float *sx, float *sy, float *depth);
bool cse_camera_unproject_ground(const CseCamera *camera, float sx, float sy, float *wx, float *wz);
float cse_camera_ground_pixels_per_unit(const CseCamera *camera);

#ifdef __cplusplus
}
#endif

#endif
