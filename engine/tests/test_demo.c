/*
 * cse_demo integration tests (no window, no audio): initialize the demo from the
 * real resources, verify models/caches/layout/self-test JSON, drive the update
 * loop for dialogue (advance, branch choice, end wrap, pointer clicks),
 * self-test request events, attack trigger + cooldown + slash FX, movement
 * (input normalisation, arena clamp, dead zone, dt clamp), save -> mutate ->
 * load round-trips via input flags and pointer buttons, rejected loads (missing,
 * corrupt, wrong scene, out-of-range coordinates), accepted boundary save with
 * dialogue-node sanitisation, benchmark-mode autoplay and clean shutdown.
 */
#include "cse_demo.h"
#include "cse_json.h"
#include "cse_save.h"
#include "test_util.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static CseDemoInput empty_input(void)
{
    CseDemoInput in;
    memset(&in, 0, sizeof(in));
    in.choiceKey = -1;
    return in;
}

static CseDemoEvents step(CseDemo *demo, CseDemoInput in, float dt)
{
    cse_demo_update(demo, &in, dt, false);
    return demo->events;
}

static CseDemoEvents step_plain(CseDemo *demo, float dt)
{
    return step(demo, empty_input(), dt);
}

static CseDemoEvents interact_step(CseDemo *demo, float dt)
{
    CseDemoInput in = empty_input();
    in.interact = true;
    return step(demo, in, dt);
}

static CseDemoEvents pointer_click(CseDemo *demo, float x, float y, float dt)
{
    CseDemoInput in = empty_input();
    in.pointerClicked = true;
    in.pointerX = x;
    in.pointerY = y;
    return step(demo, in, dt);
}

static bool events_are(CseDemoEvents e, bool attack, bool click, bool save, bool load, bool selftest, bool flags)
{
    return e.sfxAttack == attack && e.sfxClick == click && e.sfxSave == save && e.sfxLoad == load &&
           e.requestSelftest == selftest && e.flagsChanged == flags;
}

static int overlay_alpha_count(const CseOverlay *ov)
{
    int count = 0;
    if (ov == NULL || ov->pixels == NULL) return 0;
    const unsigned char *bytes = (const unsigned char *)ov->pixels;
    for (int i = 0; i < ov->width * ov->height; i++) if (bytes[i * 4 + 3] != 0) count++;
    return count;
}

static bool overlay_ready(const CseOverlay *ov, int w, int h)
{
    return ov->pixels != NULL && ov->width == w && ov->height == h;
}

static bool rect_is(CseUiRect r, float x, float y, float w, float h)
{
    return fabsf(r.x - x) < 1e-4f && fabsf(r.y - y) < 1e-4f && fabsf(r.w - w) < 1e-4f && fabsf(r.h - h) < 1e-4f;
}

static CseJson *state_json(CseDemo *demo, const char *label)
{
    char json[1024] = { 0 };
    if (!cse_demo_state_to_json(demo, json, sizeof(json))) {
        TEST_CHECK(0, "%s: cse_demo_state_to_json failed", label);
        return NULL;
    }
    CseJson *root = NULL;
    char err[256] = { 0 };
    const CseResult r = cse_json_parse(json, strlen(json), &root, err, sizeof(err));
    if (r != CSE_OK || root == NULL) {
        TEST_CHECK(0, "%s: state JSON does not parse (%s): %s", label, err, json);
        cse_json_free(root);
        return NULL;
    }
    return root;
}

static void check_state_json(CseDemo *demo, const char *label)
{
    CseJson *root = state_json(demo, label);
    if (root == NULL) return;
    TEST_CHECK_STR(cse_json_string(cse_json_object_get(root, "scene"), ""), demo->scene->id, "%s: state.scene matches", label);
    TEST_CHECK_NEAR(cse_json_number(cse_json_object_get(root, "time"), -1.0), (double)demo->time, 2e-3, "%s: state.time matches", label);
    TEST_CHECK_NEAR(cse_json_number(cse_json_object_get(root, "hero_x"), 999.0), (double)demo->heroX, 2e-3, "%s: state.hero_x matches", label);
    TEST_CHECK_NEAR(cse_json_number(cse_json_object_get(root, "hero_z"), 999.0), (double)demo->heroZ, 2e-3, "%s: state.hero_z matches", label);
    TEST_CHECK_NEAR(cse_json_number(cse_json_object_get(root, "hero_yaw_deg"), 999.0), (double)(demo->heroYawRad / CSE_DEG2RAD), 0.02,
                    "%s: state.hero_yaw_deg matches", label);
    TEST_CHECK_INT(cse_json_int(cse_json_object_get(root, "dialogue_node"), -999), demo->dialogueNode, "%s: state.dialogue_node matches", label);
    TEST_CHECK_INT(cse_json_int(cse_json_object_get(root, "dialogue_count"), -1), demo->dialogue->nodeCount, "%s: state.dialogue_count", label);
    TEST_CHECK_INT(cse_json_int(cse_json_object_get(root, "flags"), -1), (int)demo->saveFlags, "%s: state.flags matches", label);
    TEST_CHECK_NEAR(cse_json_number(cse_json_object_get(root, "volume"), -1.0), (double)demo->volume, 0.011, "%s: state.volume matches", label);
    TEST_CHECK_INT(cse_json_int(cse_json_object_get(root, "actors"), -1), demo->scene->actorCount, "%s: state.actors", label);
    TEST_CHECK_INT(cse_json_int(cse_json_object_get(root, "props"), -1), demo->scene->propCount, "%s: state.props", label);
    TEST_CHECK_INT(cse_json_int(cse_json_object_get(root, "telegraphs"), -1), demo->scene->telegraphCount, "%s: state.telegraphs", label);
    cse_json_free(root);
}

static void test_init_and_caches(CseDemo *demo, const CseSceneConfig *scene, const CseDialogue *dialogue)
{
    test_section("cse_demo_init: state, models, pre-rendered caches, layout");
    TEST_CHECK(demo->ready, "demo.ready is true after init");
    TEST_CHECK(demo->scene == scene && demo->dialogue == dialogue, "demo keeps pointers to the parsed scene/dialogue");
    TEST_CHECK_INT(demo->modelCount, scene->actorCount, "modelCount == actorCount (12)");
    TEST_CHECK_INT(demo->heroIndex, 0, "heroIndex is the first movable actor (0)");
    TEST_CHECK_NEAR(demo->heroX, scene->actors[0].x, 1e-5, "heroX starts at actor[0].x (2.97)");
    TEST_CHECK_NEAR(demo->heroZ, scene->actors[0].z, 1e-5, "heroZ starts at actor[0].z (2.97)");
    TEST_CHECK_NEAR(demo->heroYawRad, 0.0, 1e-6, "hero yaw starts at actor[0].rot_deg (0)");
    TEST_CHECK(demo->heroMove == 0.0f && demo->time == 0.0f, "heroMove and time start at 0");
    TEST_CHECK_INT(demo->dialogueNode, dialogue->start, "dialogueNode starts at dialogue->start (0)");
    TEST_CHECK_INT(demo->saveFlags, CSE_SAVE_FLAG_MUSIC | CSE_SAVE_FLAG_EFFECTS | CSE_SAVE_FLAG_HUD, "saveFlags default to music|effects|hud (7)");
    TEST_CHECK_NEAR(demo->volume, 0.55, 1e-6, "volume starts at 0.55");
    TEST_CHECK(demo->attackTimer == 0.0f && fabsf(demo->attackDuration - 0.44f) < 1e-6f, "attackTimer=0 and attackDuration=0.44s");
    TEST_CHECK_NEAR(demo->nextAutoAttack, 0.9, 1e-6, "nextAutoAttack starts at 0.9s");
    TEST_CHECK(!demo->mobileUi, "desktop UI mode by default");

    TEST_CHECK(demo->fonts != NULL, "fonts are loaded");
    TEST_CHECK(demo->backdrop.pixels != NULL && demo->backdrop.width == CSE_LOGICAL_WIDTH && demo->backdrop.height == CSE_LOGICAL_HEIGHT,
               "backdrop cache is built at 960x540");
    TEST_CHECK(demo->batch.items != NULL && demo->batch.count == 0 && demo->batch.capacity >= 32768,
               "triangle batch is preallocated (capacity=%d) and empty before the first build", demo->batch.capacity);
    TEST_CHECK(overlay_ready(&demo->decals, CSE_LOGICAL_WIDTH, CSE_LOGICAL_HEIGHT), "decals overlay 960x540");
    TEST_CHECK(overlay_ready(&demo->foreground, CSE_LOGICAL_WIDTH, CSE_LOGICAL_HEIGHT), "foreground overlay 960x540");
    TEST_CHECK(overlay_ready(&demo->fx, CSE_LOGICAL_WIDTH, CSE_LOGICAL_HEIGHT), "fx overlay 960x540");
    TEST_CHECK(overlay_ready(&demo->uiHud[0], CSE_LOGICAL_WIDTH, CSE_LOGICAL_HEIGHT), "interactive HUD cache 960x540");
    TEST_CHECK(overlay_ready(&demo->uiHud[1], CSE_LOGICAL_WIDTH, CSE_LOGICAL_HEIGHT), "benchmark HUD cache 960x540");
    TEST_CHECK(overlay_ready(&demo->uiReady, CSE_LOGICAL_WIDTH, CSE_LOGICAL_HEIGHT), "ready-message dialogue cache 960x540");
    bool dialogueCachesOk = true;
    for (int i = 0; i < CSE_MAX_DIALOGUE_NODES; i++) {
        if (i < dialogue->nodeCount) {
            if (!overlay_ready(&demo->uiDialogue[i], CSE_LOGICAL_WIDTH, CSE_LOGICAL_HEIGHT)) dialogueCachesOk = false;
        } else if (demo->uiDialogue[i].pixels != NULL) {
            dialogueCachesOk = false;
        }
    }
    TEST_CHECK(dialogueCachesOk, "all 6 dialogue node caches are pre-rendered; unused slots stay NULL");
    TEST_CHECK(overlay_alpha_count(&demo->uiHud[0]) > 1000, "interactive HUD cache contains painted pixels (%d alpha pixels)", overlay_alpha_count(&demo->uiHud[0]));
    TEST_CHECK(overlay_alpha_count(&demo->uiHud[1]) > 1000, "benchmark HUD cache contains painted pixels (%d alpha pixels)", overlay_alpha_count(&demo->uiHud[1]));
    TEST_CHECK(overlay_alpha_count(&demo->uiDialogue[0]) > 500, "dialogue node 0 cache contains painted pixels (%d alpha pixels)", overlay_alpha_count(&demo->uiDialogue[0]));
    TEST_CHECK(overlay_alpha_count(&demo->uiDialogue[1]) > 500, "branch dialogue cache contains painted pixels (%d alpha pixels)", overlay_alpha_count(&demo->uiDialogue[1]));
    TEST_CHECK(overlay_alpha_count(&demo->uiReady) > 500, "fallback/ready dialogue cache contains painted pixels (%d alpha pixels)", overlay_alpha_count(&demo->uiReady));

    bool modelsOk = true;
    for (int i = 0; i < demo->modelCount; i++) {
        if (demo->models[i].mesh.vertices == NULL || demo->models[i].mesh.vertexCount <= 0 || demo->models[i].mesh.faces == NULL ||
            demo->models[i].mesh.faceCount <= 0 || demo->models[i].boneCount != CSE_MAX_BONES)
            modelsOk = false;
    }
    TEST_CHECK(modelsOk, "all 12 character models are built with vertices, faces and 9 bones");
    TEST_CHECK_INT(demo->models[0].style, CSE_ANIM_HERO, "hero model uses the hero animation style");
    TEST_CHECK_INT(demo->models[1].style, CSE_ANIM_SLIME, "actor[1] model uses the slime animation style");
    TEST_CHECK_INT(demo->models[2].style, CSE_ANIM_SCOUT, "actor[2] model uses the scout animation style");
    TEST_CHECK_INT(demo->models[3].style, CSE_ANIM_GOLEM, "actor[3] model uses the golem animation style");

    static const bool expectDanger[4] = { true, true, false, true };
    static const uint32_t expectTelegraphRgb[4] = { 0xFF5A57u, 0xFFC857u, 0x5DEBFFu, 0xFF7B54u };
    bool zonesOk = true;
    for (int i = 0; i < scene->telegraphCount; i++) {
        const CseZoneCache *zc = &demo->zoneCaches[i];
        if (zc->pixels == NULL || zc->w <= 0 || zc->h <= 0) zonesOk = false;
        if (zc->danger != expectDanger[i] || zc->rgb != expectTelegraphRgb[i]) zonesOk = false;
        if (zc->x0 < 0 || zc->y0 < 0 || zc->x0 + zc->w > CSE_LOGICAL_WIDTH || zc->y0 + zc->h > CSE_LOGICAL_HEIGHT) zonesOk = false;
    }
    TEST_CHECK(zonesOk, "all 4 telegraph caches are baked with correct danger flags/colours and stay in bounds");
    for (int i = scene->telegraphCount; i < CSE_MAX_TELEGRAPHS; i++) {
        if (demo->zoneCaches[i].pixels != NULL) TEST_CHECK(0, "unused zone cache %d must stay NULL", i);
    }
    TEST_CHECK(1, "unused telegraph cache slots are empty");
    bool shadowsOk = true;
    int shadowCount = 0;
    for (int i = 0; i < CSE_MAX_ACTORS; i++) {
        if (i < scene->actorCount) {
            if (demo->shadowMasks[i].alpha == NULL || demo->shadowMasks[i].w <= 0 || demo->shadowMasks[i].h <= 0) shadowsOk = false;
            else shadowCount++;
        } else if (demo->shadowMasks[i].alpha != NULL) {
            shadowsOk = false;
        }
    }
    TEST_CHECK(shadowsOk && shadowCount == 12, "12 shadow masks are baked and unused slots stay NULL");

    /* Initial layout (desktop, node 0: no choices). */
    const CseUiLayout *l = &demo->layout;
    TEST_CHECK(!l->mobile && l->choiceCount == 0, "initial layout is desktop with no choices (node 0)");
    TEST_CHECK(rect_is(l->titlePanel, 22, 18, 336, 78), "title panel {22,18,336,78}");
    TEST_CHECK(rect_is(l->objectivePanel, 22, 102, 402, 54), "objective panel {22,102,402,54}");
    TEST_CHECK(rect_is(l->btnSelftest, 688, 61, 96, 28), "self-test button {688,61,96,28}");
    TEST_CHECK(rect_is(l->btnSave, 792, 61, 68, 28), "save button {792,61,68,28}");
    TEST_CHECK(rect_is(l->btnLoad, 868, 61, 68, 28), "load button {868,61,68,28}");
    TEST_CHECK(rect_is(l->dialogueCard, 24, 420, 912, 99), "dialogue card {24,420,912,99}");
    TEST_CHECK(rect_is(l->choices[0], 0, 0, 0, 0), "choice rects are zero when the node has no choices");

    /* Choice-node layout + invalid node index behaviour. */
    CseUiLayout l1;
    cse_demo_compute_layout(demo, 1, &l1);
    TEST_CHECK(!l1.mobile && l1.choiceCount == 2, "node 1 layout has 2 choices");
    TEST_CHECK(rect_is(l1.dialogueCard, 24, 420, 912, 99), "node 1 keeps the desktop dialogue card");
    TEST_CHECK(rect_is(l1.choices[0], 650, 437.5f, 266, 29), "choice 0 rect {650,437.5,266,29}");
    TEST_CHECK(rect_is(l1.choices[1], 650, 472.5f, 266, 29), "choice 1 rect {650,472.5,266,29}");
    CseUiLayout l5;
    cse_demo_compute_layout(demo, 5, &l5);
    TEST_CHECK(l5.choiceCount == 0, "end node layout has no choices");
    CseUiLayout lNeg;
    cse_demo_compute_layout(demo, -1, &lNeg);
    TEST_CHECK(lNeg.choiceCount == 0, "layout for invalid node index has no choices");
    cse_demo_compute_layout(demo, 999, &lNeg);
    TEST_CHECK(lNeg.choiceCount == 0, "layout for out-of-range node index has no choices");
    cse_demo_compute_layout(NULL, 0, &lNeg);
    cse_demo_compute_layout(demo, 0, NULL);
    TEST_CHECK(1, "compute_layout tolerates NULL demo/layout");

    /* Mobile layout is a pure function of mobileUi + node; toggle temporarily. */
    const bool wasMobile = demo->mobileUi;
    demo->mobileUi = true;
    CseUiLayout lm;
    cse_demo_compute_layout(demo, 1, &lm);
    demo->mobileUi = wasMobile;
    TEST_CHECK(lm.mobile && lm.choiceCount == 2, "mobile layout is flagged mobile and keeps 2 choices");
    TEST_CHECK(rect_is(lm.titlePanel, 16, 14, 312, 70), "mobile title panel {16,14,312,70}");
    TEST_CHECK(rect_is(lm.objectivePanel, 0, 0, 0, 0), "mobile has no objective panel");
    TEST_CHECK(rect_is(lm.btnSelftest, 736, 61, 84, 28) && rect_is(lm.btnSave, 826, 61, 54, 28) && rect_is(lm.btnLoad, 886, 61, 54, 28),
               "mobile top-right buttons {736,61,84,28} {826,61,54,28} {886,61,54,28}");
    TEST_CHECK(rect_is(lm.dialogueCard, 150, 404, 660, 113), "mobile dialogue card {150,404,660,113}");
    TEST_CHECK(rect_is(lm.choices[0], 566, 426.5f, 232, 31) && rect_is(lm.choices[1], 566, 463.5f, 232, 31),
               "mobile choices {566,426.5,232,31} and {566,463.5,232,31}");
    TEST_CHECK(lm.joystickX == 74.0f && lm.joystickY == 454.0f && lm.joystickRadius == 52.0f, "mobile joystick at (74,454) r=52");
    TEST_CHECK(lm.attackX == 884.0f && lm.attackY == 468.0f && lm.attackRadius == 40.0f, "mobile attack button at (884,468) r=40");
    TEST_CHECK(lm.talkX == 884.0f && lm.talkY == 384.0f && lm.talkRadius == 30.0f, "mobile talk button at (884,384) r=30");
    TEST_CHECK(!demo->mobileUi, "mobileUi flag restored to desktop after layout probing");

    check_state_json(demo, "after init");
}

static void test_initial_build(CseDemo *demo)
{
    test_section("cse_demo_build_layers: non-empty, deterministic, opaque geometry / decals / FX / UI");
    cse_demo_build_layers(demo, false);
    const int count1 = demo->batch.count;
    TEST_CHECK(count1 > 500, "initial interactive frame emits %d screen triangles", count1);
    TEST_CHECK(demo->batch.capacity >= count1, "batch capacity covers all emitted triangles (%d >= %d)", demo->batch.capacity, count1);
    bool finite = true;
    for (int i = 0; i < count1; i++) {
        const CseScreenTri *t = &demo->batch.items[i];
        if (!isfinite(t->x0) || !isfinite(t->y0) || !isfinite(t->z0) || !isfinite(t->x1) || !isfinite(t->y1) ||
            !isfinite(t->z1) || !isfinite(t->x2) || !isfinite(t->y2) || !isfinite(t->z2))
            finite = false;
    }
    TEST_CHECK(finite, "every emitted triangle coordinate is finite");
    const int decalsAlpha = overlay_alpha_count(&demo->decals);
    const int fxAlpha = overlay_alpha_count(&demo->fx);
    const int fgAlpha = overlay_alpha_count(&demo->foreground);
    TEST_CHECK(decalsAlpha > 1000, "decals layer contains shadows + telegraphs (%d alpha pixels)", decalsAlpha);
    TEST_CHECK(fxAlpha > 50, "fx layer contains particle effects (%d alpha pixels)", fxAlpha);
    TEST_CHECK(fgAlpha > fxAlpha, "foreground composites FX plus UI on top (%d > %d alpha pixels)", fgAlpha, fxAlpha);
    TEST_CHECK(demo->layout.choiceCount == 0 && rect_is(demo->layout.dialogueCard, 24, 420, 912, 99) && !demo->layout.mobile,
               "build_layers refreshes the desktop layout for dialogue node 0");

    /* UI must be visible in the foreground: the top HUD band has opaque-ish pixels. */
    int topBandAlpha = 0, bottomBandAlpha = 0;
    const unsigned char *fg = (const unsigned char *)demo->foreground.pixels;
    for (int y = 0; y < CSE_LOGICAL_HEIGHT; y++) {
        for (int x = 0; x < CSE_LOGICAL_WIDTH; x++) {
            if (fg[(y * CSE_LOGICAL_WIDTH + x) * 4 + 3] == 0) continue;
            if (y < 160) topBandAlpha++;
            if (y >= 420) bottomBandAlpha++;
        }
    }
    TEST_CHECK(topBandAlpha > 2000, "foreground has HUD content in the top band (%d alpha pixels)", topBandAlpha);
    TEST_CHECK(bottomBandAlpha > 2000, "foreground has dialogue-card content in the bottom band (%d alpha pixels)", bottomBandAlpha);

    /* Build once more without advancing time/state: everything must be identical. */
    unsigned char *fgCopy = (unsigned char *)malloc((size_t)CSE_LOGICAL_WIDTH * CSE_LOGICAL_HEIGHT * 4);
    unsigned char *decalCopy = (unsigned char *)malloc((size_t)CSE_LOGICAL_WIDTH * CSE_LOGICAL_HEIGHT * 4);
    CseScreenTri *triCopy = (CseScreenTri *)malloc((size_t)count1 * sizeof(CseScreenTri));
    TEST_CHECK(fgCopy != NULL && decalCopy != NULL && triCopy != NULL, "allocated snapshots for determinism check");
    if (fgCopy != NULL && decalCopy != NULL && triCopy != NULL) {
        memcpy(fgCopy, demo->foreground.pixels, (size_t)CSE_LOGICAL_WIDTH * CSE_LOGICAL_HEIGHT * 4);
        memcpy(decalCopy, demo->decals.pixels, (size_t)CSE_LOGICAL_WIDTH * CSE_LOGICAL_HEIGHT * 4);
        memcpy(triCopy, demo->batch.items, (size_t)count1 * sizeof(CseScreenTri));
    }
    cse_demo_build_layers(demo, false);
    TEST_CHECK_INT(demo->batch.count, count1, "rebuilding at the same state emits the same triangle count");
    if (fgCopy != NULL && decalCopy != NULL && triCopy != NULL) {
        TEST_CHECK(memcmp(fgCopy, demo->foreground.pixels, (size_t)CSE_LOGICAL_WIDTH * CSE_LOGICAL_HEIGHT * 4) == 0,
                   "foreground is deterministic across identical rebuilds");
        TEST_CHECK(memcmp(decalCopy, demo->decals.pixels, (size_t)CSE_LOGICAL_WIDTH * CSE_LOGICAL_HEIGHT * 4) == 0,
                   "decals layer is deterministic across identical rebuilds");
        TEST_CHECK(demo->batch.count == count1 && memcmp(triCopy, demo->batch.items, (size_t)count1 * sizeof(CseScreenTri)) == 0,
                   "triangle batch is deterministic across identical rebuilds");
    }
    free(fgCopy);
    free(decalCopy);
    free(triCopy);

    /* Benchmark-mode build also produces a non-empty frame. */
    cse_demo_build_layers(demo, true);
    TEST_CHECK(demo->batch.count > 500, "benchmark-mode build also emits opaque geometry (%d triangles)", demo->batch.count);
    TEST_CHECK(overlay_alpha_count(&demo->foreground) > 1000, "benchmark-mode foreground is non-empty (%d alpha pixels)", overlay_alpha_count(&demo->foreground));
    cse_demo_build_layers(demo, false);
    TEST_CHECK_INT(demo->batch.count, count1, "returning to interactive mode restores the interactive geometry count");
}

static void test_dialogue(CseDemo *demo)
{
    test_section("dialogue state machine: advance, branch choices, wrap, pointer clicks");
    TEST_CHECK_INT(demo->dialogueNode, 0, "starts at intro (0)");

    CseDemoEvents ev = interact_step(demo, 0.1f);
    TEST_CHECK_INT(demo->dialogueNode, 1, "interact advances intro -> howto (1)");
    TEST_CHECK(events_are(ev, false, true, false, false, false, false), "advancing dialogue sets only sfxClick");

    ev = interact_step(demo, 0.1f);
    TEST_CHECK_INT(demo->dialogueNode, 1, "interact on a branch node does not advance");
    TEST_CHECK(events_are(ev, false, false, false, false, false, false), "blocked advance emits no events");

    CseDemoInput in = empty_input();
    in.choiceKey = 2;
    ev = step(demo, in, 0.1f);
    TEST_CHECK_INT(demo->dialogueNode, 1, "choiceKey=2 is out of range on the 2-choice node and is ignored");
    TEST_CHECK(events_are(ev, false, false, false, false, false, false), "invalid choice emits no click event");
    in.choiceKey = 5;
    ev = step(demo, in, 0.1f);
    TEST_CHECK_INT(demo->dialogueNode, 1, "choiceKey=5 is ignored");
    TEST_CHECK(events_are(ev, false, false, false, false, false, false), "out-of-range choice emits no click event");

    in = empty_input();
    in.choiceKey = 0;
    ev = step(demo, in, 0.1f);
    TEST_CHECK_INT(demo->dialogueNode, 2, "choice 0 on howto jumps to engine (2)");
    TEST_CHECK(events_are(ev, false, true, false, false, false, false), "selecting a choice sets only sfxClick");

    ev = interact_step(demo, 0.1f);
    TEST_CHECK_INT(demo->dialogueNode, 3, "interact advances engine -> data (3)");
    TEST_CHECK(events_are(ev, false, true, false, false, false, false), "keyboard interact sets only sfxClick");
    ev = interact_step(demo, 0.1f);
    TEST_CHECK_INT(demo->dialogueNode, 4, "interact advances data -> limits (4)");
    ev = interact_step(demo, 0.1f);
    TEST_CHECK_INT(demo->dialogueNode, 5, "interact advances limits -> end (5)");
    ev = interact_step(demo, 0.1f);
    TEST_CHECK_INT(demo->dialogueNode, 0, "interact on end (next=null) wraps to start (0)");
    TEST_CHECK(events_are(ev, false, true, false, false, false, false), "wrap-around still counts as a click");
    ev = interact_step(demo, 0.1f);
    TEST_CHECK_INT(demo->dialogueNode, 1, "interact from start reaches howto again");

    in = empty_input();
    in.choiceKey = 1;
    ev = step(demo, in, 0.1f);
    TEST_CHECK_INT(demo->dialogueNode, 5, "choice 1 on howto jumps directly to end (5)");
    TEST_CHECK(events_are(ev, false, true, false, false, false, false), "second branch choice sets sfxClick");
    ev = interact_step(demo, 0.1f);
    TEST_CHECK_INT(demo->dialogueNode, 0, "end wraps back to start again");
    ev = interact_step(demo, 0.1f);
    TEST_CHECK_INT(demo->dialogueNode, 1, "howto reached once more for pointer tests");

    /* Pointer click on the dialogue card while a choice is pending: blocked with toast. */
    ev = pointer_click(demo, 100.0f, 470.0f, 0.1f);
    TEST_CHECK_INT(demo->dialogueNode, 1, "pointer click on the card cannot skip a branch node");
    TEST_CHECK(events_are(ev, false, false, false, false, false, false), "blocked pointer advance emits no click");
    TEST_CHECK(strstr(demo->toast, "请先点选") != NULL && demo->toastTimer > 0.0f, "blocked pointer advance shows the 'choose an option' toast (\"%s\")", demo->toast);

    /* Pointer click inside choice 0: {650,437.5,266,29}. */
    ev = pointer_click(demo, 783.0f, 452.0f, 0.1f);
    TEST_CHECK_INT(demo->dialogueNode, 2, "pointer click on choice 0 selects engine (2)");
    TEST_CHECK(events_are(ev, false, true, false, false, false, false), "pointer choice selection sets sfxClick");

    /* Pointer click on the dialogue card of a plain node advances. */
    ev = pointer_click(demo, 100.0f, 470.0f, 0.1f);
    TEST_CHECK_INT(demo->dialogueNode, 3, "pointer click on the dialogue card advances engine -> data (3)");
    TEST_CHECK(events_are(ev, false, true, false, false, false, false), "pointer advance sets sfxClick");
    ev = interact_step(demo, 0.1f);
    TEST_CHECK_INT(demo->dialogueNode, 4, "keyboard interact advances data -> limits (4)");
    ev = interact_step(demo, 0.1f);
    TEST_CHECK_INT(demo->dialogueNode, 5, "keyboard interact advances limits -> end (5)");
    ev = interact_step(demo, 0.1f);
    TEST_CHECK_INT(demo->dialogueNode, 0, "keyboard interact wraps end -> start (0)");

    /* Pointer click inside choice 1: {650,472.5,266,29}. */
    ev = interact_step(demo, 0.1f);
    TEST_CHECK_INT(demo->dialogueNode, 1, "back at howto for choice 1 pointer test");
    ev = pointer_click(demo, 783.0f, 487.0f, 0.1f);
    TEST_CHECK_INT(demo->dialogueNode, 5, "pointer click on choice 1 selects end (5)");
    TEST_CHECK(events_are(ev, false, true, false, false, false, false), "pointer click on choice 1 sets sfxClick");
    ev = interact_step(demo, 0.1f);
    TEST_CHECK_INT(demo->dialogueNode, 0, "interact wraps end -> start after pointer branch");

    /* Pointer click outside any control does nothing. */
    ev = pointer_click(demo, 944.0f, 530.0f, 0.1f);
    TEST_CHECK_INT(demo->dialogueNode, 0, "click outside the dialogue card does not advance");
    TEST_CHECK(events_are(ev, false, false, false, false, false, false), "click outside any UI control emits no events");
    (void)ev;
}

static void test_selftest_events(CseDemo *demo)
{
    test_section("self-test request events: keyboard path and UI button hit-testing");
    CseDemoInput in = empty_input();
    in.selftest = true;
    CseDemoEvents ev = step(demo, in, 0.1f);
    TEST_CHECK(events_are(ev, false, true, false, false, true, false), "input.selftest sets requestSelftest + sfxClick");
    TEST_CHECK_INT(demo->dialogueNode, 0, "requesting self-test does not change the dialogue node");
    ev = step_plain(demo, 0.1f);
    TEST_CHECK(events_are(ev, false, false, false, false, false, false), "requestSelftest is a one-shot event cleared on the next update");

    /* Self-test button is {688,61,96,28}; centre (736,75). */
    ev = pointer_click(demo, 736.0f, 75.0f, 0.1f);
    TEST_CHECK(events_are(ev, false, true, false, false, true, false), "clicking the self-test button sets requestSelftest + sfxClick");
    TEST_CHECK(events_are(demo->events, false, true, false, false, true, false), "events remain readable from demo.events after the update");
    ev = step_plain(demo, 0.1f);
    TEST_CHECK(!ev.requestSelftest, "self-test request does not repeat without another click");

    /* Just left of the button must not trigger it. */
    ev = pointer_click(demo, 687.0f, 75.0f, 0.1f);
    TEST_CHECK(events_are(ev, false, false, false, false, false, false), "click one pixel left of the self-test button is ignored");
    /* Inclusive top-left corner of the rect is a hit. */
    ev = pointer_click(demo, 688.0f, 61.0f, 0.1f);
    TEST_CHECK(ev.requestSelftest && ev.sfxClick, "click exactly on the self-test button's top-left corner hits it");
    ev = step_plain(demo, 0.1f);
    TEST_CHECK(!ev.requestSelftest, "corner click was also one-shot");
    /* Just below the button is outside. */
    ev = pointer_click(demo, 736.0f, 90.0f, 0.1f);
    TEST_CHECK(!ev.requestSelftest && !ev.sfxClick, "click below the self-test button is ignored");
    (void)ev;
}

static void test_attack(CseDemo *demo)
{
    test_section("attack: trigger, 0.44s cooldown, slash FX layer, dt clamping");
    /* Deterministic FX comparison at a fixed demo time. */
    demo->time = 5.0f;
    demo->attackTimer = 0.0f;
    cse_demo_build_layers(demo, false);
    const int fxIdle = overlay_alpha_count(&demo->fx);
    const int fgIdle = overlay_alpha_count(&demo->foreground);
    unsigned char *fxCopy = (unsigned char *)malloc((size_t)CSE_LOGICAL_WIDTH * CSE_LOGICAL_HEIGHT * 4);
    TEST_CHECK(fxCopy != NULL, "allocated idle FX snapshot");
    if (fxCopy != NULL) memcpy(fxCopy, demo->fx.pixels, (size_t)CSE_LOGICAL_WIDTH * CSE_LOGICAL_HEIGHT * 4);

    demo->attackTimer = 0.20f; /* progress p = 1 - 0.20/0.44 = 0.545 -> slash active */
    cse_demo_build_layers(demo, false);
    const int fxSlash = overlay_alpha_count(&demo->fx);
    const int fgSlash = overlay_alpha_count(&demo->foreground);
    TEST_CHECK(fxSlash > fxIdle + 20, "mid-swing slash FX adds alpha pixels to the fx layer (%d -> %d)", fxIdle, fxSlash);
    TEST_CHECK(fgSlash > fgIdle, "slash FX reaches the composited foreground (%d -> %d)", fgIdle, fgSlash);
    TEST_CHECK(fxCopy != NULL && memcmp(fxCopy, demo->fx.pixels, (size_t)CSE_LOGICAL_WIDTH * CSE_LOGICAL_HEIGHT * 4) != 0,
               "mid-swing fx pixels differ from the idle frame");
    TEST_CHECK(demo->batch.count > 0, "attack pose still emits character geometry (%d triangles)", demo->batch.count);

    demo->attackTimer = 0.01f; /* progress 0.977 >= 0.90 -> slash finished */
    cse_demo_build_layers(demo, false);
    TEST_CHECK_INT(overlay_alpha_count(&demo->fx), fxIdle, "slash FX outside its active window leaves only particles (%d pixels)", fxIdle);
    TEST_CHECK(fxCopy != NULL && memcmp(fxCopy, demo->fx.pixels, (size_t)CSE_LOGICAL_WIDTH * CSE_LOGICAL_HEIGHT * 4) == 0,
               "fx layer outside the slash window equals the idle snapshot pixel-for-pixel");
    free(fxCopy);
    demo->attackTimer = 0.0f;

    /* Trigger and cooldown sequence (dt = 0.1s, attackDuration = 0.44s). */
    CseDemoInput atk = empty_input();
    atk.attack = true;
    CseDemoEvents ev = step(demo, atk, 0.1f);
    TEST_CHECK(ev.sfxAttack == true, "attacking from idle triggers the attack SFX");
    TEST_CHECK_NEAR(demo->attackTimer, 0.34, 1e-5, "attackTimer is 0.44 - 0.1 = 0.34 after the trigger update");
    TEST_CHECK(!ev.sfxClick && !ev.sfxSave && !ev.sfxLoad, "attack trigger emits only sfxAttack");

    ev = step(demo, atk, 0.1f);
    TEST_CHECK(ev.sfxAttack == false, "holding attack during cooldown does not retrigger SFX (first cooldown frame)");
    TEST_CHECK_NEAR(demo->attackTimer, 0.24, 1e-5, "attackTimer decays to 0.24");
    ev = step(demo, atk, 0.1f);
    TEST_CHECK(ev.sfxAttack == false, "cooldown still blocks the attack (0.24 -> 0.14)");
    TEST_CHECK_NEAR(demo->attackTimer, 0.14, 1e-5, "attackTimer decays to 0.14");
    ev = step(demo, atk, 0.1f);
    TEST_CHECK(ev.sfxAttack == false, "cooldown still blocks the attack (0.14 -> 0.04)");
    TEST_CHECK_NEAR(demo->attackTimer, 0.04, 1e-5, "attackTimer decays to 0.04");
    ev = step(demo, atk, 0.1f);
    TEST_CHECK(ev.sfxAttack == false, "frame that starts at 0.04s is still inside the cooldown; no retrigger");
    TEST_CHECK(demo->attackTimer == 0.0f, "attackTimer clamps to exactly 0.0 (not negative)");

    ev = step(demo, atk, 0.1f);
    TEST_CHECK(ev.sfxAttack == true, "attack triggers again on the first update after attackTimer reaches 0");
    TEST_CHECK_NEAR(demo->attackTimer, 0.34, 1e-5, "retriggered attackTimer is 0.34");

    /* Releasing the button lets the timer run out; then a fresh press triggers again. */
    ev = step_plain(demo, 0.1f);
    TEST_CHECK(!ev.sfxAttack && fabsf(demo->attackTimer - 0.24f) < 1e-5f, "released attack decays 0.34 -> 0.24 without SFX");
    ev = step_plain(demo, 0.1f);
    TEST_CHECK(!ev.sfxAttack && fabsf(demo->attackTimer - 0.14f) < 1e-5f, "released attack decays 0.24 -> 0.14");
    ev = step_plain(demo, 0.1f);
    TEST_CHECK(!ev.sfxAttack && fabsf(demo->attackTimer - 0.04f) < 1e-5f, "released attack decays 0.14 -> 0.04");
    ev = step_plain(demo, 0.1f);
    TEST_CHECK(!ev.sfxAttack && demo->attackTimer == 0.0f, "released attack reaches exactly 0 without SFX");
    ev = step_plain(demo, 0.1f);
    TEST_CHECK(!ev.sfxAttack && demo->attackTimer == 0.0f, "further idle frames keep attackTimer at 0");
    ev = step(demo, atk, 0.1f);
    TEST_CHECK(ev.sfxAttack == true, "fresh press after full cooldown triggers SFX again");
    TEST_CHECK_NEAR(demo->attackTimer, 0.34, 1e-5, "fresh press restarts at 0.34");
    for (int i = 0; i < 4; i++) (void)step_plain(demo, 0.1f);
    TEST_CHECK(demo->attackTimer == 0.0f, "attack fully cools down after 4 more idle updates (0.34 -> 0.24 -> 0.14 -> 0.04 -> 0)");

    /* dt clamping: negative -> 0, >0.10 -> 0.10. */
    demo->attackTimer = 0.0f;
    const float before = demo->time;
    cse_demo_update(demo, &(CseDemoInput){ .choiceKey = -1 }, -1.0f, false);
    TEST_CHECK(demo->time == before, "negative dt is clamped to 0 (time unchanged)");
    const float before2 = demo->time;
    CseDemoInput zero = empty_input();
    cse_demo_update(demo, &zero, 0.5f, false);
    TEST_CHECK_NEAR(demo->time, (double)before2 + 0.1, 1e-5, "dt above 0.10s is clamped to 0.10s");
    cse_demo_update(demo, &zero, 0.1f, false);
    TEST_CHECK_NEAR(demo->time, (double)before2 + 0.2, 1e-5, "subsequent 0.1s step adds another 0.1s");
}

static void test_movement(CseDemo *demo)
{
    test_section("movement: input normalisation, arena clamp, dead zone, yaw steering");
    demo->attackTimer = 0.0f;
    demo->time = 2.0f;
    demo->heroX = 0.0f; demo->heroZ = 0.0f; demo->heroYawRad = 0.0f; demo->heroMove = 0.0f;

    /* Oversized input: each axis is clamped to [-1,1] first, so (3,4) becomes the
     * unit diagonal (1,1)/sqrt(2). With 45-degree camera yaw that is screen-down:
     * vx = 0, vz = -1 -> the hero moves 0.275 units toward -Z and faces +pi. */
    CseDemoInput m = empty_input();
    m.moveX = 3.0f;
    m.moveY = 4.0f;
    CseDemoEvents ev = step(demo, m, 0.1f);
    TEST_CHECK_NEAR(demo->heroX, 0.0, 1e-6, "moveX=3,moveY=4: axes clamp to (1,1), so X displacement is 0");
    TEST_CHECK_NEAR(demo->heroZ, -0.275, 1e-5, "moveX=3,moveY=4: clamped diagonal moves 0.275 toward -Z");
    TEST_CHECK_NEAR(sqrtf(demo->heroX * demo->heroX + demo->heroZ * demo->heroZ), 0.275, 1e-5,
                    "oversized input still moves only 2.75 units/s * 0.1s = 0.275 units");
    TEST_CHECK_NEAR(demo->heroMove, 1.0, 1e-6, "heroMove snaps to full speed 1.0 for a full-magnitude input");
    TEST_CHECK_NEAR(demo->heroYawRad, 3.14159265358979323846, 1e-4, "hero yaw turns to face the movement direction (pi rad)");
    TEST_CHECK(!ev.sfxAttack && !ev.sfxClick, "movement emits no events");

    /* Weighted stick (0.6, 0.8) is not distorted by the camera: after clamping,
     * nx=0.6, ny=0.8, then rotated into world space by the camera yaw. */
    demo->heroX = 0.0f; demo->heroZ = 0.0f; demo->heroYawRad = 0.0f; demo->heroMove = 0.0f;
    CseDemoInput w = empty_input();
    w.moveX = 0.6f;
    w.moveY = 0.8f;
    ev = step(demo, w, 0.1f);
    const float nx = 0.6f, ny = 0.8f;
    const float vx = nx * demo->camera.cosYaw - ny * demo->camera.sinYaw;
    const float vz = -nx * demo->camera.sinYaw - ny * demo->camera.cosYaw;
    const float expX = vx * 1.0f * 2.75f * 0.1f;
    const float expZ = vz * 1.0f * 2.75f * 0.1f;
    TEST_CHECK_NEAR(demo->heroX, expX, 1e-5, "moveX=0.6,moveY=0.8: displacement X matches camera-rotated unit step (%.6f)", (double)expX);
    TEST_CHECK_NEAR(demo->heroZ, expZ, 1e-5, "moveX=0.6,moveY=0.8: displacement Z matches camera-rotated unit step (%.6f)", (double)expZ);
    TEST_CHECK_NEAR(sqrtf(demo->heroX * demo->heroX + demo->heroZ * demo->heroZ), 0.275, 1e-5,
                    "a unit-length stick input moves exactly 0.275 units in 0.1s");
    TEST_CHECK_NEAR(demo->heroMove, 1.0, 1e-6, "heroMove snaps to full speed 1.0 for a full-magnitude input");
    const float targetYaw = atan2f(vx, vz);
    TEST_CHECK_NEAR(demo->heroYawRad, targetYaw, 1e-4, "hero yaw turns toward the movement direction (%.4f rad)", (double)targetYaw);
    TEST_CHECK(!ev.sfxAttack && !ev.sfxClick, "weighted movement emits no events");

    /* Hold right+forward for 20s: hero must be clamped to arenaRadius - 1.15 = 5.25. */
    demo->heroX = 0.0f; demo->heroZ = 0.0f; demo->heroYawRad = 0.0f; demo->heroMove = 0.0f;
    CseDemoInput hold = empty_input();
    hold.moveX = 1.0f;
    for (int i = 0; i < 200; i++) (void)step(demo, hold, 0.1f);
    const float r = sqrtf(demo->heroX * demo->heroX + demo->heroZ * demo->heroZ);
    const float maxRadius = demo->scene->camera.arenaRadius - 1.15f;
    TEST_CHECK_NEAR(maxRadius, 5.25, 1e-6, "expected arena movement radius is 6.4 - 1.15 = 5.25");
    TEST_CHECK_NEAR(r, maxRadius, 2e-3, "holding right for 20s clamps the hero onto the arena boundary (radius %.4f)", (double)r);
    TEST_CHECK(r <= maxRadius + 1e-3f, "hero radius never exceeds the allowed arena radius");
    TEST_CHECK(demo->heroX > 3.0f && demo->heroZ < -3.0f, "hero moved toward +X / -Z under 45-degree camera yaw (%.3f, %.3f)",
               (double)demo->heroX, (double)demo->heroZ);
    TEST_CHECK(fabsf(demo->heroX + demo->heroZ) < 2e-3f, "clamped position keeps the (vx = -vz) diagonal direction");
    const float holdYaw = atan2f(demo->camera.cosYaw, -demo->camera.sinYaw);
    TEST_CHECK_NEAR(demo->heroYawRad, holdYaw, 1e-3, "hero yaw converges to the camera-relative right vector (%.4f rad)", (double)holdYaw);
    TEST_CHECK_NEAR(demo->heroMove, 1.0, 1e-6, "heroMove stays at 1.0 while input is held");

    /* Dead zone: |move| <= 0.04 must not move the hero and decays heroMove to 0. */
    const float stuckX = demo->heroX, stuckZ = demo->heroZ, stuckYaw = demo->heroYawRad;
    CseDemoInput tiny = empty_input();
    tiny.moveX = 0.03f;
    tiny.moveY = 0.0f;
    (void)step(demo, tiny, 0.1f);
    TEST_CHECK(demo->heroX == stuckX && demo->heroZ == stuckZ, "input magnitude 0.03 is inside the 0.04 dead zone (no movement)");
    TEST_CHECK(demo->heroYawRad == stuckYaw, "dead-zone input does not change yaw");
    TEST_CHECK(demo->heroMove == 0.0f, "heroMove decays to 0 on dead-zone input");
    (void)step(demo, tiny, 0.1f);
    TEST_CHECK(demo->heroX == stuckX && demo->heroZ == stuckZ && demo->heroMove == 0.0f, "further dead-zone frames keep the hero still");

    /* Zero dt freezes movement/steering/smoothing. */
    demo->heroX = 1.0f; demo->heroZ = 1.0f; demo->heroYawRad = 0.25f; demo->heroMove = 0.5f;
    CseDemoInput full = empty_input();
    full.moveX = 1.0f;
    const float tBefore = demo->time;
    (void)step(demo, full, 0.0f);
    TEST_CHECK(demo->heroX == 1.0f && demo->heroZ == 1.0f && demo->heroYawRad == 0.25f && demo->heroMove == 0.5f,
               "dt=0 leaves position, yaw and heroMove untouched");
    TEST_CHECK(demo->time == tBefore, "dt=0 leaves time untouched");
    CseDemoInput negativeDt = full;
    (void)step(demo, negativeDt, -0.5f);
    TEST_CHECK(demo->heroX == 1.0f && demo->heroZ == 1.0f && demo->time == tBefore, "negative dt is clamped to zero for movement too");
    (void)step_plain(demo, 0.1f);
    TEST_CHECK(demo->heroMove == 0.0f && demo->heroX == 1.0f && demo->heroZ == 1.0f, "idle 0.1s step decays heroMove to 0 and keeps position");
}

static CseSaveData read_save(const char *path, const char *label)
{
    CseSaveData s;
    memset(&s, 0, sizeof(s));
    char err[256] = { 0 };
    const CseResult r = cse_save_read(path, &s, err, sizeof(err));
    TEST_CHECK(r == CSE_OK, "%s: save file reads back (got %s, %s)", label, cse_result_string(r), err);
    return s;
}

static void test_save_load(CseDemo *demo, const char *savePath)
{
    test_section("save -> mutate -> load round-trip via input flags and pointer buttons");
    test_remove(savePath);
    char tmpSidecar[640];
    snprintf(tmpSidecar, sizeof(tmpSidecar), "%s.tmp", savePath);
    test_remove(tmpSidecar);

    /* Reach dialogue node 3 (engine -> data) through real interactions, then set a known state. */
    demo->dialogueNode = 0;
    demo->attackTimer = 0.0f;
    demo->heroMove = 0.0f;
    (void)interact_step(demo, 0.1f);
    CseDemoInput pick = empty_input();
    pick.choiceKey = 0;
    (void)step(demo, pick, 0.1f);
    (void)interact_step(demo, 0.1f);
    TEST_CHECK_INT(demo->dialogueNode, 3, "reached dialogue node 3 (data) before saving");

    demo->time = 12.345f;
    demo->heroX = -1.25f;
    demo->heroZ = 2.5f;
    demo->heroYawRad = 0.5f;
    demo->heroMove = 0.0f;
    demo->attackTimer = 0.0f;
    demo->saveFlags = CSE_SAVE_FLAG_MUSIC | CSE_SAVE_FLAG_HUD;
    demo->volume = 0.35f;

    CseDemoInput sv = empty_input();
    sv.save = true;
    CseDemoEvents ev = step(demo, sv, 0.1f);
    TEST_CHECK(events_are(ev, false, false, true, false, false, false), "input.save writes the save and sets only sfxSave");
    TEST_CHECK(test_path_exists(savePath), "save file exists after input.save");
    TEST_CHECK(strstr(demo->toast, "已存档") != NULL && demo->toastTimer > 0.0f, "successful save shows the saved toast (\"%s\")", demo->toast);
    CseSaveData saved = read_save(savePath, "after input.save");
    TEST_CHECK_STR(saved.sceneId, "rift_observatory", "saved sceneId matches the scene");
    TEST_CHECK(saved.playerX == -1.25f && saved.playerZ == 2.5f, "saved playerX/playerZ match the hero (%.2f, %.2f)", (double)saved.playerX, (double)saved.playerZ);
    TEST_CHECK_NEAR(saved.playerRotDeg, 0.5 / CSE_DEG2RAD, 1e-3, "saved rotation is heroYawRad converted to degrees (%.4f)", (double)saved.playerRotDeg);
    TEST_CHECK_INT(saved.dialogueNode, 3, "saved dialogueNode is 3");
    TEST_CHECK_INT(saved.flags, (int)(CSE_SAVE_FLAG_MUSIC | CSE_SAVE_FLAG_HUD), "saved flags are 5 (music|hud)");
    TEST_CHECK_NEAR(saved.volume, 0.35, 1e-6, "saved volume is 0.35");
    TEST_CHECK(saved.playTimeMs == (uint64_t)(demo->time * 1000.0f), "saved playTimeMs equals time*1000 (got %llu)", (unsigned long long)saved.playTimeMs);
    TEST_CHECK(saved.playTimeMs > 12000, "saved playTimeMs reflects the elapsed demo time");

    /* Mutate everything that the save covers. */
    demo->heroX = 3.5f;
    demo->heroZ = -1.0f;
    demo->heroYawRad = -1.2f;
    demo->heroMove = 0.4f;
    demo->dialogueNode = 5;
    demo->saveFlags = 7;
    demo->volume = 0.9f;
    demo->time = 20.0f;
    demo->toast[0] = '\0';
    demo->toastTimer = 0.0f;

    CseDemoInput ld = empty_input();
    ld.load = true;
    ev = step(demo, ld, 0.1f);
    TEST_CHECK(events_are(ev, false, false, false, true, false, true), "input.load restores the save and sets sfxLoad + flagsChanged");
    TEST_CHECK(demo->heroX == -1.25f && demo->heroZ == 2.5f, "load restores hero position (-1.25, 2.5)");
    TEST_CHECK_NEAR(demo->heroYawRad, 0.5, 1e-4, "load restores hero yaw (0.5 rad)");
    TEST_CHECK(demo->heroMove == 0.0f, "load clears heroMove to 0");
    TEST_CHECK_INT(demo->dialogueNode, 3, "load restores dialogueNode 3");
    TEST_CHECK_INT(demo->saveFlags, (int)(CSE_SAVE_FLAG_MUSIC | CSE_SAVE_FLAG_HUD), "load restores flags 5");
    TEST_CHECK_NEAR(demo->volume, 0.35, 1e-6, "load restores volume 0.35");
    TEST_CHECK(strstr(demo->toast, "已读档") != NULL && demo->toastTimer > 0.0f, "successful load shows the loaded toast (\"%s\")", demo->toast);
    TEST_CHECK_NEAR(demo->time, 20.1, 1e-4, "load does not rewind the session clock (time advanced by dt only)");
    check_state_json(demo, "after input.load");

    /* Pointer button save: save button {792,61,68,28}, centre (826,75). */
    demo->heroX = -2.0f;
    demo->heroZ = 1.0f;
    demo->heroYawRad = 0.0f;
    demo->heroMove = 0.0f;
    demo->dialogueNode = 2;
    demo->saveFlags = 7;
    demo->volume = 0.8f;
    demo->time = 30.0f;
    demo->toast[0] = '\0';
    demo->toastTimer = 0.0f;
    ev = pointer_click(demo, 826.0f, 75.0f, 0.1f);
    TEST_CHECK(events_are(ev, false, false, true, false, false, false), "clicking the save button writes the save (sfxSave only)");
    CseSaveData saved2 = read_save(savePath, "after save-button click");
    TEST_CHECK(saved2.playerX == -2.0f && saved2.playerZ == 1.0f, "save button stored hero position (-2.0, 1.0)");
    TEST_CHECK_INT(saved2.dialogueNode, 2, "save button stored dialogueNode 2");
    TEST_CHECK_INT(saved2.flags, 7, "save button stored flags 7");
    TEST_CHECK_NEAR(saved2.volume, 0.8, 1e-6, "save button stored volume 0.8");
    TEST_CHECK(saved2.playTimeMs == (uint64_t)(demo->time * 1000.0f), "save button stored playTimeMs matching demo.time");
    TEST_CHECK_STR(demo->toast, "已存档 · 演示进度已保存到本地", "save button shows the standard saved toast");

    /* Mutate and click the load button {868,61,68,28}, centre (902,75). */
    demo->heroX = 1.0f;
    demo->heroZ = -1.0f;
    demo->heroYawRad = 0.4f;
    demo->heroMove = 0.2f;
    demo->dialogueNode = 5;
    demo->saveFlags = 0;
    demo->volume = 0.2f;
    demo->time = 40.0f;
    demo->toast[0] = '\0';
    demo->toastTimer = 0.0f;
    ev = pointer_click(demo, 902.0f, 75.0f, 0.1f);
    TEST_CHECK(events_are(ev, false, false, false, true, false, true), "clicking the load button restores the save (sfxLoad + flagsChanged)");
    TEST_CHECK(demo->heroX == -2.0f && demo->heroZ == 1.0f, "load button restored hero position (-2.0, 1.0)");
    TEST_CHECK(demo->heroYawRad == 0.0f, "load button restored hero yaw 0");
    TEST_CHECK(demo->heroMove == 0.0f, "load button cleared heroMove");
    TEST_CHECK_INT(demo->dialogueNode, 2, "load button restored dialogueNode 2");
    TEST_CHECK_INT(demo->saveFlags, 7, "load button restored flags 7");
    TEST_CHECK_NEAR(demo->volume, 0.8, 1e-6, "load button restored volume 0.8");
    TEST_CHECK(strstr(demo->toast, "已读档") != NULL, "load button shows the loaded toast (\"%s\")", demo->toast);
    check_state_json(demo, "after pointer load");

    /* Boundary of the save/load buttons: a click between them (861,75) hits neither. */
    ev = pointer_click(demo, 861.0f, 75.0f, 0.1f);
    TEST_CHECK(events_are(ev, false, false, false, false, false, false), "click between save and load buttons is ignored");
    (void)ev;
}

static void test_rejected_loads(CseDemo *demo, const char *savePath)
{
    test_section("rejected loads leave state intact (missing, corrupt, wrong scene, out-of-range)");
    char err[256] = { 0 };
    /* Deterministic reference state; heroMove=0 so smoothing cannot change it. */
    demo->heroX = 0.5f;
    demo->heroZ = -0.5f;
    demo->heroYawRad = 0.25f;
    demo->heroMove = 0.0f;
    demo->attackTimer = 0.0f;
    demo->dialogueNode = 1;
    demo->saveFlags = 4;
    demo->volume = 0.6f;
    demo->time = 50.0f;

    /* 1. Missing save file. */
    test_remove(savePath);
    demo->toast[0] = '\0';
    demo->toastTimer = 0.0f;
    CseDemoInput ld = empty_input();
    ld.load = true;
    CseDemoEvents ev = step(demo, ld, 0.1f);
    TEST_CHECK(!ev.sfxLoad && ev.sfxClick && !ev.flagsChanged, "missing file: load fails via sfxClick (no sfxLoad/flagsChanged)");
    TEST_CHECK(events_are(ev, false, true, false, false, false, false), "missing file: only sfxClick is set");
    TEST_CHECK(demo->heroX == 0.5f && demo->heroZ == -0.5f && demo->heroYawRad == 0.25f, "missing file: hero position/yaw unchanged");
    TEST_CHECK(demo->heroMove == 0.0f, "missing file: heroMove untouched");
    TEST_CHECK_INT(demo->dialogueNode, 1, "missing file: dialogueNode unchanged");
    TEST_CHECK_INT(demo->saveFlags, 4, "missing file: flags unchanged");
    TEST_CHECK_NEAR(demo->volume, 0.6, 1e-6, "missing file: volume unchanged");
    TEST_CHECK(strstr(demo->toast, "读档失败") != NULL && demo->toastTimer > 0.0f, "missing file: failure toast shown (\"%s\")", demo->toast);

    /* 2. Corrupt file (bad magic). */
    const char *garbage = "this is not a CSE save file";
    TEST_CHECK(test_write_file(savePath, garbage, strlen(garbage)), "wrote corrupt save file");
    demo->toast[0] = '\0';
    demo->toastTimer = 0.0f;
    ev = step(demo, ld, 0.1f);
    TEST_CHECK(events_are(ev, false, true, false, false, false, false), "corrupt file: load fails via sfxClick only");
    TEST_CHECK(demo->heroX == 0.5f && demo->heroZ == -0.5f && demo->heroYawRad == 0.25f, "corrupt file: hero unchanged");
    TEST_CHECK_INT(demo->dialogueNode, 1, "corrupt file: dialogueNode unchanged");
    TEST_CHECK_INT(demo->saveFlags, 4, "corrupt file: flags unchanged");
    TEST_CHECK_NEAR(demo->volume, 0.6, 1e-6, "corrupt file: volume unchanged");
    TEST_CHECK(strstr(demo->toast, "读档失败") != NULL, "corrupt file: failure toast shown (\"%s\")", demo->toast);

    /* 3. Save belonging to another scene. */
    CseSaveData other;
    cse_save_defaults(&other, "another_scene");
    TEST_CHECK(cse_save_write(savePath, &other, err, sizeof(err)) == CSE_OK, "wrote a valid save for another scene");
    demo->toast[0] = '\0';
    demo->toastTimer = 0.0f;
    ev = step(demo, ld, 0.1f);
    TEST_CHECK(events_are(ev, false, true, false, false, false, false), "wrong scene: load rejected via sfxClick only");
    TEST_CHECK(demo->heroX == 0.5f && demo->heroZ == -0.5f && demo->heroYawRad == 0.25f, "wrong scene: hero unchanged");
    TEST_CHECK_INT(demo->dialogueNode, 1, "wrong scene: dialogueNode unchanged");
    TEST_CHECK_INT(demo->saveFlags, 4, "wrong scene: flags unchanged");
    TEST_CHECK_NEAR(demo->volume, 0.6, 1e-6, "wrong scene: volume unchanged");
    TEST_CHECK(strstr(demo->toast, "其他场景") != NULL, "wrong scene: toast explains the scene mismatch (\"%s\")", demo->toast);

    /* 4. Coordinates outside the arena (6.3 > arenaRadius - 0.75 = 5.65). */
    cse_save_defaults(&other, "rift_observatory");
    other.playerX = 6.3f;
    other.playerZ = 0.0f;
    other.dialogueNode = 4;
    other.flags = 0;
    other.volume = 0.1f;
    TEST_CHECK(cse_save_write(savePath, &other, err, sizeof(err)) == CSE_OK, "wrote a valid save with out-of-range coordinates");
    demo->toast[0] = '\0';
    demo->toastTimer = 0.0f;
    ev = step(demo, ld, 0.1f);
    TEST_CHECK(events_are(ev, false, true, false, false, false, false), "out-of-range save: load rejected via sfxClick only");
    TEST_CHECK(demo->heroX == 0.5f && demo->heroZ == -0.5f && demo->heroYawRad == 0.25f, "out-of-range save: hero unchanged");
    TEST_CHECK_INT(demo->dialogueNode, 1, "out-of-range save: dialogueNode unchanged");
    TEST_CHECK_INT(demo->saveFlags, 4, "out-of-range save: flags unchanged");
    TEST_CHECK_NEAR(demo->volume, 0.6, 1e-6, "out-of-range save: volume unchanged");
    TEST_CHECK(strstr(demo->toast, "超出场景范围") != NULL, "out-of-range save: toast explains the coordinate rejection (\"%s\")", demo->toast);

    /* 5. Accepted boundary save: valid coordinates, invalid dialogueNode -> start, flags/volume restored. */
    cse_save_defaults(&other, "rift_observatory");
    other.playerX = 5.6f;
    other.playerZ = 0.0f;
    other.playerRotDeg = 90.0f;
    other.dialogueNode = 99;
    other.flags = CSE_SAVE_FLAG_EFFECTS;
    other.volume = 0.25f;
    other.playTimeMs = 4321;
    TEST_CHECK(cse_save_write(savePath, &other, err, sizeof(err)) == CSE_OK, "wrote a valid boundary-coordinate save with dialogueNode=99");
    demo->toast[0] = '\0';
    demo->toastTimer = 0.0f;
    demo->time = 60.0f;
    ev = step(demo, ld, 0.1f);
    TEST_CHECK(events_are(ev, false, false, false, true, false, true), "boundary save: load succeeds and sets sfxLoad + flagsChanged");
    TEST_CHECK(demo->heroX == 5.6f && demo->heroZ == 0.0f, "boundary save: hero position restored to (5.6, 0)");
    TEST_CHECK_NEAR(demo->heroYawRad, 90.0 / 180.0 * 3.14159265358979323846, 1e-4, "boundary save: rotation restored to 90 degrees");
    TEST_CHECK(demo->heroMove == 0.0f, "boundary save: heroMove cleared");
    TEST_CHECK_INT(demo->dialogueNode, 0, "boundary save: out-of-range dialogueNode 99 falls back to start (0)");
    TEST_CHECK_INT(demo->saveFlags, CSE_SAVE_FLAG_EFFECTS, "boundary save: flags restored to 2");
    TEST_CHECK_NEAR(demo->volume, 0.25, 1e-6, "boundary save: volume restored to 0.25");
    TEST_CHECK(strstr(demo->toast, "已读档") != NULL, "boundary save: loaded toast shown (\"%s\")", demo->toast);
    check_state_json(demo, "after boundary save load");

    /* State must also be restorable after a failed load attempt: save, fail, then load the good file. */
    CseDemoInput sv = empty_input();
    sv.save = true;
    ev = step(demo, sv, 0.1f);
    TEST_CHECK(ev.sfxSave, "re-saved the current boundary state");
    demo->heroX = 1.5f;
    demo->heroZ = 1.5f;
    demo->dialogueNode = 4;
    demo->volume = 0.75f;
    demo->saveFlags = 7;
    test_remove(savePath);
    ev = step(demo, ld, 0.1f);
    TEST_CHECK(!ev.sfxLoad && ev.sfxClick, "load with the file removed fails");
    TEST_CHECK(demo->heroX == 1.5f && demo->heroZ == 1.5f, "failed load keeps the mutated position");
    TEST_CHECK_INT(demo->dialogueNode, 4, "failed load keeps the mutated dialogue node");
    test_remove(savePath);
}

static void test_benchmark_mode_and_shutdown(CseDemo *demo, const char *savePath)
{
    test_section("benchmark-mode autoplay, shutdown and NULL safety");
    cse_demo_build_layers(demo, false);
    TEST_CHECK(demo->batch.count > 500, "interactive build before benchmark mode is non-empty");

    /* benchmarkMode auto-attacks when time >= nextAutoAttack (0.9s; clock is far beyond it now). */
    demo->attackTimer = 0.0f;
    const float before = demo->time;
    cse_demo_update(demo, NULL, 0.1f, true);
    CseDemoEvents ev = demo->events;
    TEST_CHECK(ev.sfxAttack == true, "benchmark mode auto-triggers an attack at the next autoplay beat");
    TEST_CHECK_NEAR(demo->time, (double)before + 0.1, 1e-4, "benchmark update advances time by dt");
    TEST_CHECK_NEAR(demo->attackTimer, 0.34, 1e-5, "benchmark auto-attack starts the 0.44s swing (0.44 - 0.1 = 0.34)");
    TEST_CHECK_NEAR(demo->heroX, demo->scene->actors[0].x, 1e-6, "benchmark mode pins heroX to the scene hero position");
    TEST_CHECK_NEAR(demo->heroZ, demo->scene->actors[0].z, 1e-6, "benchmark mode pins heroZ to the scene hero position");
    TEST_CHECK(demo->heroYawRad == 0.0f && demo->heroMove == 0.0f, "benchmark mode pins hero yaw and zeroes heroMove");
    cse_demo_update(demo, NULL, 0.1f, true);
    ev = demo->events;
    TEST_CHECK(!ev.sfxAttack, "benchmark autoplay does not retrigger during the 1.45s beat");
    TEST_CHECK_NEAR(demo->attackTimer, 0.24, 1e-5, "benchmark attack timer keeps decaying (0.34 -> 0.24)");
    cse_demo_build_layers(demo, true);
    TEST_CHECK(demo->batch.count > 0 && overlay_alpha_count(&demo->foreground) > 0, "benchmark-mode build emits geometry and a non-empty foreground");

    /* NULL / out-of-service safety. */
    CseDemoInput dummy = empty_input();
    cse_demo_update(NULL, &dummy, 0.1f, false);
    cse_demo_build_layers(NULL, false);
    cse_demo_set_toast(NULL, "ignored");
    char small[16] = { 0 };
    TEST_CHECK(!cse_demo_state_to_json(NULL, small, sizeof(small)), "state_to_json(NULL demo) returns false");
    TEST_CHECK(!cse_demo_state_to_json(demo, NULL, 0), "state_to_json(NULL buffer) returns false");
    char tiny[8];
    TEST_CHECK(!cse_demo_state_to_json(demo, tiny, sizeof(tiny)), "state_to_json with a too-small buffer returns false and does not overflow");
    TEST_CHECK(1, "NULL demo update/build/toast calls are safe no-ops");

    /* Shutdown releases every cache. */
    cse_demo_shutdown(demo);
    TEST_CHECK(!demo->ready, "shutdown clears demo.ready");
    TEST_CHECK(demo->fonts == NULL, "shutdown frees fonts");
    TEST_CHECK(demo->backdrop.pixels == NULL, "shutdown frees the backdrop");
    TEST_CHECK(demo->batch.items == NULL && demo->batch.count == 0 && demo->batch.capacity == 0, "shutdown frees the triangle batch");
    TEST_CHECK(demo->decals.pixels == NULL && demo->foreground.pixels == NULL && demo->fx.pixels == NULL, "shutdown frees decals/foreground/fx overlays");
    TEST_CHECK(demo->uiHud[0].pixels == NULL && demo->uiHud[1].pixels == NULL && demo->uiReady.pixels == NULL, "shutdown frees the HUD/ready caches");
    bool cachesFreed = true;
    for (int i = 0; i < CSE_MAX_DIALOGUE_NODES; i++) if (demo->uiDialogue[i].pixels != NULL) cachesFreed = false;
    for (int i = 0; i < CSE_MAX_TELEGRAPHS; i++) if (demo->zoneCaches[i].pixels != NULL) cachesFreed = false;
    for (int i = 0; i < CSE_MAX_ACTORS; i++) {
        if (demo->shadowMasks[i].alpha != NULL) cachesFreed = false;
        if (demo->models[i].mesh.vertices != NULL || demo->models[i].mesh.faces != NULL) cachesFreed = false;
    }
    TEST_CHECK(cachesFreed, "shutdown frees all dialogue caches, zone caches, shadow masks and model meshes");
    cse_demo_shutdown(demo);
    cse_demo_shutdown(NULL);
    TEST_CHECK(1, "double shutdown and cse_demo_shutdown(NULL) are safe");

    test_remove(savePath);
    char sidecar[640];
    snprintf(sidecar, sizeof(sidecar), "%s.tmp", savePath);
    test_remove(sidecar);
    TEST_CHECK(!test_path_exists(savePath), "temporary demo save removed");
}

int main(void)
{
    if (test_env_init() != 0) return 2;
    test_begin("cse_test_demo");

    CseSceneConfig scene;
    CseDialogue dialogue;
    char err[256] = { 0 };
    const CseResult sr = cse_scene_load("resources/data/demo_scene.json", &scene, err, sizeof(err));
    TEST_CHECK(sr == CSE_OK, "loaded resources/data/demo_scene.json (got %s, %s)", cse_result_string(sr), err);
    const CseResult dr = cse_dialogue_load("resources/data/demo_dialogue.json", &dialogue, err, sizeof(err));
    TEST_CHECK(dr == CSE_OK, "loaded resources/data/demo_dialogue.json (got %s, %s)", cse_result_string(dr), err);
    if (sr != CSE_OK || dr != CSE_OK) return test_summary();

    char savePath[512];
    test_tmp_path(savePath, sizeof(savePath), "demo", "sav");
    test_remove(savePath);

    CseDemo demo;
    memset(&demo, 0xA5, sizeof(demo));
    err[0] = '\0';
    const bool inited = cse_demo_init(&demo, &scene, &dialogue, "resources", savePath, false, err, sizeof(err));
    TEST_CHECK(inited && demo.ready, "cse_demo_init succeeds without a window or audio device (err=\"%s\")", err);
    if (!inited || !demo.ready) {
        cse_demo_shutdown(&demo);
        return test_summary();
    }

    test_init_and_caches(&demo, &scene, &dialogue);
    test_initial_build(&demo);
    test_dialogue(&demo);
    test_selftest_events(&demo);
    test_attack(&demo);
    test_movement(&demo);
    test_save_load(&demo, savePath);
    test_rejected_loads(&demo, savePath);
    test_benchmark_mode_and_shutdown(&demo, savePath);

    TEST_CHECK(!test_path_exists(savePath), "demo temp save is gone at the end");
    return test_summary();
}
