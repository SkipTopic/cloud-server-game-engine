#include "cse_platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <psapi.h>
#include <intrin.h>
#include <direct.h>
#elif defined(__ANDROID__)
#include <unistd.h>
#elif defined(__linux__) || defined(__APPLE__)
#include <unistd.h>
#include <sys/sysinfo.h>
#endif

static void copy_text(char *dst, size_t cap, const char *src)
{
    if (cap == 0) return;
    snprintf(dst, cap, "%s", src != NULL ? src : "");
}

void cse_platform_get_info(CseSystemInfo *info)
{
    if (info == NULL) return;
    memset(info, 0, sizeof(*info));
#if defined(_WIN32)
    copy_text(info->platform, sizeof(info->platform), "Windows (Win32 / GDI software presentation)");
    int regs[4] = { 0 };
    __cpuid(regs, 0x80000000);
    const unsigned maxExt = (unsigned)regs[0];
    char brand[49] = { 0 };
    if (maxExt >= 0x80000004u) {
        for (int i = 0; i < 3; i++) {
            __cpuid(regs, 0x80000002 + i);
            memcpy(brand + i * 16, regs, 16);
        }
        brand[48] = '\0';
    }
    // Trim leading whitespace often emitted by Intel brand strings.
    const char *trimmed = brand;
    while (*trimmed == ' ') trimmed++;
    copy_text(info->cpuModel, sizeof(info->cpuModel), trimmed[0] ? trimmed : "x86-64 CPU");
    info->logicalCores = (int)GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    info->physicalCores = info->logicalCores > 0 ? info->logicalCores / 2 : 1;
    DWORD needed = 0;
    GetLogicalProcessorInformationEx(RelationProcessorCore, NULL, &needed);
    if (needed > 0) {
        unsigned char *buffer = (unsigned char *)malloc(needed);
        if (buffer != NULL && GetLogicalProcessorInformationEx(RelationProcessorCore, (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)buffer, &needed)) {
            int count = 0;
            DWORD offset = 0;
            while (offset < needed) {
                const SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX *entry = (const SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX *)(buffer + offset);
                if (entry->Size == 0) break;
                if (entry->Relationship == RelationProcessorCore) count++;
                offset += entry->Size;
            }
            if (count > 0) info->physicalCores = count;
        }
        free(buffer);
    }
    MEMORYSTATUSEX status;
    status.dwLength = sizeof(status);
    if (GlobalMemoryStatusEx(&status)) info->totalRamMB = (uint64_t)(status.ullTotalPhys / (1024ull * 1024ull));
#elif defined(__ANDROID__)
    copy_text(info->platform, sizeof(info->platform), "Android (arm64-v8a / GLES 2.0)");
    copy_text(info->cpuModel, sizeof(info->cpuModel), "ARM64 Android SoC");
    info->logicalCores = (int)sysconf(_SC_NPROCESSORS_ONLN);
    info->physicalCores = info->logicalCores;
#else
    copy_text(info->platform, sizeof(info->platform), "POSIX / Linux");
    copy_text(info->cpuModel, sizeof(info->cpuModel), "Generic CPU");
    info->logicalCores = (int)sysconf(_SC_NPROCESSORS_ONLN);
    info->physicalCores = info->logicalCores;
#if defined(__linux__)
    struct sysinfo si;
    if (sysinfo(&si) == 0) info->totalRamMB = (uint64_t)((uint64_t)si.totalram * si.mem_unit / (1024ull * 1024ull));
#endif
#endif
    if (info->physicalCores < 1) info->physicalCores = 1;
    if (info->logicalCores < 1) info->logicalCores = info->physicalCores;
}

double cse_platform_process_memory_mb(void)
{
#if defined(_WIN32)
    PROCESS_MEMORY_COUNTERS_EX counters;
    memset(&counters, 0, sizeof(counters));
    if (GetProcessMemoryInfo(GetCurrentProcess(), (PPROCESS_MEMORY_COUNTERS)&counters, sizeof(counters))) {
        return (double)counters.PrivateUsage / (1024.0 * 1024.0);
    }
    return 0.0;
#elif defined(__linux__)
    FILE *f = fopen("/proc/self/statm", "r");
    if (f == NULL) return 0.0;
    unsigned long size = 0, resident = 0;
    const int n = fscanf(f, "%lu %lu", &size, &resident);
    fclose(f);
    if (n == 2) return (double)resident * (double)sysconf(_SC_PAGESIZE) / (1024.0 * 1024.0);
    return 0.0;
#else
    return 0.0;
#endif
}

void cse_platform_utc_timestamp(char *out, size_t outCap)
{
    if (out == NULL || outCap == 0) return;
    time_t now = time(NULL);
    struct tm tmv;
#if defined(_WIN32)
    gmtime_s(&tmv, &now);
#else
    gmtime_r(&now, &tmv);
#endif
    strftime(out, outCap, "%Y-%m-%dT%H:%M:%SZ", &tmv);
}

bool cse_platform_ensure_dir(const char *path)
{
    if (path == NULL || path[0] == '\0') return true;
    char buffer[1024];
    const size_t len = strlen(path);
    if (len >= sizeof(buffer)) return false;
    memcpy(buffer, path, len + 1);
    for (size_t i = 1; i < len; i++) {
        if (buffer[i] == '/' || buffer[i] == '\\') {
            const char saved = buffer[i];
            buffer[i] = '\0';
#if defined(_WIN32)
            if (!(strlen(buffer) == 2 && buffer[1] == ':')) _mkdir(buffer);
#else
            mkdir(buffer, 0755);
#endif
            buffer[i] = saved;
        }
    }
#if defined(_WIN32)
    if (_mkdir(buffer) == 0) return true;
    struct _stat st;
    return _stat(buffer, &st) == 0 && (st.st_mode & _S_IFDIR) != 0;
#else
    if (mkdir(buffer, 0755) == 0) return true;
    struct stat st;
    return stat(buffer, &st) == 0 && S_ISDIR(st.st_mode);
#endif
}

void cse_platform_copy_file(const char *src, const char *dst)
{
    if (src == NULL || dst == NULL) return;
    FILE *in = fopen(src, "rb");
    if (in == NULL) return;
    FILE *out = fopen(dst, "wb");
    if (out == NULL) { fclose(in); return; }
    char buffer[16384];
    size_t n;
    while ((n = fread(buffer, 1, sizeof(buffer), in)) > 0) fwrite(buffer, 1, n, out);
    fclose(out);
    fclose(in);
}
