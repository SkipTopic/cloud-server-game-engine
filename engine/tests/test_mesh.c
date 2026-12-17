/*
 * cse_mesh tests: triangle batch growth/clear/free, animation-style mapping,
 * building all 12 real character models, validating skinned-mesh topology and
 * weights, posing (determinism, animation changes, world transform), emitting
 * character/prop/world triangles and basic culling.
 */
#include "cse_mesh.h"
#include "cse_data.h"
#include "cse_math.h"
#include "test_util.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static CseScreenTri sample_tri(int index)
{
    CseScreenTri t;
    t.x0 = (float)index; t.y0 = 1.5f; t.z0 = 0.25f;
    t.x1 = (float)index + 10.0f; t.y1 = 2.5f; t.z1 = 0.30f;
    t.x2 = (float)index + 3.0f; t.y2 = 12.5f; t.z2 = 0.40f;
    t.color = (uint16_t)(0x100 + index);
    t.reserved = 0;
    return t;
}

static bool tri_finite(const CseScreenTri *t)
{
    return isfinite(t->x0) && isfinite(t->y0) && isfinite(t->z0) && isfinite(t->x1) && isfinite(t->y1) &&
           isfinite(t->z1) && isfinite(t->x2) && isfinite(t->y2) && isfinite(t->z2);
}

static bool tri_equals(const CseScreenTri *a, const CseScreenTri *b)
{
    return a->x0 == b->x0 && a->y0 == b->y0 && a->z0 == b->z0 && a->x1 == b->x1 && a->y1 == b->y1 &&
           a->z1 == b->z1 && a->x2 == b->x2 && a->y2 == b->y2 && a->z2 == b->z2 && a->color == b->color &&
           a->reserved == b->reserved;
}

static void test_batch(void)
{
    test_section("CseTriBatch: init constraints, growth, clear, free");
    CseTriBatch b;
    memset(&b, 0xA5, sizeof(b));
    TEST_CHECK(!cse_batch_init(&b, 8), "batch init rejects capacity < 16");
    TEST_CHECK(!cse_batch_init(&b, 0), "batch init rejects capacity 0");
    TEST_CHECK(!cse_batch_init(NULL, 16), "batch init rejects NULL batch");
    TEST_CHECK(cse_batch_init(&b, 16), "cse_batch_init(16) succeeds");
    TEST_CHECK(b.items != NULL && b.capacity == 16 && b.count == 0, "batch starts with capacity 16 and count 0");

    bool pushOk = true;
    for (int i = 0; i < 100; i++) {
        const CseScreenTri t = sample_tri(i);
        if (!cse_batch_push(&b, &t)) pushOk = false;
    }
    TEST_CHECK(pushOk, "100 pushes succeed across multiple reallocations");
    TEST_CHECK(b.count == 100, "count is 100 after 100 pushes");
    TEST_CHECK(b.capacity >= 100 && b.capacity == 128, "capacity doubled 16->32->64->128 (got %d)", b.capacity);
    bool contentsOk = b.items != NULL;
    if (contentsOk) {
        for (int i = 0; i < 100; i++) {
            const CseScreenTri expected = sample_tri(i);
            if (!tri_equals(&b.items[i], &expected)) contentsOk = false;
        }
    }
    TEST_CHECK(contentsOk, "all 100 triangle records survived reallocation intact");
    TEST_CHECK(!cse_batch_push(&b, NULL), "push(NULL tri) returns false");
    TEST_CHECK(!cse_batch_push(NULL, &b.items[0]), "push(NULL batch) returns false");
    TEST_CHECK(b.count == 100 && b.capacity == 128, "failed pushes do not change count or capacity");

    const int capacityBefore = b.capacity;
    const CseScreenTri *itemsBefore = b.items;
    cse_batch_clear(&b);
    TEST_CHECK(b.count == 0, "clear resets count to 0");
    TEST_CHECK(b.capacity == capacityBefore && b.items == itemsBefore, "clear keeps the allocated buffer");
    const CseScreenTri t0 = sample_tri(7);
    TEST_CHECK(cse_batch_push(&b, &t0) && b.count == 1, "push works again after clear");
    TEST_CHECK(b.items != NULL && tri_equals(&b.items[0], &t0), "reused buffer stores the new triangle");

    cse_batch_clear(NULL);
    cse_batch_free(NULL);
    cse_batch_free(&b);
    TEST_CHECK(b.items == NULL && b.count == 0 && b.capacity == 0, "free resets the batch to zero");
    cse_batch_free(&b);
    TEST_CHECK(1, "double free is safe");
}

static void test_anim_styles(void)
{
    test_section("cse_anim_style_from_name");
    struct { const char *name; CseAnimStyle style; } cases[] = {
        { "hero", CSE_ANIM_HERO }, { "loop_cast", CSE_ANIM_CAST }, { "loop_guard", CSE_ANIM_GUARD },
        { "loop_scout", CSE_ANIM_SCOUT }, { "loop_slime", CSE_ANIM_SLIME }, { "loop_golem", CSE_ANIM_GOLEM }
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        TEST_CHECK_INT(cse_anim_style_from_name(cases[i].name), cases[i].style, "\"%s\" maps to enum %d", cases[i].name, (int)cases[i].style);
    }
    TEST_CHECK_INT(cse_anim_style_from_name("unknown"), CSE_ANIM_HERO, "unknown animation name falls back to hero");
    TEST_CHECK_INT(cse_anim_style_from_name(""), CSE_ANIM_HERO, "empty animation name falls back to hero");
    TEST_CHECK_INT(cse_anim_style_from_name(NULL), CSE_ANIM_HERO, "NULL animation name falls back to hero");
}

static bool validate_model(const CseCharacterModel *m, const CseActorDef *actor, const char *label)
{
    const CseSkinnedMesh *mesh = &m->mesh;
    if (m->style != cse_anim_style_from_name(actor->anim)) {
        printf("         model %s: style %d does not match anim \"%s\"\n", label, (int)m->style, actor->anim);
        return false;
    }
    if (m->boneCount != CSE_MAX_BONES) return false;
    if (mesh->vertexCount <= 0 || mesh->faceCount <= 0) return false;
    if (mesh->vertexCapacity < mesh->vertexCount || mesh->faceCapacity < mesh->faceCount) return false;
    if (mesh->faceCount * 3 != mesh->vertexCount) return false;
    if (mesh->vertices == NULL || mesh->faces == NULL) return false;
    for (int f = 0; f < mesh->faceCount; f++) {
        const CseTriIndex idx = mesh->faces[f];
        if (idx.a >= mesh->vertexCount || idx.b >= mesh->vertexCount || idx.c >= mesh->vertexCount) return false;
        if (idx.a == idx.b || idx.b == idx.c || idx.a == idx.c) return false;
    }
    for (int v = 0; v < mesh->vertexCount; v++) {
        const CseSkinVertex *vert = &mesh->vertices[v];
        if (!isfinite(vert->x) || !isfinite(vert->y) || !isfinite(vert->z)) return false;
        if (vert->bone0 >= m->boneCount) return false;
        if (vert->bone1 != CSE_NO_BONE && vert->bone1 >= m->boneCount) return false;
        if (!isfinite(vert->bone1Weight) || vert->bone1Weight < 0.0f || vert->bone1Weight > 1.0f) return false;
        if (fabsf(vert->x) > 8.0f || fabsf(vert->y) > 8.0f || fabsf(vert->z) > 8.0f) return false;
    }
    return true;
}

static void test_models_and_emission(void)
{
    test_section("building, validating, posing and emitting all 12 real character models");
    CseSceneConfig scene;
    char err[256] = { 0 };
    if (cse_scene_load("resources/data/demo_scene.json", &scene, err, sizeof(err)) != CSE_OK) {
        TEST_CHECK(0, "could not load demo_scene.json for mesh tests: %s", err);
        return;
    }
    TEST_CHECK_INT(scene.actorCount, 12, "scene provides 12 actors for model building");
    CseCamera cam;
    cse_camera_init(&cam, &scene.camera, 960, 540);

    CseTriBatch batch;
    TEST_CHECK(cse_batch_init(&batch, 64), "init emission batch with capacity 64 (will grow)");
    int totalVerts = 0, totalFaces = 0, totalEmitted = 0, modelsBuilt = 0, modelsUsingSkeleton = 0;
    bool everyActorEmitted = true;
    bool everyVertexFinite = true;
    bool everyTriFinite = true;

    for (int i = 0; i < scene.actorCount; i++) {
        const CseActorDef *actor = &scene.actors[i];
        CseCharacterModel model;
        memset(&model, 0xA5, sizeof(model));
        char label[64];
        snprintf(label, sizeof(label), "#%d %s", i, actor->id);
        const bool built = cse_model_build(&model, actor);
        TEST_CHECK(built, "actor %s: cse_model_build succeeds", label);
        if (!built) {
            cse_model_destroy(&model);
            continue;
        }
        modelsBuilt++;
        const bool valid = validate_model(&model, actor, label);
        TEST_CHECK(valid, "actor %s: style/bones/topology/indices/weights/finite vertices valid (%d verts, %d faces)",
                   label, model.mesh.vertexCount, model.mesh.faceCount);
        totalVerts += model.mesh.vertexCount;
        totalFaces += model.mesh.faceCount;

        bool boneUsed[CSE_MAX_BONES] = { false };
        for (int v = 0; v < model.mesh.vertexCount; v++) {
            const CseSkinVertex *vert = &model.mesh.vertices[v];
            boneUsed[vert->bone0] = true;
            if (vert->bone1 != CSE_NO_BONE) boneUsed[vert->bone1] = true;
        }
        int distinctBones = 0;
        for (int b = 0; b < CSE_MAX_BONES; b++) if (boneUsed[b]) distinctBones++;
        if (distinctBones >= 2) modelsUsingSkeleton++;
        TEST_CHECK(distinctBones >= 2, "actor %s: vertices are bound to %d distinct skeleton bones", label, distinctBones);

        CsePoseInput pose;
        memset(&pose, 0, sizeof(pose));
        pose.style = model.style;
        pose.time = 0.37f + 0.11f * (float)i;
        pose.moveSpeed = (i == 0) ? 0.7f : 0.0f;
        pose.attackPhase = (i == 0) ? 0.35f : 0.0f;
        pose.worldX = actor->x;
        pose.worldZ = actor->z;
        pose.yawRad = actor->rotDeg * CSE_DEG2RAD;
        pose.scale = actor->scale;
        pose.phase = actor->phase;

        CseMat4 bones[CSE_MAX_BONES];
        CseMat4 bonesAgain[CSE_MAX_BONES];
        cse_model_pose(&model, &pose, bones);
        cse_model_pose(&model, &pose, bonesAgain);
        bool bonesFinite = true;
        for (int b = 0; b < CSE_MAX_BONES; b++) {
            for (int k = 0; k < 16; k++) if (!isfinite(bones[b].m[k])) bonesFinite = false;
        }
        TEST_CHECK(bonesFinite, "actor %s: pose produces finite bone matrices", label);
        TEST_CHECK(memcmp(bones, bonesAgain, sizeof(bones)) == 0, "actor %s: cse_model_pose is deterministic", label);
        TEST_CHECK(fabsf(bones[0].m[12] - actor->x) < 1e-4f && fabsf(bones[0].m[14] - actor->z) < 1e-4f,
                   "actor %s: root bone translates to world (%.3f, %.3f)", label, (double)actor->x, (double)actor->z);

        const int before = batch.count;
        cse_model_emit(&model, bones, &cam, &batch);
        const int emitted = batch.count - before;
        if (emitted <= 0) everyActorEmitted = false;
        TEST_CHECK(emitted > 0, "actor %s: emits %d front-facing projected triangles", label, emitted);
        for (int t = before; t < batch.count; t++) {
            if (!tri_finite(&batch.items[t])) everyTriFinite = false;
        }
        totalEmitted += emitted;

        /* Pose changes must propagate into different bone matrices. */
        if (i == 0) {
            CsePoseInput other = pose;
            other.time += 0.9f;
            CseMat4 bonesOther[CSE_MAX_BONES];
            cse_model_pose(&model, &other, bonesOther);
            TEST_CHECK(memcmp(bones, bonesOther, sizeof(bones)) != 0, "hero pose changes with time");
            CsePoseInput attack = pose;
            attack.attackPhase = 0.65f;
            CseMat4 bonesAttack[CSE_MAX_BONES];
            cse_model_pose(&model, &attack, bonesAttack);
            TEST_CHECK(memcmp(bones, bonesAttack, sizeof(bones)) != 0, "hero pose changes with attackPhase");
            CseMat4 shifted;
            const CseVec3 moved = cse_mat4_transform_point(bones[0], cse_v3(0, 0, 0));
            const CseVec3 base = cse_mat4_transform_point(bones[0], cse_v3(0, 0, 0));
            shifted = bones[0];
            TEST_CHECK(fabsf(moved.x - base.x) < 1e-5f && fabsf(moved.x - actor->x) < 1e-4f, "root bone origin projects to the actor world position");
        }
        cse_model_destroy(&model);
        TEST_CHECK(model.mesh.vertices == NULL && model.mesh.faces == NULL && model.mesh.vertexCount == 0 && model.mesh.faceCount == 0 &&
                       model.boneCount == 0,
                   "actor %s: cse_model_destroy releases mesh and zeroes the struct", label);
    }

    TEST_CHECK_INT(modelsBuilt, 12, "all 12 actor models built");
    TEST_CHECK_INT(modelsUsingSkeleton, 12, "all 12 models drive their geometry from at least 2 skeleton bones (per-part rigid binding)");
    TEST_CHECK(totalVerts > 1000 && totalFaces == totalVerts / 3, "total geometry: %d vertices / %d faces (faces*3 == vertices)", totalVerts, totalFaces);
    TEST_CHECK(everyActorEmitted && totalEmitted > 500, "every actor emitted triangles; %d emitted in total", totalEmitted);
    TEST_CHECK(batch.capacity >= batch.count && batch.count == totalEmitted, "batch grew to hold all emitted triangles (count=%d capacity=%d)",
               batch.count, batch.capacity);
    TEST_CHECK(everyTriFinite, "all emitted screen triangles have finite coordinates");
    int nonZeroColor = 0;
    for (int t = 0; t < batch.count; t++) if (batch.items[t].color != 0) nonZeroColor++;
    TEST_CHECK(nonZeroColor > batch.count / 2, "emitted triangles carry non-zero RGB565 colours (%d/%d)", nonZeroColor, batch.count);
    cse_batch_free(&batch);

    /* Invalid arguments. */
    CseCharacterModel badModel;
    memset(&badModel, 0, sizeof(badModel));
    TEST_CHECK(!cse_model_build(NULL, &scene.actors[0]), "cse_model_build(model=NULL) returns false");
    TEST_CHECK(!cse_model_build(&badModel, NULL), "cse_model_build(actor=NULL) returns false");
    cse_model_pose(NULL, NULL, NULL);
    cse_model_pose(&badModel, NULL, NULL);
    cse_model_destroy(NULL);
    cse_batch_init(&batch, 16);
    cse_model_emit(NULL, NULL, &cam, &batch);
    cse_model_emit(&badModel, (const CseMat4[CSE_MAX_BONES]){ 0 }, NULL, &batch);
    cse_model_emit(&badModel, (const CseMat4[CSE_MAX_BONES]){ 0 }, &cam, NULL);
    TEST_CHECK(batch.count == 0, "NULL arguments to pose/emit/destroy are ignored");
    cse_batch_free(&batch);
}

static void test_props_and_world_triangles(void)
{
    test_section("cse_prop_emit and cse_emit_world_triangle");
    CseSceneConfig scene;
    char err[256] = { 0 };
    if (cse_scene_load("resources/data/demo_scene.json", &scene, err, sizeof(err)) != CSE_OK) {
        TEST_CHECK(0, "could not load demo_scene.json for prop tests: %s", err);
        return;
    }
    CseCamera cam;
    cse_camera_init(&cam, &scene.camera, 960, 540);
    CseTriBatch batch;
    TEST_CHECK(cse_batch_init(&batch, 64), "init prop batch");
    int totalPropTris = 0;
    bool finiteOk = true;
    for (int i = 0; i < scene.propCount; i++) {
        const int before = batch.count;
        cse_prop_emit(&scene.props[i], &cam, 0.45f, &batch);
        const int added = batch.count - before;
        totalPropTris += added;
        TEST_CHECK(added > 0, "prop %d (%s) emits %d triangles at t=0.45", i, scene.props[i].kind, added);
        for (int t = before; t < batch.count; t++) if (!tri_finite(&batch.items[t])) finiteOk = false;
    }
    TEST_CHECK(finiteOk, "all prop triangles have finite coordinates");
    TEST_CHECK(totalPropTris > 100, "props emit a substantial geometry batch (%d triangles)", totalPropTris);

    /* Unknown prop kinds are ignored; NULL arguments are safe. */
    CsePropDef unknown = scene.props[0];
    snprintf(unknown.kind, sizeof(unknown.kind), "%s", "mystery");
    const int beforeUnknown = batch.count;
    cse_prop_emit(&unknown, &cam, 0.45f, &batch);
    TEST_CHECK_INT(batch.count, beforeUnknown, "unknown prop kind emits nothing");
    cse_prop_emit(NULL, &cam, 0.45f, &batch);
    cse_prop_emit(&scene.props[0], NULL, 0.45f, &batch);
    cse_prop_emit(&scene.props[0], &cam, 0.45f, NULL);
    TEST_CHECK_INT(batch.count, beforeUnknown, "NULL prop/camera/batch arguments are ignored");

    /* Animation changes the emitted prop geometry over time. */
    CseTriBatch early, late;
    TEST_CHECK(cse_batch_init(&early, 64) && cse_batch_init(&late, 64), "init two prop comparison batches");
    cse_prop_emit(&scene.props[5], &cam, 0.0f, &early);
    cse_prop_emit(&scene.props[5], &cam, 1.25f, &late);
    TEST_CHECK(early.count > 0 && late.count > 0, "banner emits at both timestamps (%d / %d triangles)", early.count, late.count);
    TEST_CHECK(early.count == late.count && memcmp(early.items, late.items, (size_t)early.count * sizeof(CseScreenTri)) != 0,
               "banner geometry bends over time (same triangle count, different vertices)");
    cse_batch_free(&early);
    cse_batch_free(&late);
    cse_batch_free(&batch);

    /* Direct world-space triangle emission: winding/culling and baked shade. */
    TEST_CHECK(cse_batch_init(&batch, 16), "init world-triangle batch");
    const CseVec3 p0 = cse_v3(0.0f, 0.0f, 1.0f), p1 = cse_v3(1.0f, 0.0f, 1.0f), p2 = cse_v3(0.0f, 1.0f, 1.0f);
    CseScreenTri direct;
    memset(&direct, 0, sizeof(direct));
    cse_emit_world_triangle(&batch, &cam, p0, p1, p2, 0x36E4D2u, false, false);
    TEST_CHECK_INT(batch.count, 1, "front-facing world triangle (normal +Z toward camera) is emitted once");
    if (batch.count >= 1) {
        direct = batch.items[0];
        TEST_CHECK(tri_finite(&direct), "emitted world triangle has finite screen coordinates");
        TEST_CHECK(direct.color != 0, "emitted world triangle has a non-zero RGB565 colour (0x%04X)", (unsigned)direct.color);
        TEST_CHECK(direct.z0 > 0.0f && direct.z0 < 1.0f, "emitted world triangle depth is inside [0,1] (%.4f)", (double)direct.z0);
    }
    cse_emit_world_triangle(&batch, &cam, p0, p2, p1, 0x36E4D2u, false, false);
    TEST_CHECK_INT(batch.count, 1, "back-facing single-sided world triangle is culled");
    cse_emit_world_triangle(&batch, &cam, p0, p2, p1, 0x36E4D2u, true, false);
    TEST_CHECK_INT(batch.count, 2, "back-facing double-sided world triangle is emitted");
    if (batch.count == 2) {
        TEST_CHECK(tri_finite(&batch.items[1]), "double-sided emitted triangle is finite");
        TEST_CHECK(memcmp(&batch.items[1], &direct, sizeof(CseScreenTri)) != 0, "reversed winding changes the projected vertex order");
    }
    cse_emit_world_triangle(&batch, &cam, p0, p1, p1, 0x36E4D2u, true, false);
    TEST_CHECK_INT(batch.count, 2, "degenerate world triangle (repeated vertex) is skipped");
    cse_emit_world_triangle(&batch, &cam, p0, p1, p2, 0x36E4D2u, false, true);
    TEST_CHECK_INT(batch.count, 3, "baked-shade world triangle is emitted");
    if (batch.count == 3) {
        TEST_CHECK(tri_finite(&batch.items[2]), "baked-shade emitted triangle is finite");
        TEST_CHECK(batch.items[2].color != direct.color, "baked shading changes the RGB565 colour (0x%04X vs 0x%04X)",
                   (unsigned)batch.items[2].color, (unsigned)direct.color);
    }
    cse_emit_world_triangle(NULL, &cam, p0, p1, p2, 0xFFFFFFu, true, false);
    cse_emit_world_triangle(&batch, NULL, p0, p1, p2, 0xFFFFFFu, true, false);
    TEST_CHECK_INT(batch.count, 3, "NULL batch/camera arguments are ignored");
    cse_batch_free(&batch);
}

int main(void)
{
    if (test_env_init() != 0) return 2;
    test_begin("cse_test_mesh");
    test_batch();
    test_anim_styles();
    test_models_and_emission();
    test_props_and_world_triangles();
    return test_summary();
}
