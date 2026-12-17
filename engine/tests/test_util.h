#ifndef CSE_TEST_UTIL_H
#define CSE_TEST_UTIL_H

/*
 * Minimal shared harness for the CSE pure-logic test suite.
 *
 * Every test executable:
 *   1. calls test_env_init() (chdir to the repository root if needed),
 *   2. calls test_begin("<name>") and one or more test_section("..."),
 *   3. uses TEST_CHECK* macros (each prints PASS/FAIL immediately),
 *   4. returns test_summary() so any failed check yields a non-zero exit code.
 *
 * Tests are linked only against cse_core (no window, audio, GPU or cse_win).
 * Temporary files always live under build/tests/ with a per-process unique
 * name and are removed by the owning test before it exits.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void test_begin(const char *suiteName);
void test_section(const char *title);
int test_summary(void);

void test_check_impl(int pass, const char *file, int line, const char *expr, const char *fmt, ...);
void test_check_int_impl(long long actual, long long expected, const char *file, int line, const char *expr,
                         const char *fmt, ...);
void test_check_near_impl(double actual, double expected, double tolerance, const char *file, int line,
                          const char *expr, const char *fmt, ...);
void test_check_str_impl(const char *actual, const char *expected, const char *file, int line, const char *expr,
                         const char *fmt, ...);

#define TEST_CHECK(cond, ...) \
    test_check_impl((cond) ? 1 : 0, __FILE__, __LINE__, #cond, __VA_ARGS__)
#define TEST_CHECK_INT(actual, expected, ...) \
    test_check_int_impl((long long)(actual), (long long)(expected), __FILE__, __LINE__, \
                        #actual " == " #expected, __VA_ARGS__)
#define TEST_CHECK_NEAR(actual, expected, tolerance, ...) \
    test_check_near_impl((double)(actual), (double)(expected), (double)(tolerance), __FILE__, __LINE__, \
                         #actual " ~= " #expected, __VA_ARGS__)
#define TEST_CHECK_STR(actual, expected, ...) \
    test_check_str_impl((actual), (expected), __FILE__, __LINE__, #actual " == " #expected, __VA_ARGS__)

/* Returns 0 when the repository root was found (and entered), non-zero otherwise. */
int test_env_init(void);

/* Writes "build/tests/tmp_<suite>_<pid>_<sequence>_<name>.<ext>" into out. */
void test_tmp_path(char *out, size_t cap, const char *name, const char *ext);
void test_remove(const char *path);
bool test_path_exists(const char *path);

/* Reads a whole file into a malloc'd buffer (NUL terminated, *sizeOut excludes the NUL). */
unsigned char *test_read_file(const char *path, size_t *sizeOut);
bool test_write_file(const char *path, const void *data, size_t size);
bool test_append_file(const char *path, const void *data, size_t size);

#ifdef __cplusplus
}
#endif

#endif
