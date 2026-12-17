#include "cse_demo.h"

#include "cse_save.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static inline float clamp01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }
static inline float smoothf(float e0, float e1, float x)
{
    const float t = clamp01((x - e0) / (e1 - e0));
    return t * t * (3.0f - 2.0f * t);
}
static inline float fractf(float x) { return x - floorf(x); }
static inline uint32_t hash_u32(uint32_t x)
{
    x ^= x >> 16; x *= 0x7FEB352Du; x ^= x >> 15; x *= 0x846CA68Bu; x ^= x >> 16;
    return x;
}
static inline float hash_f(uint32_t a, uint32_t b, uint32_t c)
{
    const uint32_t h = hash_u32(a * 0x9E3779B1u ^ b * 0x85EBCA77u ^ c * 0xC2B2AE3Du);
    return (float)(h & 0xFFFFFFu) / 16777216.0f;
}

static inline CseColor rgbc(uint32_t rgb, uint8_t a)
{
    return cse_color_rgb(rgb, a);
}

static inline bool point_in_rect(float x, float y, const CseUiRect *r)
{
    return x >= r->x && y >= r->y && x <= r->x + r->w && y <= r->y + r->h;
}

static bool bake_ui_caches(CseDemo *demo);
static void free_ui_caches(CseDemo *demo);
static void draw_dynamic_overlay(CseDemo *demo, CseOverlay *fg, const CseUiLayout *l, bool benchmarkMode);
static void build_fx_particles(CseDemo *demo, CseOverlay *fg);
static void build_slash_fx(CseDemo *demo, CseOverlay *fg);
static bool bake_zone_caches(CseDemo *demo);
static void free_zone_caches(CseDemo *demo);
static bool bake_shadow_masks(CseDemo *demo);
static void free_shadow_masks(CseDemo *demo);
static const float kShadowRadiusByStyle[6] = { 0.47f, 0.50f, 0.48f, 0.45f, 0.52f, 0.60f };

static int benchmark_node_index(const CseDemo *demo, float time)
{
    int order[CSE_MAX_DIALOGUE_NODES];
    int count = 0;
    for (int i = 0; i < demo->dialogue->nodeCount; i++) {
        if (demo->dialogue->nodes[i].choiceCount == 0) order[count++] = i;
    }
    if (count == 0) return demo->dialogue->start;
    int slot = (int)(time / 3.6f) % count;
    if (slot < 0) slot += count;
    return order[slot];
}

void cse_demo_compute_layout(const CseDemo *demo, int nodeIndex, CseUiLayout *layout)
{
    if (demo == NULL || layout == NULL) return;
    memset(layout, 0, sizeof(*layout));
    const bool mobile = demo->mobileUi;
    layout->mobile = mobile;
    if (mobile) {
        layout->titlePanel = (CseUiRect){ 16, 14, 312, 70 };
        layout->objectivePanel = (CseUiRect){ 0, 0, 0, 0 };
        layout->btnSelftest = (CseUiRect){ 736, 61, 84, 28 };
        layout->btnSave = (CseUiRect){ 826, 61, 54, 28 };
        layout->btnLoad = (CseUiRect){ 886, 61, 54, 28 };
        layout->dialogueCard = (CseUiRect){ 150, 404, 660, 113 };
        layout->joystickX = 74.0f; layout->joystickY = 454.0f; layout->joystickRadius = 52.0f;
        layout->attackX = 884.0f; layout->attackY = 468.0f; layout->attackRadius = 40.0f;
        layout->talkX = 884.0f; layout->talkY = 384.0f; layout->talkRadius = 30.0f;
    } else {
        layout->titlePanel = (CseUiRect){ 22, 18, 336, 78 };
        layout->objectivePanel = (CseUiRect){ 22, 102, 402, 54 };
        layout->btnSelftest = (CseUiRect){ 688, 61, 96, 28 };
        layout->btnSave = (CseUiRect){ 792, 61, 68, 28 };
        layout->btnLoad = (CseUiRect){ 868, 61, 68, 28 };
        layout->dialogueCard = (CseUiRect){ 24, 420, 912, 99 };
    }
    int choiceCount = 0;
    if (demo->dialogue != NULL && nodeIndex >= 0 && nodeIndex < demo->dialogue->nodeCount) {
        choiceCount = demo->dialogue->nodes[nodeIndex].choiceCount;
    }
    if (choiceCount > CSE_MAX_DIALOGUE_CHOICES) choiceCount = CSE_MAX_DIALOGUE_CHOICES;
    layout->choiceCount = choiceCount;
    if (choiceCount > 0) {
        const float x = mobile ? 566.0f : 650.0f;
        const float w = mobile ? 232.0f : 266.0f;
        const float h = mobile ? 31.0f : 29.0f;
        const float gap = mobile ? 6.0f : 6.0f;
        const float total = (float)choiceCount * h + (float)(choiceCount - 1) * gap;
        float y = layout->dialogueCard.y + (layout->dialogueCard.h - total) * 0.5f;
        for (int i = 0; i < choiceCount; i++) {
            layout->choices[i] = (CseUiRect){ x, y, w, h };
            y += h + gap;
        }
    }
}

static void prewarm_all_text(CseDemo *demo)
{
    const CseUiStrings *u = &demo->scene->ui;
    const char *uiStrings[] = {
        u->title, u->subtitle, u->badgeDesktop, u->badgeMobile, u->objectiveTitle, u->objectiveLine,
        u->hintDesktop, u->hintMobile, u->stageBadge, u->autoplayLabel, u->interactiveLabel, u->readyMessage
    };
    const int bodySizes[] = { 11, 12, 13, 14, 15, 16, 17, 18, 19, 20 };
    const int displaySizes[] = { 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32 };
    for (size_t s = 0; s < sizeof(uiStrings) / sizeof(uiStrings[0]); s++) {
        for (size_t k = 0; k < sizeof(bodySizes) / sizeof(bodySizes[0]); k++) cse_fonts_prewarm(demo->fonts, CSE_FACE_BODY, bodySizes[k], uiStrings[s]);
        for (size_t k = 0; k < sizeof(displaySizes) / sizeof(displaySizes[0]); k++) cse_fonts_prewarm(demo->fonts, CSE_FACE_DISPLAY, displaySizes[k], uiStrings[s]);
    }
    for (int i = 0; i < demo->dialogue->nodeCount; i++) {
        const CseDialogueNode *n = &demo->dialogue->nodes[i];
        for (size_t k = 0; k < sizeof(bodySizes) / sizeof(bodySizes[0]); k++) {
            cse_fonts_prewarm(demo->fonts, CSE_FACE_BODY, bodySizes[k], n->speaker);
            cse_fonts_prewarm(demo->fonts, CSE_FACE_BODY, bodySizes[k], n->text);
        }
        for (size_t k = 0; k < sizeof(displaySizes) / sizeof(displaySizes[0]); k++) cse_fonts_prewarm(demo->fonts, CSE_FACE_DISPLAY, displaySizes[k], n->speaker);
        for (int c = 0; c < n->choiceCount; c++) {
            cse_fonts_prewarm(demo->fonts, CSE_FACE_BODY, 15, n->choices[c].text);
            cse_fonts_prewarm(demo->fonts, CSE_FACE_BODY, 16, n->choices[c].text);
        }
    }
    // Common digits and punctuation used by the HUD and benchmark report.
    for (size_t k = 0; k < sizeof(bodySizes) / sizeof(bodySizes[0]); k++) cse_fonts_prewarm(demo->fonts, CSE_FACE_BODY, bodySizes[k], "0123456789.:%/+- ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz");
}

bool cse_demo_init(CseDemo *demo, const CseSceneConfig *scene, const CseDialogue *dialogue,
                   const char *resourcesRoot, const char *savePath, bool mobileUi, char *err, size_t errCap)
{
    if (demo == NULL || scene == NULL || dialogue == NULL || resourcesRoot == NULL) {
        cse_set_error(err, errCap, "demo: invalid argument");
        return false;
    }
    memset(demo, 0, sizeof(*demo));
    demo->scene = scene;
    demo->dialogue = dialogue;
    demo->mobileUi = mobileUi;
    if (savePath != NULL) snprintf(demo->savePath, sizeof(demo->savePath), "%s", savePath);
    cse_camera_init(&demo->camera, &scene->camera, CSE_LOGICAL_WIDTH, CSE_LOGICAL_HEIGHT);
    if (!cse_batch_init(&demo->batch, 32768) ||
        !cse_ov_init(&demo->decals, CSE_LOGICAL_WIDTH, CSE_LOGICAL_HEIGHT) ||
        !cse_ov_init(&demo->foreground, CSE_LOGICAL_WIDTH, CSE_LOGICAL_HEIGHT)) {
        cse_set_error(err, errCap, "demo: out of memory");
        cse_demo_shutdown(demo);
        return false;
    }
    if (!bake_zone_caches(demo)) {
        cse_set_error(err, errCap, "demo: failed to prepare telegraph caches");
        cse_demo_shutdown(demo);
        return false;
    }
    if (!bake_shadow_masks(demo)) {
        cse_set_error(err, errCap, "demo: failed to prepare shadow caches");
        cse_demo_shutdown(demo);
        return false;
    }
    if (!cse_backdrop_build(&demo->backdrop, scene, &demo->camera)) {
        cse_set_error(err, errCap, "demo: failed to build backdrop");
        cse_demo_shutdown(demo);
        return false;
    }
    char bodyPath[768], displayPath[768];
    snprintf(bodyPath, sizeof(bodyPath), "%s/fonts/NotoSansSC-VF.ttf", resourcesRoot);
    snprintf(displayPath, sizeof(displayPath), "%s/fonts/ZCOOLKuaiLe-Regular.ttf", resourcesRoot);
    if (cse_fonts_init(&demo->fonts, bodyPath, displayPath, err, errCap) != CSE_OK) {
        cse_demo_shutdown(demo);
        return false;
    }
    demo->modelCount = scene->actorCount;
    for (int i = 0; i < demo->modelCount; i++) {
        if (!cse_model_build(&demo->models[i], &scene->actors[i])) {
            cse_set_error(err, errCap, "demo: failed to build model for actor '%s'", scene->actors[i].id);
            cse_demo_shutdown(demo);
            return false;
        }
    }
    demo->heroIndex = 0;
    for (int i = 0; i < scene->actorCount; i++) {
        if (scene->actors[i].movable) { demo->heroIndex = i; break; }
    }
    const CseActorDef *hero = &scene->actors[demo->heroIndex];
    demo->heroX = hero->x; demo->heroZ = hero->z;
    demo->heroYawRad = hero->rotDeg * CSE_DEG2RAD;
    demo->heroMove = 0.0f;
    demo->attackDuration = 0.44f;
    demo->attackTimer = 0.0f;
    demo->nextAutoAttack = 0.9f;
    demo->dialogueNode = dialogue->start;
    demo->saveFlags = CSE_SAVE_FLAG_MUSIC | CSE_SAVE_FLAG_EFFECTS | CSE_SAVE_FLAG_HUD;
    demo->volume = 0.55f;
    demo->ready = true;
    cse_demo_compute_layout(demo, demo->dialogueNode, &demo->layout);
    prewarm_all_text(demo);
    if (!bake_ui_caches(demo)) {
        cse_set_error(err, errCap, "demo: failed to allocate pre-rendered UI caches");
        cse_demo_shutdown(demo);
        return false;
    }
    return true;
}

void cse_demo_shutdown(CseDemo *demo)
{
    if (demo == NULL) return;
    for (int i = 0; i < demo->modelCount && i < CSE_MAX_ACTORS; i++) cse_model_destroy(&demo->models[i]);
    cse_batch_free(&demo->batch);
    cse_ov_shutdown(&demo->decals);
    cse_ov_shutdown(&demo->foreground);
    free_ui_caches(demo);
    free_zone_caches(demo);
    free_shadow_masks(demo);
    cse_backdrop_shutdown(&demo->backdrop);
    if (demo->fonts != NULL) {
        cse_fonts_shutdown(demo->fonts);
        demo->fonts = NULL;
    }
    demo->ready = false;
}

void cse_demo_set_toast(CseDemo *demo, const char *text)
{
    if (demo == NULL) return;
    snprintf(demo->toast, sizeof(demo->toast), "%s", text != NULL ? text : "");
    demo->toastTimer = 2.6f;
}

static void demo_save(CseDemo *demo)
{
    CseSaveData save;
    cse_save_defaults(&save, demo->scene->id);
    save.playerX = demo->heroX;
    save.playerZ = demo->heroZ;
    save.playerRotDeg = demo->heroYawRad / CSE_DEG2RAD;
    save.dialogueNode = demo->dialogueNode;
    save.flags = demo->saveFlags;
    save.volume = demo->volume;
    save.playTimeMs = (uint64_t)(demo->time * 1000.0f);
    char error[192] = { 0 };
    const CseResult r = cse_save_write(demo->savePath, &save, error, sizeof(error));
    demo->events.sfxSave = (r == CSE_OK);
    demo->events.sfxClick = (r != CSE_OK);
    if (r == CSE_OK) cse_demo_set_toast(demo, "已存档 · 演示进度已保存到本地");
    else {
        char message[192];
        snprintf(message, sizeof(message), "存档失败：%s", error);
        cse_demo_set_toast(demo, message);
    }
}

static void demo_load(CseDemo *demo)
{
    CseSaveData save;
    char error[192] = { 0 };
    const CseResult r = cse_save_read(demo->savePath, &save, error, sizeof(error));
    if (r != CSE_OK) {
        char message[192];
        snprintf(message, sizeof(message), "读档失败：%s", error);
        cse_demo_set_toast(demo, message);
        demo->events.sfxClick = true;
        return;
    }
    if (strcmp(save.sceneId, demo->scene->id) != 0) {
        cse_demo_set_toast(demo, "读档失败：存档属于其他场景");
        demo->events.sfxClick = true;
        return;
    }
    const float rMin = 0.0f;
    const float rMax = demo->scene->camera.arenaRadius - 0.75f;
    if (!isfinite(save.playerX) || !isfinite(save.playerZ) || save.playerX * save.playerX + save.playerZ * save.playerZ > rMax * rMax + 0.01f) {
        cse_demo_set_toast(demo, "读档失败：存档坐标超出场景范围");
        demo->events.sfxClick = true;
        return;
    }
    demo->heroX = save.playerX; demo->heroZ = save.playerZ;
    demo->heroYawRad = save.playerRotDeg * CSE_DEG2RAD;
    demo->heroMove = 0.0f;
    demo->dialogueNode = (save.dialogueNode >= 0 && save.dialogueNode < demo->dialogue->nodeCount) ? save.dialogueNode : demo->dialogue->start;
    demo->saveFlags = save.flags;
    demo->volume = save.volume;
    demo->events.sfxLoad = true;
    demo->events.flagsChanged = true;
    cse_demo_set_toast(demo, "已读档 · 进度与设置已恢复");
    (void)rMin;
}

static bool advance_dialogue(CseDemo *demo, bool fromPointer)
{
    if (demo->dialogueNode < 0 || demo->dialogueNode >= demo->dialogue->nodeCount) {
        demo->dialogueNode = demo->dialogue->start;
        demo->events.sfxClick = true;
        return true;
    }
    const CseDialogueNode *node = &demo->dialogue->nodes[demo->dialogueNode];
    if (node->choiceCount > 0) {
        if (fromPointer) cse_demo_set_toast(demo, "请先点选右侧的一个选项");
        return false;
    }
    demo->dialogueNode = (node->next >= 0) ? node->next : demo->dialogue->start;
    demo->events.sfxClick = true;
    return true;
}

static bool select_choice(CseDemo *demo, int choice)
{
    if (demo->dialogueNode < 0 || demo->dialogueNode >= demo->dialogue->nodeCount) return false;
    const CseDialogueNode *node = &demo->dialogue->nodes[demo->dialogueNode];
    if (choice < 0 || choice >= node->choiceCount) return false;
    const int next = node->choices[choice].next;
    demo->dialogueNode = (next >= 0) ? next : demo->dialogue->start;
    demo->events.sfxClick = true;
    return true;
}

void cse_demo_update(CseDemo *demo, const CseDemoInput *input, float dt, bool benchmarkMode)
{
    if (demo == NULL || !demo->ready) return;
    if (dt < 0.0f) dt = 0.0f;
    if (dt > 0.10f) dt = 0.10f;
    memset(&demo->events, 0, sizeof(demo->events));
    CseDemoInput local;
    memset(&local, 0, sizeof(local));
    local.choiceKey = -1;
    if (input != NULL) local = *input;
    demo->lastInput = local;
    demo->touchMoveX = local.moveX;
    demo->touchMoveY = local.moveY;
    demo->touchAttack = local.touchAttackHeld;
    demo->touchTalk = local.touchTalkHeld;
    if (demo->toastTimer > 0.0f) demo->toastTimer = CSE_MAX(0.0f, demo->toastTimer - dt);
    demo->time += dt;
    if (benchmarkMode) {
        if (demo->time >= demo->nextAutoAttack) {
            demo->attackTimer = demo->attackDuration;
            demo->nextAutoAttack = demo->time + 1.45f;
            demo->events.sfxAttack = true;
        }
        if (demo->attackTimer > 0.0f) demo->attackTimer = CSE_MAX(0.0f, demo->attackTimer - dt);
        demo->heroMove = 0.0f;
        demo->heroX = demo->scene->actors[demo->heroIndex].x;
        demo->heroZ = demo->scene->actors[demo->heroIndex].z;
        demo->heroYawRad = demo->scene->actors[demo->heroIndex].rotDeg * CSE_DEG2RAD;
        return;
    }

    CseUiLayout layout;
    cse_demo_compute_layout(demo, demo->dialogueNode, &layout);
    bool pointerConsumed = false;
    if (local.pointerClicked) {
        const float px = local.pointerX, py = local.pointerY;
        if (point_in_rect(px, py, &layout.btnSelftest)) {
            demo->events.requestSelftest = true; demo->events.sfxClick = true; pointerConsumed = true;
        } else if (point_in_rect(px, py, &layout.btnSave)) {
            demo_save(demo); pointerConsumed = true;
        } else if (point_in_rect(px, py, &layout.btnLoad)) {
            demo_load(demo); pointerConsumed = true;
        } else {
            for (int i = 0; i < layout.choiceCount; i++) {
                if (point_in_rect(px, py, &layout.choices[i])) {
                    select_choice(demo, i);
                    pointerConsumed = true;
                    break;
                }
            }
            if (!pointerConsumed && point_in_rect(px, py, &layout.dialogueCard)) {
                advance_dialogue(demo, true);
                pointerConsumed = true;
            }
        }
    }
    (void)pointerConsumed;
    if (local.save) demo_save(demo);
    if (local.load) demo_load(demo);
    if (local.selftest) { demo->events.requestSelftest = true; demo->events.sfxClick = true; }
    if (local.choiceKey >= 0) select_choice(demo, local.choiceKey);
    if (local.interact && !local.pointerClicked) advance_dialogue(demo, false);

    const float mx = CSE_CLAMP(local.moveX, -1.0f, 1.0f);
    const float my = CSE_CLAMP(local.moveY, -1.0f, 1.0f);
    float len = sqrtf(mx * mx + my * my);
    if (len > 1.0f) len = 1.0f;
    float vx = 0.0f, vz = 0.0f;
    if (len > 0.04f) {
        const float nx = mx / sqrtf(mx * mx + my * my), ny = my / sqrtf(mx * mx + my * my);
        vx = nx * demo->camera.cosYaw - ny * demo->camera.sinYaw;
        vz = -nx * demo->camera.sinYaw - ny * demo->camera.cosYaw;
        const float maxRadius = demo->scene->camera.arenaRadius - 1.15f;
        demo->heroX += vx * len * 2.75f * dt;
        demo->heroZ += vz * len * 2.75f * dt;
        const float r2 = demo->heroX * demo->heroX + demo->heroZ * demo->heroZ;
        if (r2 > maxRadius * maxRadius) {
            const float inv = maxRadius / sqrtf(r2);
            demo->heroX *= inv; demo->heroZ *= inv;
        }
        const float targetYaw = atan2f(vx, vz);
        float diff = targetYaw - demo->heroYawRad;
        while (diff > CSE_PI) diff -= 2.0f * CSE_PI;
        while (diff < -CSE_PI) diff += 2.0f * CSE_PI;
        demo->heroYawRad += diff * CSE_MIN(1.0f, dt * 12.0f);
    }
    demo->heroMove += ((len > 0.04f ? len : 0.0f) - demo->heroMove) * CSE_MIN(1.0f, dt * 12.0f);
    if (local.attack && demo->attackTimer <= 0.0f) {
        demo->attackTimer = demo->attackDuration;
        demo->events.sfxAttack = true;
    }
    if (demo->attackTimer > 0.0f) demo->attackTimer = CSE_MAX(0.0f, demo->attackTimer - dt);
}

static void actor_world_position(const CseDemo *demo, int index, float *x, float *z, float *yaw, bool benchmarkMode)
{
    const CseActorDef *def = &demo->scene->actors[index];
    *x = def->x; *z = def->z; *yaw = def->rotDeg * CSE_DEG2RAD;
    if (index == demo->heroIndex) {
        if (benchmarkMode) {
            *x = def->x; *z = def->z; *yaw = def->rotDeg * CSE_DEG2RAD;
        } else {
            *x = demo->heroX; *z = demo->heroZ; *yaw = demo->heroYawRad;
        }
    }
}

static inline uint32_t pd255(uint32_t x)
{
    x += 128u;
    return (x + (x >> 8)) >> 8;
}

static inline void blend_direct(CseOverlay *ov, int x, int y, uint32_t rgb, uint32_t alpha)
{
    if (alpha == 0) return;
    if (alpha > 255u) alpha = 255u;
    uint8_t *d = (uint8_t *)(ov->pixels + (size_t)y * (size_t)ov->width + (size_t)x);
    const uint32_t sr = (rgb >> 16) & 255u, sg = (rgb >> 8) & 255u, sb = rgb & 255u;
    if (alpha == 255u) {
        d[0] = (uint8_t)sr; d[1] = (uint8_t)sg; d[2] = (uint8_t)sb; d[3] = 255u;
        return;
    }
    const uint32_t inv = 255u - alpha;
    d[0] = (uint8_t)pd255(sr * alpha + d[0] * inv);
    d[1] = (uint8_t)pd255(sg * alpha + d[1] * inv);
    d[2] = (uint8_t)pd255(sb * alpha + d[2] * inv);
    d[3] = (uint8_t)pd255(alpha * 255u + d[3] * inv);
}

static bool bake_zone_caches(CseDemo *demo)
{
    const float ppu = cse_camera_ground_pixels_per_unit(&demo->camera);
    const float twoPi = 2.0f * CSE_PI;
    const float toQ = 65536.0f / twoPi;
    for (int z = 0; z < demo->scene->telegraphCount && z < CSE_MAX_TELEGRAPHS; z++) {
        const CseTelegraphDef *def = &demo->scene->telegraphs[z];
        CseZoneCache *cache = &demo->zoneCaches[z];
        memset(cache, 0, sizeof(*cache));
        cache->danger = (strcmp(def->kind, "danger") == 0);
        cache->rgb = def->color ? def->color : 0xFF5A57u;
        float minX = 1e9f, maxX = -1e9f, minY = 1e9f, maxY = -1e9f;
        const float rr = def->radius + 0.23f;
        for (int k = 0; k < 32; k++) {
            const float a = (float)k * (twoPi / 32.0f);
            float px, py;
            cse_camera_project(&demo->camera, def->x + cosf(a) * rr, 0.0f, def->z + sinf(a) * rr, &px, &py, NULL);
            minX = fminf(minX, px); maxX = fmaxf(maxX, px);
            minY = fminf(minY, py); maxY = fmaxf(maxY, py);
        }
        cache->x0 = CSE_MAX(0, (int)floorf(minX));
        cache->y0 = CSE_MAX(0, (int)floorf(minY));
        const int x1 = CSE_MIN(CSE_LOGICAL_WIDTH, (int)ceilf(maxX));
        const int y1 = CSE_MIN(CSE_LOGICAL_HEIGHT, (int)ceilf(maxY));
        cache->w = x1 - cache->x0;
        cache->h = y1 - cache->y0;
        if (cache->w <= 0 || cache->h <= 0) continue;
        cache->pixels = (CseZonePixel *)calloc((size_t)cache->w * (size_t)cache->h, sizeof(CseZonePixel));
        if (cache->pixels == NULL) return false;
        const float R = def->radius;
        const float innerR = R * 0.72f;
        for (int iy = 0; iy < cache->h; iy++) {
            for (int ix = 0; ix < cache->w; ix++) {
                const int px = cache->x0 + ix, py = cache->y0 + iy;
                float gx = 0.0f, gz = 0.0f;
                cse_camera_unproject_ground(&demo->camera, (float)px + 0.5f, (float)py + 0.5f, &gx, &gz);
                const float dx = gx - def->x, dz = gz - def->z;
                const float dist = sqrtf(dx * dx + dz * dz);
                if (dist > R + 0.2f) continue;
                float angle = atan2f(dz, dx) + CSE_PI * 0.5f;
                while (angle < 0.0f) angle += twoPi;
                while (angle >= twoPi) angle -= twoPi;
                CseZonePixel *pk = &cache->pixels[iy * cache->w + ix];
                pk->angleQ = (uint16_t)((uint32_t)(angle * toQ) & 0xFFFFu);
                pk->fill = (uint8_t)(clamp01((R - dist) * ppu + 0.5f) * 255.0f + 0.5f);
                pk->wedge = (uint8_t)(clamp01((R - 0.03f - dist) * ppu + 0.5f) * 255.0f + 0.5f);
                pk->ring = (uint8_t)(clamp01((0.026f - fabsf(dist - R)) * ppu + 0.5f) * 255.0f + 0.5f);
                pk->halo = (uint8_t)(clamp01((0.10f - fabsf(dist - R - 0.055f)) / 0.10f) * 255.0f + 0.5f);
                pk->inner = (uint8_t)(clamp01((0.030f - fabsf(dist - innerR)) * ppu + 0.5f) * 255.0f + 0.5f);
                const float diamond = fabsf(dx) + fabsf(dz);
                pk->diamond = (uint8_t)(clamp01((0.11f - diamond) * ppu + 0.5f) * 255.0f + 0.5f);
                const float halfA = 0.028f / fmaxf(dist, 0.15f);
                const float hq = halfA * toQ;
                pk->edgeHalf = (uint8_t)CSE_MIN(255.0f, hq * 0.5f);
                if (cache->danger) {
                    const float dash = sinf(angle * 14.0f + def->phase * 6.0f);
                    pk->innerMask = (dash > 0.15f) ? pk->inner : 0;
                }
            }
        }
    }
    return true;
}

static void free_zone_caches(CseDemo *demo)
{
    for (int i = 0; i < CSE_MAX_TELEGRAPHS; i++) {
        free(demo->zoneCaches[i].pixels);
        demo->zoneCaches[i].pixels = NULL;
    }
}

static bool bake_shadow_masks(CseDemo *demo)
{
    for (int i = 0; i < demo->scene->actorCount && i < CSE_MAX_ACTORS; i++) {
        const CseActorDef *def = &demo->scene->actors[i];
        CseShadowMask *mask = &demo->shadowMasks[i];
        memset(mask, 0, sizeof(*mask));
        const CseAnimStyle style = cse_anim_style_from_name(def->anim);
        const float sr = kShadowRadiusByStyle[style] * def->scale;
        const float rx = sr * 1.05f, rz = sr * 0.78f;
        float ax, ay;
        cse_camera_project(&demo->camera, def->x, 0.0f, def->z, &ax, &ay, NULL);
        float minDx = 1e9f, maxDx = -1e9f, minDy = 1e9f, maxDy = -1e9f;
        const float rr = fmaxf(rx, rz) * 1.12f;
        for (int k = 0; k < 16; k++) {
            const float a = (float)k * (2.0f * CSE_PI / 16.0f);
            float px, py;
            cse_camera_project(&demo->camera, def->x + cosf(a) * rr, 0.0f, def->z + sinf(a) * rr, &px, &py, NULL);
            minDx = fminf(minDx, px - ax); maxDx = fmaxf(maxDx, px - ax);
            minDy = fminf(minDy, py - ay); maxDy = fmaxf(maxDy, py - ay);
        }
        mask->dx = (int)floorf(minDx) - 1;
        mask->dy = (int)floorf(minDy) - 1;
        const int x1 = (int)ceilf(maxDx) + 1, y1 = (int)ceilf(maxDy) + 1;
        mask->w = x1 - mask->dx;
        mask->h = y1 - mask->dy;
        if (mask->w <= 0 || mask->h <= 0) continue;
        mask->alpha = (uint8_t *)calloc((size_t)mask->w * (size_t)mask->h, 1);
        if (mask->alpha == NULL) return false;
        for (int iy = 0; iy < mask->h; iy++) {
            for (int ix = 0; ix < mask->w; ix++) {
                const float sx = ax + (float)(mask->dx + ix) + 0.5f;
                const float sy = ay + (float)(mask->dy + iy) + 0.5f;
                float gx = 0.0f, gz = 0.0f;
                cse_camera_unproject_ground(&demo->camera, sx, sy, &gx, &gz);
                const float dx = (gx - def->x) / rx, dz = (gz - def->z) / rz;
                const float d = sqrtf(dx * dx + dz * dz);
                if (d < 1.0f) {
                    const float fade = 1.0f - smoothf(0.15f, 1.0f, d);
                    mask->alpha[iy * mask->w + ix] = (uint8_t)(104.0f * fade + 0.5f);
                }
            }
        }
    }
    return true;
}

static void free_shadow_masks(CseDemo *demo)
{
    for (int i = 0; i < CSE_MAX_ACTORS; i++) {
        free(demo->shadowMasks[i].alpha);
        demo->shadowMasks[i].alpha = NULL;
    }
}

static inline void draw_shadow_mask(CseDemo *demo, int actorIndex, CseOverlay *ov, float wx, float wz)
{
    const CseShadowMask *mask = &demo->shadowMasks[actorIndex];
    if (mask->alpha == NULL) return;
    float ax, ay;
    cse_camera_project(&demo->camera, wx, 0.0f, wz, &ax, &ay, NULL);
    const int bx = (int)lroundf(ax) + mask->dx, by = (int)lroundf(ay) + mask->dy;
    for (int iy = 0; iy < mask->h; iy++) {
        const int py = by + iy;
        if (py < 0 || py >= ov->height) continue;
        const uint8_t *row = mask->alpha + (size_t)iy * (size_t)mask->w;
        for (int ix = 0; ix < mask->w; ix++) {
            const uint8_t a = row[ix];
            if (a == 0) continue;
            const int px = bx + ix;
            if (px < 0 || px >= ov->width) continue;
            blend_direct(ov, px, py, 0x040513u, a);
        }
    }
}

static void draw_cached_telegraph(CseDemo *demo, int zoneIndex, CseOverlay *ov, float time)
{
    const CseZoneCache *zc = &demo->zoneCaches[zoneIndex];
    const CseTelegraphDef *def = &demo->scene->telegraphs[zoneIndex];
    if (zc->pixels == NULL) return;
    const float progress = fractf(time / def->period + def->phase);
    const float pulse = 0.5f + 0.5f * sinf(time * 3.0f + def->phase * 4.0f);
    const bool danger = zc->danger;
    const uint32_t rgb = zc->rgb;
    const float urgency = danger ? smoothf(0.78f, 1.0f, progress) : (0.5f + 0.5f * pulse);
    const uint32_t fillBase = danger ? (uint32_t)(20.0f + 14.0f * progress) : (uint32_t)(25.0f + 10.0f * pulse);
    const uint32_t wedgeBase = (uint32_t)(52.0f + 30.0f * progress);
    const uint32_t ringBase = (uint32_t)(170.0f + 70.0f * urgency);
    const uint32_t haloBase = (uint32_t)(30.0f * (0.6f + 0.4f * urgency));
    const int sweepQ = (int)(progress * 65536.0f);
    const float spinRad = time * 0.55f + def->phase;
    const float spinF = fmodf(spinRad, 2.0f * CSE_PI) / (2.0f * CSE_PI);
    int spinQ = (int)(spinF * 65536.0f);
    if (spinQ < 0) spinQ += 65536;
    for (int iy = 0; iy < zc->h; iy++) {
        const CseZonePixel *pk = &zc->pixels[iy * zc->w];
        const int py = zc->y0 + iy;
        for (int ix = 0; ix < zc->w; ix++, pk++) {
            if (!(pk->fill | pk->ring | pk->inner | pk->innerMask | pk->diamond)) continue;
            const int px = zc->x0 + ix;
            if (pk->fill) blend_direct(ov, px, py, rgb, pd255(fillBase * pk->fill));
            if (danger) {
                if (pk->wedge && pk->angleQ <= (uint16_t)sweepQ) blend_direct(ov, px, py, rgb, pd255(wedgeBase * pk->wedge));
                if (pk->edgeHalf && pk->wedge) {
                    int diff = (int)pk->angleQ - sweepQ;
                    if (diff < 0) diff = -diff;
                    if (diff > 32768) diff = 65536 - diff;
                    if (diff < (int)pk->edgeHalf * 2) blend_direct(ov, px, py, 0xFFF4E8u, pd255(160u * pk->wedge));
                }
            }
            if (pk->ring) blend_direct(ov, px, py, rgb, pd255(ringBase * pk->ring));
            if (pk->halo) blend_direct(ov, px, py, rgb, pd255(haloBase * pk->halo));
            if (danger) {
                if (pk->innerMask) blend_direct(ov, px, py, rgb, pd255(150u * pk->innerMask));
            } else if (pk->inner) {
                const int a1 = ((int)pk->angleQ - spinQ) & 0xFFFF;
                const int a2 = ((int)pk->angleQ + spinQ + 12500) & 0xFFFF;
                if (a1 < 12000 || a2 < 8860) blend_direct(ov, px, py, rgb, pd255(150u * pk->inner));
            }
            if (pk->diamond) blend_direct(ov, px, py, 0xFFF6E5u, pd255(190u * pk->diamond));
        }
    }
}

static void build_fx_particles(CseDemo *demo, CseOverlay *fg)
{
    const CseParticleDef *pd = &demo->scene->particles;
    const int count = CSE_MIN(pd->count, 256);
    const float arenaR = demo->scene->camera.arenaRadius;
    for (int i = 0; i < count; i++) {
        const float h0 = hash_f((uint32_t)i, pd->seed, 11);
        const float h1 = hash_f((uint32_t)i, pd->seed, 23);
        const float h2 = hash_f((uint32_t)i, pd->seed, 37);
        const float h3 = hash_f((uint32_t)i, pd->seed, 41);
        const float speed = 0.22f + 0.55f * h0;
        const float cycle = fmodf(h2 * 4.0f + demo->time * speed * fmaxf(pd->speed, 0.2f), 4.0f) / 4.0f;
        const float height = 0.12f + cycle * 3.1f;
        const float ang = h1 * 2.0f * CSE_PI + demo->time * (0.08f + 0.10f * h3) * (h3 > 0.5f ? 1.0f : -1.0f);
        float radius = (0.7f + sqrtf(h3) * (arenaR - 1.5f));
        const float wx = cosf(ang) * radius + sinf(cycle * 5.0f + h0 * 9.0f) * 0.18f;
        const float wz = sinf(ang) * radius + cosf(cycle * 4.0f + h1 * 7.0f) * 0.18f;
        float sx, sy, depth;
        cse_camera_project(&demo->camera, wx, height, wz, &sx, &sy, &depth);
        const float fade = sinf(cycle * CSE_PI);
        const float hcol = hash_f((uint32_t)i, pd->seed, 53);
        const uint32_t rgb = (hcol < 0.55f) ? pd->colorA : pd->colorB;
        const float size = 1.6f + 2.6f * h0;
        const uint32_t alpha = (uint32_t)((90.0f + 120.0f * fade) * (0.4f + 0.6f * fade));
        const CseColor col = rgbc(rgb, (uint8_t)CSE_MIN(alpha, 255u));
        if ((i & 3) == 0) cse_ov_fill_glow(fg, sx, sy, size * 3.1f, rgbc(rgb, (uint8_t)(alpha / 2)));
        if ((i & 1) == 0) cse_ov_fill_diamond(fg, sx, sy, size, size * 1.45f, col);
        else cse_ov_fill_circle(fg, sx, sy, size * 0.72f, col);
        if ((i % 11) == 0) cse_ov_fill_glow(fg, sx, sy, size * 2.2f, rgbc(0xFFFFFFu, 110));
        (void)depth;
    }
}

static void build_slash_fx(CseDemo *demo, CseOverlay *fg)
{
    if (demo->attackTimer <= 0.0f) return;
    const float p = 1.0f - demo->attackTimer / demo->attackDuration;
    if (p <= 0.16f || p >= 0.90f) return;
    const float sweep = smoothf(0.16f, 0.60f, p);
    const float fade = (1.0f - smoothf(0.58f, 0.90f, p)) * smoothf(0.12f, 0.24f, p);
    const float yaw = demo->heroYawRad;
    const CseVec3 hero = cse_v3(demo->heroX, 0.0f, demo->heroZ);
    const int samples = 14;
    const float endAngle = 1.12f - 2.28f * sweep;
    for (int layer = 0; layer < 3; layer++) {
        const float radius = 1.26f + 0.12f * (float)layer;
        const float height = 0.74f + 0.12f * (float)layer;
        const float thickness = (layer == 1) ? 5.0f : ((layer == 0) ? 2.2f : 2.0f + 0.0f);
        const uint32_t rgb = (layer == 1) ? 0xE8FFFAu : ((layer == 0) ? 0x62F0EAu : 0xFFE39Au);
        const uint8_t alpha = (uint8_t)((layer == 1 ? 230.0f : 145.0f) * fade);
        if (alpha < 6) continue;
        float prevX = 0.0f, prevY = 0.0f;
        bool havePrev = false;
        for (int s = 0; s <= samples; s++) {
            const float a = endAngle + (1.15f) * ((float)s / (float)samples);
            const float clamped = CSE_CLAMP(a, -1.36f, 1.36f);
            const float r = radius * (1.0f - 0.10f * fabsf(clamped) / 1.36f);
            const float wx = hero.x + sinf(yaw + clamped) * r;
            const float wz = hero.z + cosf(yaw + clamped) * r;
            const float wy = height + 0.16f * sinf((float)s / (float)samples * CSE_PI) - 0.22f * fabsf(clamped);
            float sx, sy;
            cse_camera_project(&demo->camera, wx, wy, wz, &sx, &sy, NULL);
            if (havePrev) cse_ov_draw_line(fg, prevX, prevY, sx, sy, thickness, rgbc(rgb, alpha));
            prevX = sx; prevY = sy; havePrev = true;
        }
    }
    // Ground flash ring around the hero.
    const float groundR = 0.75f + 0.9f * sweep;
    const float groundFade = (1.0f - smoothf(0.3f, 0.8f, p)) * smoothf(0.12f, 0.28f, p);
    const float steps = 28.0f;
    float lx = 0.0f, ly = 0.0f;
    bool have = false;
    for (int s = 0; s <= (int)steps; s++) {
        const float a = (float)s * (2.0f * CSE_PI / steps);
        float sx, sy;
        cse_camera_project(&demo->camera, hero.x + cosf(a) * groundR, 0.035f, hero.z + sinf(a) * groundR, &sx, &sy, NULL);
        if (have) cse_ov_draw_line(fg, lx, ly, sx, sy, 2.2f, rgbc(0x72F5EEu, (uint8_t)(150.0f * groundFade)));
        lx = sx; ly = sy; have = true;
    }
}

static void ov_text(CseOverlay *fg, CseFonts *fonts, CseFontFace face, int px, float x, float y,
                    CseColor color, CseTextAlign align, const char *text)
{
    cse_fonts_draw(fg, fonts, face, px, x, y, color, align, text);
}

static void draw_button_ov(CseOverlay *fg, CseFonts *fonts, const CseUiRect *r, const char *label,
                           CseColor fill, CseColor border, CseColor textColor, int fontPx)
{
    cse_ov_fill_round_rect(fg, r->x, r->y, r->w, r->h, r->h * 0.5f, fill);
    cse_ov_stroke_round_rect(fg, r->x, r->y, r->w, r->h, r->h * 0.5f, 1.2f, border);
    const float y = r->y + (r->h - (float)fontPx * 1.26f) * 0.5f - 0.5f;
    ov_text(fg, fonts, CSE_FACE_BODY, fontPx, r->x + r->w * 0.5f, y, textColor, CSE_ALIGN_CENTER, label);
}

static void draw_static_hud(CseDemo *demo, CseOverlay *fg, const CseUiLayout *l, bool benchmarkMode)
{
    const CseUiStrings *ui = &demo->scene->ui;
    const bool mobile = demo->mobileUi;
    const CseColor panel = cse_color(9, 13, 35, 218);
    const CseColor panelSoft = cse_color(9, 13, 35, 158);
    const CseColor border = cse_color(104, 226, 238, 100);
    const CseColor textMain = cse_color(242, 246, 255, 255);
    const CseColor textMuted = cse_color(163, 184, 222, 255);
    const CseColor gold = cse_color(255, 211, 122, 255);
    const CseColor cyan = cse_color(112, 236, 244, 255);
    const CseUiRect *tp = &l->titlePanel;
    cse_ov_fill_round_rect(fg, tp->x, tp->y, tp->w, tp->h, 17.0f, panel);
    cse_ov_stroke_round_rect(fg, tp->x, tp->y, tp->w, tp->h, 17.0f, 1.3f, border);
    const float iconX = mobile ? tp->x + 24.0f : tp->x + 29.0f;
    const float iconY = tp->y + tp->h * 0.5f;
    cse_ov_fill_diamond(fg, iconX, iconY, 12.0f, 17.0f, cyan);
    cse_ov_fill_diamond(fg, iconX, iconY, 7.0f, 10.5f, rgbc(0x14224A, 230));
    cse_ov_fill_circle(fg, iconX - 2.0f, iconY - 4.0f, 2.0f, cse_color(255, 255, 255, 190));
    if (mobile) {
        ov_text(fg, demo->fonts, CSE_FACE_DISPLAY, 28, tp->x + 49.0f, tp->y + 5.0f, textMain, CSE_ALIGN_LEFT, ui->title);
        ov_text(fg, demo->fonts, CSE_FACE_BODY, 13, tp->x + 51.0f, tp->y + 42.0f, textMuted, CSE_ALIGN_LEFT, ui->subtitle);
    } else {
        ov_text(fg, demo->fonts, CSE_FACE_DISPLAY, 31, tp->x + 58.0f, tp->y + 7.0f, textMain, CSE_ALIGN_LEFT, ui->title);
        ov_text(fg, demo->fonts, CSE_FACE_BODY, 14, tp->x + 60.0f, tp->y + 44.0f, textMuted, CSE_ALIGN_LEFT, ui->subtitle);
    }
    if (!mobile) {
        const CseUiRect *op = &l->objectivePanel;
        cse_ov_fill_round_rect(fg, op->x, op->y, op->w, op->h, 13.0f, panelSoft);
        cse_ov_stroke_round_rect(fg, op->x, op->y, op->w, op->h, 13.0f, 1.1f, cse_color(255, 211, 122, 80));
        cse_ov_fill_diamond(fg, op->x + 20.0f, op->y + op->h * 0.5f, 6.0f, 9.0f, gold);
        ov_text(fg, demo->fonts, CSE_FACE_DISPLAY, 18, op->x + 35.0f, op->y + 7.0f, gold, CSE_ALIGN_LEFT, ui->objectiveTitle);
        ov_text(fg, demo->fonts, CSE_FACE_BODY, 12, op->x + 36.0f, op->y + 30.0f, cse_color(206, 221, 244, 255), CSE_ALIGN_LEFT, ui->objectiveLine);
    }
    const char *badgeText = mobile ? ui->badgeMobile : ui->badgeDesktop;
    const int badgePx = mobile ? 13 : 14;
    const float badgeW = cse_fonts_width(demo->fonts, CSE_FACE_BODY, badgePx, badgeText) + 46.0f;
    const float badgeH = mobile ? 32.0f : 34.0f;
    const float badgeX = (mobile ? 944.0f : 938.0f) - badgeW;
    const float badgeY = mobile ? 18.0f : 20.0f;
    cse_ov_fill_round_rect(fg, badgeX, badgeY, badgeW, badgeH, badgeH * 0.5f, panelSoft);
    cse_ov_stroke_round_rect(fg, badgeX, badgeY, badgeW, badgeH, badgeH * 0.5f, 1.2f, border);
    cse_ov_fill_circle(fg, badgeX + 17.0f, badgeY + badgeH * 0.5f, 4.5f, cse_color(112, 245, 194, 255));
    cse_ov_fill_glow(fg, badgeX + 17.0f, badgeY + badgeH * 0.5f, 10.0f, cse_color(112, 245, 194, 90));
    ov_text(fg, demo->fonts, CSE_FACE_BODY, badgePx, badgeX + 29.0f, badgeY + (badgeH - (float)badgePx * 1.28f) * 0.5f,
            cse_color(208, 236, 250, 255), CSE_ALIGN_LEFT, badgeText);
    const CseColor btnFill = cse_color(16, 26, 60, 224);
    const float btnFont = mobile ? 13.0f : 14.0f;
    draw_button_ov(fg, demo->fonts, &l->btnSelftest, "自检", btnFill, cse_color(112, 232, 244, 150), cse_color(222, 248, 255, 255), (int)btnFont);
    draw_button_ov(fg, demo->fonts, &l->btnSave, "存档", btnFill, cse_color(255, 211, 122, 135), cse_color(255, 232, 178, 255), (int)btnFont);
    draw_button_ov(fg, demo->fonts, &l->btnLoad, "读档", btnFill, cse_color(255, 211, 122, 135), cse_color(255, 232, 178, 255), (int)btnFont);
    if (!mobile) {
        const char *stage = benchmarkMode ? ui->autoplayLabel : ui->stageBadge;
        ov_text(fg, demo->fonts, CSE_FACE_BODY, 12, 936.0f, 93.0f, rgbc(0xA8C8EE, 235), CSE_ALIGN_RIGHT, stage);
        ov_text(fg, demo->fonts, CSE_FACE_BODY, 13, 480.0f, 520.5f, cse_color(176, 196, 230, 245), CSE_ALIGN_CENTER, ui->hintDesktop);
    }
}

static void draw_dialogue_layer(CseDemo *demo, CseOverlay *fg, const CseUiLayout *l, int nodeIndex)
{
    const CseUiStrings *ui = &demo->scene->ui;
    const bool mobile = demo->mobileUi;
    const CseColor gold = cse_color(255, 211, 122, 255);
    const CseColor textMain = cse_color(242, 246, 255, 255);
    const CseUiRect *card = &l->dialogueCard;
    cse_ov_fill_round_rect(fg, card->x, card->y, card->w, card->h, 17.0f, cse_color(9, 13, 35, 234));
    cse_ov_stroke_round_rect(fg, card->x, card->y, card->w, card->h, 17.0f, 1.3f, cse_color(104, 226, 238, 130));
    const float avatarR = mobile ? 23.0f : 27.0f;
    const float avatarX = card->x + (mobile ? 31.0f : 44.0f);
    const float avatarY = card->y + card->h * 0.5f;
    cse_ov_fill_circle(fg, avatarX, avatarY, avatarR, cse_color(31, 61, 104, 245));
    cse_ov_draw_ring(fg, avatarX, avatarY, avatarR - 1.5f, 2.2f, 0.0f, 360.0f, cse_color(112, 236, 244, 210));
    cse_ov_fill_circle(fg, avatarX - avatarR * 0.25f, avatarY - avatarR * 0.25f, avatarR * 0.45f, cse_color(48, 96, 140, 125));
    const char *speaker = "引擎";
    const char *bodyText = ui->readyMessage;
    int choiceCount = 0;
    if (nodeIndex >= 0 && nodeIndex < demo->dialogue->nodeCount) {
        const CseDialogueNode *node = &demo->dialogue->nodes[nodeIndex];
        speaker = node->speaker; bodyText = node->text; choiceCount = node->choiceCount;
    }
    uint32_t initialCp = 0;
    cse_utf8_next(speaker, &initialCp);
    char initial[5] = { 0 };
    if (initialCp != 0) cse_utf8_encode(initialCp, initial);
    const int avatarPx = mobile ? 23 : 26;
    ov_text(fg, demo->fonts, CSE_FACE_DISPLAY, avatarPx, avatarX, avatarY - (float)avatarPx * 0.64f, cse_color(244, 249, 255, 255), CSE_ALIGN_CENTER, initial);
    const float textX = card->x + (mobile ? 64.0f : 84.0f);
    const float speakerY = card->y + (mobile ? 7.0f : 9.0f);
    ov_text(fg, demo->fonts, CSE_FACE_DISPLAY, mobile ? 17 : 18, textX, speakerY, gold, CSE_ALIGN_LEFT, speaker);
    const float textY = card->y + (mobile ? 29.0f : 35.0f);
    const float textMaxW = choiceCount > 0 ? (mobile ? 338.0f : 520.0f) : (mobile ? 572.0f : 790.0f);
    const int bodyPx = mobile ? 16 : 18;
    const float lineH = mobile ? 20.5f : 23.0f;
    cse_fonts_draw_wrapped(fg, demo->fonts, CSE_FACE_BODY, bodyPx, textX, textY, textMaxW, lineH, 2,
                           cse_color(238, 243, 255, 255), CSE_ALIGN_LEFT, bodyText);
    if (choiceCount > 0 && nodeIndex >= 0) {
        const CseDialogueNode *node = &demo->dialogue->nodes[nodeIndex];
        for (int i = 0; i < l->choiceCount && i < node->choiceCount; i++) {
            const CseUiRect *cr = &l->choices[i];
            cse_ov_fill_round_rect(fg, cr->x, cr->y, cr->w, cr->h, cr->h * 0.5f, cse_color(24, 44, 82, 238));
            cse_ov_stroke_round_rect(fg, cr->x, cr->y, cr->w, cr->h, cr->h * 0.5f, 1.25f, cse_color(112, 236, 244, 185));
            cse_ov_fill_circle(fg, cr->x + 17.0f, cr->y + cr->h * 0.5f, 8.5f, cse_color(112, 236, 244, 230));
            char number[4];
            snprintf(number, sizeof(number), "%d", i + 1);
            ov_text(fg, demo->fonts, CSE_FACE_BODY, 13, cr->x + 17.0f, cr->y + (cr->h - 16.0f) * 0.5f, cse_color(9, 24, 48, 255), CSE_ALIGN_CENTER, number);
            const int choicePx = mobile ? 15 : 16;
            ov_text(fg, demo->fonts, CSE_FACE_BODY, choicePx, cr->x + 32.0f, cr->y + (cr->h - (float)choicePx * 1.29f) * 0.5f, textMain, CSE_ALIGN_LEFT, node->choices[i].text);
        }
    }
}

static void draw_touch_controls(CseDemo *demo, CseOverlay *fg, const CseUiLayout *l)
{
    const float jx = l->joystickX, jy = l->joystickY, jr = l->joystickRadius;
    const float heldLen = sqrtf(demo->touchMoveX * demo->touchMoveX + demo->touchMoveY * demo->touchMoveY);
    const float clampK = heldLen > 1.0f ? 1.0f / heldLen : 1.0f;
    const float kx = jx + demo->touchMoveX * clampK * 31.0f;
    const float ky = jy + demo->touchMoveY * clampK * 31.0f;
    cse_ov_fill_circle(fg, jx, jy, jr - 2.0f, cse_color(12, 23, 50, 128));
    cse_ov_draw_ring(fg, jx, jy, jr - 3.0f, 2.4f, 0.0f, 360.0f, cse_color(183, 224, 245, 135));
    cse_ov_draw_ring(fg, jx, jy, 18.0f, 1.2f, 0.0f, 360.0f, cse_color(183, 224, 245, 72));
    for (int i = 0; i < 4; i++) {
        const float a = (float)i * CSE_PI * 0.5f;
        cse_ov_fill_diamond(fg, jx + cosf(a) * 38.0f, jy + sinf(a) * 38.0f, 3.2f, 3.2f, cse_color(190, 229, 247, 120));
    }
    cse_ov_fill_circle(fg, kx, ky, 21.0f, cse_color(75, 207, 220, demo->touchAttack ? 210 : 165));
    cse_ov_fill_circle(fg, kx - 5.0f, ky - 5.0f, 7.0f, cse_color(224, 252, 255, 102));
    const float ax = l->attackX, ay = l->attackY, ar = l->attackRadius;
    cse_ov_fill_circle(fg, ax, ay, ar, cse_color(33, 91, 112, demo->touchAttack ? 228 : 188));
    cse_ov_draw_ring(fg, ax, ay, ar - 1.2f, 2.4f, 0.0f, 360.0f, cse_color(128, 244, 249, 230));
    ov_text(fg, demo->fonts, CSE_FACE_DISPLAY, 23, ax, ay - 15.0f, cse_color(244, 252, 255, 255), CSE_ALIGN_CENTER, "挥击");
    const float tx = l->talkX, ty = l->talkY, tr2 = l->talkRadius;
    cse_ov_fill_circle(fg, tx, ty, tr2, cse_color(43, 55, 108, demo->touchTalk ? 230 : 192));
    cse_ov_draw_ring(fg, tx, ty, tr2 - 1.2f, 2.2f, 0.0f, 360.0f, cse_color(255, 211, 122, 220));
    ov_text(fg, demo->fonts, CSE_FACE_DISPLAY, 18, tx, ty - 11.5f, cse_color(255, 240, 205, 255), CSE_ALIGN_CENTER, "对话");
}

static void draw_dynamic_overlay(CseDemo *demo, CseOverlay *fg, const CseUiLayout *l, bool benchmarkMode)
{
    (void)benchmarkMode;
    if (demo->mobileUi) draw_touch_controls(demo, fg, l);
    if (demo->toastTimer > 0.0f && demo->toast[0] != '\0') {
        const float alphaF = CSE_MIN(1.0f, demo->toastTimer / 0.35f);
        const float textW = cse_fonts_width(demo->fonts, CSE_FACE_BODY, 16, demo->toast);
        const float w = textW + 42.0f, h = 34.0f;
        const float x = (960.0f - w) * 0.5f;
        const float y = l->dialogueCard.y - 44.0f;
        cse_ov_fill_round_rect(fg, x, y, w, h, 17.0f, cse_color(10, 18, 42, (uint8_t)(232 * alphaF)));
        cse_ov_stroke_round_rect(fg, x, y, w, h, 17.0f, 1.2f, cse_color(255, 211, 122, (uint8_t)(150 * alphaF)));
        ov_text(fg, demo->fonts, CSE_FACE_BODY, 16, 480.0f, y + 6.0f, cse_color(255, 236, 192, (uint8_t)(255 * alphaF)), CSE_ALIGN_CENTER, demo->toast);
    }
}

static bool bake_ui_caches(CseDemo *demo)
{
    if (!cse_ov_init(&demo->fx, CSE_LOGICAL_WIDTH, CSE_LOGICAL_HEIGHT)) return false;
    for (int b = 0; b < 2; b++) {
        if (!cse_ov_init(&demo->uiHud[b], CSE_LOGICAL_WIDTH, CSE_LOGICAL_HEIGHT)) return false;
        CseUiLayout l;
        cse_demo_compute_layout(demo, demo->dialogueNode, &l);
        draw_static_hud(demo, &demo->uiHud[b], &l, b == 1);
    }
    if (!cse_ov_init(&demo->uiReady, CSE_LOGICAL_WIDTH, CSE_LOGICAL_HEIGHT)) return false;
    {
        CseUiLayout l;
        cse_demo_compute_layout(demo, -1, &l);
        draw_dialogue_layer(demo, &demo->uiReady, &l, -1);
    }
    for (int i = 0; i < demo->dialogue->nodeCount && i < CSE_MAX_DIALOGUE_NODES; i++) {
        if (!cse_ov_init(&demo->uiDialogue[i], CSE_LOGICAL_WIDTH, CSE_LOGICAL_HEIGHT)) return false;
        CseUiLayout l;
        cse_demo_compute_layout(demo, i, &l);
        draw_dialogue_layer(demo, &demo->uiDialogue[i], &l, i);
    }
    return true;
}

static void free_ui_caches(CseDemo *demo)
{
    cse_ov_shutdown(&demo->fx);
    cse_ov_shutdown(&demo->uiHud[0]);
    cse_ov_shutdown(&demo->uiHud[1]);
    cse_ov_shutdown(&demo->uiReady);
    for (int i = 0; i < CSE_MAX_DIALOGUE_NODES; i++) cse_ov_shutdown(&demo->uiDialogue[i]);
}

void cse_demo_build_layers(CseDemo *demo, bool benchmarkMode)
{
    if (demo == NULL || !demo->ready) return;
    const bool prof = demo->profileEnabled;
    uint64_t tPrev = prof ? cse_time_ns() : 0;
    cse_batch_clear(&demo->batch);
    cse_ov_clear(&demo->decals);
    cse_ov_clear(&demo->fx);
    const int nodeIndex = benchmarkMode ? benchmark_node_index(demo, demo->time) : demo->dialogueNode;
    // Opaque geometry.
    for (int i = 0; i < demo->scene->actorCount; i++) {
        const CseActorDef *def = &demo->scene->actors[i];
        float x, z, yaw;
        actor_world_position(demo, i, &x, &z, &yaw, benchmarkMode);
        const bool isHero = (i == demo->heroIndex);
        const float move = isHero ? demo->heroMove : 0.0f;
        const float attack = isHero ? (demo->attackTimer > 0.0f ? 1.0f - demo->attackTimer / demo->attackDuration : 0.0f) : 0.0f;
        CsePoseInput pose;
        pose.style = demo->models[i].style;
        pose.time = demo->time;
        pose.moveSpeed = move;
        pose.attackPhase = attack;
        pose.worldX = x; pose.worldZ = z; pose.yawRad = yaw;
        pose.scale = def->scale;
        pose.phase = def->phase;
        CseMat4 bones[CSE_MAX_BONES];
        cse_model_pose(&demo->models[i], &pose, bones);
        cse_model_emit(&demo->models[i], bones, &demo->camera, &demo->batch);
    }
    for (int i = 0; i < demo->scene->propCount; i++) {
        cse_prop_emit(&demo->scene->props[i], &demo->camera, demo->time, &demo->batch);
    }
    if (prof) {
        const uint64_t now = cse_time_ns();
        demo->profile.geometryNs += now - tPrev;
        tPrev = now;
    }
    for (int i = 0; i < demo->scene->actorCount; i++) {
        float x, z, yaw;
        actor_world_position(demo, i, &x, &z, &yaw, benchmarkMode);
        draw_shadow_mask(demo, i, &demo->decals, x, z);
        (void)yaw;
    }
    if (prof) {
        const uint64_t now = cse_time_ns();
        demo->profile.shadowNs += now - tPrev;
        tPrev = now;
    }
    for (int i = 0; i < demo->scene->telegraphCount; i++) {
        draw_cached_telegraph(demo, i, &demo->decals, demo->time);
    }
    if (prof) {
        const uint64_t now = cse_time_ns();
        demo->profile.telegraphNs += now - tPrev;
        tPrev = now;
    }
    // Dynamic particle/slash effects, then pre-rendered UI layers composited above them.
    build_fx_particles(demo, &demo->fx);
    if (prof) {
        const uint64_t now = cse_time_ns();
        demo->profile.particlesNs += now - tPrev;
        tPrev = now;
    }
    build_slash_fx(demo, &demo->fx);
    if (prof) {
        const uint64_t now = cse_time_ns();
        demo->profile.slashNs += now - tPrev;
        tPrev = now;
    }
    const CseOverlay *hud = &demo->uiHud[benchmarkMode ? 1 : 0];
    const CseOverlay *dialogueLayer = (nodeIndex >= 0 && nodeIndex < demo->dialogue->nodeCount && demo->uiDialogue[nodeIndex].pixels != NULL)
                                    ? &demo->uiDialogue[nodeIndex] : &demo->uiReady;
    CseUiLayout layout;
    cse_demo_compute_layout(demo, nodeIndex, &layout);
    memcpy(demo->foreground.pixels, demo->fx.pixels, (size_t)CSE_LOGICAL_WIDTH * (size_t)CSE_LOGICAL_HEIGHT * 4u);
    // Only composite the screen bands where each pre-rendered UI layer has content.
    if (demo->mobileUi) {
        cse_ov_composite_over_rows(hud, &demo->foreground, 0, 100);
    } else {
        cse_ov_composite_over_rows(hud, &demo->foreground, 0, 160);
        cse_ov_composite_over_rows(hud, &demo->foreground, 516, CSE_LOGICAL_HEIGHT);
    }
    cse_ov_composite_over_rows(dialogueLayer, &demo->foreground,
                               (int)layout.dialogueCard.y - 2, (int)(layout.dialogueCard.y + layout.dialogueCard.h) + 3);
    draw_dynamic_overlay(demo, &demo->foreground, &layout, benchmarkMode);
    demo->layout = layout;
    if (prof) {
        const uint64_t now = cse_time_ns();
        demo->profile.uiNs += now - tPrev;
        demo->profile.frames++;
    }
}

bool cse_demo_state_to_json(const CseDemo *demo, char *out, size_t outCap)
{
    if (demo == NULL || out == NULL || outCap == 0) return false;
    const int n = snprintf(out, outCap,
        "{\"scene\":\"%s\",\"time\":%.3f,\"hero_x\":%.3f,\"hero_z\":%.3f,\"hero_yaw_deg\":%.2f,"
        "\"dialogue_node\":%d,\"dialogue_count\":%d,\"flags\":%u,\"volume\":%.2f,\"actors\":%d,"
        "\"props\":%d,\"telegraphs\":%d}",
        demo->scene->id, (double)demo->time, (double)demo->heroX, (double)demo->heroZ,
        (double)(demo->heroYawRad / CSE_DEG2RAD), demo->dialogueNode, demo->dialogue->nodeCount,
        demo->saveFlags, (double)demo->volume, demo->scene->actorCount, demo->scene->propCount,
        demo->scene->telegraphCount);
    return n > 0 && (size_t)n < outCap;
}
