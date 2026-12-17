#include "test_util.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <direct.h>
#include <process.h>
#define TEST_CHDIR _chdir
static int test_pid(void) { return _getpid(); }
#else
#include <unistd.h>
#define TEST_CHDIR chdir
static int test_pid(void) { return (int)getpid(); }
#endif

#define TEST_MAX_FAILURE_RECORDS 64
#define TEST_FAILURE_TEXT 768

static char g_suite[128] = "cse_test";
static int g_passed = 0;
static int g_failed = 0;
static int g_sections = 0;
static char g_failures[TEST_MAX_FAILURE_RECORDS][TEST_FAILURE_TEXT];
static int g_failureRecords = 0;
static int g_tmpSequence = 0;

static const char *base_name(const char *path)
{
    const char *slash = strrchr(path, '/');
    const char *backslash = strrchr(path, '\\');
    const char *cut = path;
    if (slash != NULL) cut = slash + 1;
    if (backslash != NULL && backslash + 1 > cut) cut = backslash + 1;
    return cut;
}

void test_begin(const char *suiteName)
{
    if (suiteName != NULL) snprintf(g_suite, sizeof(g_suite), "%s", suiteName);
    g_passed = 0;
    g_failed = 0;
    g_sections = 0;
    g_failureRecords = 0;
    g_tmpSequence = 0;
    printf("=====================================================================\n");
    printf("CSE test suite: %s\n", g_suite);
    printf("=====================================================================\n");
    fflush(stdout);
}

void test_section(const char *title)
{
    g_sections++;
    printf("\n-- %s --\n", title != NULL ? title : "");
    fflush(stdout);
}

static void record_failure(const char *file, int line, const char *expr, const char *detail)
{
    if (g_failureRecords >= TEST_MAX_FAILURE_RECORDS) return;
    snprintf(g_failures[g_failureRecords], TEST_FAILURE_TEXT, "%s:%d [%s] %s", base_name(file), line,
             expr != NULL ? expr : "", detail != NULL ? detail : "");
    g_failureRecords++;
}

void test_check_impl(int pass, const char *file, int line, const char *expr, const char *fmt, ...)
{
    char detail[512];
    va_list args;
    va_start(args, fmt);
    vsnprintf(detail, sizeof(detail), fmt != NULL ? fmt : "", args);
    va_end(args);
    if (pass) {
        g_passed++;
        printf("  [PASS] %s\n", detail);
    } else {
        g_failed++;
        printf("  [FAIL] %s\n         at %s:%d  check: %s\n", detail, base_name(file), line, expr);
        record_failure(file, line, expr, detail);
    }
    fflush(stdout);
}

void test_check_int_impl(long long actual, long long expected, const char *file, int line, const char *expr,
                         const char *fmt, ...)
{
    char detail[512];
    va_list args;
    va_start(args, fmt);
    vsnprintf(detail, sizeof(detail), fmt != NULL ? fmt : "", args);
    va_end(args);
    const int pass = actual == expected;
    if (pass) {
        g_passed++;
        printf("  [PASS] %s\n", detail);
    } else {
        g_failed++;
        printf("  [FAIL] %s (actual %lld, expected %lld)\n         at %s:%d  check: %s\n", detail, actual, expected,
               base_name(file), line, expr);
        char full[TEST_FAILURE_TEXT];
        snprintf(full, sizeof(full), "%s (actual %lld, expected %lld)", detail, actual, expected);
        record_failure(file, line, expr, full);
    }
    fflush(stdout);
}

void test_check_near_impl(double actual, double expected, double tolerance, const char *file, int line,
                          const char *expr, const char *fmt, ...)
{
    char detail[512];
    va_list args;
    va_start(args, fmt);
    vsnprintf(detail, sizeof(detail), fmt != NULL ? fmt : "", args);
    va_end(args);
    const bool pass = actual == expected || (actual == actual && expected == expected && (actual - expected) <= tolerance &&
                                            (expected - actual) <= tolerance);
    if (pass) {
        g_passed++;
        printf("  [PASS] %s\n", detail);
    } else {
        g_failed++;
        printf("  [FAIL] %s (actual %.12g, expected %.12g, tolerance %.6g)\n         at %s:%d  check: %s\n", detail,
               actual, expected, tolerance, base_name(file), line, expr);
        char full[TEST_FAILURE_TEXT];
        snprintf(full, sizeof(full), "%s (actual %.12g, expected %.12g, tolerance %.6g)", detail, actual, expected,
                 tolerance);
        record_failure(file, line, expr, full);
    }
    fflush(stdout);
}

void test_check_str_impl(const char *actual, const char *expected, const char *file, int line, const char *expr,
                         const char *fmt, ...)
{
    char detail[512];
    va_list args;
    va_start(args, fmt);
    vsnprintf(detail, sizeof(detail), fmt != NULL ? fmt : "", args);
    va_end(args);
    const bool pass = actual != NULL && expected != NULL && strcmp(actual, expected) == 0;
    if (pass) {
        g_passed++;
        printf("  [PASS] %s\n", detail);
    } else {
        g_failed++;
        printf("  [FAIL] %s (actual \"%s\", expected \"%s\")\n         at %s:%d  check: %s\n", detail,
               actual != NULL ? actual : "(null)", expected != NULL ? expected : "(null)", base_name(file), line, expr);
        char full[TEST_FAILURE_TEXT];
        snprintf(full, sizeof(full), "%s (actual \"%s\", expected \"%s\")", detail,
                 actual != NULL ? actual : "(null)", expected != NULL ? expected : "(null)");
        record_failure(file, line, expr, full);
    }
    fflush(stdout);
}

int test_summary(void)
{
    const int total = g_passed + g_failed;
    const bool ok = g_failed == 0 && total > 0;
    printf("\n=====================================================================\n");
    printf("%s: %s — %d passed, %d failed, %d checks in %d sections\n", g_suite, ok ? "PASS" : "FAIL", g_passed,
           g_failed, total, g_sections);
    if (g_failed > 0) {
        printf("Failed checks:\n");
        for (int i = 0; i < g_failureRecords; i++) printf("  - %s\n", g_failures[i]);
    } else if (total == 0) {
        printf("No checks were executed; treating this as a failure.\n");
    }
    printf("=====================================================================\n");
    fflush(stdout);
    return ok ? 0 : 1;
}

int test_env_init(void)
{
    /* CTest runs every test with WORKING_DIRECTORY = repository root. When the
     * executable is launched by hand from build/tests or below, walk up until
     * the real resources directory is visible and switch to the root. */
    static const char *probe = "resources/data/demo_scene.json";
    char path[1024];
    char prefix[256] = "";
    for (int up = 0; up <= 8; up++) {
        snprintf(path, sizeof(path), "%s%s", prefix, probe);
        if (test_path_exists(path)) {
            if (up > 0) {
                snprintf(path, sizeof(path), "%s.", prefix);
                if (TEST_CHDIR(path) != 0) {
                    fprintf(stderr, "FATAL: cannot chdir to '%s'\n", path);
                    return 1;
                }
            }
            return 0;
        }
        const size_t used = strlen(prefix);
        if (used + 3 >= sizeof(prefix)) break;
        memcpy(prefix + used, "../", 4);
    }
    fprintf(stderr,
            "FATAL: cannot locate repository root (resources/data/demo_scene.json).\n"
            "       Run CTest (which sets WORKING_DIRECTORY to the repository root) or start this\n"
            "       executable with a current directory inside the repository tree.\n");
    return 1;
}

void test_tmp_path(char *out, size_t cap, const char *name, const char *ext)
{
    if (out == NULL || cap == 0) return;
    g_tmpSequence++;
    char tag[96];
    snprintf(tag, sizeof(tag), "%s", g_suite);
    if (strncmp(tag, "cse_test_", 9) == 0) memmove(tag, tag + 9, strlen(tag + 9) + 1);
    snprintf(out, cap, "build/tests/tmp_%s_%d_%d_%s.%s", tag, test_pid(), g_tmpSequence,
             name != NULL ? name : "file", ext != NULL ? ext : "tmp");
}

void test_remove(const char *path)
{
    if (path != NULL) remove(path);
}

bool test_path_exists(const char *path)
{
    if (path == NULL) return false;
    FILE *f = fopen(path, "rb");
    if (f == NULL) return false;
    fclose(f);
    return true;
}

unsigned char *test_read_file(const char *path, size_t *sizeOut)
{
    if (sizeOut != NULL) *sizeOut = 0;
    if (path == NULL) return NULL;
    FILE *f = fopen(path, "rb");
    if (f == NULL) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return NULL;
    }
    const long size = ftell(f);
    if (size < 0 || size > 32 * 1024 * 1024) {
        fclose(f);
        return NULL;
    }
    rewind(f);
    unsigned char *data = (unsigned char *)malloc((size_t)size + 1);
    if (data == NULL) {
        fclose(f);
        return NULL;
    }
    const size_t got = fread(data, 1, (size_t)size, f);
    fclose(f);
    if (got != (size_t)size) {
        free(data);
        return NULL;
    }
    data[size] = '\0';
    if (sizeOut != NULL) *sizeOut = (size_t)size;
    return data;
}

bool test_write_file(const char *path, const void *data, size_t size)
{
    if (path == NULL || (data == NULL && size > 0)) return false;
    FILE *f = fopen(path, "wb");
    if (f == NULL) return false;
    const bool wrote = size == 0 || fwrite(data, 1, size, f) == size;
    const bool closed = fclose(f) == 0;
    return wrote && closed;
}

bool test_append_file(const char *path, const void *data, size_t size)
{
    if (path == NULL || (data == NULL && size > 0)) return false;
    FILE *f = fopen(path, "ab");
    if (f == NULL) return false;
    const bool wrote = size == 0 || fwrite(data, 1, size, f) == size;
    const bool closed = fclose(f) == 0;
    return wrote && closed;
}
