/*
 * cse_json tests: strict JSON grammar, \u escapes + surrogate pairs, raw UTF-8,
 * duplicate keys, trailing content, nesting limit, accessors and file parsing.
 */
#include "cse_json.h"
#include "test_util.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static CseJson *parse_ok(const char *text, const char *label)
{
    CseJson *root = NULL;
    char err[256] = { 0 };
    const CseResult r = cse_json_parse(text, strlen(text), &root, err, sizeof(err));
    if (r != CSE_OK || root == NULL) {
        TEST_CHECK(0, "%s: expected parse success, got %s (%s)", label, cse_result_string(r), err);
        cse_json_free(root);
        return NULL;
    }
    TEST_CHECK(1, "%s: parsed", label);
    return root;
}

static void expect_parse_error(const char *text, const char *label)
{
    CseJson *root = (CseJson *)0x1;
    char err[256] = { 0 };
    const CseResult r = cse_json_parse(text, strlen(text), &root, err, sizeof(err));
    const bool ok = r == CSE_ERR_PARSE && root == NULL && err[0] != '\0';
    TEST_CHECK(ok, "%s: rejected with CSE_ERR_PARSE and error text", label);
    if (!ok) {
        printf("         json: %s\n         result=%s root=%p err=\"%s\"\n", text, cse_result_string(r), (void *)root, err);
        cse_json_free(root);
    }
}

static void test_valid_documents(void)
{
    test_section("valid documents and typed accessors");
    const char *doc =
        "{ \"name\": \"CSE\", \"version\": 1, \"ok\": true, \"off\": false, \"nil\": null,"
        "  \"pi\": 3.25, \"neg\": -2.5e2, \"arr\": [1, 2, 3], \"empty\": [], \"obj\": {},"
        "  \"nested\": { \"a\": [ { \"b\": \"c\" }, null ] } }";
    CseJson *root = parse_ok(doc, "mixed object");
    if (root == NULL) return;
    TEST_CHECK_INT(cse_json_type(root), CSE_JSON_OBJECT, "root has object type");
    TEST_CHECK_INT(cse_json_count(root), 11, "object reports 11 members");
    TEST_CHECK_INT(cse_json_count(cse_json_object_get(root, "name")), 0, "count() of a scalar is zero");
    TEST_CHECK_INT(cse_json_count(cse_json_object_get(root, "arr")), 3, "array count is 3");

    const CseJson *name = cse_json_object_get(root, "name");
    TEST_CHECK_INT(cse_json_type(name), CSE_JSON_STRING, "name is a string");
    TEST_CHECK_STR(cse_json_string(name, "fallback"), "CSE", "name value");
    TEST_CHECK_INT(cse_json_string_length(name), 3, "name byte length");
    TEST_CHECK_STR(cse_json_string(cse_json_object_get(root, "missing"), "fallback"), "fallback", "missing string falls back");
    TEST_CHECK_STR(cse_json_string(cse_json_object_get(root, "version"), "not-a-string"), "not-a-string",
                   "string getter on number falls back");

    const CseJson *version = cse_json_object_get(root, "version");
    TEST_CHECK_INT(cse_json_type(version), CSE_JSON_NUMBER, "version is a number");
    TEST_CHECK_INT(cse_json_int(version, -99), 1, "version int is 1");
    TEST_CHECK_NEAR(cse_json_number(version, -1.0), 1.0, 1e-12, "version number is 1.0");
    TEST_CHECK_NEAR(cse_json_float(version, -1.0f), 1.0, 1e-6, "version float is 1.0");
    TEST_CHECK_INT(cse_json_int(cse_json_object_get(root, "name"), 77), 77, "int getter on string falls back");
    TEST_CHECK_NEAR(cse_json_number(cse_json_object_get(root, "name"), -1.5), -1.5, 1e-12, "number getter on string falls back");
    TEST_CHECK_NEAR(cse_json_float(cse_json_object_get(root, "name"), 2.5f), 2.5, 1e-6, "float getter on string falls back");

    TEST_CHECK_INT(cse_json_type(cse_json_object_get(root, "ok")), CSE_JSON_BOOL, "ok is bool");
    TEST_CHECK(cse_json_bool(cse_json_object_get(root, "ok"), false) == true, "ok reads true");
    TEST_CHECK(cse_json_bool(cse_json_object_get(root, "off"), true) == false, "off reads false");
    TEST_CHECK(cse_json_bool(cse_json_object_get(root, "missing"), true) == true, "missing bool falls back to true");
    TEST_CHECK(cse_json_bool(cse_json_object_get(root, "name"), false) == false, "bool getter on string falls back");

    TEST_CHECK(cse_json_type(cse_json_object_get(root, "nil")) == CSE_JSON_NULL, "nil is JSON null");
    TEST_CHECK(cse_json_is_null(cse_json_object_get(root, "nil")), "is_null(nil) is true");
    TEST_CHECK(!cse_json_is_null(cse_json_object_get(root, "off")), "is_null(false) is false");
    TEST_CHECK(cse_json_is_null(NULL), "is_null(NULL) is true");

    TEST_CHECK_NEAR(cse_json_number(cse_json_object_get(root, "pi"), 0.0), 3.25, 1e-12, "pi is 3.25");
    TEST_CHECK_NEAR(cse_json_number(cse_json_object_get(root, "neg"), 0.0), -250.0, 1e-9, "neg is -250");

    const CseJson *arr = cse_json_object_get(root, "arr");
    TEST_CHECK_INT(cse_json_type(arr), CSE_JSON_ARRAY, "arr is array");
    TEST_CHECK_INT(cse_json_int(cse_json_array_get(arr, 0), -1), 1, "arr[0] == 1");
    TEST_CHECK_INT(cse_json_int(cse_json_array_get(arr, 1), -1), 2, "arr[1] == 2");
    TEST_CHECK_INT(cse_json_int(cse_json_array_get(arr, 2), -1), 3, "arr[2] == 3");
    TEST_CHECK(cse_json_array_get(arr, 3) == NULL, "out-of-range array index returns NULL");
    TEST_CHECK(cse_json_array_get(NULL, 0) == NULL, "array_get(NULL) returns NULL");
    TEST_CHECK(cse_json_array_get(cse_json_object_get(root, "obj"), 0) == NULL, "array_get on object returns NULL");
    TEST_CHECK_INT(cse_json_count(cse_json_object_get(root, "empty")), 0, "empty array count is 0");
    TEST_CHECK_INT(cse_json_count(cse_json_object_get(root, "obj")), 0, "empty object count is 0");

    const CseJson *nested = cse_json_object_get(root, "nested");
    const CseJson *nestedA = cse_json_object_get(nested, "a");
    TEST_CHECK_INT(cse_json_count(nestedA), 2, "nested.a has 2 entries");
    TEST_CHECK_STR(cse_json_string(cse_json_object_get(cse_json_array_get(nestedA, 0), "b"), ""), "c", "nested.a[0].b == c");
    TEST_CHECK(cse_json_is_null(cse_json_array_get(nestedA, 1)), "nested.a[1] is null");
    TEST_CHECK(cse_json_object_get(root, "nope") == NULL, "missing object key returns NULL");
    TEST_CHECK(cse_json_object_get(root, NULL) == NULL, "object_get(obj, NULL) returns NULL");
    TEST_CHECK(cse_json_object_get(NULL, "name") == NULL, "object_get(NULL, key) returns NULL");
    cse_json_free(root);

    CseJson *n = parse_ok("null", "top-level null");
    if (n != NULL) {
        TEST_CHECK_INT(cse_json_type(n), CSE_JSON_NULL, "top-level null type");
        TEST_CHECK(cse_json_is_null(n), "top-level null is_null");
        TEST_CHECK_INT(cse_json_count(n), 0, "top-level null count is 0");
        cse_json_free(n);
    }
    CseJson *t = parse_ok("true", "top-level true");
    if (t != NULL) {
        TEST_CHECK_INT(cse_json_type(t), CSE_JSON_BOOL, "top-level true type");
        TEST_CHECK(cse_json_bool(t, false) == true, "top-level true value");
        cse_json_free(t);
    }
    CseJson *f = parse_ok(" false ", "top-level false with whitespace");
    if (f != NULL) {
        TEST_CHECK(cse_json_bool(f, true) == false, "top-level false value");
        cse_json_free(f);
    }
    CseJson *s = parse_ok("\"hello\"", "top-level string");
    if (s != NULL) {
        TEST_CHECK_STR(cse_json_string(s, ""), "hello", "top-level string value");
        TEST_CHECK_INT(cse_json_string_length(s), 5, "top-level string length");
        cse_json_free(s);
    }
    CseJson *emptyArr = parse_ok(" [ ] ", "whitespace padded empty array");
    if (emptyArr != NULL) {
        TEST_CHECK_INT(cse_json_type(emptyArr), CSE_JSON_ARRAY, "empty array type");
        TEST_CHECK_INT(cse_json_count(emptyArr), 0, "empty array count");
        cse_json_free(emptyArr);
    }
    CseJson *emptyObj = parse_ok("{}", "empty object");
    if (emptyObj != NULL) {
        TEST_CHECK_INT(cse_json_type(emptyObj), CSE_JSON_OBJECT, "empty object type");
        TEST_CHECK_INT(cse_json_count(emptyObj), 0, "empty object count");
        cse_json_free(emptyObj);
    }
    cse_json_free(NULL);
    TEST_CHECK(cse_json_type(NULL) == CSE_JSON_NULL, "type(NULL) is JSON null");
    TEST_CHECK(cse_json_bool(NULL, true) == true, "bool(NULL) falls back");
    TEST_CHECK_INT(cse_json_int(NULL, 9), 9, "int(NULL) falls back");
    TEST_CHECK_NEAR(cse_json_number(NULL, 7.5), 7.5, 1e-12, "number(NULL) falls back");
    TEST_CHECK_NEAR(cse_json_float(NULL, 2.5f), 2.5, 1e-6, "float(NULL) falls back");
    TEST_CHECK_STR(cse_json_string(NULL, "fb"), "fb", "string(NULL) falls back");
    TEST_CHECK_INT(cse_json_string_length(NULL), 0, "string_length(NULL) is 0");
    TEST_CHECK_INT(cse_json_count(NULL), 0, "count(NULL) is 0");
}

static void test_numbers(void)
{
    test_section("number grammar and integer range");
    struct NumCase { const char *text; double value; } cases[] = {
        { "0", 0.0 }, { "-0", 0.0 }, { "1", 1.0 }, { "-1", -1.0 }, { "1.5", 1.5 }, { "-1.5", -1.5 },
        { "1e3", 1000.0 }, { "1E-3", 0.001 }, { "2.5e+2", 250.0 }, { "0.125", 0.125 }, { "-0.5", -0.5 },
        { "1e0", 1.0 }, { "1234567890", 1234567890.0 }, { "9007199254740991", 9007199254740991.0 }
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        char label[96];
        snprintf(label, sizeof(label), "number %s", cases[i].text);
        CseJson *root = parse_ok(cases[i].text, label);
        if (root == NULL) continue;
        TEST_CHECK_INT(cse_json_type(root), CSE_JSON_NUMBER, "%s: type is number", cases[i].text);
        TEST_CHECK_NEAR(cse_json_number(root, 12345.0), cases[i].value, 1e-9 * (fabs(cases[i].value) + 1.0),
                        "%s: parsed value", cases[i].text);
        cse_json_free(root);
    }

    CseJson *root = parse_ok("[2147483647,-2147483648,2147483648,-2147483649,1.9]", "int boundary array");
    if (root != NULL) {
        TEST_CHECK_INT(cse_json_int(cse_json_array_get(root, 0), 0), 2147483647, "INT_MAX round-trips");
        TEST_CHECK_INT(cse_json_int(cse_json_array_get(root, 1), 0), (-2147483647 - 1), "INT_MIN round-trips");
        TEST_CHECK_INT(cse_json_int(cse_json_array_get(root, 2), 777), 777, "2147483648 overflows int -> fallback");
        TEST_CHECK_INT(cse_json_int(cse_json_array_get(root, 3), 777), 777, "-2147483649 overflows int -> fallback");
        TEST_CHECK_INT(cse_json_int(cse_json_array_get(root, 4), 777), 1, "fractional number truncates toward zero");
        cse_json_free(root);
    }
}

static void test_strings(void)
{
    test_section("string escapes, \\u escapes, surrogate pairs and raw UTF-8");
    /* JSON text: "\"\\\/\b\f\n\r\t" -> 8 decoded bytes. */
    CseJson *esc = parse_ok("\"\\\"\\\\\\/\\b\\f\\n\\r\\t\"", "all simple escapes");
    if (esc != NULL) {
        const unsigned char expected[8] = { '"', '\\', '/', '\b', '\f', '\n', '\r', '\t' };
        const char *s = cse_json_string(esc, "");
        TEST_CHECK_INT(cse_json_string_length(esc), 8, "simple escapes decode to 8 bytes");
        TEST_CHECK_INT(strlen(s), 8, "decoded string is NUL terminated after 8 bytes");
        TEST_CHECK(s != NULL && memcmp(s, expected, 8) == 0, "simple escapes match expected byte sequence");
        cse_json_free(esc);
    }

    const char *unicodeDoc =
        "[\"\\u7834\\u88c2\\u7684\\u4E16\\u754C\",\"A\\u00e9\\u4e2d\",\"\\uD83D\\uDE00\",\"a\\u0000b\","
        "\"\\u0000\",\"\\u007f\\u0080\\u07ff\\u0800\\uffff\"]";
    CseJson *u = parse_ok(unicodeDoc, "unicode escape array");
    if (u != NULL) {
        const CseJson *s0 = cse_json_array_get(u, 0);
        TEST_CHECK_STR(cse_json_string(s0, ""), "破裂的世界", "\\u7834... decodes to UTF-8 破裂的世界");
        TEST_CHECK_INT(cse_json_string_length(s0), 15, "five CJK codepoints are 15 UTF-8 bytes");

        const CseJson *s1 = cse_json_array_get(u, 1);
        const unsigned char expect1[] = { 'A', 0xC3, 0xA9, 0xE4, 0xB8, 0xAD };
        TEST_CHECK_INT(cse_json_string_length(s1), 6, "A\\u00e9\\u4e2d is 6 bytes");
        TEST_CHECK(cse_json_string(s1, NULL) != NULL && memcmp(cse_json_string(s1, ""), expect1, 6) == 0,
                   "2-byte and 3-byte \\u escapes encode to UTF-8");

        const CseJson *s2 = cse_json_array_get(u, 2);
        const unsigned char expect2[] = { 0xF0, 0x9F, 0x98, 0x80 };
        TEST_CHECK_INT(cse_json_string_length(s2), 4, "surrogate pair is 4 UTF-8 bytes");
        TEST_CHECK(cse_json_string(s2, NULL) != NULL && memcmp(cse_json_string(s2, ""), expect2, 4) == 0,
                   "surrogate pair U+1F600 encodes as F0 9F 98 80");
        uint32_t cp = 0;
        const int consumed = cse_utf8_next(cse_json_string(s2, ""), &cp);
        TEST_CHECK_INT(consumed, 4, "decoded surrogate pair consumes 4 bytes");
        TEST_CHECK(cp == 0x1F600u, "decoded surrogate pair is U+1F600");

        const CseJson *s3 = cse_json_array_get(u, 3);
        const unsigned char expect3[] = { 'a', 0x00, 'b' };
        TEST_CHECK_INT(cse_json_string_length(s3), 3, "\\u0000 counts as one byte and keeps following bytes");
        TEST_CHECK(cse_json_string(s3, NULL) != NULL && memcmp(cse_json_string(s3, ""), expect3, 3) == 0,
                   "embedded NUL from \\u0000 is preserved with explicit length");

        const CseJson *s4 = cse_json_array_get(u, 4);
        TEST_CHECK_INT(cse_json_string_length(s4), 1, "string of only \\u0000 has length 1");
        TEST_CHECK(cse_json_string(s4, NULL) != NULL && cse_json_string(s4, "")[0] == '\0', "only-NUL string is empty as C string");
        cse_json_free(u);
    }

    /* Raw UTF-8 bytes must pass through untouched. */
    CseJson *raw = parse_ok("[\"破裂的世界\", \"Aé中😀\"]", "raw UTF-8 array");
    if (raw != NULL) {
        const CseJson *r0 = cse_json_array_get(raw, 0);
        TEST_CHECK_STR(cse_json_string(r0, ""), "破裂的世界", "raw UTF-8 Chinese passes through");
        TEST_CHECK_INT(cse_json_string_length(r0), 15, "raw UTF-8 Chinese byte length is 15");
        const CseJson *r1 = cse_json_array_get(raw, 1);
        TEST_CHECK_STR(cse_json_string(r1, ""), "Aé中😀", "raw UTF-8 mixed text passes through");
        TEST_CHECK_INT(cse_json_string_length(r1), 10, "A + é(2) + 中(3) + 😀(4) = 10 bytes");
        const char *cur = cse_json_string(r1, "");
        const uint32_t expectCp[4] = { 'A', 0xE9u, 0x4E2Du, 0x1F600u };
        const int expectLen[4] = { 1, 2, 3, 4 };
        for (int i = 0; i < 4; i++) {
            uint32_t cp = 0;
            const int n = cse_utf8_next(cur, &cp);
            TEST_CHECK(n == expectLen[i] && cp == expectCp[i], "raw UTF-8 walk step %d yields U+%04X", i + 1, (unsigned)expectCp[i]);
            cur += n > 0 ? n : 0;
        }
        cse_json_free(raw);
    }

    /* Escaped and raw forms decode to the same bytes. */
    CseJson *same = parse_ok("[\"破裂\",\"\\u7834\\u88c2\"]", "raw vs escaped");
    if (same != NULL) {
        const char *a = cse_json_string(cse_json_array_get(same, 0), "");
        const char *b = cse_json_string(cse_json_array_get(same, 1), "");
        TEST_CHECK(strcmp(a, b) == 0, "escaped and raw UTF-8 spell the same string");
        cse_json_free(same);
    }
}

static void test_duplicates_and_trailing(void)
{
    test_section("duplicate keys and trailing content");
    struct BadCase { const char *label; const char *text; const char *errNeedle; } bad[] = {
        { "duplicate key at root", "{\"a\":1,\"a\":2}", "duplicate" },
        { "duplicate key nested", "{\"outer\":{\"k\":1,\"k\":2}}", "duplicate" },
        { "duplicate key via unicode escape", "{\"a\":1,\"\\u0061\":2}", "duplicate" },
        { "duplicate non-adjacent key", "{\"a\":1,\"b\":2,\"a\":3}", "duplicate" },
        { "trailing object", "{} {}", "trailing" },
        { "trailing number", "1 2", "trailing" },
        { "trailing literal", "true false", "trailing" },
        { "trailing string", "\"a\" \"b\"", "trailing" },
        { "trailing array junk", "[1]x", "trailing" },
        { "trailing literal garbage", "nulll", "trailing" },
        { "trailing comma at root", "1,", "trailing" },
        { "comment after value", "{\"a\":1} // comment", "trailing" },
        { "leading BOM", "\xEF\xBB\xBF{}", "" }
    };
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        CseJson *root = NULL;
        char err[256] = { 0 };
        const CseResult r = cse_json_parse(bad[i].text, strlen(bad[i].text), &root, err, sizeof(err));
        const bool rejected = r == CSE_ERR_PARSE && root == NULL && err[0] != '\0';
        const bool needleOk = bad[i].errNeedle[0] == '\0' || strstr(err, bad[i].errNeedle) != NULL;
        TEST_CHECK(rejected && needleOk, "%s: rejected with error text%s%s", bad[i].label,
                   bad[i].errNeedle[0] != '\0' ? " containing '" : "", bad[i].errNeedle[0] != '\0' ? bad[i].errNeedle : "");
        if (!(rejected && needleOk)) printf("         result=%s root=%p err=\"%s\"\n", cse_result_string(r), (void *)root, err);
        cse_json_free(root);
    }

    /* Same key in sibling objects is not a duplicate. */
    CseJson *ok = parse_ok("{\"x\":{\"a\":1},\"y\":{\"a\":2}}", "same key in different objects");
    if (ok != NULL) {
        TEST_CHECK_INT(cse_json_int(cse_json_object_get(cse_json_object_get(ok, "y"), "a"), 0), 2, "sibling objects keep independent keys");
        cse_json_free(ok);
    }
    CseJson *ws = parse_ok(" \r\n\t {\n \"a\" : [ 1 , 2 ]\n}\t ", "whitespace around tokens");
    if (ws != NULL) {
        TEST_CHECK_INT(cse_json_count(cse_json_object_get(ws, "a")), 2, "whitespace-padded document parses");
        cse_json_free(ws);
    }
}

static void test_malformed(void)
{
    test_section("malformed JSON is rejected");
    const struct { const char *label; const char *text; } bad[] = {
        { "empty input", "" },
        { "whitespace only", "   \n\t " },
        { "unclosed object", "{\"a\":1" },
        { "unclosed array", "[1,2" },
        { "unclosed string", "\"abc" },
        { "missing value", "{\"a\":}" },
        { "array trailing comma", "[1,2,]" },
        { "object trailing comma", "{\"a\":1,}" },
        { "array leading comma", "[,1]" },
        { "missing colon", "{\"a\" 1}" },
        { "missing key", "{:1}" },
        { "missing comma in array", "[1 2]" },
        { "missing comma in object", "{\"a\":1 \"b\":2}" },
        { "unquoted key", "{a:1}" },
        { "single quoted string", "'abc'" },
        { "bare token", "undefined" },
        { "incomplete true", "tru" },
        { "incomplete null", "nul" },
        { "leading zero", "01" },
        { "negative leading zero", "-01" },
        { "leading plus", "+1" },
        { "leading decimal point", ".5" },
        { "trailing decimal point", "1." },
        { "empty exponent", "1e" },
        { "exponent plus without digits", "1e+" },
        { "double minus", "--1" },
        { "number overflow", "1e999" },
        { "NaN literal", "NaN" },
        { "Infinity literal", "Infinity" },
        { "hex number", "0x10" },
        { "unescaped newline in string", "\"a\nb\"" },
        { "unescaped tab in string", "\"a\tb\"" },
        { "invalid escape", "\"\\x41\"" },
        { "truncated unicode escape", "\"\\u12\"" },
        { "invalid unicode hex", "\"\\uZZZZ\"" },
        { "lone high surrogate", "\"\\uD800\"" },
        { "lone low surrogate", "\"\\uDC00\"" },
        { "high surrogate then normal escape", "\"\\uD800\\u0041\"" },
        { "high surrogate at end", "\"\\uD83D\"" },
        { "high surrogate then plain char", "\"\\uD83Dx\"" },
        { "object as array close", "[1}" },
        { "array as object close", "{\"a\":1]" },
        { "comma before close only", "{\"a\":,}" }
    };
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) expect_parse_error(bad[i].text, bad[i].label);
}

static void test_nesting(void)
{
    test_section("nesting depth limit");
    char deep[2200];
    for (int depth = 63; depth <= 64; depth++) {
        const int half = depth;
        const int n = half * 2 + 1;
        for (int i = 0; i < half; i++) deep[i] = '[';
        deep[half] = '0';
        for (int i = 0; i < half; i++) deep[half + 1 + i] = ']';
        deep[n] = '\0';
        CseJson *root = NULL;
        char err[256] = { 0 };
        const CseResult r = cse_json_parse(deep, (size_t)n, &root, err, sizeof(err));
        if (depth == 63) {
            TEST_CHECK(r == CSE_OK && root != NULL, "63 nested arrays are accepted (limit is inclusive)");
            if (root != NULL) {
                const CseJson *cur = root;
                int levels = 0;
                while (cur != NULL && cse_json_type(cur) == CSE_JSON_ARRAY) {
                    levels++;
                    cur = cse_json_array_get(cur, 0);
                }
                TEST_CHECK_INT(levels, 63, "63 nested array levels are walkable");
                TEST_CHECK_INT(cse_json_int(cur, -1), 0, "innermost value is 0");
                cse_json_free(root);
            }
        } else {
            TEST_CHECK(r == CSE_ERR_PARSE && root == NULL && strstr(err, "depth") != NULL,
                       "64 nested arrays are rejected with a depth error");
            if (r != CSE_ERR_PARSE) printf("         result=%s err=\"%s\"\n", cse_result_string(r), err);
            cse_json_free(root);
        }
    }
    const int n = 1000;
    for (int i = 0; i < n; i++) deep[i] = '[';
    for (int i = 0; i < n; i++) deep[n + i] = ']';
    deep[2 * n] = '\0';
    CseJson *root = NULL;
    char err[256] = { 0 };
    TEST_CHECK(cse_json_parse(deep, (size_t)(2 * n), &root, err, sizeof(err)) == CSE_ERR_PARSE,
               "1000 nested arrays are rejected without stack overflow");
    cse_json_free(root);
}

static void test_arguments_and_files(void)
{
    test_section("argument handling, length-bounded input and parse_file");
    CseJson *root = (CseJson *)0x1;
    char err[256] = { 0 };
    TEST_CHECK_INT(cse_json_parse(NULL, 0, &root, err, sizeof(err)), CSE_ERR_INVALID_ARG, "parse(NULL) -> INVALID_ARG");
    TEST_CHECK(root == NULL, "outRoot is reset to NULL on invalid argument");
    TEST_CHECK_INT(cse_json_parse("{}", 2, NULL, err, sizeof(err)), CSE_ERR_INVALID_ARG, "parse(outRoot=NULL) -> INVALID_ARG");
    TEST_CHECK_INT(cse_json_parse_file(NULL, &root, err, sizeof(err)), CSE_ERR_INVALID_ARG, "parse_file(NULL) -> INVALID_ARG");
    err[0] = '\0';
    TEST_CHECK_INT(cse_json_parse_file("resources/data/this_file_does_not_exist.json", &root, err, sizeof(err)), CSE_ERR_IO,
                   "parse_file(missing) -> CSE_ERR_IO");
    TEST_CHECK(root == NULL && err[0] != '\0', "missing file leaves root NULL and reports an error");

    /* Length-bounded parsing must stop at `length`, not at a NUL or trailing bytes. */
    root = NULL;
    TEST_CHECK(cse_json_parse("123abc", 3, &root, err, sizeof(err)) == CSE_OK && cse_json_int(root, 0) == 123,
               "length-bounded parse reads only the prefix '123'");
    cse_json_free(root);
    root = NULL;
    TEST_CHECK(cse_json_parse("123abc", 6, &root, err, sizeof(err)) == CSE_ERR_PARSE, "length including junk is rejected");
    cse_json_free(root);
    root = NULL;
    TEST_CHECK(cse_json_parse("trueXYZ", 4, &root, err, sizeof(err)) == CSE_OK && cse_json_bool(root, false) == true,
               "length-bounded parse of 'true'");
    cse_json_free(root);
    const char embedded[] = "[1]\0junk";
    root = NULL;
    TEST_CHECK(cse_json_parse(embedded, 3, &root, err, sizeof(err)) == CSE_OK && cse_json_count(root) == 1,
               "embedded NUL is not a terminator when length is explicit");
    cse_json_free(root);
    root = NULL;
    TEST_CHECK(cse_json_parse(embedded, 8, &root, err, sizeof(err)) == CSE_ERR_PARSE, "bytes after the value are trailing content");
    cse_json_free(root);

    /* Real resource file round-trips through parse_file. */
    root = NULL;
    err[0] = '\0';
    TEST_CHECK(cse_json_parse_file("resources/data/demo_scene.json", &root, err, sizeof(err)) == CSE_OK && root != NULL,
               "parse_file reads resources/data/demo_scene.json");
    if (root != NULL) {
        TEST_CHECK_INT(cse_json_type(root), CSE_JSON_OBJECT, "demo_scene.json root is an object");
        TEST_CHECK_INT(cse_json_int(cse_json_object_get(root, "version"), -1), 1, "demo_scene.json version is 1");
        TEST_CHECK_INT(cse_json_count(cse_json_object_get(root, "actors")), 12, "demo_scene.json has 12 actors");
        cse_json_free(root);
    } else {
        printf("         err=\"%s\"\n", err);
    }

    /* Invalid file: error must mention a line/column. */
    char badPath[512];
    test_tmp_path(badPath, sizeof(badPath), "bad", "json");
    const char *badDoc = "{\n  \"a\": [1, 2,]\n}\n";
    TEST_CHECK(test_write_file(badPath, badDoc, strlen(badDoc)), "wrote temporary malformed JSON file");
    root = NULL;
    err[0] = '\0';
    TEST_CHECK_INT(cse_json_parse_file(badPath, &root, err, sizeof(err)), CSE_ERR_PARSE, "parse_file(bad JSON) -> CSE_ERR_PARSE");
    TEST_CHECK(root == NULL && strstr(err, "line 2") != NULL, "parse_file error carries line 2 position");
    if (strstr(err, "line 2") == NULL) printf("         err=\"%s\"\n", err);
    cse_json_free(root);
    test_remove(badPath);
    TEST_CHECK(!test_path_exists(badPath), "temporary malformed JSON file removed");
}

int main(void)
{
    if (test_env_init() != 0) return 2;
    test_begin("cse_test_json");
    test_valid_documents();
    test_numbers();
    test_strings();
    test_duplicates_and_trailing();
    test_malformed();
    test_nesting();
    test_arguments_and_files();
    return test_summary();
}
