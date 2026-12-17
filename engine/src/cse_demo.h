#ifndef CSE_DEMO_H
#define CSE_DEMO_H

#include "cse_backdrop.h"
#include "cse_data.h"
#include "cse_font.h"
#include "cse_mesh.h"
#include "cse_overlay.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CSE_LOGICAL_WIDTH  960
#define CSE_LOGICAL_HEIGHT 540

typedef struct CseDemoInput {
    float moveX;
    float moveY;
    bool attack;
    bool interact;
    bool save;
    bool load;
    bool selftest;
    int choiceKey;          // 0..2 selects a dialogue choice, -1 = none
    bool pointerDown;
    bool pointerClicked;
    float pointerX;
    float pointerY;
    bool touchAttackHeld;
    bool touchTalkHeld;
} CseDemoInput;

typedef struct CseDemoEvents {
    bool sfxAttack;
    bool sfxClick;
    bool sfxSave;
    bool sfxLoad;
    bool requestSelftest;
    bool flagsChanged;
} CseDemoEvents;

typedef struct CseUiRect {
    float x, y, w, h;
} CseUiRect;

typedef struct CseUiLayout {
    CseUiRect titlePanel;
    CseUiRect objectivePanel;
    CseUiRect badgePanel;
    CseUiRect btnSelftest;
    CseUiRect btnSave;
    CseUiRect btnLoad;
    CseUiRect dialogueCard;
    int choiceCount;
    CseUiRect choices[CSE_MAX_DIALOGUE_CHOICES];
    bool mobile;
    float joystickX, joystickY, joystickRadius;
    float attackX, attackY, attackRadius;
    float talkX, talkY, talkRadius;
} CseUiLayout;

typedef struct CseDemoProfile {
    uint64_t geometryNs;
    uint64_t shadowNs;
    uint64_t telegraphNs;
    uint64_t particlesNs;
    uint64_t slashNs;
    uint64_t uiNs;
    uint64_t frames;
} CseDemoProfile;

typedef struct CseZonePixel {
    uint16_t angleQ;
    uint8_t fill, ring, wedge, inner, halo, diamond, edgeHalf;
    uint8_t innerMask;
    uint8_t pad[2];
} CseZonePixel;

typedef struct CseZoneCache {
    int x0, y0, w, h;
    bool danger;
    uint32_t rgb;
    CseZonePixel *pixels;
} CseZoneCache;

typedef struct CseShadowMask {
    int dx, dy, w, h;
    uint8_t *alpha;
} CseShadowMask;

typedef struct CseDemo {
    const CseSceneConfig *scene;
    const CseDialogue *dialogue;
    CseCamera camera;
    CseBackdrop backdrop;
    CseFonts *fonts;
    CseCharacterModel models[CSE_MAX_ACTORS];
    int modelCount;
    int heroIndex;
    CseTriBatch batch;
    CseOverlay decals;
    CseOverlay foreground;
    CseOverlay fx;
    CseOverlay uiHud[2];              // pre-rendered static HUD: [0] interactive, [1] benchmark
    CseOverlay uiDialogue[CSE_MAX_DIALOGUE_NODES];
    CseOverlay uiReady;               // fallback card for dialogueNode < 0
    CseZoneCache zoneCaches[CSE_MAX_TELEGRAPHS];
    CseShadowMask shadowMasks[CSE_MAX_ACTORS];
    bool mobileUi;
    char savePath[512];
    bool ready;

    float time;
    float heroX, heroZ, heroYawRad;
    float heroMove;
    float attackTimer;
    float attackDuration;
    float nextAutoAttack;
    int dialogueNode;
    float toastTimer;
    char toast[192];
    uint32_t saveFlags;
    float volume;
    float touchMoveX, touchMoveY;
    bool touchAttack, touchTalk;
    CseDemoInput lastInput;
    CseDemoEvents events;
    CseUiLayout layout;
    bool profileEnabled;
    CseDemoProfile profile;
} CseDemo;

bool cse_demo_init(CseDemo *demo, const CseSceneConfig *scene, const CseDialogue *dialogue,
                   const char *resourcesRoot, const char *savePath, bool mobileUi, char *err, size_t errCap);
void cse_demo_shutdown(CseDemo *demo);
void cse_demo_update(CseDemo *demo, const CseDemoInput *input, float dt, bool benchmarkMode);
void cse_demo_build_layers(CseDemo *demo, bool benchmarkMode);
void cse_demo_compute_layout(const CseDemo *demo, int nodeIndex, CseUiLayout *layout);
void cse_demo_set_toast(CseDemo *demo, const char *text);

// Export the current interactive state to JSON for automated tests and reports.
bool cse_demo_state_to_json(const CseDemo *demo, char *out, size_t outCap);

#ifdef __cplusplus
}
#endif

#endif
