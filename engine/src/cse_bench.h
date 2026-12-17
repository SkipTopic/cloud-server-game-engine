#ifndef CSE_BENCH_H
#define CSE_BENCH_H

#include "cse_common.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CSE_BENCH_SLOW_FRAME_NS 33333333ull

typedef struct CseBenchThresholds {
    double minAverageFps;
    double minWorstSecondFps;
    double maxP95Ms;
    double maxSlowFrameRatio;
    bool checkMemoryStability;
    double maxSteadyMemoryGrowthMB;
} CseBenchThresholds;

CseBenchThresholds cse_bench_default_thresholds(void);

typedef struct CseBenchRecorder {
    uint64_t *durationsNs;
    uint64_t count;
    uint64_t capacity;
    uint64_t totalNs;
    uint64_t startNs;
    bool overflow;
} CseBenchRecorder;

void cse_bench_recorder_init(CseBenchRecorder *recorder);
void cse_bench_recorder_reset(CseBenchRecorder *recorder);
void cse_bench_recorder_free(CseBenchRecorder *recorder);
bool cse_bench_add_frame(CseBenchRecorder *recorder, uint64_t wallStartNs, uint64_t durationNs);

typedef struct CseBenchResult {
    uint64_t frameCount;
    double elapsedSeconds;
    double averageFps;
    double worstSecondFps;
    double worstSecondStartSeconds;
    double bestSecondFps;
    double p50Ms;
    double p90Ms;
    double p95Ms;
    double p99Ms;
    double p999Ms;
    double maxMs;
    double slowFrameMs;
    uint64_t slowFrameCount;
    double slowFrameRatio;
    uint64_t framesOver50Ms;
    uint64_t framesOver100Ms;
    double lastFiveSecondsAvgFps;
    double lastMinuteAvgFps;
    bool passAverage;
    bool passWorstSecond;
    bool passP95;
    bool passSlowFrames;
} CseBenchResult;

typedef struct CseBenchReport {
    char label[64];
    char startedUtc[40];
    char platform[48];
    char renderer[128];
    char cpuModel[128];
    int physicalCores;
    int logicalCores;
    uint64_t totalRamMB;
    int width;
    int height;
    double warmupSeconds;
    double requestedSeconds;
    bool audioReady;
    bool musicPlaying;
    bool windowVisible;
    uint64_t presentFailures;
    uint64_t presentedFrames;
    double memoryAtStartMB;
    double memoryAtEndMB;
    double memoryPeakMB;
    double steadyMemoryGrowthMB;
    bool hasSteadyMemoryGrowth;
    char screenshotPath[512];
    char notes[256];
    CseBenchThresholds thresholds;
    CseBenchResult result;
    bool pass;
} CseBenchReport;

CseResult cse_bench_analyze(const CseBenchRecorder *recorder, const CseBenchThresholds *thresholds,
                            CseBenchResult *result, char *err, size_t errCap);
bool cse_bench_write_json(const CseBenchReport *report, const char *path, char *err, size_t errCap);
bool cse_bench_write_frames_csv(const CseBenchRecorder *recorder, const char *path, char *err, size_t errCap);
void cse_bench_print_summary(const CseBenchReport *report);

#ifdef __cplusplus
}
#endif

#endif
