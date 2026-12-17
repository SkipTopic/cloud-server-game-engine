#include "cse_bench.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

CseBenchThresholds cse_bench_default_thresholds(void)
{
    CseBenchThresholds t;
    t.minAverageFps = 60.0;
    t.minWorstSecondFps = 45.0;
    t.maxP95Ms = 20.0;
    t.maxSlowFrameRatio = 0.01;
    t.checkMemoryStability = false;
    t.maxSteadyMemoryGrowthMB = 8.0;
    return t;
}

void cse_bench_recorder_init(CseBenchRecorder *recorder)
{
    if (recorder != NULL) memset(recorder, 0, sizeof(*recorder));
}

void cse_bench_recorder_reset(CseBenchRecorder *recorder)
{
    if (recorder == NULL) return;
    recorder->count = 0;
    recorder->totalNs = 0;
    recorder->startNs = 0;
    recorder->overflow = false;
}

void cse_bench_recorder_free(CseBenchRecorder *recorder)
{
    if (recorder == NULL) return;
    free(recorder->durationsNs);
    memset(recorder, 0, sizeof(*recorder));
}

static int compare_u64(const void *a, const void *b)
{
    const uint64_t va = *(const uint64_t *)a, vb = *(const uint64_t *)b;
    return (va > vb) - (va < vb);
}

bool cse_bench_add_frame(CseBenchRecorder *recorder, uint64_t wallStartNs, uint64_t durationNs)
{
    if (recorder == NULL) return false;
    if (recorder->count == 0) recorder->startNs = wallStartNs;
    if (recorder->count >= recorder->capacity) {
        const uint64_t next = (recorder->capacity == 0) ? 16384 : recorder->capacity * 2;
        uint64_t *grown = (uint64_t *)realloc(recorder->durationsNs, (size_t)next * sizeof(uint64_t));
        if (grown == NULL) { recorder->overflow = true; return false; }
        recorder->durationsNs = grown;
        recorder->capacity = next;
    }
    recorder->durationsNs[recorder->count++] = durationNs;
    recorder->totalNs += durationNs;
    return true;
}

static double percentile_sorted(const uint64_t *sorted, uint64_t count, double fraction)
{
    if (count == 0) return 0.0;
    uint64_t rank = (uint64_t)ceil(fraction * (double)count);
    if (rank < 1) rank = 1;
    if (rank > count) rank = count;
    return (double)sorted[rank - 1] / 1.0e6;
}

static double avg_fps_over_range(const uint64_t *durations, uint64_t first, uint64_t endExclusive)
{
    if (endExclusive <= first) return 0.0;
    uint64_t sum = 0;
    for (uint64_t i = first; i < endExclusive; i++) sum += durations[i];
    if (sum == 0) return 0.0;
    return (double)(endExclusive - first) * 1.0e9 / (double)sum;
}

CseResult cse_bench_analyze(const CseBenchRecorder *recorder, const CseBenchThresholds *thresholds,
                            CseBenchResult *result, char *err, size_t errCap)
{
    if (result != NULL) memset(result, 0, sizeof(*result));
    if (recorder == NULL || thresholds == NULL || result == NULL) {
        cse_set_error(err, errCap, "benchmark: invalid argument");
        return CSE_ERR_INVALID_ARG;
    }
    if (recorder->count == 0 || recorder->totalNs == 0) {
        cse_set_error(err, errCap, "benchmark: no frame samples");
        return CSE_ERR_RANGE;
    }
    const uint64_t n = recorder->count;
    const uint64_t *d = recorder->durationsNs;
    const double elapsed = (double)recorder->totalNs / 1.0e9;
    result->frameCount = n;
    result->elapsedSeconds = elapsed;
    result->averageFps = (double)n / elapsed;
    result->slowFrameMs = (double)CSE_BENCH_SLOW_FRAME_NS / 1.0e6;

    // Percentiles use a sorted copy and nearest-rank indexing.
    uint64_t *sorted = (uint64_t *)malloc((size_t)n * sizeof(uint64_t));
    uint64_t *prefix = (uint64_t *)malloc((size_t)n * sizeof(uint64_t));
    if (sorted == NULL || prefix == NULL) {
        free(sorted); free(prefix);
        cse_set_error(err, errCap, "benchmark: out of memory");
        return CSE_ERR_OOM;
    }
    uint64_t acc = 0;
    uint64_t slow = 0, over50 = 0, over100 = 0;
    for (uint64_t i = 0; i < n; i++) {
        prefix[i] = acc;
        sorted[i] = d[i];
        acc += d[i];
        if (d[i] > CSE_BENCH_SLOW_FRAME_NS) slow++;
        if (d[i] > 50000000ull) over50++;
        if (d[i] > 100000000ull) over100++;
    }
    qsort(sorted, (size_t)n, sizeof(uint64_t), compare_u64);
    result->p50Ms = percentile_sorted(sorted, n, 0.50);
    result->p90Ms = percentile_sorted(sorted, n, 0.90);
    result->p95Ms = percentile_sorted(sorted, n, 0.95);
    result->p99Ms = percentile_sorted(sorted, n, 0.99);
    result->p999Ms = percentile_sorted(sorted, n, 0.999);
    result->maxMs = (double)sorted[n - 1] / 1.0e6;

    // Sliding 1-second window: maximum frames whose start times fit inside 1s is the best
    // second, minimum is the worst second. Require at least 1s of data for a full window.
    uint64_t worst = UINT64_MAX, best = 0, worstStart = 0;
    uint64_t end = 0;
    const uint64_t windowNs = 1000000000ull;
    uint64_t windowsConsidered = 0;
    for (uint64_t start = 0; start < n; start++) {
        // Only complete 1-second observation windows are eligible; truncated tail windows
        // would otherwise under-count frames at the end of a short benchmark.
        if (prefix[start] + windowNs > recorder->totalNs) break;
        if (end < start) end = start;
        while (end < n && prefix[end] - prefix[start] < windowNs) end++;
        const uint64_t framesInWindow = end - start;
        windowsConsidered++;
        if (framesInWindow > best) best = framesInWindow;
        if (framesInWindow < worst) {
            worst = framesInWindow;
            worstStart = prefix[start];
        }
    }
    // If the measurement is shorter than one second, scale the single observed window to FPS.
    if (windowsConsidered == 0) {
        worst = (uint64_t)llround(result->averageFps);
        best = worst;
        worstStart = 0;
    }
    result->worstSecondFps = (double)worst;
    result->bestSecondFps = (double)best;
    result->worstSecondStartSeconds = (double)worstStart / 1.0e9;
    result->slowFrameCount = slow;
    result->slowFrameRatio = (double)slow / (double)n;
    result->framesOver50Ms = over50;
    result->framesOver100Ms = over100;

    // Tail windows.
    uint64_t tailStart = 0;
    while (tailStart < n && recorder->totalNs - prefix[tailStart] > 5000000000ull) tailStart++;
    result->lastFiveSecondsAvgFps = avg_fps_over_range(d, tailStart, n);
    tailStart = 0;
    while (tailStart < n && recorder->totalNs - prefix[tailStart] > 60000000000ull) tailStart++;
    result->lastMinuteAvgFps = avg_fps_over_range(d, tailStart, n);

    const double eps = 1e-9;
    result->passAverage = result->averageFps + eps >= thresholds->minAverageFps;
    result->passWorstSecond = result->worstSecondFps + eps >= thresholds->minWorstSecondFps;
    result->passP95 = result->p95Ms <= thresholds->maxP95Ms + eps;
    result->passSlowFrames = result->slowFrameRatio <= thresholds->maxSlowFrameRatio + eps;
    free(sorted);
    free(prefix);
    return CSE_OK;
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
                case '\t': fputs("\\t", f); break;
                default:
                    if (*p < 0x20) fprintf(f, "\\u%04x", *p);
                    else fputc(*p, f);
                    break;
            }
        }
    }
    fputc('"', f);
}

bool cse_bench_write_json(const CseBenchReport *r, const char *path, char *err, size_t errCap)
{
    if (r == NULL || path == NULL) {
        cse_set_error(err, errCap, "benchmark: invalid argument");
        return false;
    }
    FILE *f = fopen(path, "wb");
    if (f == NULL) {
        cse_set_error(err, errCap, "benchmark: cannot write '%s'", path);
        return false;
    }
    const CseBenchResult *b = &r->result;
    fprintf(f, "{\n  \"schema\": \"cse.benchmark.v1\",\n  \"label\": "); json_escape(f, r->label);
    fprintf(f, ",\n  \"started_utc\": "); json_escape(f, r->startedUtc);
    fprintf(f, ",\n  \"platform\": "); json_escape(f, r->platform);
    fprintf(f, ",\n  \"renderer\": "); json_escape(f, r->renderer);
    fprintf(f, ",\n  \"cpu_model\": "); json_escape(f, r->cpuModel);
    fprintf(f, ",\n  \"physical_cores\": %d,\n  \"logical_cores\": %d,\n  \"total_ram_mb\": %llu,\n",
            r->physicalCores, r->logicalCores, (unsigned long long)r->totalRamMB);
    fprintf(f, "  \"resolution\": [%d, %d],\n  \"warmup_seconds\": %.3f,\n  \"requested_seconds\": %.3f,\n",
            r->width, r->height, r->warmupSeconds, r->requestedSeconds);
    fprintf(f, "  \"audio_ready\": %s,\n  \"music_playing\": %s,\n  \"window_visible\": %s,\n",
            r->audioReady ? "true" : "false", r->musicPlaying ? "true" : "false", r->windowVisible ? "true" : "false");
    fprintf(f, "  \"presented_frames\": %llu,\n  \"present_failures\": %llu,\n",
            (unsigned long long)r->presentedFrames, (unsigned long long)r->presentFailures);
    fprintf(f, "  \"process_memory\": {\"start_mb\": %.3f, \"end_mb\": %.3f, \"peak_mb\": %.3f, \"steady_growth_mb\": %.3f, \"has_steady_marker\": %s},\n",
            r->memoryAtStartMB, r->memoryAtEndMB, r->memoryPeakMB, r->steadyMemoryGrowthMB, r->hasSteadyMemoryGrowth ? "true" : "false");
    fprintf(f, "  \"screenshot\": "); json_escape(f, r->screenshotPath);
    fprintf(f, ",\n  \"notes\": "); json_escape(f, r->notes);
    fprintf(f, ",\n  \"thresholds\": {\"min_average_fps\": %.3f, \"min_worst_second_fps\": %.3f, \"max_p95_ms\": %.3f, \"max_slow_frame_ratio\": %.6f, \"check_memory_stability\": %s, \"max_steady_memory_growth_mb\": %.3f},\n",
            r->thresholds.minAverageFps, r->thresholds.minWorstSecondFps, r->thresholds.maxP95Ms,
            r->thresholds.maxSlowFrameRatio, r->thresholds.checkMemoryStability ? "true" : "false",
            r->thresholds.maxSteadyMemoryGrowthMB);
    fprintf(f, "  \"metrics\": {\n");
    fprintf(f, "    \"frame_count\": %llu,\n    \"elapsed_seconds\": %.6f,\n    \"average_fps\": %.4f,\n",
            (unsigned long long)b->frameCount, b->elapsedSeconds, b->averageFps);
    fprintf(f, "    \"worst_one_second_fps\": %.3f,\n    \"worst_one_second_start_seconds\": %.4f,\n    \"best_one_second_fps\": %.3f,\n",
            b->worstSecondFps, b->worstSecondStartSeconds, b->bestSecondFps);
    fprintf(f, "    \"p50_ms\": %.5f,\n    \"p90_ms\": %.5f,\n    \"p95_ms\": %.5f,\n    \"p99_ms\": %.5f,\n    \"p99_9_ms\": %.5f,\n    \"max_ms\": %.5f,\n",
            b->p50Ms, b->p90Ms, b->p95Ms, b->p99Ms, b->p999Ms, b->maxMs);
    fprintf(f, "    \"slow_frame_threshold_ms\": %.5f,\n    \"slow_frame_count\": %llu,\n    \"slow_frame_ratio\": %.8f,\n    \"frames_over_50ms\": %llu,\n    \"frames_over_100ms\": %llu,\n",
            b->slowFrameMs, (unsigned long long)b->slowFrameCount, b->slowFrameRatio,
            (unsigned long long)b->framesOver50Ms, (unsigned long long)b->framesOver100Ms);
    fprintf(f, "    \"last_five_seconds_avg_fps\": %.4f,\n    \"last_minute_avg_fps\": %.4f\n  },\n",
            b->lastFiveSecondsAvgFps, b->lastMinuteAvgFps);
    fprintf(f, "  \"checks\": {\"average_fps\": %s, \"worst_one_second_fps\": %s, \"p95_ms\": %s, \"slow_frame_ratio\": %s, \"audio\": %s, \"presentation\": %s, \"window_visible\": %s, \"memory_stability\": %s},\n",
            b->passAverage ? "true" : "false", b->passWorstSecond ? "true" : "false", b->passP95 ? "true" : "false",
            b->passSlowFrames ? "true" : "false",
            (r->audioReady && r->musicPlaying) ? "true" : "false",
            r->presentFailures == 0 && r->presentedFrames == b->frameCount ? "true" : "false",
            r->windowVisible ? "true" : "false",
            (!r->thresholds.checkMemoryStability || !r->hasSteadyMemoryGrowth || r->steadyMemoryGrowthMB <= r->thresholds.maxSteadyMemoryGrowthMB) ? "true" : "false");
    fprintf(f, "  \"pass\": %s\n}\n", r->pass ? "true" : "false");
    const bool ok = ferror(f) == 0;
    const bool closeOk = fclose(f) == 0;
    if (!ok || !closeOk) {
        cse_set_error(err, errCap, "benchmark: write failed for '%s'", path);
        return false;
    }
    return true;
}

bool cse_bench_write_frames_csv(const CseBenchRecorder *recorder, const char *path, char *err, size_t errCap)
{
    if (recorder == NULL || path == NULL) {
        cse_set_error(err, errCap, "benchmark: invalid argument");
        return false;
    }
    FILE *f = fopen(path, "wb");
    if (f == NULL) {
        cse_set_error(err, errCap, "benchmark: cannot write '%s'", path);
        return false;
    }
    fprintf(f, "index,start_seconds,duration_ms,fps\n");
    uint64_t t = 0;
    for (uint64_t i = 0; i < recorder->count; i++) {
        const uint64_t d = recorder->durationsNs ? recorder->durationsNs[i] : 0;
        fprintf(f, "%llu,%.9f,%.6f,%.4f\n", (unsigned long long)i, (double)t / 1.0e9,
                (double)d / 1.0e6, d > 0 ? 1.0e9 / (double)d : 0.0);
        t += d;
    }
    const bool ok = ferror(f) == 0;
    const bool closeOk = fclose(f) == 0;
    if (!ok || !closeOk) {
        cse_set_error(err, errCap, "benchmark: write failed for '%s'", path);
        return false;
    }
    return true;
}

void cse_bench_print_summary(const CseBenchReport *r)
{
    if (r == NULL) return;
    const CseBenchResult *b = &r->result;
    printf("CSE benchmark [%s] %dx%d, %.1fs (+%.1fs warmup)\n", r->label, r->width, r->height, b->elapsedSeconds, r->warmupSeconds);
    printf("  frames        : %llu\n", (unsigned long long)b->frameCount);
    printf("  average       : %.2f FPS (min %.1f) %s\n", b->averageFps, r->thresholds.minAverageFps, b->passAverage ? "PASS" : "FAIL");
    printf("  worst 1s      : %.0f FPS (min %.1f) %s\n", b->worstSecondFps, r->thresholds.minWorstSecondFps, b->passWorstSecond ? "PASS" : "FAIL");
    printf("  p95 frame     : %.3f ms (max %.1f) %s\n", b->p95Ms, r->thresholds.maxP95Ms, b->passP95 ? "PASS" : "FAIL");
    printf("  slow >33.333ms: %llu / %.3f%% (max %.2f%%) %s\n", (unsigned long long)b->slowFrameCount,
           b->slowFrameRatio * 100.0, r->thresholds.maxSlowFrameRatio * 100.0, b->passSlowFrames ? "PASS" : "FAIL");
    printf("  distribution  : p50 %.3f, p90 %.3f, p99 %.3f, p99.9 %.3f, max %.3f ms\n", b->p50Ms, b->p90Ms, b->p99Ms, b->p999Ms, b->maxMs);
    printf("  audio/present : ready=%s playing=%s failures=%llu\n", r->audioReady ? "yes" : "no", r->musicPlaying ? "yes" : "no", (unsigned long long)r->presentFailures);
    printf("  memory        : start %.1f MB, end %.1f MB, peak %.1f MB, steady growth %.2f MB\n", r->memoryAtStartMB, r->memoryAtEndMB, r->memoryPeakMB, r->steadyMemoryGrowthMB);
    printf("  RESULT        : %s\n", r->pass ? "PASS" : "FAIL");
}
