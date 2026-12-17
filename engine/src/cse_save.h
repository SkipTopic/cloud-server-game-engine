#ifndef CSE_SAVE_H
#define CSE_SAVE_H

#include "cse_common.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CSE_SAVE_FORMAT_VERSION 1u
#define CSE_SAVE_FLAG_MUSIC     (1u << 0)
#define CSE_SAVE_FLAG_EFFECTS   (1u << 1)
#define CSE_SAVE_FLAG_HUD       (1u << 2)

typedef struct CseSaveData {
    char sceneId[32];
    float playerX;
    float playerZ;
    float playerRotDeg;
    int32_t dialogueNode;
    uint32_t flags;
    float volume;
    uint64_t playTimeMs;
} CseSaveData;

uint32_t cse_crc32(const void *data, size_t size);
void cse_save_defaults(CseSaveData *save, const char *sceneId);
CseResult cse_save_write(const char *path, const CseSaveData *save, char *err, size_t errCap);
CseResult cse_save_read(const char *path, CseSaveData *save, char *err, size_t errCap);
bool cse_save_equal(const CseSaveData *a, const CseSaveData *b);

#ifdef __cplusplus
}
#endif

#endif
