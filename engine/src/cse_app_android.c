#if defined(__ANDROID__)

#include "raylib.h"
#include "rlgl.h"

#include "cse_audio.h"
#include "cse_data.h"
#include "cse_demo.h"
#include "cse_platform.h"
#include "cse_selftest.h"

#include <android_native_app_glue.h>
#include <GLES2/gl2.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

extern struct android_app *GetAndroidApp(void);

typedef struct AndroidView {
    int screenW, screenH;
    int vx, vy, vw, vh;
    float scale;
} AndroidView;

typedef enum TouchKind {
    TOUCH_NONE = 0,
    TOUCH_JOYSTICK,
    TOUCH_ATTACK,
    TOUCH_TALK,
    TOUCH_UI
} TouchKind;

typedef struct TouchSlot {
    int id;
    TouchKind kind;
    bool active;
    bool seen;
} TouchSlot;

static AndroidView g_view;
static TouchSlot g_touches[10];
static bool g_lastGlOk = true;

static bool android_save_screenshot(const char *path, char *err, size_t errCap);

static void file_stamp(char *out, size_t cap)
{
    time_t now = time(NULL);
    struct tm t;
    localtime_r(&now, &t);
    strftime(out, cap, "%Y%m%d_%H%M%S", &t);
}

static void ensure_parent_dir(const char *path)
{
    char dir[1024];
    snprintf(dir, sizeof(dir), "%s", path);
    char *slash = strrchr(dir, '/');
    if (slash != NULL) {
        *slash = '\0';
        cse_platform_ensure_dir(dir);
    }
}

static Texture2D make_overlay_texture(const void *pixels)
{
    Image img = { 0 };
    img.data = (void *)pixels;
    img.width = CSE_LOGICAL_WIDTH;
    img.height = CSE_LOGICAL_HEIGHT;
    img.mipmaps = 1;
    img.format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8;
    Texture2D texture = LoadTextureFromImage(img);
    SetTextureFilter(texture, TEXTURE_FILTER_BILINEAR);
    SetTextureWrap(texture, TEXTURE_WRAP_CLAMP);
    return texture;
}

static Texture2D make_background_texture(const uint16_t *rgb565)
{
    const size_t count = (size_t)CSE_LOGICAL_WIDTH * (size_t)CSE_LOGICAL_HEIGHT;
    uint8_t *rgba = (uint8_t *)malloc(count * 4u);
    if (rgba == NULL) {
        Texture2D bad = { 0 };
        return bad;
    }
    for (size_t i = 0; i < count; i++) {
        const uint32_t rgb = cse_rgb_from_rgb565(rgb565[i]);
        rgba[i * 4 + 0] = (uint8_t)((rgb >> 16) & 255u);
        rgba[i * 4 + 1] = (uint8_t)((rgb >> 8) & 255u);
        rgba[i * 4 + 2] = (uint8_t)(rgb & 255u);
        rgba[i * 4 + 3] = 255u;
    }
    Texture2D texture = make_overlay_texture(rgba);
    free(rgba);
    return texture;
}

static void update_view(void)
{
    const int rw = GetRenderWidth();
    const int rh = GetRenderHeight();
    g_view.screenW = rw > 0 ? rw : CSE_LOGICAL_WIDTH;
    g_view.screenH = rh > 0 ? rh : CSE_LOGICAL_HEIGHT;
    const float sx = (float)g_view.screenW / (float)CSE_LOGICAL_WIDTH;
    const float sy = (float)g_view.screenH / (float)CSE_LOGICAL_HEIGHT;
    g_view.scale = fminf(sx, sy);
    g_view.vw = (int)lroundf((float)CSE_LOGICAL_WIDTH * g_view.scale);
    g_view.vh = (int)lroundf((float)CSE_LOGICAL_HEIGHT * g_view.scale);
    if (g_view.vw > g_view.screenW) g_view.vw = g_view.screenW;
    if (g_view.vh > g_view.screenH) g_view.vh = g_view.screenH;
    g_view.vx = (g_view.screenW - g_view.vw) / 2;
    g_view.vy = (g_view.screenH - g_view.vh) / 2;
}

static bool point_in_rect_touch(float x, float y, const CseUiRect *r)
{
    return x >= r->x && y >= r->y && x <= r->x + r->w && y <= r->y + r->h;
}

static void draw_texture_full(Texture2D tex)
{
    const Rectangle src = { 0.0f, 0.0f, (float)tex.width, (float)tex.height };
    const Rectangle dst = { 0.0f, 0.0f, (float)CSE_LOGICAL_WIDTH, (float)CSE_LOGICAL_HEIGHT };
    DrawTexturePro(tex, src, dst, (Vector2){ 0.0f, 0.0f }, 0.0f, WHITE);
}

static bool android_render(CseDemo *demo, Texture2D bgTex, Texture2D decalsTex, Texture2D fgTex,
                           const char *capturePath, char *captureErr, size_t captureErrCap)
{
    update_view();
    BeginDrawing();
    rlDisableDepthTest();
    rlDisableDepthMask();
    rlDisableScissorTest();
    rlDrawRenderBatchActive();
    glViewport(0, 0, g_view.screenW, g_view.screenH);
    glDepthMask(GL_TRUE);
    glClearColor(0.018f, 0.024f, 0.055f, 1.0f);
    glClearDepthf(1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    rlViewport(g_view.vx, g_view.vy, g_view.vw, g_view.vh);
    rlMatrixMode(RL_PROJECTION);
    rlLoadIdentity();
    rlOrtho(0.0f, (float)CSE_LOGICAL_WIDTH, (float)CSE_LOGICAL_HEIGHT, 0.0f, 0.0f, 1.0f);
    rlMatrixMode(RL_MODELVIEW);
    rlLoadIdentity();
    rlDisableDepthTest();
    rlDisableDepthMask();
    rlEnableColorBlend();
    rlSetBlendMode(RL_BLEND_ALPHA);

    draw_texture_full(bgTex);
    UpdateTexture(decalsTex, demo->decals.pixels);
    BeginBlendMode(BLEND_ALPHA_PREMULTIPLY);
    draw_texture_full(decalsTex);
    EndBlendMode();
    rlDrawRenderBatchActive();

    // Opaque geometry: screen-space triangles with CPU-projected depth in [0,1].
    // With rlOrtho(0,W,H,0,0,1), z = -depth maps near -> -1 and far -> +1 in NDC.
    glDepthMask(GL_TRUE);
    glClear(GL_DEPTH_BUFFER_BIT);
    rlEnableDepthTest();
    glDepthFunc(GL_LEQUAL);
    rlDisableColorBlend();
    rlBegin(RL_TRIANGLES);
    for (int i = 0; i < demo->batch.count; i++) {
        const CseScreenTri *t = &demo->batch.items[i];
        const uint32_t rgb = cse_rgb_from_rgb565(t->color);
        rlColor4ub((unsigned char)((rgb >> 16) & 255u), (unsigned char)((rgb >> 8) & 255u), (unsigned char)(rgb & 255u), 255);
        rlVertex3f(t->x0, t->y0, -t->z0);
        rlVertex3f(t->x1, t->y1, -t->z1);
        rlVertex3f(t->x2, t->y2, -t->z2);
    }
    rlEnd();
    rlDrawRenderBatchActive();
    rlDisableDepthTest();
    rlDisableDepthMask();

    UpdateTexture(fgTex, demo->foreground.pixels);
    rlEnableColorBlend();
    rlSetBlendMode(RL_BLEND_ALPHA_PREMULTIPLY);
    draw_texture_full(fgTex);
    rlSetBlendMode(RL_BLEND_ALPHA);
    rlDrawRenderBatchActive();
    // Read the framebuffer while the freshly drawn back buffer is still current.
    bool shotOk = true;
    if (capturePath != NULL && capturePath[0] != '\0') {
        shotOk = android_save_screenshot(capturePath, captureErr, captureErrCap);
    }
    EndDrawing();

    bool ok = true;
    GLenum err = glGetError();
    while (err != GL_NO_ERROR) {
        ok = false;
        err = glGetError();
    }
    g_lastGlOk = ok;
    return ok && shotOk;
}

static void reset_touch_state(void)
{
    memset(g_touches, 0, sizeof(g_touches));
    for (int i = 0; i < 10; i++) g_touches[i].id = -1;
}

static TouchSlot *find_touch_slot(int id)
{
    for (int i = 0; i < 10; i++) if (g_touches[i].active && g_touches[i].id == id) return &g_touches[i];
    return NULL;
}

static TouchSlot *alloc_touch_slot(int id)
{
    for (int i = 0; i < 10; i++) {
        if (!g_touches[i].active) {
            g_touches[i].active = true;
            g_touches[i].seen = true;
            g_touches[i].id = id;
            g_touches[i].kind = TOUCH_NONE;
            return &g_touches[i];
        }
    }
    return NULL;
}

static void map_touch_to_logical(Vector2 raw, float *lx, float *ly)
{
    if (g_view.scale <= 0.0001f) g_view.scale = 1.0f;
    *lx = (raw.x - (float)g_view.vx) / g_view.scale;
    *ly = (raw.y - (float)g_view.vy) / g_view.scale;
}

static void* android_get_storage_dir(bool externalPreferred)
{
    struct android_app *app = GetAndroidApp();
    if (app == NULL || app->activity == NULL) return NULL;
    if (externalPreferred && app->activity->externalDataPath != NULL && app->activity->externalDataPath[0] != '\0') {
        return (void *)app->activity->externalDataPath;
    }
    return (void *)app->activity->internalDataPath;
}

static bool android_save_screenshot(const char *path, char *err, size_t errCap)
{
    ensure_parent_dir(path);
    Image image = LoadImageFromScreen();
    if (image.data == NULL || image.width <= 0 || image.height <= 0) {
        cse_set_error(err, errCap, "Android screenshot: framebuffer readback failed");
        return false;
    }
    const bool ok = ExportImage(image, path);
    UnloadImage(image);
    if (!ok) cse_set_error(err, errCap, "Android screenshot: PNG export failed");
    return ok;
}

static void run_selftest_android(CseSelfTestReport *report, CseDemo *demo, CseAudio *audio)
{
    const bool frameOk = g_lastGlOk && demo->batch.count > 0;
    cse_selftest_run(report, demo, audio, "cse_selftest_tmp.sav", "Android arm64-v8a · GLES 2.0", frameOk);
    snprintf(report->screenshotMessage, sizeof(report->screenshotMessage), "点击“保存截图”可保存本页 PNG 到应用外部目录");
    cse_audio_play_selftest(audio);
}

int main(int argc, char **argv)
{
    (void)argc; (void)argv;
    SetTraceLogLevel(LOG_INFO);
    // Requested size only selects landscape orientation on Android; the surface uses display size.
    InitWindow(1280, 720, "Rift Observatory - CSE GLES Demo");
    SetTargetFPS(60);
    SetExitKey(KEY_NULL);
    const char *resources = "resources";
    CseSceneConfig scene;
    CseDialogue dialogue;
    char err[512] = { 0 };
    if (cse_scene_load("resources/data/demo_scene.json", &scene, err, sizeof(err)) != CSE_OK) {
        TraceLog(LOG_ERROR, "CSE: scene load failed: %s", err);
        CloseWindow();
        return 2;
    }
    if (cse_dialogue_load("resources/data/demo_dialogue.json", &dialogue, err, sizeof(err)) != CSE_OK) {
        TraceLog(LOG_ERROR, "CSE: dialogue load failed: %s", err);
        CloseWindow();
        return 2;
    }
    CseDemo demo;
    if (!cse_demo_init(&demo, &scene, &dialogue, resources, "cse_demo.sav", true, err, sizeof(err))) {
        TraceLog(LOG_ERROR, "CSE: demo init failed: %s", err);
        CloseWindow();
        return 2;
    }
    Texture2D bgTex = make_background_texture(demo.backdrop.pixels);
    Texture2D decalsTex = make_overlay_texture(demo.decals.pixels);
    Texture2D fgTex = make_overlay_texture(demo.foreground.pixels);
    if (bgTex.id == 0 || decalsTex.id == 0 || fgTex.id == 0) {
        TraceLog(LOG_ERROR, "CSE: GLES texture creation failed");
        cse_demo_shutdown(&demo);
        CloseWindow();
        return 2;
    }
    CseAudio audio;
    cse_audio_init(&audio, resources, demo.volume);
    CseSystemInfo sys;
    cse_platform_get_info(&sys);
    reset_touch_state();
    int uiMode = 0; // 0 demo, 1 selftest result page
    CseSelfTestReport report;
    memset(&report, 0, sizeof(report));
    bool capturePage = false;
    char captureShotPath[1024] = { 0 };
    char captureShotErr[160] = { 0 };
    uint64_t last = cse_time_ns();
    while (!WindowShouldClose()) {
        const uint64_t now = cse_time_ns();
        float dt = (float)((double)(now - last) / 1.0e9);
        last = now;
        dt = CSE_CLAMP(dt, 0.0001f, 0.05f);
        update_view();
        for (int i = 0; i < 10; i++) g_touches[i].seen = false;
        CseDemoInput input;
        memset(&input, 0, sizeof(input));
        input.choiceKey = -1;
        bool pageBack = false, pageRerun = false, pageShot = false;
        float joyX = 0.0f, joyY = 0.0f;
        bool attackHeld = false, talkHeld = false;
        const int touchCount = GetTouchPointCount();
        for (int i = 0; i < touchCount && i < 10; i++) {
            const int id = GetTouchPointId(i);
            const Vector2 raw = GetTouchPosition(i);
            if (raw.x < 0.0f && raw.y < 0.0f) continue;
            float lx = 0.0f, ly = 0.0f;
            map_touch_to_logical(raw, &lx, &ly);
            TouchSlot *slot = find_touch_slot(id);
            if (slot == NULL) {
                slot = alloc_touch_slot(id);
                if (slot == NULL) continue;
                if (uiMode == 0) {
                    // Hit regions mirror the pre-rendered mobile layout.
                    const float jx = 74.0f, jy = 454.0f, jr = 52.0f;
                    const float ax = 884.0f, ay = 468.0f, ar = 40.0f;
                    const float tx = 884.0f, ty = 384.0f, tr = 30.0f;
                    const float dxj = lx - jx, dyj = ly - jy;
                    const float dxa = lx - ax, dya = ly - ay;
                    const float dxt = lx - tx, dyt = ly - ty;
                    if (dxj * dxj + dyj * dyj <= jr * jr) {
                        slot->kind = TOUCH_JOYSTICK;
                    } else if (dxa * dxa + dya * dya <= ar * ar) {
                        slot->kind = TOUCH_ATTACK;
                        input.attack = true;
                    } else if (dxt * dxt + dyt * dyt <= tr * tr) {
                        slot->kind = TOUCH_TALK;
                        input.interact = true;
                    } else {
                        slot->kind = TOUCH_UI;
                        input.pointerDown = true;
                        input.pointerClicked = true;
                        input.pointerX = lx;
                        input.pointerY = ly;
                    }
                } else {
                    slot->kind = TOUCH_UI;
                    CseSelfTestButtons buttons;
                    cse_selftest_buttons(&buttons);
                    if (point_in_rect_touch(lx, ly, &buttons.back)) pageBack = true;
                    else if (point_in_rect_touch(lx, ly, &buttons.rerun)) pageRerun = true;
                    else if (point_in_rect_touch(lx, ly, &buttons.screenshot)) pageShot = true;
                }
            } else {
                slot->seen = true;
            }
            if (slot->kind == TOUCH_JOYSTICK && uiMode == 0) {
                joyX = (lx - 74.0f) / 34.0f;
                joyY = (ly - 454.0f) / 34.0f;
                const float len = sqrtf(joyX * joyX + joyY * joyY);
                if (len > 1.0f) { joyX /= len; joyY /= len; }
            } else if (slot->kind == TOUCH_ATTACK && uiMode == 0) {
                attackHeld = true;
            } else if (slot->kind == TOUCH_TALK && uiMode == 0) {
                talkHeld = true;
            }
        }
        // Release touches that disappeared this frame.
        for (int i = 0; i < 10; i++) {
            if (g_touches[i].active && !g_touches[i].seen) {
                g_touches[i].active = false;
                g_touches[i].kind = TOUCH_NONE;
            }
        }
        input.moveX = joyX; input.moveY = joyY;
        input.touchAttackHeld = attackHeld;
        input.touchTalkHeld = talkHeld;
        bool wantSelftest = false;
        if (uiMode == 0) {
            cse_demo_update(&demo, &input, dt, false);
            if (demo.events.sfxAttack) cse_audio_play_attack(&audio);
            if (demo.events.sfxClick) cse_audio_play_click(&audio);
            if (demo.events.sfxSave) cse_audio_play_save(&audio);
            if (demo.events.sfxLoad) cse_audio_play_load(&audio);
            if (demo.events.requestSelftest) wantSelftest = true;
            cse_audio_update(&audio);
            cse_demo_build_layers(&demo, false);
        } else {
            if (pageBack) {
                uiMode = 0;
                cse_audio_play_click(&audio);
            } else if (pageRerun) {
                run_selftest_android(&report, &demo, &audio);
            } else if (pageShot) {
                capturePage = true;
                {
                    const char *extDir = (const char *)android_get_storage_dir(true);
                    if (extDir == NULL) extDir = ".";
                    char dirPath[768], stamp[40];
                    file_stamp(stamp, sizeof(stamp));
                    snprintf(dirPath, sizeof(dirPath), "%s/screenshots", extDir);
                    cse_platform_ensure_dir(dirPath);
                    snprintf(captureShotPath, sizeof(captureShotPath), "%s/selftest_%s.png", dirPath, stamp);
                }
                cse_audio_play_click(&audio);
            }
            CseDemoInput idle;
            memset(&idle, 0, sizeof(idle)); idle.choiceKey = -1;
            cse_demo_update(&demo, &idle, dt, false);
            cse_audio_update(&audio);
            cse_demo_build_layers(&demo, false);
            cse_selftest_draw_page(&demo.foreground, demo.fonts, &report, true);
        }
        const bool frameOk = android_render(&demo, bgTex, decalsTex, fgTex, capturePage ? captureShotPath : NULL,
                                            captureShotErr, sizeof(captureShotErr));
        if (wantSelftest) {
            run_selftest_android(&report, &demo, &audio);
            uiMode = 1;
        }
        if (capturePage) {
            capturePage = false;
            const char *extDir = (const char *)android_get_storage_dir(true);
            if (extDir == NULL) extDir = ".";
            if (frameOk) {
                snprintf(report.screenshotPath, sizeof(report.screenshotPath), "%s", captureShotPath);
                snprintf(report.screenshotMessage, sizeof(report.screenshotMessage), "截图已保存到应用外部目录 screenshots/");
                cse_audio_play_save(&audio);
            } else {
                snprintf(report.screenshotMessage, sizeof(report.screenshotMessage), "截图保存失败：%s",
                         captureShotErr[0] ? captureShotErr : "GLES 输出异常");
            }
            char reportPath[1024];
            snprintf(reportPath, sizeof(reportPath), "%s/reports", extDir);
            cse_platform_ensure_dir(reportPath);
            char reportFile[1024];
            snprintf(reportFile, sizeof(reportFile), "%s/selftest_latest.json", reportPath);
            char jsonErr[160] = { 0 };
            cse_selftest_write_json(&report, reportFile, jsonErr, sizeof(jsonErr));
            TraceLog(LOG_INFO, "CSE selftest: %s (%d/%d), screenshot=%s", report.pass ? "PASS" : "FAIL",
                     report.passed, report.count, report.screenshotPath);
        }
        // Surface Android hardware back as leaving the result page first.
        if (IsKeyPressed(KEY_BACK)) {
            if (uiMode == 1) { uiMode = 0; reset_touch_state(); }
            else break;
        }
    }
    cse_audio_shutdown(&audio);
    UnloadTexture(fgTex);
    UnloadTexture(decalsTex);
    UnloadTexture(bgTex);
    cse_demo_shutdown(&demo);
    CloseWindow();
    return 0;
}

#endif
