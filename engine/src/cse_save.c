#include "cse_save.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#if defined(_WIN32)
#include <direct.h>
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

#define SAVE_MAGIC "CSESAVE1"
#define SAVE_HEADER_SIZE 16u

typedef struct SaveHeader {
    char magic[8];
    uint32_t version;
    uint32_t payloadSize;
    uint32_t crc32;
} SaveHeader;

typedef struct SavePayload {
    char sceneId[32];
    float playerX;
    float playerZ;
    float playerRotDeg;
    int32_t dialogueNode;
    uint32_t flags;
    float volume;
    uint32_t reserved;
    uint64_t playTimeMs;
} SavePayload;

uint32_t cse_crc32(const void *data, size_t size)
{
    const uint8_t *bytes = (const uint8_t *)data;
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < size; i++) {
        crc ^= bytes[i];
        for (int bit = 0; bit < 8; bit++) {
            crc = (crc >> 1) ^ (0xEDB88320u & (uint32_t)(-(int32_t)(crc & 1u)));
        }
    }
    return ~crc;
}

void cse_save_defaults(CseSaveData *save, const char *sceneId)
{
    if (save == NULL) return;
    memset(save, 0, sizeof(*save));
    if (sceneId != NULL) snprintf(save->sceneId, sizeof(save->sceneId), "%s", sceneId);
    save->playerRotDeg = 45.0f;
    save->dialogueNode = -1;
    save->flags = CSE_SAVE_FLAG_MUSIC | CSE_SAVE_FLAG_EFFECTS | CSE_SAVE_FLAG_HUD;
    save->volume = 0.55f;
    save->playTimeMs = 0;
}

bool cse_save_equal(const CseSaveData *a, const CseSaveData *b)
{
    if (a == NULL || b == NULL) return false;
    return strcmp(a->sceneId, b->sceneId) == 0 &&
           a->playerX == b->playerX && a->playerZ == b->playerZ &&
           a->playerRotDeg == b->playerRotDeg &&
           a->dialogueNode == b->dialogueNode && a->flags == b->flags &&
           a->volume == b->volume && a->playTimeMs == b->playTimeMs;
}

static void ensure_parent_directory(const char *path)
{
#if !defined(__ANDROID__)
    char dir[1024];
    snprintf(dir, sizeof(dir), "%s", path);
    char *lastSlash = strrchr(dir, '/');
    char *lastBackslash = strrchr(dir, '\\');
    if (lastBackslash != NULL && (lastSlash == NULL || lastBackslash > lastSlash)) lastSlash = lastBackslash;
    if (lastSlash == NULL || lastSlash == dir) return;
    *lastSlash = '\0';
#if defined(_WIN32)
    _mkdir(dir);
#else
    mkdir(dir, 0755);
#endif
#else
    (void)path;
#endif
}

CseResult cse_save_write(const char *path, const CseSaveData *save, char *err, size_t errCap)
{
    if (path == NULL || save == NULL) {
        cse_set_error(err, errCap, "save: invalid argument");
        return CSE_ERR_INVALID_ARG;
    }
    if (save->sceneId[0] == '\0' || strlen(save->sceneId) >= sizeof(save->sceneId) ||
        !isfinite(save->playerX) || !isfinite(save->playerZ) || !isfinite(save->playerRotDeg) ||
        save->volume < 0.0f || save->volume > 1.0f) {
        cse_set_error(err, errCap, "save: values out of range");
        return CSE_ERR_RANGE;
    }
    SavePayload payload;
    memset(&payload, 0, sizeof(payload));
    memcpy(payload.sceneId, save->sceneId, sizeof(payload.sceneId));
    payload.playerX = save->playerX;
    payload.playerZ = save->playerZ;
    payload.playerRotDeg = save->playerRotDeg;
    payload.dialogueNode = save->dialogueNode;
    payload.flags = save->flags;
    payload.volume = save->volume;
    payload.playTimeMs = save->playTimeMs;

    SaveHeader header;
    memcpy(header.magic, SAVE_MAGIC, sizeof(header.magic));
    header.version = CSE_SAVE_FORMAT_VERSION;
    header.payloadSize = (uint32_t)sizeof(payload);
    header.crc32 = cse_crc32(&payload, sizeof(payload));

    ensure_parent_directory(path);
#if defined(__ANDROID__)
    FILE *file = fopen(path, "wb");
    if (file == NULL) {
        cse_set_error(err, errCap, "save: cannot write '%s'", path);
        return CSE_ERR_IO;
    }
    const bool ok = fwrite(&header, sizeof(header), 1, file) == 1 && fwrite(&payload, sizeof(payload), 1, file) == 1;
    const bool flushOk = fflush(file) == 0;
    fclose(file);
    if (!ok || !flushOk) {
        cse_set_error(err, errCap, "save: write failed for '%s'", path);
        return CSE_ERR_IO;
    }
    return CSE_OK;
#else
    char tmpPath[1200];
    if (snprintf(tmpPath, sizeof(tmpPath), "%s.tmp", path) >= (int)sizeof(tmpPath)) {
        cse_set_error(err, errCap, "save: path too long");
        return CSE_ERR_INVALID_ARG;
    }
    FILE *file = fopen(tmpPath, "wb");
    if (file == NULL) {
        cse_set_error(err, errCap, "save: cannot create temporary file for '%s'", path);
        return CSE_ERR_IO;
    }
    const bool ok = fwrite(&header, sizeof(header), 1, file) == 1 && fwrite(&payload, sizeof(payload), 1, file) == 1;
    const bool flushOk = fflush(file) == 0;
    const bool closeOk = fclose(file) == 0;
    if (!ok || !flushOk || !closeOk) {
        remove(tmpPath);
        cse_set_error(err, errCap, "save: write failed for '%s'", path);
        return CSE_ERR_IO;
    }
    bool replaced;
#if defined(_WIN32)
    replaced = MoveFileExA(tmpPath, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
    replaced = rename(tmpPath, path) == 0;
#endif
    if (!replaced) {
        remove(tmpPath);
        cse_set_error(err, errCap, "save: cannot replace '%s'", path);
        return CSE_ERR_IO;
    }
    return CSE_OK;
#endif
}

CseResult cse_save_read(const char *path, CseSaveData *save, char *err, size_t errCap)
{
    if (save != NULL) memset(save, 0, sizeof(*save));
    if (path == NULL || save == NULL) {
        cse_set_error(err, errCap, "save: invalid argument");
        return CSE_ERR_INVALID_ARG;
    }
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        cse_set_error(err, errCap, "save: cannot open '%s'", path);
        return CSE_ERR_IO;
    }
    SaveHeader header;
    if (fread(&header, sizeof(header), 1, file) != 1) {
        fclose(file);
        cse_set_error(err, errCap, "save: truncated header");
        return CSE_ERR_FORMAT;
    }
    if (memcmp(header.magic, SAVE_MAGIC, sizeof(header.magic)) != 0) {
        fclose(file);
        cse_set_error(err, errCap, "save: bad magic");
        return CSE_ERR_FORMAT;
    }
    if (header.version != CSE_SAVE_FORMAT_VERSION) {
        fclose(file);
        cse_set_error(err, errCap, "save: unsupported version %u", header.version);
        return CSE_ERR_VERSION;
    }
    if (header.payloadSize != sizeof(SavePayload)) {
        fclose(file);
        cse_set_error(err, errCap, "save: unexpected payload size %u", header.payloadSize);
        return CSE_ERR_FORMAT;
    }
    SavePayload payload;
    if (fread(&payload, sizeof(payload), 1, file) != 1) {
        fclose(file);
        cse_set_error(err, errCap, "save: truncated payload");
        return CSE_ERR_FORMAT;
    }
    const int extra = fgetc(file);
    fclose(file);
    if (extra != EOF) {
        cse_set_error(err, errCap, "save: trailing data");
        return CSE_ERR_FORMAT;
    }
    if (cse_crc32(&payload, sizeof(payload)) != header.crc32) {
        cse_set_error(err, errCap, "save: checksum mismatch");
        return CSE_ERR_CHECKSUM;
    }
    if (memchr(payload.sceneId, '\0', sizeof(payload.sceneId)) == NULL || payload.sceneId[0] == '\0') {
        cse_set_error(err, errCap, "save: invalid scene id");
        return CSE_ERR_FORMAT;
    }
    if (!isfinite(payload.playerX) || !isfinite(payload.playerZ) || !isfinite(payload.playerRotDeg) ||
        payload.volume < 0.0f || payload.volume > 1.0f) {
        cse_set_error(err, errCap, "save: payload values out of range");
        return CSE_ERR_FORMAT;
    }
    memcpy(save->sceneId, payload.sceneId, sizeof(save->sceneId));
    save->playerX = payload.playerX;
    save->playerZ = payload.playerZ;
    save->playerRotDeg = payload.playerRotDeg;
    save->dialogueNode = payload.dialogueNode;
    save->flags = payload.flags;
    save->volume = payload.volume;
    save->playTimeMs = payload.playTimeMs;
    return CSE_OK;
}
