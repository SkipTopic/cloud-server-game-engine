#ifndef CSE_MESH_H
#define CSE_MESH_H

#include "cse_common.h"
#include "cse_data.h"
#include "cse_raster.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CSE_MAX_BONES 9
#define CSE_NO_BONE   255

typedef struct CseTriBatch {
    CseScreenTri *items;
    int count;
    int capacity;
} CseTriBatch;

bool cse_batch_init(CseTriBatch *batch, int initialCapacity);
void cse_batch_clear(CseTriBatch *batch);
void cse_batch_free(CseTriBatch *batch);
bool cse_batch_push(CseTriBatch *batch, const CseScreenTri *tri);

typedef struct CseSkinVertex {
    float x, y, z;
    uint8_t r, g, b, reserved;
    uint8_t bone0, bone1, reserved2, reserved3;
    float bone1Weight;
} CseSkinVertex;

typedef struct CseTriIndex {
    uint16_t a, b, c;
} CseTriIndex;

typedef struct CseSkinnedMesh {
    CseSkinVertex *vertices;
    int vertexCount, vertexCapacity;
    CseTriIndex *faces;
    int faceCount, faceCapacity;
} CseSkinnedMesh;

typedef enum CseAnimStyle {
    CSE_ANIM_HERO = 0,
    CSE_ANIM_CAST,
    CSE_ANIM_GUARD,
    CSE_ANIM_SCOUT,
    CSE_ANIM_SLIME,
    CSE_ANIM_GOLEM
} CseAnimStyle;

typedef struct CseCharacterModel {
    CseAnimStyle style;
    int boneCount;
    CseVec3 pivots[CSE_MAX_BONES];
    CseSkinnedMesh mesh;
} CseCharacterModel;

typedef struct CsePoseInput {
    CseAnimStyle style;
    float time;
    float moveSpeed;       // 0..1
    float attackPhase;     // 0..1 for hero swing, 0 = none
    float worldX;
    float worldZ;
    float yawRad;
    float scale;
    float phase;
} CsePoseInput;

CseAnimStyle cse_anim_style_from_name(const char *name);
bool cse_model_build(CseCharacterModel *model, const CseActorDef *actor);
void cse_model_destroy(CseCharacterModel *model);
void cse_model_pose(const CseCharacterModel *model, const CsePoseInput *input, CseMat4 bones[CSE_MAX_BONES]);
void cse_model_emit(const CseCharacterModel *model, const CseMat4 bones[CSE_MAX_BONES],
                    const CseCamera *camera, CseTriBatch *batch);

// Dynamic low-poly props (floating crystals and animated banners) emitted in world space.
void cse_prop_emit(const CsePropDef *prop, const CseCamera *camera, float time, CseTriBatch *batch);

// Small reusable building blocks, also used by the self-test and prop generator.
void cse_emit_world_triangle(CseTriBatch *batch, const CseCamera *camera, CseVec3 p0, CseVec3 p1, CseVec3 p2,
                             uint32_t color, bool doubleSided, bool useBakedShade);

#ifdef __cplusplus
}
#endif

#endif
