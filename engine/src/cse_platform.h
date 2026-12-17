#ifndef CSE_PLATFORM_H
#define CSE_PLATFORM_H

#include "cse_common.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct CseSystemInfo {
    char platform[48];
    char cpuModel[128];
    int physicalCores;
    int logicalCores;
    uint64_t totalRamMB;
} CseSystemInfo;

void cse_platform_get_info(CseSystemInfo *info);
double cse_platform_process_memory_mb(void);
void cse_platform_utc_timestamp(char *out, size_t outCap);
bool cse_platform_ensure_dir(const char *path);
void cse_platform_copy_file(const char *src, const char *dst);

#ifdef __cplusplus
}
#endif

#endif
