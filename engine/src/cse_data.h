#ifndef CSE_DATA_H
#define CSE_DATA_H

#include "cse_common.h"
#include "cse_json.h"
#include "cse_math.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CSE_MAX_ACTORS         24
#define CSE_MAX_PROPS          32
#define CSE_MAX_TELEGRAPHS     8
#define CSE_MAX_DIALOGUE_NODES 24
#define CSE_MAX_DIALOGUE_CHOICES 3

typedef struct CsePalette {
    uint32_t skyTop;
    uint32_t skyBottom;
    uint32_t nebula;
    uint32_t stoneDark;
    uint32_t stoneMid;
    uint32_t stoneLight;
    uint32_t seam;
    uint32_t rim;
    uint32_t rune;
    uint32_t runeGlow;
    uint32_t crack;
    uint32_t rockDark;
    uint32_t rockLight;
} CsePalette;

typedef struct CseActorDef {
    char id[32];
    char archetype[20];
    char anim[24];
    float x;
    float z;
    float rotDeg;
    float scale;
    uint32_t color;        // optional accent override; 0 means archetype default
    float phase;
    bool movable;
} CseActorDef;

typedef struct CsePropDef {
    char kind[20];
    float x;
    float z;
    float y;
    float scale;
    float rotDeg;
    uint32_t color;
    float phase;
} CsePropDef;

typedef struct CseTelegraphDef {
    char id[24];
    char kind[16];
    float x;
    float z;
    float radius;
    float period;
    float phase;
    uint32_t color;
} CseTelegraphDef;

typedef struct CseParticleDef {
    int count;
    uint32_t colorA;
    uint32_t colorB;
    float speed;
    uint32_t seed;
} CseParticleDef;

typedef struct CseUiStrings {
    char title[64];
    char subtitle[96];
    char badgeDesktop[96];
    char badgeMobile[96];
    char objectiveTitle[80];
    char objectiveLine[160];
    char hintDesktop[256];
    char hintMobile[160];
    char stageBadge[64];
    char autoplayLabel[48];
    char interactiveLabel[48];
    char readyMessage[160];
} CseUiStrings;

typedef struct CseSceneConfig {
    int version;
    char id[32];
    CseCameraDef camera;
    CsePalette palette;
    int actorCount;
    CseActorDef actors[CSE_MAX_ACTORS];
    int propCount;
    CsePropDef props[CSE_MAX_PROPS];
    int telegraphCount;
    CseTelegraphDef telegraphs[CSE_MAX_TELEGRAPHS];
    CseParticleDef particles;
    CseUiStrings ui;
} CseSceneConfig;

typedef struct CseDialogueChoice {
    char text[128];
    int next;
} CseDialogueChoice;

typedef struct CseDialogueNode {
    char id[32];
    char speaker[64];
    char text[512];
    int next;              // -1 terminates the dialogue
    int choiceCount;
    CseDialogueChoice choices[CSE_MAX_DIALOGUE_CHOICES];
} CseDialogueNode;

typedef struct CseDialogue {
    int version;
    char id[32];
    int start;
    int nodeCount;
    CseDialogueNode nodes[CSE_MAX_DIALOGUE_NODES];
} CseDialogue;

CseResult cse_scene_parse_json(const CseJson *root, CseSceneConfig *out, char *err, size_t errCap);
CseResult cse_scene_load(const char *path, CseSceneConfig *out, char *err, size_t errCap);
CseResult cse_dialogue_parse_json(const CseJson *root, CseDialogue *out, char *err, size_t errCap);
CseResult cse_dialogue_load(const char *path, CseDialogue *out, char *err, size_t errCap);

int cse_dialogue_find_node(const CseDialogue *dialogue, const char *id);

#ifdef __cplusplus
}
#endif

#endif
