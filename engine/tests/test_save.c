/*
 * cse_save tests: CRC32 known vectors, defaults/equality, write + read round-trip,
 * atomic overwrite, tampered CRC, bad magic, version mismatch, payload-size
 * mismatch, truncated header/payload and trailing data. All temporary files use
 * unique names under build/tests/ and are removed again.
 */
#include "cse_save.h"
#include "cse_data.h"
#include "test_util.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SAVE_HEADER_BYTES 20u

static uint32_t read_le32(const unsigned char *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void write_le32(unsigned char *p, uint32_t v)
{
    p[0] = (unsigned char)(v & 0xFFu);
    p[1] = (unsigned char)((v >> 8) & 0xFFu);
    p[2] = (unsigned char)((v >> 16) & 0xFFu);
    p[3] = (unsigned char)((v >> 24) & 0xFFu);
}

static void fill_sample(CseSaveData *s)
{
    memset(s, 0, sizeof(*s));
    snprintf(s->sceneId, sizeof(s->sceneId), "%s", "rift_observatory");
    s->playerX = -3.25f;
    s->playerZ = 4.5f;
    s->playerRotDeg = 123.75f;
    s->dialogueNode = 2;
    s->flags = CSE_SAVE_FLAG_MUSIC | CSE_SAVE_FLAG_HUD;
    s->volume = 0.35f;
    s->playTimeMs = 987654321ull;
}

static void test_crc_and_defaults(void)
{
    test_section("CRC32 known vectors, defaults and equality");
    TEST_CHECK(cse_crc32("123456789", 9) == 0xCBF43926u, "CRC32(\"123456789\") == 0xCBF43926");
    TEST_CHECK(cse_crc32("abc", 3) == 0x352441C2u, "CRC32(\"abc\") == 0x352441C2");
    TEST_CHECK(cse_crc32("a", 1) == 0xE8B7BE43u, "CRC32(\"a\") == 0xE8B7BE43");
    TEST_CHECK(cse_crc32("", 0) == 0u, "CRC32(empty) == 0");
    const char same[] = "same bytes";
    TEST_CHECK(cse_crc32(same, 10) == cse_crc32(same, 10), "CRC32 is deterministic");
    TEST_CHECK(cse_crc32("abcd", 4) != cse_crc32("abce", 4), "CRC32 changes when one byte changes");

    CseSaveData d;
    memset(&d, 0xA5, sizeof(d));
    cse_save_defaults(&d, "unit_scene");
    TEST_CHECK_STR(d.sceneId, "unit_scene", "defaults copy the scene id");
    TEST_CHECK(d.playerX == 0.0f && d.playerZ == 0.0f, "defaults place the player at the origin");
    TEST_CHECK(d.playerRotDeg == 45.0f, "default rotation is 45 degrees");
    TEST_CHECK_INT(d.dialogueNode, -1, "default dialogue node is -1");
    TEST_CHECK_INT(d.flags, (int)(CSE_SAVE_FLAG_MUSIC | CSE_SAVE_FLAG_EFFECTS | CSE_SAVE_FLAG_HUD), "default flags enable music/effects/HUD");
    TEST_CHECK(d.volume == 0.55f, "default volume is 0.55");
    TEST_CHECK(d.playTimeMs == 0, "default play time is 0");
    cse_save_defaults(&d, NULL);
    TEST_CHECK(d.sceneId[0] == '\0' && d.dialogueNode == -1, "defaults accept a NULL scene id");
    cse_save_defaults(NULL, "ignored");
    TEST_CHECK(1, "cse_save_defaults(NULL) is a safe no-op");

    CseSaveData a, b;
    fill_sample(&a);
    b = a;
    TEST_CHECK(cse_save_equal(&a, &a), "a save equals itself");
    TEST_CHECK(cse_save_equal(&a, &b), "a byte-identical copy is equal");
    TEST_CHECK(!cse_save_equal(&a, NULL), "NULL is never equal");
    TEST_CHECK(!cse_save_equal(NULL, &a), "NULL is never equal (reversed)");
    b = a; snprintf(b.sceneId, sizeof(b.sceneId), "%s", "other_scene");
    TEST_CHECK(!cse_save_equal(&a, &b), "different sceneId breaks equality");
    b = a; b.playerX += 0.25f;
    TEST_CHECK(!cse_save_equal(&a, &b), "different playerX breaks equality");
    b = a; b.playerZ -= 0.5f;
    TEST_CHECK(!cse_save_equal(&a, &b), "different playerZ breaks equality");
    b = a; b.playerRotDeg += 1.0f;
    TEST_CHECK(!cse_save_equal(&a, &b), "different playerRotDeg breaks equality");
    b = a; b.dialogueNode += 1;
    TEST_CHECK(!cse_save_equal(&a, &b), "different dialogueNode breaks equality");
    b = a; b.flags ^= CSE_SAVE_FLAG_HUD;
    TEST_CHECK(!cse_save_equal(&a, &b), "different flags break equality");
    b = a; b.volume += 0.1f;
    TEST_CHECK(!cse_save_equal(&a, &b), "different volume breaks equality");
    b = a; b.playTimeMs += 1;
    TEST_CHECK(!cse_save_equal(&a, &b), "different playTimeMs breaks equality");
}

static void test_roundtrip_and_layout(const char *goodPath, const char *secondPath)
{
    test_section("write + read round-trip and on-disk header");
    CseSaveData a, b;
    fill_sample(&a);
    char err[256] = { 0 };
    test_remove(goodPath);
    char tmpSidecar[640];
    snprintf(tmpSidecar, sizeof(tmpSidecar), "%s.tmp", goodPath);
    test_remove(tmpSidecar);
    const CseResult w = cse_save_write(goodPath, &a, err, sizeof(err));
    TEST_CHECK(w == CSE_OK, "cse_save_write succeeds (err=\"%s\")", err);
    TEST_CHECK(test_path_exists(goodPath), "save file exists after write");
    TEST_CHECK(!test_path_exists(tmpSidecar), "temporary .tmp sidecar is gone after atomic replace");
    if (w != CSE_OK) return;

    size_t size = 0;
    unsigned char *raw = test_read_file(goodPath, &size);
    TEST_CHECK(raw != NULL, "read back raw save bytes");
    if (raw == NULL) return;
    TEST_CHECK(size > SAVE_HEADER_BYTES, "save file contains header + payload (%zu bytes)", size);
    TEST_CHECK(memcmp(raw, "CSESAVE1", 8) == 0, "on-disk magic is \"CSESAVE1\"");
    TEST_CHECK_INT(read_le32(raw + 8), (int)CSE_SAVE_FORMAT_VERSION, "on-disk format version is CSE_SAVE_FORMAT_VERSION");
    const uint32_t payloadSize = read_le32(raw + 12);
    const uint32_t storedCrc = read_le32(raw + 16);
    TEST_CHECK_INT(payloadSize, (int)(size - SAVE_HEADER_BYTES), "payload size field equals file size minus 20-byte header");
    TEST_CHECK(cse_crc32(raw + SAVE_HEADER_BYTES, payloadSize) == storedCrc, "header CRC32 matches the payload bytes");
    free(raw);

    memset(&b, 0xA5, sizeof(b));
    memset(err, 0, sizeof(err));
    const CseResult r = cse_save_read(goodPath, &b, err, sizeof(err));
    TEST_CHECK(r == CSE_OK, "cse_save_read succeeds (err=\"%s\")", err);
    TEST_CHECK(cse_save_equal(&a, &b), "read-back save equals the written save");
    TEST_CHECK_STR(b.sceneId, "rift_observatory", "sceneId round-trips");
    TEST_CHECK(b.playerX == -3.25f && b.playerZ == 4.5f, "player X/Z round-trip exactly");
    TEST_CHECK(b.playerRotDeg == 123.75f, "rotation round-trips exactly");
    TEST_CHECK_INT(b.dialogueNode, 2, "dialogueNode round-trips");
    TEST_CHECK_INT(b.flags, (int)(CSE_SAVE_FLAG_MUSIC | CSE_SAVE_FLAG_HUD), "flags round-trip");
    TEST_CHECK(b.volume == 0.35f, "volume round-trips exactly");
    TEST_CHECK(b.playTimeMs == 987654321ull, "playTimeMs round-trips");
    TEST_CHECK(cse_save_equal(&a, &b), "repeated equality check is stable");

    /* Second read is repeatable and does not depend on prior state. */
    CseSaveData c;
    memset(&c, 0x5A, sizeof(c));
    TEST_CHECK(cse_save_read(goodPath, &c, err, sizeof(err)) == CSE_OK && cse_save_equal(&a, &c), "second read returns the same data");

    /* Defaults round-trip untouched. */
    CseSaveData d, e;
    cse_save_defaults(&d, "unit_scene");
    test_remove(secondPath);
    TEST_CHECK(cse_save_write(secondPath, &d, err, sizeof(err)) == CSE_OK, "default save writes");
    memset(&e, 0xA5, sizeof(e));
    TEST_CHECK(cse_save_read(secondPath, &e, err, sizeof(err)) == CSE_OK && cse_save_equal(&d, &e),
               "default save round-trips with dialogueNode=-1 and neutral coordinates");

    /* Boundary values: 31-byte scene id, zero flags/volume, max-ish play time. */
    CseSaveData f, g;
    memset(&f, 0, sizeof(f));
    snprintf(f.sceneId, sizeof(f.sceneId), "%s", "abcdefghijklmnopqrstuvwxyz12345");
    f.playerX = -5.25f; f.playerZ = 5.25f; f.playerRotDeg = -180.0f;
    f.dialogueNode = CSE_MAX_DIALOGUE_NODES - 1;
    f.flags = 0;
    f.volume = 0.0f;
    f.playTimeMs = 0x123456789ABCDEFull;
    test_remove(goodPath);
    TEST_CHECK(cse_save_write(goodPath, &f, err, sizeof(err)) == CSE_OK, "boundary-value save writes");
    memset(&g, 0xCC, sizeof(g));
    TEST_CHECK(cse_save_read(goodPath, &g, err, sizeof(err)) == CSE_OK && cse_save_equal(&f, &g),
               "31-byte sceneId, zero flags/volume and large playTimeMs round-trip");
    TEST_CHECK_STR(g.sceneId, "abcdefghijklmnopqrstuvwxyz12345", "31-byte sceneId round-trips");
    TEST_CHECK(g.volume == 0.0f && g.flags == 0 && g.dialogueNode == CSE_MAX_DIALOGUE_NODES - 1,
               "flags=0, volume=0 and dialogueNode=23 round-trip");
    TEST_CHECK(g.playTimeMs == 0x123456789ABCDEFull, "large playTimeMs round-trips");

    /* Overwriting an existing save atomically replaces its contents. */
    fill_sample(&a);
    a.dialogueNode = 4;
    a.volume = 1.0f;
    a.flags = CSE_SAVE_FLAG_EFFECTS;
    a.playTimeMs = 42;
    TEST_CHECK(cse_save_write(goodPath, &a, err, sizeof(err)) == CSE_OK, "overwrite existing save succeeds");
    TEST_CHECK(cse_save_read(goodPath, &g, err, sizeof(err)) == CSE_OK && cse_save_equal(&a, &g),
               "overwritten save reads back as the new data");
    TEST_CHECK(!cse_save_equal(&f, &g), "overwritten save differs from the old data");
    TEST_CHECK(!test_path_exists(tmpSidecar), "no .tmp sidecar remains after overwrite");
}

static void expect_bad_save(const unsigned char *data, size_t size, CseResult expected, const char *needle,
                            const char *badPath, const char *label)
{
    TEST_CHECK(test_write_file(badPath, data, size), "%s: prepared corrupt save file", label);
    CseSaveData out;
    memset(&out, 0x5A, sizeof(out));
    char err[256] = { 0 };
    const CseResult r = cse_save_read(badPath, &out, err, sizeof(err));
    const bool rejected = r == expected && err[0] != '\0';
    const bool needleOk = needle == NULL || strstr(err, needle) != NULL;
    TEST_CHECK(rejected && needleOk, "%s: rejected with %s%s%s%s", label, cse_result_string(expected),
               needle != NULL ? " (error mentions '" : "", needle != NULL ? needle : "",
               needle != NULL ? "')" : "");
    if (!(rejected && needleOk)) printf("         result=%s err=\"%s\"\n", cse_result_string(r), err);
    test_remove(badPath);
}

static void test_corruption(const char *goodPath, const char *badPath, const char *truncPath)
{
    test_section("corrupt saves are rejected: CRC, magic, version, size, truncation, trailing data");
    CseSaveData a;
    fill_sample(&a);
    char err[256] = { 0 };
    test_remove(goodPath);
    TEST_CHECK(cse_save_write(goodPath, &a, err, sizeof(err)) == CSE_OK, "wrote clean save for corruption matrix");
    size_t size = 0;
    unsigned char *raw = test_read_file(goodPath, &size);
    TEST_CHECK(raw != NULL && size > SAVE_HEADER_BYTES, "loaded clean save bytes");
    if (raw == NULL || size <= SAVE_HEADER_BYTES) {
        free(raw);
        return;
    }
    unsigned char *buf = (unsigned char *)malloc(size + 16);
    TEST_CHECK(buf != NULL, "allocated corruption scratch buffer");
    if (buf == NULL) {
        free(raw);
        return;
    }

    /* 1. Tamper one payload byte (scene id) without touching the header CRC. */
    memcpy(buf, raw, size);
    buf[SAVE_HEADER_BYTES] ^= 0x5A;
    expect_bad_save(buf, size, CSE_ERR_CHECKSUM, "checksum", badPath, "payload byte tampered");
    TEST_CHECK(read_le32(raw + 16) == read_le32(buf + 16), "payload tamper left header CRC untouched");

    /* 2. Tamper a float field in the payload. */
    memcpy(buf, raw, size);
    buf[SAVE_HEADER_BYTES + 33] ^= 0x01;
    expect_bad_save(buf, size, CSE_ERR_CHECKSUM, "checksum", badPath, "playerX byte tampered");

    /* 3. Tamper the stored CRC itself. */
    memcpy(buf, raw, size);
    buf[16] ^= 0x01;
    expect_bad_save(buf, size, CSE_ERR_CHECKSUM, "checksum", badPath, "stored CRC tampered");

    /* 4. Bad magic. */
    memcpy(buf, raw, size);
    buf[0] = 'X';
    expect_bad_save(buf, size, CSE_ERR_FORMAT, "magic", badPath, "bad magic byte");

    /* 5. Unsupported versions. */
    memcpy(buf, raw, size);
    write_le32(buf + 8, 2);
    expect_bad_save(buf, size, CSE_ERR_VERSION, "version", badPath, "version 2");
    write_le32(buf + 8, 0);
    expect_bad_save(buf, size, CSE_ERR_VERSION, "version", badPath, "version 0");
    write_le32(buf + 8, 0xFFFFFFFFu);
    expect_bad_save(buf, size, CSE_ERR_VERSION, "version", badPath, "version 0xFFFFFFFF");

    /* 6. Payload size mismatch. */
    memcpy(buf, raw, size);
    const uint32_t payloadSize = read_le32(raw + 12);
    write_le32(buf + 12, payloadSize + 4);
    expect_bad_save(buf, size, CSE_ERR_FORMAT, "payload size", badPath, "payload size +4");
    write_le32(buf + 12, payloadSize - 4);
    expect_bad_save(buf, size, CSE_ERR_FORMAT, "payload size", badPath, "payload size -4");
    write_le32(buf + 12, 0);
    expect_bad_save(buf, size, CSE_ERR_FORMAT, "payload size", badPath, "payload size 0");

    /* 7. Truncated header at several lengths. */
    const size_t headerCuts[] = { 0, 1, 7, 8, 15, 16, 19 };
    for (size_t i = 0; i < sizeof(headerCuts) / sizeof(headerCuts[0]); i++) {
        char label[96];
        snprintf(label, sizeof(label), "truncated header (%zu of 20 bytes)", headerCuts[i]);
        expect_bad_save(raw, headerCuts[i], CSE_ERR_FORMAT, NULL, truncPath, label);
    }

    /* 8. Truncated payload with a complete header. */
    const size_t payloadCuts[] = { 20, 21, 20 + 10, size - 8, size - 1 };
    for (size_t i = 0; i < sizeof(payloadCuts) / sizeof(payloadCuts[0]); i++) {
        char label[96];
        snprintf(label, sizeof(label), "truncated payload (%zu of %zu bytes)", payloadCuts[i], size);
        expect_bad_save(raw, payloadCuts[i], CSE_ERR_FORMAT, "payload", truncPath, label);
    }

    /* 9. Trailing byte after an otherwise valid save. */
    memcpy(buf, raw, size);
    buf[size] = 0x00;
    expect_bad_save(buf, size + 1, CSE_ERR_FORMAT, "trailing", badPath, "one trailing zero byte");
    memcpy(buf, raw, size);
    buf[size] = 0x7F;
    expect_bad_save(buf, size + 1, CSE_ERR_FORMAT, "trailing", badPath, "one trailing non-zero byte");

    /* 10. A valid save still reads fine after all corruption attempts. */
    CseSaveData check;
    TEST_CHECK(cse_save_read(goodPath, &check, err, sizeof(err)) == CSE_OK && cse_save_equal(&a, &check),
               "clean save remains readable after corruption tests");
    free(buf);
    free(raw);
}

static void test_invalid_arguments(const char *argPath)
{
    test_section("argument validation and I/O errors");
    CseSaveData a;
    fill_sample(&a);
    char err[256] = { 0 };
    test_remove(argPath);

    TEST_CHECK_INT(cse_save_write(NULL, &a, err, sizeof(err)), CSE_ERR_INVALID_ARG, "write(path=NULL) -> INVALID_ARG");
    TEST_CHECK_INT(cse_save_write(argPath, NULL, err, sizeof(err)), CSE_ERR_INVALID_ARG, "write(save=NULL) -> INVALID_ARG");
    TEST_CHECK(!test_path_exists(argPath), "invalid write did not create a file");

    CseSaveData bad = a;
    bad.sceneId[0] = '\0';
    TEST_CHECK_INT(cse_save_write(argPath, &bad, err, sizeof(err)), CSE_ERR_RANGE, "empty sceneId -> CSE_ERR_RANGE");
    TEST_CHECK(!test_path_exists(argPath), "range-rejected write did not create a file");
    bad = a;
    memset(bad.sceneId, 'z', sizeof(bad.sceneId));
    TEST_CHECK_INT(cse_save_write(argPath, &bad, err, sizeof(err)), CSE_ERR_RANGE,
                   "32-byte non-terminated sceneId -> RANGE");
    bad = a; bad.volume = 1.5f;
    TEST_CHECK_INT(cse_save_write(argPath, &bad, err, sizeof(err)), CSE_ERR_RANGE, "volume > 1 -> RANGE");
    bad = a; bad.volume = -0.01f;
    TEST_CHECK_INT(cse_save_write(argPath, &bad, err, sizeof(err)), CSE_ERR_RANGE, "volume < 0 -> RANGE");
    bad = a; bad.playerX = NAN;
    TEST_CHECK_INT(cse_save_write(argPath, &bad, err, sizeof(err)), CSE_ERR_RANGE, "NaN playerX -> RANGE");
    bad = a; bad.playerZ = INFINITY;
    TEST_CHECK_INT(cse_save_write(argPath, &bad, err, sizeof(err)), CSE_ERR_RANGE, "infinite playerZ -> RANGE");
    bad = a; bad.playerRotDeg = NAN;
    TEST_CHECK_INT(cse_save_write(argPath, &bad, err, sizeof(err)), CSE_ERR_RANGE, "NaN rotation -> RANGE");
    TEST_CHECK(!test_path_exists(argPath), "all range-rejected writes leave no file behind");

    CseSaveData out;
    memset(&out, 0x5A, sizeof(out));
    TEST_CHECK_INT(cse_save_read(NULL, &out, err, sizeof(err)), CSE_ERR_INVALID_ARG, "read(path=NULL) -> INVALID_ARG");
    TEST_CHECK_INT(cse_save_read(argPath, NULL, err, sizeof(err)), CSE_ERR_INVALID_ARG, "read(save=NULL) -> INVALID_ARG");
    err[0] = '\0';
    TEST_CHECK_INT(cse_save_read("build/tests/tmp_save_this_file_does_not_exist.sav", &out, err, sizeof(err)), CSE_ERR_IO,
                   "read(missing file) -> CSE_ERR_IO");
    TEST_CHECK(err[0] != '\0', "missing-file read reports an error message");
    TEST_CHECK_INT(cse_save_read(argPath, &out, err, sizeof(err)), CSE_ERR_IO, "read(nonexistent argPath) -> CSE_ERR_IO");
    test_remove(argPath);
}

int main(void)
{
    if (test_env_init() != 0) return 2;
    test_begin("cse_test_save");
    char goodPath[512], secondPath[512], badPath[512], truncPath[512], argPath[512];
    test_tmp_path(goodPath, sizeof(goodPath), "good", "sav");
    test_tmp_path(secondPath, sizeof(secondPath), "second", "sav");
    test_tmp_path(badPath, sizeof(badPath), "bad", "sav");
    test_tmp_path(truncPath, sizeof(truncPath), "trunc", "sav");
    test_tmp_path(argPath, sizeof(argPath), "arg", "sav");

    test_crc_and_defaults();
    test_roundtrip_and_layout(goodPath, secondPath);
    test_corruption(goodPath, badPath, truncPath);
    test_invalid_arguments(argPath);

    test_remove(goodPath);
    test_remove(secondPath);
    test_remove(badPath);
    test_remove(truncPath);
    test_remove(argPath);
    char sidecar[640];
    snprintf(sidecar, sizeof(sidecar), "%s.tmp", goodPath);
    test_remove(sidecar);
    snprintf(sidecar, sizeof(sidecar), "%s.tmp", secondPath);
    test_remove(sidecar);
    snprintf(sidecar, sizeof(sidecar), "%s.tmp", argPath);
    test_remove(sidecar);
    TEST_CHECK(!test_path_exists(goodPath) && !test_path_exists(badPath) && !test_path_exists(truncPath) && !test_path_exists(argPath),
               "all temporary save files were removed");
    return test_summary();
}
