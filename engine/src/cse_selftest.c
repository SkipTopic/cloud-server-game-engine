#include "cse_selftest.h"

#include "cse_json.h"
#include "cse_mesh.h"
#include "cse_platform.h"
#include "cse_raster.h"
#include "cse_save.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static inline CseColor rgbc(uint32_t rgb, uint8_t a)
{
    return cse_color_rgb(rgb, a);
}

static void st_add(CseSelfTestReport *report, const char *id, const char *title, bool pass, const char *detail)
{
    if (report->count >= CSE_SELFTEST_MAX_ITEMS) return;
    CseSelfTestItem *it = &report->items[report->count++];
    memset(it, 0, sizeof(*it));
    snprintf(it->id, sizeof(it->id), "%s", id);
    snprintf(it->title, sizeof(it->title), "%s", title);
    snprintf(it->detail, sizeof(it->detail), "%s", detail != NULL ? detail : "");
    it->pass = pass;
    if (pass) report->passed++; else report->failed++;
}

static bool st_json_parser(void)
{
    CseJson *root = NULL;
    char err[128];
    const char *valid = "{\"a\":[1,true,\"x\\u7834\"],\"b\":-2.5e2}";
    if (cse_json_parse(valid, strlen(valid), &root, err, sizeof(err)) != CSE_OK || root == NULL) return false;
    const bool shapeOk = cse_json_type(cse_json_object_get(root, "a")) == CSE_JSON_ARRAY &&
                         cse_json_count(cse_json_object_get(root, "a")) == 3 &&
                         cse_json_float(cse_json_object_get(root, "b"), 0.0f) == -250.0f;
    cse_json_free(root);
    const char *invalid[] = { "{\"a\":}", "[1,2,]", "{\"a\":1,\"a\":2}", "\"\\uD800\"", "01" };
    bool rejectsAll = true;
    for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
        CseJson *bad = NULL;
        if (cse_json_parse(invalid[i], strlen(invalid[i]), &bad, err, sizeof(err)) == CSE_OK) {
            rejectsAll = false;
            cse_json_free(bad);
        }
    }
    return shapeOk && rejectsAll;
}

static bool st_rgb565(void)
{
    const uint16_t red = cse_rgb565_from_rgb(0xFF0000u);
    const uint16_t green = cse_rgb565_from_rgb(0x00FF00u);
    const uint16_t blue = cse_rgb565_from_rgb(0x0000FFu);
    const uint32_t dr = cse_rgb_from_rgb565(red), dg = cse_rgb_from_rgb565(green), db = cse_rgb_from_rgb565(blue);
    const uint16_t blended = cse_rgb565_blend(cse_rgb565_from_rgb(0x000000u), 0xFFFFFFu, 128u);
    const uint16_t blendedBack = cse_rgb565_blend(0, 0xFFFFFFu, 0);
    return red == 0xF800u && green == 0x07E0u && blue == 0x001Fu &&
           ((dr >> 16) & 255) >= 250 && ((dg >> 8) & 255) >= 250 && (db & 255) >= 250 &&
           blended != 0 && blended != 0xFFFFu && blendedBack == 0;
}

static bool st_raster(void)
{
    CseRaster raster;
    if (!cse_raster_init(&raster, 64, 64)) return false;
    uint16_t bg[64 * 64];
    for (int i = 0; i < 64 * 64; i++) bg[i] = 0;
    cse_raster_begin_frame(&raster, bg);
    CseScreenTri farTri = { 0, 0, 0.72f, 64, 0, 0.72f, 0, 64, 0.72f, cse_rgb565_from_rgb(0xFF2020u), 0 };
    CseScreenTri nearTri = { 16, 16, 0.28f, 16, 48, 0.28f, 48, 32, 0.28f, cse_rgb565_from_rgb(0x20FF20u), 0 };
    const CseScreenTri tris[2] = { farTri, nearTri };
    cse_raster_draw_tris(&raster, tris, 2);
    const bool ok = raster.color[32 * 64 + 32] == cse_rgb565_from_rgb(0x20FF20u) &&
                    raster.color[10 * 64 + 10] == cse_rgb565_from_rgb(0xFF2020u) &&
                    raster.depth[32 * 64 + 32] < raster.depth[10 * 64 + 10] &&
                    raster.stats.pixelsShaded > 2000;
    cse_raster_shutdown(&raster);
    return ok;
}

static bool st_save(const char *tempPath, char *detail, size_t detailCap)
{
    CseSaveData a, b;
    cse_save_defaults(&a, "selftest_scene");
    a.playerX = 1.25f; a.playerZ = -2.5f; a.playerRotDeg = 33.0f;
    a.dialogueNode = 2; a.playTimeMs = 12345;
    char err[128] = { 0 };
    if (cse_save_write(tempPath, &a, err, sizeof(err)) != CSE_OK) {
        snprintf(detail, detailCap, "写入失败：%s", err);
        return false;
    }
    const CseResult readR = cse_save_read(tempPath, &b, err, sizeof(err));
    const bool roundtrip = readR == CSE_OK && cse_save_equal(&a, &b);
    bool corruptRejected = false;
    FILE *f = fopen(tempPath, "r+b");
    if (f != NULL) {
        if (fseek(f, 16 + 8, SEEK_SET) == 0) {
            int c = fgetc(f);
            if (c != EOF) {
                fseek(f, -1, SEEK_CUR);
                fputc(c ^ 0x5A, f);
            }
        }
        fclose(f);
        CseSaveData c;
        char err2[128] = { 0 };
        corruptRejected = cse_save_read(tempPath, &c, err2, sizeof(err2)) == CSE_ERR_CHECKSUM;
    }
    remove(tempPath);
    char tmpPath[1100];
    snprintf(tmpPath, sizeof(tmpPath), "%s.tmp", tempPath);
    remove(tmpPath);
    if (roundtrip && corruptRejected) snprintf(detail, detailCap, "写入/读回一致；篡改载荷被 CRC32 拒绝");
    else if (!roundtrip) snprintf(detail, detailCap, "存档往返不一致");
    else snprintf(detail, detailCap, "损坏存档未被校验拒绝");
    return roundtrip && corruptRejected;
}

static bool st_font(CseDemo *demo, char *detail, size_t detailCap)
{
    const char *sample = "破裂的世界";
    const char *cursor = sample;
    int total = 0, visible = 0;
    for (;;) {
        uint32_t cp = 0;
        const int n = cse_utf8_next(cursor, &cp);
        if (n <= 0) break;
        cursor += n;
        total++;
        if (cse_fonts_glyph_has_pixels(demo->fonts, CSE_FACE_BODY, 32, cp, NULL)) visible++;
    }
    const float width = cse_fonts_width(demo->fonts, CSE_FACE_BODY, 32, sample);
    const bool ok = total == 5 && visible == 5 && width > 100.0f;
    snprintf(detail, detailCap, "%d/%d 个汉字已栅格化（32 px，宽度 %.0f px）", visible, total, (double)width);
    return ok;
}

static bool st_overlay(CseFonts *fonts, char *detail, size_t detailCap)
{
    CseOverlay ov;
    if (!cse_ov_init(&ov, 220, 72)) { snprintf(detail, detailCap, "叠层分配失败"); return false; }
    cse_ov_fill_round_rect(&ov, 4, 4, 212, 64, 16, cse_color(20, 48, 90, 220));
    cse_fonts_draw(&ov, fonts, CSE_FACE_BODY, 26, 20, 18, cse_color(255, 255, 255, 255), CSE_ALIGN_LEFT, "引擎自检");
    uint16_t dst[220 * 72];
    for (int i = 0; i < 220 * 72; i++) dst[i] = 0x0841u;
    cse_ov_composite_rgb565(&ov, dst);
    const uint8_t *bytes = (const uint8_t *)ov.pixels;
    int alphaPixels = 0, changed = 0;
    for (int i = 0; i < 220 * 72; i++) {
        if (bytes[i * 4 + 3] > 0) alphaPixels++;
        if (dst[i] != 0x0841u) changed++;
    }
    cse_ov_shutdown(&ov);
    const bool ok = alphaPixels > 5000 && changed > 5000;
    snprintf(detail, detailCap, "中文与圆角面板合成成功（%d 个像素发生混合）", changed);
    return ok;
}

void cse_selftest_run(CseSelfTestReport *report, CseDemo *demo, CseAudio *audio,
                      const char *tempSavePath, const char *platformDetail, bool platformRenderOk)
{
    if (report == NULL || demo == NULL) return;
    memset(report, 0, sizeof(*report));
    const uint64_t t0 = cse_time_ns();
    cse_platform_utc_timestamp(report->timestamp, sizeof(report->timestamp));
    snprintf(report->platform, sizeof(report->platform), "%s", platformDetail != NULL ? platformDetail : "unknown");
    char detail[192];
    const CseSceneConfig *s = demo->scene;
    const CseDialogue *d = demo->dialogue;
    snprintf(detail, sizeof(detail), "%d 角色 / %d 道具 / %d 预警区 · JSON 校验通过", s->actorCount, s->propCount, s->telegraphCount);
    st_add(report, "data_scene", "场景数据", s->actorCount >= 1 && s->actorCount <= CSE_MAX_ACTORS &&
           s->telegraphCount <= CSE_MAX_TELEGRAPHS && demo->modelCount == s->actorCount, detail);
    bool dialogueOk = d->nodeCount > 0 && d->start >= 0 && d->start < d->nodeCount;
    int choiceNodes = 0;
    for (int i = 0; i < d->nodeCount && dialogueOk; i++) {
        const CseDialogueNode *n = &d->nodes[i];
        if (n->choiceCount > 0) choiceNodes++;
        for (int c = 0; c < n->choiceCount; c++) {
            if (n->choices[c].next < -1 || n->choices[c].next >= d->nodeCount) dialogueOk = false;
        }
        if (n->choiceCount == 0 && (n->next < -1 || n->next >= d->nodeCount)) dialogueOk = false;
    }
    snprintf(detail, sizeof(detail), "%d 个节点 · %d 个分支点 · 跳转目标校验通过", d->nodeCount, choiceNodes);
    st_add(report, "data_dialogue", "分支对话数据", dialogueOk, detail);
    st_add(report, "json_parser", "严格 JSON 解析", st_json_parser(), "合法输入通过，尾逗号/重复键/残缺转义均被拒绝");
    st_add(report, "rgb565", "RGB565 色彩通道", st_rgb565(), "原色编码、解码与 alpha 混合结果符合预期");
    st_add(report, "raster", "CPU 深度光栅", st_raster(), "近三角形正确遮挡远三角形（64×64 样例）");
    st_add(report, "font", "中文 TTF 字体", st_font(demo, detail, sizeof(detail)), detail);
    st_add(report, "overlay", "透明叠层合成", st_overlay(demo->fonts, detail, sizeof(detail)), detail);
    st_add(report, "save", "存档往返与校验", st_save(tempSavePath, detail, sizeof(detail)), detail);
    const bool audioOk = audio != NULL && audio->audioReady && audio->musicLoaded && cse_audio_music_playing(audio);
    snprintf(detail, sizeof(detail), "%s", audioOk ? "音频设备就绪，主题循环正在播放" :
             (audio != NULL && audio->audioReady ? "音频设备就绪但音乐未播放" : "音频设备不可用（未检测到输出）"));
    st_add(report, "audio", "音频设备与循环", audioOk, detail);
    const bool frameOk = platformRenderOk && demo->batch.count > 0 && demo->backdrop.pixels != NULL;
    snprintf(detail, sizeof(detail), "%d 个屏幕三角形 · %s", demo->batch.count, platformRenderOk ? "输出帧已呈现" : "输出帧未呈现");
    st_add(report, "frame_render", "演示帧与呈现", frameOk, detail);
    bool platformOk = sizeof(void *) == 8;
#if defined(__ANDROID__)
#if !defined(__aarch64__)
    platformOk = false;
#endif
#endif
    snprintf(detail, sizeof(detail), "%s", platformDetail != NULL ? platformDetail : "unknown");
    st_add(report, "platform", "目标平台与 ABI", platformOk, detail);
    report->durationMs = (double)(cse_time_ns() - t0) / 1.0e6;
    report->pass = (report->failed == 0);
}

void cse_selftest_buttons(CseSelfTestButtons *buttons)
{
    if (buttons == NULL) return;
    buttons->back = (CseUiRect){ 60.0f, 474.0f, 150.0f, 40.0f };
    buttons->rerun = (CseUiRect){ 640.0f, 474.0f, 130.0f, 40.0f };
    buttons->screenshot = (CseUiRect){ 782.0f, 474.0f, 130.0f, 40.0f };
}

static void page_text(CseOverlay *overlay, CseFonts *fonts, CseFontFace face, int px, float x, float y,
                      CseColor color, CseTextAlign align, const char *text)
{
    cse_fonts_draw(overlay, fonts, face, px, x, y, color, align, text);
}

void cse_selftest_draw_page(CseOverlay *overlay, CseFonts *fonts, const CseSelfTestReport *report, bool mobileUi)
{
    if (overlay == NULL || fonts == NULL || report == NULL) return;
    (void)mobileUi;
    cse_ov_clear(overlay);
    // Deep full-screen backdrop with subtle atmospheric glows.
    for (int y = 0; y < overlay->height; y++) {
        const float t = (float)y / (float)(overlay->height - 1);
        const uint8_t r = (uint8_t)(7 + 10 * t), g = (uint8_t)(11 + 8 * t), b = (uint8_t)(28 + 22 * t);
        for (int x = 0; x < overlay->width; x++) {
            uint8_t *p = (uint8_t *)(overlay->pixels + (size_t)y * (size_t)overlay->width + (size_t)x);
            p[0] = (uint8_t)CSE_MIN(255, r + (int)(14.0f * expf(-((x - 820) * (x - 820) + (y - 30) * (y - 30)) / 70000.0f)));
            p[1] = g;
            p[2] = (uint8_t)CSE_MIN(255, b + (int)(22.0f * expf(-((x - 160) * (x - 160) + (y - 480) * (y - 480)) / 90000.0f)));
            p[3] = 255u;
        }
    }
    // Decorative rings and diamonds.
    cse_ov_draw_ring(overlay, 850.0f, 34.0f, 134.0f, 1.2f, 0.0f, 360.0f, cse_color(104, 226, 238, 44));
    cse_ov_draw_ring(overlay, 850.0f, 34.0f, 166.0f, 1.0f, 20.0f, 250.0f, cse_color(255, 211, 122, 48));
    cse_ov_draw_ring(overlay, 80.0f, 500.0f, 112.0f, 1.0f, 0.0f, 360.0f, cse_color(104, 226, 238, 32));
    cse_ov_fill_diamond(overlay, 48.0f, 48.0f, 9.0f, 13.0f, cse_color(112, 236, 244, 240));
    cse_ov_fill_diamond(overlay, 48.0f, 48.0f, 5.0f, 7.5f, cse_color(15, 25, 54, 240));
    page_text(overlay, fonts, CSE_FACE_BODY, 13, 68.0f, 39.0f, cse_color(139, 188, 225, 245), CSE_ALIGN_LEFT, "CSE ENGINE · DIAGNOSTICS / 离线自检");
    page_text(overlay, fonts, CSE_FACE_DISPLAY, 38, 44.0f, 61.0f, cse_color(245, 249, 255, 255), CSE_ALIGN_LEFT, "引擎自检结果");
    char sub[256];
    snprintf(sub, sizeof(sub), "%s   ·   %s   ·   %.1f ms", report->timestamp, report->platform, report->durationMs);
    page_text(overlay, fonts, CSE_FACE_BODY, 13, 48.0f, 112.0f, cse_color(156, 181, 222, 245), CSE_ALIGN_LEFT, sub);
    // Summary card.
    const bool pass = report->pass;
    const uint32_t statusRgb = pass ? 0x58F0B4u : 0xFF7B6Bu;
    cse_ov_fill_round_rect(overlay, 650.0f, 48.0f, 262.0f, 76.0f, 20.0f, cse_color(13, 30, 54, 220));
    cse_ov_stroke_round_rect(overlay, 650.0f, 48.0f, 262.0f, 76.0f, 20.0f, 1.4f, rgbc(statusRgb, 150));
    cse_ov_fill_circle(overlay, 690.0f, 86.0f, 22.0f, rgbc(statusRgb, 45));
    cse_ov_draw_ring(overlay, 690.0f, 86.0f, 21.0f, 2.2f, 0.0f, 360.0f, rgbc(statusRgb, 230));
    if (pass) {
        cse_ov_draw_line(overlay, 679.0f, 86.0f, 687.5f, 94.5f, 3.2f, rgbc(statusRgb, 255));
        cse_ov_draw_line(overlay, 687.5f, 94.5f, 702.0f, 78.0f, 3.2f, rgbc(statusRgb, 255));
    } else {
        cse_ov_draw_line(overlay, 681.0f, 77.0f, 699.0f, 95.0f, 3.2f, rgbc(statusRgb, 255));
        cse_ov_draw_line(overlay, 699.0f, 77.0f, 681.0f, 95.0f, 3.2f, rgbc(statusRgb, 255));
    }
    page_text(overlay, fonts, CSE_FACE_DISPLAY, 26, 724.0f, 62.0f, rgbc(statusRgb, 255), CSE_ALIGN_LEFT, pass ? "全部通过" : "存在未通过项");
    char score[96];
    snprintf(score, sizeof(score), "%d / %d 项检查通过", report->passed, report->count);
    page_text(overlay, fonts, CSE_FACE_BODY, 15, 726.0f, 95.0f, cse_color(213, 230, 250, 245), CSE_ALIGN_LEFT, score);
    // Checks panel.
    cse_ov_fill_round_rect(overlay, 48.0f, 137.0f, 864.0f, 322.0f, 22.0f, cse_color(10, 16, 40, 220));
    cse_ov_stroke_round_rect(overlay, 48.0f, 137.0f, 864.0f, 322.0f, 22.0f, 1.2f, cse_color(104, 226, 238, 72));
    const float colX[2] = { 68.0f, 498.0f };
    for (int i = 0; i < report->count && i < 12; i++) {
        const CseSelfTestItem *it = &report->items[i];
        const int col = i / 6, row = i % 6;
        const float x = colX[col], y = 148.0f + (float)row * 50.0f;
        const uint32_t rgb = it->pass ? 0x5EF0B5u : 0xFF7466u;
        cse_ov_fill_circle(overlay, x + 14.0f, y + 18.0f, 11.0f, rgbc(rgb, 38));
        cse_ov_draw_ring(overlay, x + 14.0f, y + 18.0f, 10.0f, 1.8f, 0.0f, 360.0f, rgbc(rgb, 240));
        if (it->pass) {
            cse_ov_draw_line(overlay, x + 8.5f, y + 18.0f, x + 12.8f, y + 22.5f, 2.1f, rgbc(rgb, 255));
            cse_ov_draw_line(overlay, x + 12.8f, y + 22.5f, x + 20.0f, y + 13.5f, 2.1f, rgbc(rgb, 255));
        } else {
            cse_ov_draw_line(overlay, x + 9.0f, y + 13.0f, x + 19.0f, y + 23.0f, 2.1f, rgbc(rgb, 255));
            cse_ov_draw_line(overlay, x + 19.0f, y + 13.0f, x + 9.0f, y + 23.0f, 2.1f, rgbc(rgb, 255));
        }
        page_text(overlay, fonts, CSE_FACE_BODY, 16, x + 34.0f, y + 1.0f, it->pass ? cse_color(239, 245, 255, 255) : cse_color(255, 190, 180, 255), CSE_ALIGN_LEFT, it->title);
        page_text(overlay, fonts, CSE_FACE_BODY, 12, x + 34.0f, y + 23.0f, cse_color(152, 175, 215, 245), CSE_ALIGN_LEFT, it->detail);
        if (row < 5) {
            cse_ov_fill_rect(overlay, x + 32.0f, y + 45.0f, 350.0f, 1.0f, cse_color(108, 142, 196, 36));
        }
    }
    // Buttons.
    CseSelfTestButtons b;
    cse_selftest_buttons(&b);
    const CseUiRect rects[3] = { b.back, b.rerun, b.screenshot };
    const char *labels[3] = { "返回演示", "重新自检", "保存截图" };
    for (int i = 0; i < 3; i++) {
        const bool primary = (i == 2);
        cse_ov_fill_round_rect(overlay, rects[i].x, rects[i].y, rects[i].w, rects[i].h, 20.0f,
                               primary ? cse_color(25, 83, 100, 238) : cse_color(17, 29, 62, 228));
        cse_ov_stroke_round_rect(overlay, rects[i].x, rects[i].y, rects[i].w, rects[i].h, 20.0f, 1.3f,
                                 primary ? cse_color(112, 236, 244, 220) : cse_color(122, 158, 211, 150));
        page_text(overlay, fonts, CSE_FACE_BODY, 16, rects[i].x + rects[i].w * 0.5f, rects[i].y + 9.0f,
                  primary ? cse_color(235, 254, 255, 255) : cse_color(222, 234, 251, 255), CSE_ALIGN_CENTER, labels[i]);
    }
    if (report->screenshotMessage[0] != '\0') {
        page_text(overlay, fonts, CSE_FACE_BODY, 12, 228.0f, 489.0f, cse_color(255, 224, 162, 240), CSE_ALIGN_LEFT, report->screenshotMessage);
    } else {
        page_text(overlay, fonts, CSE_FACE_BODY, 12, 228.0f, 489.0f, cse_color(143, 165, 203, 230), CSE_ALIGN_LEFT, "结果页与基准报告均可离线保存、复查");
    }
}

static void json_escape(FILE *f, const char *s)
{
    fputc('"', f);
    if (s != NULL) {
        for (const unsigned char *p = (const unsigned char *)s; *p != '\0'; p++) {
            switch (*p) {
                case '"': fputs("\\\"", f); break;
                case '\\': fputs("\\\\", f); break;
                case '\n': fputs("\\n", f); break;
                case '\r': fputs("\\r", f); break;
                default:
                    if (*p < 0x20) fprintf(f, "\\u%04x", *p); else fputc(*p, f);
                    break;
            }
        }
    }
    fputc('"', f);
}

bool cse_selftest_write_json(const CseSelfTestReport *r, const char *path, char *err, size_t errCap)
{
    if (r == NULL || path == NULL) {
        cse_set_error(err, errCap, "selftest: invalid argument");
        return false;
    }
    FILE *f = fopen(path, "wb");
    if (f == NULL) {
        cse_set_error(err, errCap, "selftest: cannot write '%s'", path);
        return false;
    }
    fprintf(f, "{\n  \"schema\": \"cse.selftest.v1\",\n  \"timestamp_utc\": ");
    json_escape(f, r->timestamp);
    fprintf(f, ",\n  \"platform\": "); json_escape(f, r->platform);
    fprintf(f, ",\n  \"duration_ms\": %.3f,\n  \"passed\": %d,\n  \"failed\": %d,\n  \"total\": %d,\n  \"pass\": %s,\n",
            r->durationMs, r->passed, r->failed, r->count, r->pass ? "true" : "false");
    fprintf(f, "  \"screenshot\": "); json_escape(f, r->screenshotPath);
    fprintf(f, ",\n  \"screenshot_message\": "); json_escape(f, r->screenshotMessage);
    fprintf(f, ",\n  \"checks\": [\n");
    for (int i = 0; i < r->count; i++) {
        fprintf(f, "    {\"id\": "); json_escape(f, r->items[i].id);
        fprintf(f, ", \"title\": "); json_escape(f, r->items[i].title);
        fprintf(f, ", \"pass\": %s, \"detail\": ", r->items[i].pass ? "true" : "false"); json_escape(f, r->items[i].detail);
        fprintf(f, "}%s\n", (i + 1 < r->count) ? "," : "");
    }
    fprintf(f, "  ]\n}\n");
    const bool ok = ferror(f) == 0;
    const bool closeOk = fclose(f) == 0;
    if (!ok || !closeOk) {
        cse_set_error(err, errCap, "selftest: write failed for '%s'", path);
        return false;
    }
    return true;
}
