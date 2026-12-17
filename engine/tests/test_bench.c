/*
 * cse_bench tests with deterministic, synthetic frame-time traces:
 *   stable    : 200 x 10ms                         -> 100 FPS, all thresholds pass
 *   one-slow  : 100 x 10ms + 1 x 50ms + 100 x 10ms -> average 98.0488, worst1s 96, one slow frame
 *   mixed     : 100 x 10ms + 10 x 50ms + 10 x 80ms -> p90 50, p95 80, worst1s 14, slow ratio 20/120
 *   edge      : 33.333333ms, 50ms, 100ms + 7 x 10ms -> exact threshold boundaries (strict >)
 * Verifies average/max/percentiles/worst-1s/slow ratio/threshold decisions, recorder
 * growth/reset/free, report JSON + frames CSV writing, and re-parses the JSON.
 */
#include "cse_bench.h"
#include "cse_json.h"
#include "test_util.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MS(x) ((uint64_t)(x) * 1000000ull)

static bool add_trace(CseBenchRecorder *rec, const uint64_t *durations, size_t count)
{
    uint64_t wall = 1000ull;
    for (size_t i = 0; i < count; i++) {
        if (!cse_bench_add_frame(rec, wall, durations[i])) return false;
        wall += durations[i];
    }
    return true;
}

static void fill_trace(uint64_t *out, size_t *count, const uint64_t *parts, const int *repeats, size_t partCount)
{
    size_t at = 0;
    for (size_t p = 0; p < partCount; p++) {
        for (int r = 0; r < repeats[p]; r++) out[at++] = parts[p];
    }
    *count = at;
}

static void check_result_common(const CseBenchResult *r, uint64_t frames, double elapsed, double average,
                                double worst, double best, double worstStart, double p50, double p90, double p95,
                                double p99, double p999, double maxMs, uint64_t slow, double slowRatio,
                                uint64_t over50, uint64_t over100, double tailFps, const char *label)
{
    char msg[256];
    TEST_CHECK_INT(r->frameCount, frames, "%s: frameCount", label);
    TEST_CHECK_NEAR(r->elapsedSeconds, elapsed, 1e-9, "%s: elapsedSeconds", label);
    TEST_CHECK_NEAR(r->averageFps, average, 1e-6, "%s: averageFps", label);
    TEST_CHECK_NEAR(r->worstSecondFps, worst, 1e-9, "%s: worstSecondFps", label);
    TEST_CHECK_NEAR(r->bestSecondFps, best, 1e-9, "%s: bestSecondFps", label);
    TEST_CHECK_NEAR(r->worstSecondStartSeconds, worstStart, 1e-9, "%s: worstSecondStartSeconds", label);
    TEST_CHECK_NEAR(r->p50Ms, p50, 1e-9, "%s: p50Ms", label);
    TEST_CHECK_NEAR(r->p90Ms, p90, 1e-9, "%s: p90Ms", label);
    TEST_CHECK_NEAR(r->p95Ms, p95, 1e-9, "%s: p95Ms", label);
    TEST_CHECK_NEAR(r->p99Ms, p99, 1e-9, "%s: p99Ms", label);
    TEST_CHECK_NEAR(r->p999Ms, p999, 1e-9, "%s: p999Ms", label);
    TEST_CHECK_NEAR(r->maxMs, maxMs, 1e-9, "%s: maxMs", label);
    TEST_CHECK_NEAR(r->slowFrameMs, 33.333333, 1e-6, "%s: slowFrameMs is 33.333333", label);
    TEST_CHECK_INT(r->slowFrameCount, slow, "%s: slowFrameCount", label);
    TEST_CHECK_NEAR(r->slowFrameRatio, slowRatio, 1e-12, "%s: slowFrameRatio", label);
    TEST_CHECK_INT(r->framesOver50Ms, over50, "%s: framesOver50Ms", label);
    TEST_CHECK_INT(r->framesOver100Ms, over100, "%s: framesOver100Ms", label);
    TEST_CHECK_NEAR(r->lastFiveSecondsAvgFps, tailFps, 1e-6, "%s: lastFiveSecondsAvgFps", label);
    TEST_CHECK_NEAR(r->lastMinuteAvgFps, tailFps, 1e-6, "%s: lastMinuteAvgFps", label);
    snprintf(msg, sizeof(msg), "%s: stats verified", label);
    (void)msg;
}

static void test_defaults_and_errors(void)
{
    test_section("default thresholds and argument errors");
    const CseBenchThresholds th = cse_bench_default_thresholds();
    TEST_CHECK_NEAR(th.minAverageFps, 60.0, 1e-12, "default minAverageFps is 60");
    TEST_CHECK_NEAR(th.minWorstSecondFps, 45.0, 1e-12, "default minWorstSecondFps is 45");
    TEST_CHECK_NEAR(th.maxP95Ms, 20.0, 1e-12, "default maxP95Ms is 20");
    TEST_CHECK_NEAR(th.maxSlowFrameRatio, 0.01, 1e-12, "default maxSlowFrameRatio is 0.01");
    TEST_CHECK(!th.checkMemoryStability, "memory stability check is off by default");
    TEST_CHECK_NEAR(th.maxSteadyMemoryGrowthMB, 8.0, 1e-12, "default maxSteadyMemoryGrowthMB is 8");

    CseBenchRecorder rec;
    cse_bench_recorder_init(&rec);
    TEST_CHECK(rec.durationsNs == NULL && rec.count == 0 && rec.capacity == 0 && rec.totalNs == 0 && rec.startNs == 0 && !rec.overflow,
               "recorder_init zeroes every field");
    CseBenchResult res;
    char err[256] = { 0 };
    TEST_CHECK_INT(cse_bench_analyze(NULL, &th, &res, err, sizeof(err)), CSE_ERR_INVALID_ARG, "analyze(NULL recorder) -> INVALID_ARG");
    TEST_CHECK_INT(cse_bench_analyze(&rec, NULL, &res, err, sizeof(err)), CSE_ERR_INVALID_ARG, "analyze(NULL thresholds) -> INVALID_ARG");
    TEST_CHECK_INT(cse_bench_analyze(&rec, &th, NULL, err, sizeof(err)), CSE_ERR_INVALID_ARG, "analyze(NULL result) -> INVALID_ARG");
    err[0] = '\0';
    memset(&res, 0xA5, sizeof(res));
    TEST_CHECK_INT(cse_bench_analyze(&rec, &th, &res, err, sizeof(err)), CSE_ERR_RANGE, "analyze(empty recorder) -> CSE_ERR_RANGE");
    TEST_CHECK(err[0] != '\0', "empty-recorder error message is populated");
    TEST_CHECK(res.frameCount == 0 && res.averageFps == 0.0, "failed analyze leaves a zeroed result");

    /* A single zero-duration frame makes totalNs zero and must be rejected. */
    TEST_CHECK(cse_bench_add_frame(&rec, 500, 0), "add one zero-duration frame");
    err[0] = '\0';
    TEST_CHECK_INT(cse_bench_analyze(&rec, &th, &res, err, sizeof(err)), CSE_ERR_RANGE, "analyze(zero total duration) -> CSE_ERR_RANGE");
    TEST_CHECK(err[0] != '\0', "zero-duration error message is populated");
    cse_bench_recorder_free(&rec);

    TEST_CHECK(!cse_bench_add_frame(NULL, 0, MS(10)), "add_frame(NULL) returns false");
    cse_bench_recorder_init(NULL);
    cse_bench_recorder_reset(NULL);
    cse_bench_recorder_free(NULL);
    TEST_CHECK(1, "recorder init/reset/free accept NULL");
    cse_bench_print_summary(NULL);
    TEST_CHECK(1, "print_summary(NULL) is a safe no-op");
}

static void test_stable_trace(void)
{
    test_section("stable 10ms x 200 trace");
    uint64_t trace[200];
    for (int i = 0; i < 200; i++) trace[i] = MS(10);
    CseBenchRecorder rec;
    cse_bench_recorder_init(&rec);
    TEST_CHECK(add_trace(&rec, trace, 200), "record 200 frames");
    TEST_CHECK(rec.count == 200 && rec.totalNs == 2000ull * 1000000ull, "recorder count=200 and totalNs=2e9");
    TEST_CHECK(rec.startNs == 1000ull, "first wallStartNs is stored as recorder startNs");

    const CseBenchThresholds th = cse_bench_default_thresholds();
    CseBenchResult res;
    char err[256] = { 0 };
    TEST_CHECK_INT(cse_bench_analyze(&rec, &th, &res, err, sizeof(err)), CSE_OK, "analyze stable trace (err=\"%s\")", err);
    check_result_common(&res, 200, 2.0, 100.0, 100.0, 100.0, 0.0, 10.0, 10.0, 10.0, 10.0, 10.0, 10.0, 0, 0.0, 0, 0, 100.0,
                        "stable");
    TEST_CHECK(res.passAverage && res.passWorstSecond && res.passP95 && res.passSlowFrames,
               "stable trace passes all four default threshold checks");
    TEST_CHECK(res.slowFrameCount == 0 && res.framesOver50Ms == 0 && res.framesOver100Ms == 0, "stable trace has no slow frames");
    cse_bench_recorder_free(&rec);
}

static void test_one_slow_frame(void)
{
    test_section("one 50ms frame among 200 x 10ms frames: average / worst-1s / slow ratio");
    uint64_t trace[256];
    size_t count = 0;
    const uint64_t parts[3] = { MS(10), MS(50), MS(10) };
    const int repeats[3] = { 100, 1, 100 };
    fill_trace(trace, &count, parts, repeats, 3);
    TEST_CHECK_INT(count, 201, "trace has 201 frames");
    CseBenchRecorder rec;
    cse_bench_recorder_init(&rec);
    TEST_CHECK(add_trace(&rec, trace, count), "record one-slow trace");
    TEST_CHECK(rec.totalNs == 2050ull * 1000000ull, "trace total duration is 2.05s");

    const CseBenchThresholds th = cse_bench_default_thresholds();
    CseBenchResult res;
    char err[256] = { 0 };
    TEST_CHECK_INT(cse_bench_analyze(&rec, &th, &res, err, sizeof(err)), CSE_OK, "analyze one-slow trace (err=\"%s\")", err);
    check_result_common(&res, 201, 2.05, 201.0 / 2.05, 96.0, 100.0, 0.05, 10.0, 10.0, 10.0, 10.0, 50.0, 50.0, 1,
                        1.0 / 201.0, 0, 0, 201.0 / 2.05, "one-slow");
    TEST_CHECK(res.passAverage && res.passWorstSecond && res.passP95 && res.passSlowFrames,
               "one 50ms frame still passes all default thresholds (slow ratio 1/201 <= 1%%)");
    TEST_CHECK(res.worstSecondFps < res.bestSecondFps, "worst second (96) is lower than best second (100)");
    cse_bench_recorder_free(&rec);
}

static void test_mixed_trace_and_thresholds(void)
{
    test_section("mixed 10/50/80ms trace: percentiles, worst-1s, thresholds");
    uint64_t trace[256];
    size_t count = 0;
    const uint64_t parts[3] = { MS(10), MS(50), MS(80) };
    const int repeats[3] = { 100, 10, 10 };
    fill_trace(trace, &count, parts, repeats, 3);
    TEST_CHECK_INT(count, 120, "mixed trace has 120 frames");
    CseBenchRecorder rec;
    cse_bench_recorder_init(&rec);
    TEST_CHECK(add_trace(&rec, trace, count), "record mixed trace");
    TEST_CHECK(rec.totalNs == 2300ull * 1000000ull, "mixed trace total duration is 2.3s");

    const CseBenchThresholds defaults = cse_bench_default_thresholds();
    CseBenchResult res;
    char err[256] = { 0 };
    TEST_CHECK_INT(cse_bench_analyze(&rec, &defaults, &res, err, sizeof(err)), CSE_OK, "analyze mixed trace (err=\"%s\")", err);
    check_result_common(&res, 120, 2.3, 120.0 / 2.3, 14.0, 100.0, 1.3, 10.0, 50.0, 80.0, 80.0, 80.0, 80.0, 20,
                        20.0 / 120.0, 10, 0, 120.0 / 2.3, "mixed");
    TEST_CHECK(!res.passAverage && !res.passWorstSecond && !res.passP95 && !res.passSlowFrames,
               "mixed trace fails all four default threshold checks");
    TEST_CHECK(res.p99Ms == 80.0 && res.p999Ms == 80.0 && res.maxMs == 80.0, "tail percentiles and max reflect the worst 80ms frames");

    /* Lenient thresholds: all pass. */
    CseBenchThresholds th = defaults;
    th.minAverageFps = 30.0;
    th.minWorstSecondFps = 10.0;
    th.maxP95Ms = 120.0;
    th.maxSlowFrameRatio = 0.25;
    CseBenchResult lenient;
    TEST_CHECK(cse_bench_analyze(&rec, &th, &lenient, err, sizeof(err)) == CSE_OK, "analyze with lenient thresholds");
    TEST_CHECK(lenient.passAverage && lenient.passWorstSecond && lenient.passP95 && lenient.passSlowFrames,
               "lenient thresholds pass all four checks");
    TEST_CHECK(lenient.averageFps == res.averageFps && lenient.worstSecondFps == res.worstSecondFps && lenient.p95Ms == res.p95Ms &&
                   lenient.slowFrameRatio == res.slowFrameRatio,
               "threshold choices do not change measured metrics");

    /* Exact boundary: comparisons are inclusive (with a tiny epsilon). */
    th = defaults;
    th.minAverageFps = res.averageFps;
    th.minWorstSecondFps = res.worstSecondFps;
    th.maxP95Ms = res.p95Ms;
    th.maxSlowFrameRatio = res.slowFrameRatio;
    CseBenchResult boundary;
    TEST_CHECK(cse_bench_analyze(&rec, &th, &boundary, err, sizeof(err)) == CSE_OK, "analyze with exact-boundary thresholds");
    TEST_CHECK(boundary.passAverage && boundary.passWorstSecond && boundary.passP95 && boundary.passSlowFrames,
               "exact-boundary thresholds pass (inclusive comparisons)");

    /* Just past the boundary: all four fail. */
    th.minAverageFps = res.averageFps + 0.01;
    th.minWorstSecondFps = res.worstSecondFps + 0.5;
    th.maxP95Ms = res.p95Ms - 0.01;
    th.maxSlowFrameRatio = res.slowFrameRatio - 0.001;
    CseBenchResult strict;
    TEST_CHECK(cse_bench_analyze(&rec, &th, &strict, err, sizeof(err)) == CSE_OK, "analyze with strict thresholds");
    TEST_CHECK(!strict.passAverage && !strict.passWorstSecond && !strict.passP95 && !strict.passSlowFrames,
               "thresholds just past the measured values fail all four checks");

    /* Only the affected check changes when one threshold is tightened at a time
     * (starting from the lenient thresholds where all four checks pass). */
    th = defaults;
    th.minAverageFps = 30.0;
    th.minWorstSecondFps = 10.0;
    th.maxP95Ms = 79.5;
    th.maxSlowFrameRatio = 0.25;
    CseBenchResult onlyP95;
    TEST_CHECK(cse_bench_analyze(&rec, &th, &onlyP95, err, sizeof(err)) == CSE_OK, "analyze with only p95 tightened");
    TEST_CHECK(!onlyP95.passP95 && onlyP95.passAverage && onlyP95.passWorstSecond && onlyP95.passSlowFrames,
               "tightening only maxP95Ms flips only passP95");

    th = defaults;
    th.minAverageFps = 30.0;
    th.minWorstSecondFps = 10.0;
    th.maxP95Ms = 120.0;
    th.maxSlowFrameRatio = 0.16;
    CseBenchResult onlySlow;
    TEST_CHECK(cse_bench_analyze(&rec, &th, &onlySlow, err, sizeof(err)) == CSE_OK, "analyze with only slow-ratio tightened");
    TEST_CHECK(!onlySlow.passSlowFrames && onlySlow.passAverage && onlySlow.passWorstSecond && onlySlow.passP95,
               "tightening only maxSlowFrameRatio flips only passSlowFrames");
    cse_bench_recorder_free(&rec);
}

static void test_edge_strictness_and_short_trace(void)
{
    test_section("strict slow/over-50/over-100 boundaries and sub-1s trace");
    const uint64_t trace[10] = { 33333333ull, 50000000ull, 100000000ull, MS(10), MS(10), MS(10), MS(10),
                                 MS(10), MS(10), MS(10) };
    CseBenchRecorder rec;
    cse_bench_recorder_init(&rec);
    TEST_CHECK(add_trace(&rec, trace, 10), "record boundary trace");
    const uint64_t total = 33333333ull + 50000000ull + 100000000ull + 7ull * MS(10);
    TEST_CHECK(rec.totalNs == total, "boundary trace total = 253333333ns");
    const CseBenchThresholds defaults = cse_bench_default_thresholds();
    CseBenchResult res;
    char err[256] = { 0 };
    TEST_CHECK_INT(cse_bench_analyze(&rec, &defaults, &res, err, sizeof(err)), CSE_OK, "analyze boundary trace (err=\"%s\")", err);
    const double avg = 10.0 * 1.0e9 / (double)total;
    check_result_common(&res, 10, (double)total / 1.0e9, avg, 39.0, 39.0, 0.0, 10.0, 50.0, 100.0, 100.0, 100.0, 100.0,
                        2, 0.2, 1, 0, avg, "boundary");
    TEST_CHECK_INT(res.slowFrameCount, 2, "33333333ns is not slow; 50ms and 100ms are (strict >)");
    TEST_CHECK_INT(res.framesOver50Ms, 1, "exactly 50ms is not over 50ms; only 100ms counts");
    TEST_CHECK_INT(res.framesOver100Ms, 0, "exactly 100ms is not over 100ms");
    TEST_CHECK(!res.passAverage && !res.passWorstSecond && !res.passP95 && !res.passSlowFrames,
               "boundary trace fails all default thresholds");
    TEST_CHECK(res.worstSecondFps == 39.0 && res.bestSecondFps == 39.0 && res.worstSecondStartSeconds == 0.0,
               "sub-1s trace scales worst/best second from rounded average FPS (39)");

    CseBenchThresholds lenient = defaults;
    lenient.minAverageFps = 30.0;
    lenient.minWorstSecondFps = 30.0;
    lenient.maxP95Ms = 120.0;
    lenient.maxSlowFrameRatio = 0.25;
    CseBenchResult lenientRes;
    TEST_CHECK(cse_bench_analyze(&rec, &lenient, &lenientRes, err, sizeof(err)) == CSE_OK, "analyze boundary trace with lenient thresholds");
    TEST_CHECK(lenientRes.passAverage && lenientRes.passWorstSecond && lenientRes.passP95 && lenientRes.passSlowFrames,
               "lenient thresholds pass the boundary trace");
    cse_bench_recorder_free(&rec);

    /* A single frame is a valid trace and uses the rounded average for worst 1s. */
    cse_bench_recorder_init(&rec);
    const uint64_t single = MS(10);
    TEST_CHECK(add_trace(&rec, &single, 1), "record a single 10ms frame");
    CseBenchResult one;
    TEST_CHECK(cse_bench_analyze(&rec, &defaults, &one, err, sizeof(err)) == CSE_OK, "analyze single-frame trace");
    TEST_CHECK_INT(one.frameCount, 1, "single frame count");
    TEST_CHECK_NEAR(one.averageFps, 100.0, 1e-9, "single 10ms frame -> 100 FPS");
    TEST_CHECK(one.worstSecondFps == 100.0 && one.bestSecondFps == 100.0, "single frame worst/best second = 100");
    TEST_CHECK_NEAR(one.p50Ms, 10.0, 1e-9, "single frame p50 = 10ms");
    TEST_CHECK(one.passAverage && one.passWorstSecond && one.passP95 && one.passSlowFrames,
               "single 10ms frame passes all default thresholds");
    cse_bench_recorder_free(&rec);
}

static void test_recorder_growth(void)
{
    test_section("recorder capacity growth, reset and free");
    CseBenchRecorder rec;
    cse_bench_recorder_init(&rec);
    const uint64_t firstWall = 777ull;
    bool ok = true;
    for (uint64_t i = 0; i < 17000; i++) {
        if (!cse_bench_add_frame(&rec, firstWall + i * 1000000ull, 1000000ull)) ok = false;
    }
    TEST_CHECK(ok, "17000 add_frame calls all succeed");
    TEST_CHECK(rec.count == 17000 && rec.totalNs == 17000ull * 1000000ull, "17000 frames counted and totalNs summed");
    TEST_CHECK(rec.capacity >= 17000 && rec.durationsNs != NULL && !rec.overflow, "capacity grew from 16384 to fit 17000 frames (capacity=%llu)",
               (unsigned long long)rec.capacity);
    TEST_CHECK(rec.startNs == firstWall, "startNs is fixed by the first frame's wallStartNs");
    bool samplesOk = rec.durationsNs != NULL;
    if (samplesOk) {
        const uint64_t probes[] = { 0, 1, 16383, 16384, 16999 };
        for (size_t i = 0; i < sizeof(probes) / sizeof(probes[0]); i++) {
            if (rec.durationsNs[probes[i]] != 1000000ull) samplesOk = false;
        }
    }
    TEST_CHECK(samplesOk, "samples around the 16384 reallocation boundary are preserved");

    CseBenchResult res;
    CseBenchThresholds th = cse_bench_default_thresholds();
    char err[256] = { 0 };
    TEST_CHECK(cse_bench_analyze(&rec, &th, &res, err, sizeof(err)) == CSE_OK, "analyze grown recorder");
    TEST_CHECK_INT(res.frameCount, 17000, "grown recorder analyzes all 17000 frames");
    TEST_CHECK_NEAR(res.averageFps, 1000.0, 1e-9, "17000 x 1ms frames -> 1000 FPS");
    TEST_CHECK_NEAR(res.p95Ms, 1.0, 1e-9, "17000 x 1ms -> p95 = 1ms");
    TEST_CHECK_NEAR(res.worstSecondFps, 1000.0, 1e-9, "17000 x 1ms -> worst second = 1000 FPS");
    TEST_CHECK(res.passAverage && res.passWorstSecond && res.passP95 && res.passSlowFrames, "1000 FPS trace passes default thresholds");

    const uint64_t *samples = rec.durationsNs;
    const uint64_t keptCapacity = rec.capacity;
    cse_bench_recorder_reset(&rec);
    TEST_CHECK(rec.count == 0 && rec.totalNs == 0 && rec.startNs == 0 && !rec.overflow, "reset clears count/total/start/overflow");
    TEST_CHECK(rec.durationsNs == samples && rec.capacity == keptCapacity, "reset keeps the allocated buffer for reuse");
    TEST_CHECK(cse_bench_add_frame(&rec, 42, MS(20)), "add_frame works after reset");
    TEST_CHECK(rec.count == 1 && rec.startNs == 42 && rec.totalNs == MS(20), "recorder restarts cleanly after reset");
    cse_bench_recorder_free(&rec);
    TEST_CHECK(rec.durationsNs == NULL && rec.count == 0 && rec.capacity == 0 && rec.totalNs == 0 && rec.startNs == 0, "free releases and zeroes the recorder");
}

static CseJson *parse_json_file_checked(const char *path, const char *label)
{
    CseJson *root = NULL;
    char err[256] = { 0 };
    const CseResult r = cse_json_parse_file(path, &root, err, sizeof(err));
    TEST_CHECK(r == CSE_OK && root != NULL, "%s: rewritten JSON parses cleanly (err=\"%s\")", label, err);
    return root;
}

static void test_json_and_csv(void)
{
    test_section("benchmark report JSON writing/escaping/checks and frames CSV");
    uint64_t trace[256];
    size_t count = 0;
    const uint64_t parts[3] = { MS(10), MS(50), MS(10) };
    const int repeats[3] = { 100, 1, 100 };
    fill_trace(trace, &count, parts, repeats, 3);
    CseBenchRecorder rec;
    cse_bench_recorder_init(&rec);
    TEST_CHECK(add_trace(&rec, trace, count), "record one-slow trace for report");

    CseBenchThresholds th = cse_bench_default_thresholds();
    CseBenchResult res;
    char err[256] = { 0 };
    TEST_CHECK(cse_bench_analyze(&rec, &th, &res, err, sizeof(err)) == CSE_OK, "analyze one-slow trace for report");

    char jsonPath[512], jsonPath2[512], csvPath[512], missingPath[512];
    test_tmp_path(jsonPath, sizeof(jsonPath), "report", "json");
    test_tmp_path(jsonPath2, sizeof(jsonPath2), "report_negative", "json");
    test_tmp_path(csvPath, sizeof(csvPath), "frames", "csv");
    test_tmp_path(missingPath, sizeof(missingPath), "missing_dir", "json");
    test_remove(jsonPath);
    test_remove(jsonPath2);
    test_remove(csvPath);

    CseBenchReport rep;
    memset(&rep, 0, sizeof(rep));
    snprintf(rep.label, sizeof(rep.label), "混合 \"引号\" \\ 斜杠\n换行\t制表\x01 未来");
    snprintf(rep.startedUtc, sizeof(rep.startedUtc), "%s", "2026-12-17T09:00:00Z");
    snprintf(rep.platform, sizeof(rep.platform), "%s", "Windows x64 test");
    snprintf(rep.renderer, sizeof(rep.renderer), "%s", "CSE-Soft RGB565+D16");
    snprintf(rep.cpuModel, sizeof(rep.cpuModel), "%s", "Test CPU Model");
    rep.physicalCores = 4;
    rep.logicalCores = 8;
    rep.totalRamMB = 16384;
    rep.width = 960;
    rep.height = 540;
    rep.warmupSeconds = 1.5;
    rep.requestedSeconds = 2.0;
    rep.audioReady = true;
    rep.musicPlaying = true;
    rep.windowVisible = true;
    rep.presentFailures = 0;
    rep.presentedFrames = res.frameCount;
    rep.memoryAtStartMB = 20.5;
    rep.memoryAtEndMB = 21.25;
    rep.memoryPeakMB = 22.75;
    rep.steadyMemoryGrowthMB = 0.25;
    rep.hasSteadyMemoryGrowth = true;
    snprintf(rep.screenshotPath, sizeof(rep.screenshotPath), "%s", "build/tests/shot.png");
    snprintf(rep.notes, sizeof(rep.notes), "%s", "note \"quoted\"\nsecond line");
    rep.thresholds = th;
    rep.result = res;
    rep.pass = res.passAverage && res.passWorstSecond && res.passP95 && res.passSlowFrames;

    err[0] = '\0';
    TEST_CHECK(cse_bench_write_json(&rep, jsonPath, err, sizeof(err)), "cse_bench_write_json writes the report (err=\"%s\")", err);
    TEST_CHECK(test_path_exists(jsonPath), "report JSON file exists on disk");
    CseJson *root = parse_json_file_checked(jsonPath, "positive report");
    if (root != NULL) {
        TEST_CHECK_STR(cse_json_string(cse_json_object_get(root, "schema"), ""), "cse.benchmark.v1", "schema is cse.benchmark.v1");
        TEST_CHECK_STR(cse_json_string(cse_json_object_get(root, "label"), ""), rep.label,
                       "label with quotes/backslash/newline/tab/control-char/CJK round-trips through JSON escaping");
        TEST_CHECK_STR(cse_json_string(cse_json_object_get(root, "started_utc"), ""), "2026-12-17T09:00:00Z", "started_utc round-trips");
        TEST_CHECK_STR(cse_json_string(cse_json_object_get(root, "platform"), ""), "Windows x64 test", "platform round-trips");
        TEST_CHECK_STR(cse_json_string(cse_json_object_get(root, "renderer"), ""), "CSE-Soft RGB565+D16", "renderer round-trips");
        TEST_CHECK_STR(cse_json_string(cse_json_object_get(root, "cpu_model"), ""), "Test CPU Model", "cpu_model round-trips");
        TEST_CHECK_INT(cse_json_int(cse_json_object_get(root, "physical_cores"), -1), 4, "physical_cores");
        TEST_CHECK_INT(cse_json_int(cse_json_object_get(root, "logical_cores"), -1), 8, "logical_cores");
        TEST_CHECK(cse_json_number(cse_json_object_get(root, "total_ram_mb"), 0.0) == 16384.0, "total_ram_mb");
        const CseJson *resolution = cse_json_object_get(root, "resolution");
        TEST_CHECK(cse_json_count(resolution) == 2 && cse_json_int(cse_json_array_get(resolution, 0), -1) == 960 &&
                       cse_json_int(cse_json_array_get(resolution, 1), -1) == 540,
                   "resolution is [960, 540]");
        TEST_CHECK_NEAR(cse_json_number(cse_json_object_get(root, "warmup_seconds"), -1.0), 1.5, 1e-9, "warmup_seconds");
        TEST_CHECK_NEAR(cse_json_number(cse_json_object_get(root, "requested_seconds"), -1.0), 2.0, 1e-9, "requested_seconds");
        TEST_CHECK(cse_json_bool(cse_json_object_get(root, "audio_ready"), false) == true, "audio_ready true");
        TEST_CHECK(cse_json_bool(cse_json_object_get(root, "music_playing"), false) == true, "music_playing true");
        TEST_CHECK(cse_json_bool(cse_json_object_get(root, "window_visible"), false) == true, "window_visible true");
        TEST_CHECK_INT(cse_json_int(cse_json_object_get(root, "presented_frames"), -1), 201, "presented_frames");
        TEST_CHECK_INT(cse_json_int(cse_json_object_get(root, "present_failures"), -1), 0, "present_failures");
        const CseJson *mem = cse_json_object_get(root, "process_memory");
        TEST_CHECK(cse_json_type(mem) == CSE_JSON_OBJECT, "process_memory is an object");
        TEST_CHECK_NEAR(cse_json_number(cse_json_object_get(mem, "start_mb"), -1.0), 20.5, 1e-9, "memory start_mb");
        TEST_CHECK_NEAR(cse_json_number(cse_json_object_get(mem, "end_mb"), -1.0), 21.25, 1e-9, "memory end_mb");
        TEST_CHECK_NEAR(cse_json_number(cse_json_object_get(mem, "peak_mb"), -1.0), 22.75, 1e-9, "memory peak_mb");
        TEST_CHECK_NEAR(cse_json_number(cse_json_object_get(mem, "steady_growth_mb"), -1.0), 0.25, 1e-9, "memory steady_growth_mb");
        TEST_CHECK(cse_json_bool(cse_json_object_get(mem, "has_steady_marker"), false) == true, "memory has_steady_marker true");
        TEST_CHECK_STR(cse_json_string(cse_json_object_get(root, "screenshot"), ""), "build/tests/shot.png", "screenshot path round-trips");
        TEST_CHECK_STR(cse_json_string(cse_json_object_get(root, "notes"), ""), "note \"quoted\"\nsecond line", "notes escape quotes and newline");
        const CseJson *jth = cse_json_object_get(root, "thresholds");
        TEST_CHECK(cse_json_type(jth) == CSE_JSON_OBJECT, "thresholds is an object");
        TEST_CHECK_NEAR(cse_json_number(cse_json_object_get(jth, "min_average_fps"), -1.0), 60.0, 1e-9, "thresholds.min_average_fps");
        TEST_CHECK_NEAR(cse_json_number(cse_json_object_get(jth, "min_worst_second_fps"), -1.0), 45.0, 1e-9, "thresholds.min_worst_second_fps");
        TEST_CHECK_NEAR(cse_json_number(cse_json_object_get(jth, "max_p95_ms"), -1.0), 20.0, 1e-9, "thresholds.max_p95_ms");
        TEST_CHECK_NEAR(cse_json_number(cse_json_object_get(jth, "max_slow_frame_ratio"), -1.0), 0.01, 1e-9, "thresholds.max_slow_frame_ratio");
        TEST_CHECK(cse_json_bool(cse_json_object_get(jth, "check_memory_stability"), true) == false, "thresholds.check_memory_stability false");
        TEST_CHECK_NEAR(cse_json_number(cse_json_object_get(jth, "max_steady_memory_growth_mb"), -1.0), 8.0, 1e-9, "thresholds.max_steady_memory_growth_mb");
        const CseJson *jm = cse_json_object_get(root, "metrics");
        TEST_CHECK(cse_json_type(jm) == CSE_JSON_OBJECT, "metrics is an object");
        TEST_CHECK_INT(cse_json_int(cse_json_object_get(jm, "frame_count"), -1), 201, "metrics.frame_count");
        TEST_CHECK_NEAR(cse_json_number(cse_json_object_get(jm, "elapsed_seconds"), -1.0), 2.05, 1e-6, "metrics.elapsed_seconds");
        TEST_CHECK_NEAR(cse_json_number(cse_json_object_get(jm, "average_fps"), -1.0), 201.0 / 2.05, 1e-3, "metrics.average_fps");
        TEST_CHECK_NEAR(cse_json_number(cse_json_object_get(jm, "worst_one_second_fps"), -1.0), 96.0, 1e-9, "metrics.worst_one_second_fps");
        TEST_CHECK_NEAR(cse_json_number(cse_json_object_get(jm, "worst_one_second_start_seconds"), -1.0), 0.05, 1e-9, "metrics.worst_one_second_start_seconds");
        TEST_CHECK_NEAR(cse_json_number(cse_json_object_get(jm, "best_one_second_fps"), -1.0), 100.0, 1e-9, "metrics.best_one_second_fps");
        TEST_CHECK_NEAR(cse_json_number(cse_json_object_get(jm, "p50_ms"), -1.0), 10.0, 1e-6, "metrics.p50_ms");
        TEST_CHECK_NEAR(cse_json_number(cse_json_object_get(jm, "p90_ms"), -1.0), 10.0, 1e-6, "metrics.p90_ms");
        TEST_CHECK_NEAR(cse_json_number(cse_json_object_get(jm, "p95_ms"), -1.0), 10.0, 1e-6, "metrics.p95_ms");
        TEST_CHECK_NEAR(cse_json_number(cse_json_object_get(jm, "p99_ms"), -1.0), 10.0, 1e-6, "metrics.p99_ms");
        TEST_CHECK_NEAR(cse_json_number(cse_json_object_get(jm, "p99_9_ms"), -1.0), 50.0, 1e-6, "metrics.p99_9_ms");
        TEST_CHECK_NEAR(cse_json_number(cse_json_object_get(jm, "max_ms"), -1.0), 50.0, 1e-6, "metrics.max_ms");
        TEST_CHECK_NEAR(cse_json_number(cse_json_object_get(jm, "slow_frame_threshold_ms"), -1.0), 33.333333, 1e-5, "metrics.slow_frame_threshold_ms");
        TEST_CHECK_INT(cse_json_int(cse_json_object_get(jm, "slow_frame_count"), -1), 1, "metrics.slow_frame_count");
        TEST_CHECK_NEAR(cse_json_number(cse_json_object_get(jm, "slow_frame_ratio"), -1.0), 1.0 / 201.0, 1e-7, "metrics.slow_frame_ratio");
        TEST_CHECK_INT(cse_json_int(cse_json_object_get(jm, "frames_over_50ms"), -1), 0, "metrics.frames_over_50ms");
        TEST_CHECK_INT(cse_json_int(cse_json_object_get(jm, "frames_over_100ms"), -1), 0, "metrics.frames_over_100ms");
        TEST_CHECK_NEAR(cse_json_number(cse_json_object_get(jm, "last_five_seconds_avg_fps"), -1.0), 201.0 / 2.05, 1e-3, "metrics.last_five_seconds_avg_fps");
        TEST_CHECK_NEAR(cse_json_number(cse_json_object_get(jm, "last_minute_avg_fps"), -1.0), 201.0 / 2.05, 1e-3, "metrics.last_minute_avg_fps");
        const CseJson *jc = cse_json_object_get(root, "checks");
        TEST_CHECK(cse_json_type(jc) == CSE_JSON_OBJECT, "checks is an object");
        TEST_CHECK(cse_json_bool(cse_json_object_get(jc, "average_fps"), false) == true, "checks.average_fps true");
        TEST_CHECK(cse_json_bool(cse_json_object_get(jc, "worst_one_second_fps"), false) == true, "checks.worst_one_second_fps true");
        TEST_CHECK(cse_json_bool(cse_json_object_get(jc, "p95_ms"), false) == true, "checks.p95_ms true");
        TEST_CHECK(cse_json_bool(cse_json_object_get(jc, "slow_frame_ratio"), false) == true, "checks.slow_frame_ratio true");
        TEST_CHECK(cse_json_bool(cse_json_object_get(jc, "audio"), false) == true, "checks.audio true when audioReady && musicPlaying");
        TEST_CHECK(cse_json_bool(cse_json_object_get(jc, "presentation"), false) == true, "checks.presentation true when frames presented without failure");
        TEST_CHECK(cse_json_bool(cse_json_object_get(jc, "window_visible"), false) == true, "checks.window_visible true");
        TEST_CHECK(cse_json_bool(cse_json_object_get(jc, "memory_stability"), false) == true, "checks.memory_stability true when check disabled");
        TEST_CHECK(cse_json_bool(cse_json_object_get(root, "pass"), false) == true, "report pass is true");
        cse_json_free(root);
    }

    /* Negative report: audio/presentation/visibility fail and memory growth exceeds the (enabled) limit. */
    CseBenchReport neg = rep;
    neg.audioReady = false;
    neg.musicPlaying = false;
    neg.windowVisible = false;
    neg.presentedFrames = res.frameCount - 1;
    neg.presentFailures = 1;
    neg.thresholds.checkMemoryStability = true;
    neg.thresholds.maxSteadyMemoryGrowthMB = 0.5;
    neg.hasSteadyMemoryGrowth = true;
    neg.steadyMemoryGrowthMB = 1.25;
    neg.pass = false;
    err[0] = '\0';
    TEST_CHECK(cse_bench_write_json(&neg, jsonPath2, err, sizeof(err)), "negative report writes (err=\"%s\")", err);
    CseJson *negRoot = parse_json_file_checked(jsonPath2, "negative report");
    if (negRoot != NULL) {
        const CseJson *jc = cse_json_object_get(negRoot, "checks");
        TEST_CHECK(cse_json_bool(cse_json_object_get(jc, "audio"), true) == false, "checks.audio false when audio not ready");
        TEST_CHECK(cse_json_bool(cse_json_object_get(jc, "presentation"), true) == false, "checks.presentation false when a frame failed to present");
        TEST_CHECK(cse_json_bool(cse_json_object_get(jc, "window_visible"), true) == false, "checks.window_visible false when window not visible");
        TEST_CHECK(cse_json_bool(cse_json_object_get(jc, "memory_stability"), true) == false,
                   "checks.memory_stability false when growth 1.25MB exceeds enabled limit 0.5MB");
        TEST_CHECK(cse_json_bool(cse_json_object_get(jc, "average_fps"), false) == true, "negative report still passes benchmark metric checks");
        TEST_CHECK(cse_json_bool(cse_json_object_get(negRoot, "pass"), true) == false, "negative report pass is false");
        TEST_CHECK_INT(cse_json_int(cse_json_object_get(negRoot, "presented_frames"), -1), 200, "negative report presented_frames is 200");
        TEST_CHECK_NEAR(cse_json_number(cse_json_object_get(cse_json_object_get(negRoot, "process_memory"), "steady_growth_mb"), -1.0), 1.25, 1e-9,
                        "negative report steady growth is 1.25MB");
        cse_json_free(negRoot);
    }

    /* Guard paths for write_json. */
    err[0] = '\0';
    TEST_CHECK(!cse_bench_write_json(NULL, jsonPath, err, sizeof(err)), "write_json(report=NULL) returns false");
    TEST_CHECK(!cse_bench_write_json(&rep, NULL, err, sizeof(err)), "write_json(path=NULL) returns false");
    err[0] = '\0';
    TEST_CHECK(!cse_bench_write_json(&rep, "build/tests/tmp_bench_no_such_dir_for_report/report.json", err, sizeof(err)),
               "write_json into a missing directory returns false");
    TEST_CHECK(err[0] != '\0', "write_json failure populates the error message");

    /* Per-frame CSV. */
    err[0] = '\0';
    TEST_CHECK(cse_bench_write_frames_csv(&rec, csvPath, err, sizeof(err)), "cse_bench_write_frames_csv writes the CSV (err=\"%s\")", err);
    size_t csvSize = 0;
    unsigned char *csv = test_read_file(csvPath, &csvSize);
    TEST_CHECK(csv != NULL && csvSize > 0, "CSV file is readable (%zu bytes)", csvSize);
    if (csv != NULL) {
        TEST_CHECK(strncmp((const char *)csv, "index,start_seconds,duration_ms,fps\n", 36) == 0, "CSV header is exact");
        int lines = 0;
        for (size_t i = 0; i < csvSize; i++) if (csv[i] == '\n') lines++;
        TEST_CHECK_INT(lines, 202, "CSV has one header line plus 201 frame rows");
        TEST_CHECK(strstr((const char *)csv, "\n0,0.000000000,10.000000,100.0000\n") != NULL, "CSV row 0 has the expected start/duration/FPS");
        TEST_CHECK(strstr((const char *)csv, "\n50,0.500000000,10.000000,100.0000\n") != NULL, "CSV row 50 starts at 0.5s");
        TEST_CHECK(strstr((const char *)csv, "\n100,1.000000000,50.000000,20.0000\n") != NULL, "CSV row 100 is the 50ms frame at 1.0s (20 FPS)");
        TEST_CHECK(strstr((const char *)csv, "\n101,1.050000000,10.000000,100.0000\n") != NULL, "CSV row 101 resumes at 1.05s");
        TEST_CHECK(strstr((const char *)csv, "\n200,2.040000000,10.000000,100.0000\n") != NULL, "CSV row 200 starts at 2.04s");
        free(csv);
    }
    err[0] = '\0';
    TEST_CHECK(!cse_bench_write_frames_csv(NULL, csvPath, err, sizeof(err)), "write_frames_csv(recorder=NULL) returns false");
    TEST_CHECK(!cse_bench_write_frames_csv(&rec, NULL, err, sizeof(err)), "write_frames_csv(path=NULL) returns false");
    TEST_CHECK(!cse_bench_write_frames_csv(&rec, "build/tests/tmp_bench_no_such_dir_for_csv/frames.csv", err, sizeof(err)),
               "write_frames_csv into missing directory returns false");

    cse_bench_recorder_free(&rec);
    test_remove(jsonPath);
    test_remove(jsonPath2);
    test_remove(csvPath);
    TEST_CHECK(!test_path_exists(jsonPath) && !test_path_exists(jsonPath2) && !test_path_exists(csvPath), "temporary bench report/CSV files removed");
    (void)missingPath;
}

int main(void)
{
    if (test_env_init() != 0) return 2;
    test_begin("cse_test_bench");
    test_defaults_and_errors();
    test_stable_trace();
    test_one_slow_frame();
    test_mixed_trace_and_thresholds();
    test_edge_strictness_and_short_trace();
    test_recorder_growth();
    test_json_and_csv();
    return test_summary();
}
