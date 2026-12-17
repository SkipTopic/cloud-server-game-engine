#include "raylib.h"
#include "cse_soft.h"
#include "cse_audio.h"
#include "cse_bench.h"
#include "cse_data.h"
#include "cse_demo.h"
#include "cse_platform.h"
#include "cse_selftest.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

// cse_soft.h temporarily renames Win32 symbols to coexist with raylib.h.
// Calls in this file use raylib's names, so remove those compatibility macros.
#undef CloseWindow
#undef Rectangle
#undef ShowCursor
#undef DrawTextA
#undef DrawTextW
#undef DrawTextExA
#undef DrawTextExW

typedef struct AppOptions {
    char mode[16];
    char resources[512];
    char save[512];
    char label[64];
    double seconds;
    double warmup;
    bool soak;
    bool noThresholds;
    bool mobilePreview;
    bool profile;
    char report[512];
    char screenshot[512];
    char csv[512];
} AppOptions;

static void ensure_parent_of_file(const char *path)
{
    if (path == NULL) return;
    char dir[1024];
    snprintf(dir, sizeof(dir), "%s", path);
    char *slash = strrchr(dir, '/');
    char *bslash = strrchr(dir, '\\');
    if (bslash != NULL && (slash == NULL || bslash > slash)) slash = bslash;
    if (slash == NULL) return;
    *slash = '\0';
    if (dir[0] != '\0') cse_platform_ensure_dir(dir);
}

static void file_stamp(char *out, size_t cap)
{
    time_t now = time(NULL);
    struct tm t;
#if defined(_WIN32)
    localtime_s(&t, &now);
#else
    localtime_r(&now, &t);
#endif
    strftime(out, cap, "%Y%m%d_%H%M%S", &t);
}

static void options_defaults(AppOptions *opt)
{
    memset(opt, 0, sizeof(*opt));
    snprintf(opt->mode, sizeof(opt->mode), "demo");
    snprintf(opt->resources, sizeof(opt->resources), "resources");
    snprintf(opt->save, sizeof(opt->save), "saves/cse_demo.sav");
    snprintf(opt->label, sizeof(opt->label), "current-host-960x540");
    opt->seconds = 15.0;
    opt->warmup = 3.0;
    snprintf(opt->report, sizeof(opt->report), "reports/benchmark.json");
    snprintf(opt->screenshot, sizeof(opt->screenshot), "reports/benchmark.png");
}

static void print_help(void)
{
    printf("CSE %s — Cloud-Software Engine technical demo\n", CSE_ENGINE_VERSION);
    printf("Usage: cse_demo.exe [options]\n");
    printf("  --demo                 Interactive technical demo at 960x540, 60 FPS cap (default)\n");
    printf("  --benchmark            Run uncapped real-window benchmark and write a report\n");
    printf("  --selftest             Run in-app style self-check, save result page + JSON, exit\n");
    printf("  --seconds N            Benchmark measurement seconds (default 15)\n");
    printf("  --warmup N             Benchmark warmup seconds (default 3)\n");
    printf("  --label TEXT           Label recorded in the benchmark report\n");
    printf("  --report PATH          Report JSON path (default reports/benchmark.json)\n");
    printf("  --screenshot PATH      PNG output path (benchmark/selftest)\n");
    printf("  --csv PATH             Per-frame CSV output for benchmark (optional)\n");
    printf("  --resources DIR        Runtime resource directory (default resources)\n");
    printf("  --save PATH            Interactive save file path\n");
    printf("  --soak                 Enable 30-minute style memory stability checks\n");
    printf("  --no-thresholds        Benchmark still reports PASS/FAIL but exits 0\n");
    printf("  --mobile-preview       Draw Android touch UI layout on desktop\n");
    printf("  --profile              Print per-stage timing breakdown for benchmarks\n");
}

static bool parse_options(int argc, char **argv, AppOptions *opt)
{
    options_defaults(opt);
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (strcmp(a, "--help") == 0 || strcmp(a, "-h") == 0) { print_help(); return false; }
        else if (strcmp(a, "--demo") == 0) snprintf(opt->mode, sizeof(opt->mode), "demo");
        else if (strcmp(a, "--benchmark") == 0) snprintf(opt->mode, sizeof(opt->mode), "benchmark");
        else if (strcmp(a, "--selftest") == 0) snprintf(opt->mode, sizeof(opt->mode), "selftest");
        else if (strcmp(a, "--soak") == 0) opt->soak = true;
        else if (strcmp(a, "--no-thresholds") == 0) opt->noThresholds = true;
        else if (strcmp(a, "--mobile-preview") == 0) opt->mobilePreview = true;
        else if (strcmp(a, "--profile") == 0) opt->profile = true;
        else if ((strcmp(a, "--seconds") == 0 || strcmp(a, "--warmup") == 0) && i + 1 < argc) {
            const double value = atof(argv[++i]);
            if (!(value >= 0.0) || value > 86400.0) { fprintf(stderr, "invalid duration for %s\n", a); return false; }
            if (strcmp(a, "--seconds") == 0) opt->seconds = value; else opt->warmup = value;
        } else if ((strcmp(a, "--label") == 0 || strcmp(a, "--report") == 0 || strcmp(a, "--screenshot") == 0 ||
                    strcmp(a, "--csv") == 0 || strcmp(a, "--resources") == 0 || strcmp(a, "--save") == 0) && i + 1 < argc) {
            const char *v = argv[++i];
            if (strcmp(a, "--label") == 0) snprintf(opt->label, sizeof(opt->label), "%s", v);
            else if (strcmp(a, "--report") == 0) snprintf(opt->report, sizeof(opt->report), "%s", v);
            else if (strcmp(a, "--screenshot") == 0) snprintf(opt->screenshot, sizeof(opt->screenshot), "%s", v);
            else if (strcmp(a, "--csv") == 0) snprintf(opt->csv, sizeof(opt->csv), "%s", v);
            else if (strcmp(a, "--resources") == 0) snprintf(opt->resources, sizeof(opt->resources), "%s", v);
            else snprintf(opt->save, sizeof(opt->save), "%s", v);
        } else {
            fprintf(stderr, "unknown or incomplete option: %s\n", a);
            print_help();
            return false;
        }
    }
    if (strcmp(opt->mode, "selftest") == 0) {
        if (strcmp(opt->report, "reports/benchmark.json") == 0) snprintf(opt->report, sizeof(opt->report), "reports/selftest.json");
        if (strcmp(opt->screenshot, "reports/benchmark.png") == 0) snprintf(opt->screenshot, sizeof(opt->screenshot), "reports/selftest.png");
    }
    return true;
}

typedef struct SceneBundle {
    CseSceneConfig scene;
    CseDialogue dialogue;
    char scenePath[768];
    char dialoguePath[768];
} SceneBundle;

static bool load_scene_bundle(const AppOptions *opt, SceneBundle *bundle)
{
    char err[512] = { 0 };
    snprintf(bundle->scenePath, sizeof(bundle->scenePath), "%s/data/demo_scene.json", opt->resources);
    snprintf(bundle->dialoguePath, sizeof(bundle->dialoguePath), "%s/data/demo_dialogue.json", opt->resources);
    if (cse_scene_load(bundle->scenePath, &bundle->scene, err, sizeof(err)) != CSE_OK) {
        fprintf(stderr, "scene load failed: %s\n", err);
        return false;
    }
    if (cse_dialogue_load(bundle->dialoguePath, &bundle->dialogue, err, sizeof(err)) != CSE_OK) {
        fprintf(stderr, "dialogue load failed: %s\n", err);
        return false;
    }
    return true;
}

static void render_demo_to_soft(CseSoft *soft, CseDemo *demo)
{
    cse_soft_begin_frame(soft, demo->backdrop.pixels);
    cse_soft_blend_overlay(soft, &demo->decals);
    cse_soft_draw_tris(soft, demo->batch.items, demo->batch.count);
    cse_soft_blend_overlay(soft, &demo->foreground);
}

static void make_benchmark_window_topmost(CseSoft *soft)
{
    if (soft == NULL || soft->hwnd == NULL) return;
    SetWindowPos(soft->hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    SetForegroundWindow(soft->hwnd);
}

static void dispatch_demo_audio(CseAudio *audio, CseDemo *demo)
{
    if (demo->events.sfxAttack) cse_audio_play_attack(audio);
    if (demo->events.sfxClick) cse_audio_play_click(audio);
    if (demo->events.sfxSave) cse_audio_play_save(audio);
    if (demo->events.sfxLoad) cse_audio_play_load(audio);
    if (demo->events.flagsChanged) {
        cse_audio_set_volume(audio, demo->volume);
        cse_audio_apply_flags(audio, demo->saveFlags);
    }
}

static int run_benchmark(const AppOptions *opt, SceneBundle *bundle)
{
    CseDemo demo;
    CseSoft soft;
    CseAudio audio;
    CseBenchRecorder recorder;
    memset(&soft, 0, sizeof(soft));
    memset(&audio, 0, sizeof(audio));
    cse_bench_recorder_init(&recorder);
    CseSystemInfo sys;
    cse_platform_get_info(&sys);
    ensure_parent_of_file(opt->report);
    if (opt->csv[0] != '\0') ensure_parent_of_file(opt->csv);
    if (opt->screenshot[0] != '\0') ensure_parent_of_file(opt->screenshot);
    SetTraceLogLevel(LOG_WARNING);
    InitWindow(CSE_LOGICAL_WIDTH, CSE_LOGICAL_HEIGHT, "Rift Observatory - CSE CPU Benchmark");
    SetTargetFPS(0);
    SetExitKey(KEY_NULL);
    char err[512] = { 0 };
    if (!cse_demo_init(&demo, &bundle->scene, &bundle->dialogue, opt->resources, opt->save, opt->mobilePreview, err, sizeof(err))) {
        fprintf(stderr, "demo init failed: %s\n", err);
        CloseWindow();
        return 2;
    }
    if (!cse_soft_init(&soft, CSE_LOGICAL_WIDTH, CSE_LOGICAL_HEIGHT)) {
        fprintf(stderr, "failed to initialize CSE software renderer / presenter\n");
        cse_demo_shutdown(&demo);
        CloseWindow();
        return 2;
    }
    make_benchmark_window_topmost(&soft);
    const bool audioInited = cse_audio_init(&audio, opt->resources, demo.volume);
    if (!audioInited) CSE_LOG_WARN("benchmark: audio init returned false; report will record the failure");
    CseBenchReport report;
    memset(&report, 0, sizeof(report));
    snprintf(report.label, sizeof(report.label), "%s", opt->label);
    cse_platform_utc_timestamp(report.startedUtc, sizeof(report.startedUtc));
    snprintf(report.platform, sizeof(report.platform), "%s", sys.platform);
    snprintf(report.renderer, sizeof(report.renderer), "CSE-Soft %s | RGB565 + D16 | SSE2 + scalar span | Win32 GDI BitBlt", CSE_ENGINE_VERSION);
    snprintf(report.cpuModel, sizeof(report.cpuModel), "%s", sys.cpuModel);
    report.physicalCores = sys.physicalCores;
    report.logicalCores = sys.logicalCores;
    report.totalRamMB = sys.totalRamMB;
    report.width = CSE_LOGICAL_WIDTH;
    report.height = CSE_LOGICAL_HEIGHT;
    report.warmupSeconds = opt->warmup;
    report.requestedSeconds = opt->seconds;
    report.thresholds = cse_bench_default_thresholds();
    report.thresholds.checkMemoryStability = opt->soak;
    report.thresholds.maxSteadyMemoryGrowthMB = 8.0;
    report.audioReady = audio.audioReady;
    report.musicPlaying = cse_audio_music_playing(&audio);
    snprintf(report.notes, sizeof(report.notes), "Uncapped real-window benchmark: update + audio stream + CPU skinning/raster + SIMD overlays + GDI BitBlt present, no sleep/VSync. Screenshot captured after sampling.");

    uint64_t lastNow = cse_time_ns();
    const uint64_t loopStart = lastNow;
    bool aborted = false;
    // Warmup: real frames with audio and presentation, not recorded.
    while (true) {
        const uint64_t now = cse_time_ns();
        if ((double)(now - loopStart) / 1.0e9 >= opt->warmup) break;
        float dt = (float)((double)(now - lastNow) / 1.0e9);
        dt = CSE_CLAMP(dt, 0.0001f, 0.05f);
        lastNow = now;
        CseDemoInput input;
        memset(&input, 0, sizeof(input));
        input.choiceKey = -1;
        cse_demo_update(&demo, &input, dt, true);
        dispatch_demo_audio(&audio, &demo);
        cse_audio_update(&audio);
        cse_demo_build_layers(&demo, true);
        render_demo_to_soft(&soft, &demo);
        BeginDrawing();
        EndDrawing();
        if (WindowShouldClose()) { aborted = true; break; }
    }
    if (!aborted) {
        // Measurement loop, entirely uncapped.
        lastNow = cse_time_ns();
        const uint64_t measureStart = lastNow;
        const uint64_t targetNs = (uint64_t)llround(opt->seconds * 1.0e9);
        double memoryPeak = cse_platform_process_memory_mb();
        const double memoryStart = memoryPeak;
        double memorySteadyBase = 0.0;
        bool haveSteadyBase = false;
        double nextMemSample = 0.0;
        uint64_t presentFailures = 0;
        uint64_t profUpdate = 0, profAudio = 0, profBuild = 0, profClear = 0, profDecals = 0, profTris = 0, profFg = 0, profPresent = 0;
        uint64_t statTrisRaster = 0, statPixInside = 0, statPixShaded = 0, statPixTested = 0;
        if (opt->profile) { demo.profileEnabled = true; memset(&demo.profile, 0, sizeof(demo.profile)); }
        while (recorder.totalNs < targetNs) {
            const uint64_t wallStart = cse_time_ns();
            float dt = (float)((double)(wallStart - lastNow) / 1.0e9);
            dt = CSE_CLAMP(dt, 0.00005f, 0.05f);
            lastNow = wallStart;
            CseDemoInput input;
            memset(&input, 0, sizeof(input));
            input.choiceKey = -1;
            cse_demo_update(&demo, &input, dt, true);
            const uint64_t profT1 = opt->profile ? cse_time_ns() : 0;
            dispatch_demo_audio(&audio, &demo);
            cse_audio_update(&audio);
            const uint64_t profT2 = opt->profile ? cse_time_ns() : 0;
            cse_demo_build_layers(&demo, true);
            const uint64_t profT3 = opt->profile ? cse_time_ns() : 0;
            if (!opt->profile) {
                render_demo_to_soft(&soft, &demo);
                BeginDrawing();
                EndDrawing();
            } else {
                cse_soft_begin_frame(&soft, demo.backdrop.pixels);
                const uint64_t profT4 = cse_time_ns();
                cse_soft_blend_overlay(&soft, &demo.decals);
                const uint64_t profT5 = cse_time_ns();
                cse_soft_draw_tris(&soft, demo.batch.items, demo.batch.count);
                const uint64_t profT6 = cse_time_ns();
                cse_soft_blend_overlay(&soft, &demo.foreground);
                const uint64_t profT7 = cse_time_ns();
                BeginDrawing();
                EndDrawing();
                const uint64_t profT8 = cse_time_ns();
                profUpdate += profT1 - wallStart;
                profAudio += profT2 - profT1;
                profBuild += profT3 - profT2;
                profClear += profT4 - profT3;
                profDecals += profT5 - profT4;
                profTris += profT6 - profT5;
                profFg += profT7 - profT6;
                profPresent += profT8 - profT7;
                statTrisRaster += soft.raster.stats.trianglesRasterized;
                statPixInside += soft.raster.stats.pixelsInside;
                statPixShaded += soft.raster.stats.pixelsShaded;
                statPixTested += soft.raster.stats.pixelsTested;
            }
            const uint64_t wallEnd = cse_time_ns();
            if (!soft.lastPresentOk) presentFailures++;
            if (!cse_bench_add_frame(&recorder, wallStart, wallEnd - wallStart)) {
                aborted = true;
                break;
            }
            const double elapsed = (double)recorder.totalNs / 1.0e9;
            if (elapsed >= nextMemSample) {
                const double mb = cse_platform_process_memory_mb();
                if (mb > memoryPeak) memoryPeak = mb;
                if (!haveSteadyBase && elapsed >= 300.0) {
                    memorySteadyBase = mb;
                    haveSteadyBase = true;
                }
                nextMemSample = elapsed + 1.0;
            }
            if (WindowShouldClose()) { aborted = true; break; }
        }
        const double memoryEnd = cse_platform_process_memory_mb();
        if (memoryEnd > memoryPeak) memoryPeak = memoryEnd;
        report.memoryAtStartMB = memoryStart;
        report.memoryAtEndMB = memoryEnd;
        report.memoryPeakMB = memoryPeak;
        report.hasSteadyMemoryGrowth = haveSteadyBase;
        report.steadyMemoryGrowthMB = haveSteadyBase ? (memoryEnd - memorySteadyBase) : 0.0;
        report.presentFailures = presentFailures;
        report.presentedFrames = recorder.count > presentFailures ? recorder.count - presentFailures : 0;
        (void)measureStart;
        if (opt->profile && recorder.count > 0) {
            const double inv = 1.0 / (double)recorder.count / 1000000.0;
            printf("CSE profile (avg over %llu frames): update %.3f ms | audio %.3f ms | build_layers %.3f ms | clear/copy %.3f ms | decals %.3f ms | triangles %.3f ms | foreground %.3f ms | present+raylib %.3f ms | total(prof) %.3f ms\n",
                (unsigned long long)recorder.count, (double)profUpdate * inv, (double)profAudio * inv, (double)profBuild * inv,
                (double)profClear * inv, (double)profDecals * inv, (double)profTris * inv, (double)profFg * inv, (double)profPresent * inv,
                (double)(profUpdate + profAudio + profBuild + profClear + profDecals + profTris + profFg + profPresent) * inv);
            if (demo.profile.frames > 0) {
                const double dinv = 1.0 / (double)demo.profile.frames / 1000.0;
                printf("CSE profile build_layers detail (us): geometry %.1f | shadows %.1f | telegraphs %.1f | particles %.1f | slash %.1f | ui %.1f\n",
                    (double)demo.profile.geometryNs * dinv, (double)demo.profile.shadowNs * dinv, (double)demo.profile.telegraphNs * dinv,
                    (double)demo.profile.particlesNs * dinv, (double)demo.profile.slashNs * dinv, (double)demo.profile.uiNs * dinv);
            }
            printf("CSE raster stats/frame: submitted %d, rasterized %.0f, pixels tested %.0f, inside %.0f, shaded %.0f (overdraw %.2fx of 518400)\n",
                demo.batch.count, (double)statTrisRaster / (double)recorder.count, (double)statPixTested / (double)recorder.count,
                (double)statPixInside / (double)recorder.count, (double)statPixShaded / (double)recorder.count,
                (double)statPixShaded / (double)recorder.count / 518400.0);
        }
    }
    report.windowVisible = IsWindowVisible(soft.hwnd) && !IsIconic(soft.hwnd);
    report.audioReady = audio.audioReady;
    report.musicPlaying = cse_audio_music_playing(&audio);
    char analyzeErr[256] = { 0 };
    const CseResult analyzed = cse_bench_analyze(&recorder, &report.thresholds, &report.result, analyzeErr, sizeof(analyzeErr));
    if (analyzed != CSE_OK) {
        fprintf(stderr, "benchmark analysis failed: %s\n", analyzeErr);
        report.pass = false;
    } else {
        const bool audioOk = report.audioReady && report.musicPlaying;
        const bool presentOk = report.presentFailures == 0 && report.presentedFrames == report.result.frameCount;
        const bool memoryOk = !report.thresholds.checkMemoryStability ||
                              (report.hasSteadyMemoryGrowth && report.steadyMemoryGrowthMB <= report.thresholds.maxSteadyMemoryGrowthMB);
        report.pass = !aborted && report.result.passAverage && report.result.passWorstSecond &&
                      report.result.passP95 && report.result.passSlowFrames && audioOk && presentOk && report.windowVisible && memoryOk;
    }
    // Capture screenshot after measurement so instrumentation does not inflate a measured frame.
    bool screenshotSaved = true;
    if (!aborted && opt->screenshot[0] != '\0') {
        ensure_parent_of_file(opt->screenshot);
        char pngErr[256] = { 0 };
        screenshotSaved = cse_soft_save_png(&soft, opt->screenshot, pngErr, sizeof(pngErr));
        if (screenshotSaved) snprintf(report.screenshotPath, sizeof(report.screenshotPath), "%s", opt->screenshot);
        else fprintf(stderr, "screenshot failed: %s\n", pngErr);
    }
    if (!screenshotSaved) report.pass = false;
    if (aborted) snprintf(report.notes, sizeof(report.notes), "ABORTED before requested duration/warmup completed.");

    char writeErr[256] = { 0 };
    const bool reportOk = cse_bench_write_json(&report, opt->report, writeErr, sizeof(writeErr));
    if (!reportOk) fprintf(stderr, "report write failed: %s\n", writeErr);
    if (opt->csv[0] != '\0') {
        char csvErr[256] = { 0 };
        if (!cse_bench_write_frames_csv(&recorder, opt->csv, csvErr, sizeof(csvErr))) fprintf(stderr, "csv write failed: %s\n", csvErr);
    }
    cse_audio_shutdown(&audio);
    cse_soft_shutdown(&soft);
    cse_demo_shutdown(&demo);
    CloseWindow();
    if (analyzed == CSE_OK) cse_bench_print_summary(&report);
    if (!reportOk) return 2;
    return (report.pass || opt->noThresholds) ? 0 : 1;
}

static void selftest_platform_detail(const CseSystemInfo *sys, char *out, size_t cap)
{
    snprintf(out, cap, "Windows x64 · CSE-Soft · Win32/GDI");
    (void)sys;
}

static bool capture_soft_page(CseSoft *soft, const char *path, char *outPath, size_t outCap, char *message, size_t msgCap)
{
    ensure_parent_of_file(path);
    char pngErr[256] = { 0 };
    if (cse_soft_save_png(soft, path, pngErr, sizeof(pngErr))) {
        snprintf(outPath, outCap, "%s", path);
        snprintf(message, msgCap, "截图已保存：%s", path);
        return true;
    }
    snprintf(outPath, outCap, "%s", path);
    snprintf(message, msgCap, "截图保存失败：%s", pngErr);
    return false;
}

static int run_selftest_cli(const AppOptions *opt, SceneBundle *bundle)
{
    CseDemo demo;
    CseSoft soft;
    CseAudio audio;
    memset(&soft, 0, sizeof(soft));
    memset(&audio, 0, sizeof(audio));
    CseSystemInfo sys;
    cse_platform_get_info(&sys);
    ensure_parent_of_file(opt->report);
    ensure_parent_of_file(opt->screenshot);
    SetTraceLogLevel(LOG_WARNING);
    InitWindow(CSE_LOGICAL_WIDTH, CSE_LOGICAL_HEIGHT, "Rift Observatory - CSE Self-Test");
    SetTargetFPS(0);
    SetExitKey(KEY_NULL);
    char err[512] = { 0 };
    if (!cse_demo_init(&demo, &bundle->scene, &bundle->dialogue, opt->resources, opt->save, false, err, sizeof(err))) {
        fprintf(stderr, "demo init failed: %s\n", err);
        CloseWindow();
        return 2;
    }
    if (!cse_soft_init(&soft, CSE_LOGICAL_WIDTH, CSE_LOGICAL_HEIGHT)) {
        fprintf(stderr, "failed to initialize CSE software renderer / presenter\n");
        cse_demo_shutdown(&demo);
        CloseWindow();
        return 2;
    }
    cse_audio_init(&audio, opt->resources, demo.volume);
    // Draw a few warm frames so the real pipeline (render, audio, GDI present) is exercised.
    uint64_t last = cse_time_ns();
    for (int i = 0; i < 4; i++) {
        const uint64_t now = cse_time_ns();
        float dt = (float)((double)(now - last) / 1.0e9);
        last = now;
        dt = CSE_CLAMP(dt, 0.0001f, 0.05f);
        CseDemoInput input;
        memset(&input, 0, sizeof(input));
        input.choiceKey = -1;
        cse_demo_update(&demo, &input, dt, true);
        cse_audio_update(&audio);
        cse_demo_build_layers(&demo, true);
        render_demo_to_soft(&soft, &demo);
        BeginDrawing();
        EndDrawing();
    }
    CseSelfTestReport report;
    char platformDetail[128];
    selftest_platform_detail(&sys, platformDetail, sizeof(platformDetail));
    cse_selftest_run(&report, &demo, &audio, "saves/cse_selftest_tmp.sav", platformDetail, soft.lastPresentOk && demo.batch.count > 0);
    cse_audio_play_selftest(&audio);
    cse_audio_update(&audio);
    // Render the result page and present it before saving the screenshot.
    cse_demo_build_layers(&demo, true);
    cse_selftest_draw_page(&demo.foreground, demo.fonts, &report, false);
    render_demo_to_soft(&soft, &demo);
    BeginDrawing();
    EndDrawing();
    bool shotOk = true;
    if (opt->screenshot[0] != '\0') {
        char msg[160];
        shotOk = capture_soft_page(&soft, opt->screenshot, report.screenshotPath, sizeof(report.screenshotPath), msg, sizeof(msg));
        snprintf(report.screenshotMessage, sizeof(report.screenshotMessage), "%s", msg);
    }
    char writeErr[256] = { 0 };
    const bool jsonOk = cse_selftest_write_json(&report, opt->report, writeErr, sizeof(writeErr));
    if (!jsonOk) fprintf(stderr, "selftest report write failed: %s\n", writeErr);
    printf("CSE selftest: %s (%d/%d checks passed, %.2f ms)\n", report.pass ? "PASS" : "FAIL", report.passed, report.count, report.durationMs);
    for (int i = 0; i < report.count; i++) {
        printf("  [%s] %-18s %s\n", report.items[i].pass ? "PASS" : "FAIL", report.items[i].id, report.items[i].detail);
    }
    printf("  screenshot: %s\n  report: %s\n", report.screenshotPath[0] ? report.screenshotPath : "(none)", opt->report);
    cse_audio_shutdown(&audio);
    cse_soft_shutdown(&soft);
    cse_demo_shutdown(&demo);
    CloseWindow();
    return (report.pass && shotOk && jsonOk) ? 0 : 1;
}

static bool point_in_rect_app(float x, float y, const CseUiRect *r)
{
    return x >= r->x && y >= r->y && x <= r->x + r->w && y <= r->y + r->h;
}

static void run_selftest_interactive(CseSelfTestReport *report, CseDemo *demo, CseAudio *audio, CseSoft *soft, const CseSystemInfo *sys)
{
    char platformDetail[128];
    selftest_platform_detail(sys, platformDetail, sizeof(platformDetail));
    const bool frameOk = soft->lastPresentOk && demo->batch.count > 0;
    cse_selftest_run(report, demo, audio, "saves/cse_selftest_tmp.sav", platformDetail, frameOk);
    snprintf(report->screenshotMessage, sizeof(report->screenshotMessage), "点击“保存截图”可将本页写成 PNG");
    cse_audio_play_selftest(audio);
}

static int run_interactive(const AppOptions *opt, SceneBundle *bundle)
{
    CseDemo demo;
    CseSoft soft;
    CseAudio audio;
    memset(&soft, 0, sizeof(soft));
    memset(&audio, 0, sizeof(audio));
    CseSystemInfo sys;
    cse_platform_get_info(&sys);
    SetTraceLogLevel(LOG_WARNING);
    InitWindow(CSE_LOGICAL_WIDTH, CSE_LOGICAL_HEIGHT, "破裂的世界 · CSE 引擎技术演示");
    SetTargetFPS(60);
    SetExitKey(KEY_NULL);
    char err[512] = { 0 };
    if (!cse_demo_init(&demo, &bundle->scene, &bundle->dialogue, opt->resources, opt->save, opt->mobilePreview, err, sizeof(err))) {
        fprintf(stderr, "demo init failed: %s\n", err);
        CloseWindow();
        return 2;
    }
    if (!cse_soft_init(&soft, CSE_LOGICAL_WIDTH, CSE_LOGICAL_HEIGHT)) {
        fprintf(stderr, "failed to initialize CSE software renderer / presenter\n");
        cse_demo_shutdown(&demo);
        CloseWindow();
        return 2;
    }
    cse_audio_init(&audio, opt->resources, demo.volume);
    enum { UI_DEMO = 0, UI_SELFTEST = 1 };
    int uiMode = UI_DEMO;
    CseSelfTestReport report;
    memset(&report, 0, sizeof(report));
    bool wantSelftest = false;
    bool capturePage = false;
    bool quickShot = false;
    int quickShotCounter = 0;
    uint64_t last = cse_time_ns();
    while (!WindowShouldClose()) {
        const uint64_t now = cse_time_ns();
        float dt = (float)((double)(now - last) / 1.0e9);
        last = now;
        dt = CSE_CLAMP(dt, 0.0001f, 0.05f);
        const Vector2 mouse = GetMousePosition();
        const bool clicked = IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
        if (uiMode == UI_DEMO) {
            CseDemoInput input;
            memset(&input, 0, sizeof(input));
            input.choiceKey = -1;
            input.moveX = (IsKeyDown(KEY_D) || IsKeyDown(KEY_RIGHT) ? 1.0f : 0.0f) - (IsKeyDown(KEY_A) || IsKeyDown(KEY_LEFT) ? 1.0f : 0.0f);
            input.moveY = (IsKeyDown(KEY_W) || IsKeyDown(KEY_UP) ? 1.0f : 0.0f) - (IsKeyDown(KEY_S) || IsKeyDown(KEY_DOWN) ? 1.0f : 0.0f);
            input.attack = IsKeyPressed(KEY_SPACE) || IsKeyPressed(KEY_J);
            input.interact = IsKeyPressed(KEY_E) || IsKeyPressed(KEY_ENTER);
            input.save = IsKeyPressed(KEY_F5);
            input.load = IsKeyPressed(KEY_F9);
            input.selftest = IsKeyPressed(KEY_F1);
            if (IsKeyPressed(KEY_ONE)) input.choiceKey = 0;
            if (IsKeyPressed(KEY_TWO)) input.choiceKey = 1;
            if (IsKeyPressed(KEY_THREE)) input.choiceKey = 2;
            input.pointerDown = IsMouseButtonDown(MOUSE_BUTTON_LEFT);
            input.pointerClicked = clicked;
            input.pointerX = mouse.x; input.pointerY = mouse.y;
            quickShot = IsKeyPressed(KEY_F12);
            cse_demo_update(&demo, &input, dt, false);
            if (demo.events.requestSelftest) wantSelftest = true;
            dispatch_demo_audio(&audio, &demo);
            cse_audio_update(&audio);
            cse_demo_build_layers(&demo, false);
            render_demo_to_soft(&soft, &demo);
            BeginDrawing();
            EndDrawing();
            if (quickShot) {
                char path[256], stamp[40];
                char savedPath[512];
                file_stamp(stamp, sizeof(stamp));
                snprintf(path, sizeof(path), "screenshots/demo_%s_%02d.png", stamp, quickShotCounter++);
                char msg[160];
                if (capture_soft_page(&soft, path, savedPath, sizeof(savedPath), msg, sizeof(msg))) {
                    char toast[192];
                    snprintf(toast, sizeof(toast), "截图已保存：%s", savedPath);
                    cse_demo_set_toast(&demo, toast);
                } else cse_demo_set_toast(&demo, msg);
            }
            if (wantSelftest) {
                wantSelftest = false;
                run_selftest_interactive(&report, &demo, &audio, &soft, &sys);
                uiMode = UI_SELFTEST;
            }
            if (IsKeyPressed(KEY_ESCAPE)) break;
        } else {
            CseSelfTestButtons buttons;
            cse_selftest_buttons(&buttons);
            if (IsKeyPressed(KEY_ESCAPE) || IsKeyPressed(KEY_F1)) {
                uiMode = UI_DEMO;
                cse_audio_play_click(&audio);
            } else if (clicked) {
                if (point_in_rect_app(mouse.x, mouse.y, &buttons.back)) {
                    uiMode = UI_DEMO; cse_audio_play_click(&audio);
                } else if (point_in_rect_app(mouse.x, mouse.y, &buttons.rerun)) {
                    run_selftest_interactive(&report, &demo, &audio, &soft, &sys);
                } else if (point_in_rect_app(mouse.x, mouse.y, &buttons.screenshot)) {
                    capturePage = true; cse_audio_play_click(&audio);
                }
            }
            CseDemoInput idle;
            memset(&idle, 0, sizeof(idle)); idle.choiceKey = -1;
            cse_demo_update(&demo, &idle, dt, false);
            dispatch_demo_audio(&audio, &demo);
            cse_audio_update(&audio);
            cse_demo_build_layers(&demo, false);
            cse_selftest_draw_page(&demo.foreground, demo.fonts, &report, opt->mobilePreview);
            render_demo_to_soft(&soft, &demo);
            BeginDrawing();
            EndDrawing();
            if (capturePage) {
                capturePage = false;
                char stamp[40], path[256];
                file_stamp(stamp, sizeof(stamp));
                snprintf(path, sizeof(path), "reports/selftest_page_%s.png", stamp);
                char msg[160];
                const bool shotOk = capture_soft_page(&soft, path, report.screenshotPath, sizeof(report.screenshotPath), msg, sizeof(msg));
                snprintf(report.screenshotMessage, sizeof(report.screenshotMessage), "%s", msg);
                if (shotOk) cse_audio_play_save(&audio); else cse_audio_play_click(&audio);
                char jsonPath[256];
                snprintf(jsonPath, sizeof(jsonPath), "reports/selftest_latest.json");
                ensure_parent_of_file(jsonPath);
                char jsonErr[256] = { 0 };
                (void)cse_selftest_write_json(&report, jsonPath, jsonErr, sizeof(jsonErr));
            }
        }
    }
    cse_audio_shutdown(&audio);
    cse_soft_shutdown(&soft);
    cse_demo_shutdown(&demo);
    CloseWindow();
    return 0;
}

int main(int argc, char **argv)
{
    AppOptions opt;
    if (!parse_options(argc, argv, &opt)) return 0;
    SceneBundle bundle;
    memset(&bundle, 0, sizeof(bundle));
    if (!load_scene_bundle(&opt, &bundle)) return 3;
    int result;
    if (strcmp(opt.mode, "benchmark") == 0) result = run_benchmark(&opt, &bundle);
    else if (strcmp(opt.mode, "selftest") == 0) result = run_selftest_cli(&opt, &bundle);
    else result = run_interactive(&opt, &bundle);
    cse_log_close();
    return result;
}
