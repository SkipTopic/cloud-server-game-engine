#ifndef CSE_SELFTEST_H
#define CSE_SELFTEST_H

#include "cse_audio.h"
#include "cse_demo.h"
#include "cse_font.h"
#include "cse_overlay.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CSE_SELFTEST_MAX_ITEMS 16

typedef struct CseSelfTestItem {
    char id[32];
    char title[48];
    char detail[192];
    bool pass;
} CseSelfTestItem;

typedef struct CseSelfTestReport {
    CseSelfTestItem items[CSE_SELFTEST_MAX_ITEMS];
    int count;
    int passed;
    int failed;
    double durationMs;
    bool pass;
    char timestamp[40];
    char platform[128];
    char screenshotPath[512];
    char screenshotMessage[160];
} CseSelfTestReport;

typedef struct CseSelfTestButtons {
    CseUiRect back;
    CseUiRect rerun;
    CseUiRect screenshot;
} CseSelfTestButtons;

void cse_selftest_run(CseSelfTestReport *report, CseDemo *demo, CseAudio *audio,
                      const char *tempSavePath, const char *platformDetail, bool platformRenderOk);
void cse_selftest_buttons(CseSelfTestButtons *buttons);
void cse_selftest_draw_page(CseOverlay *overlay, CseFonts *fonts, const CseSelfTestReport *report, bool mobileUi);
bool cse_selftest_write_json(const CseSelfTestReport *report, const char *path, char *err, size_t errCap);

#ifdef __cplusplus
}
#endif

#endif
