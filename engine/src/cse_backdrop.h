#ifndef CSE_BACKDROP_H
#define CSE_BACKDROP_H

#include "cse_common.h"
#include "cse_data.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct CseBackdrop {
    int width;
    int height;
    uint16_t *pixels;      // static RGB565 backdrop in the fixed logical camera
} CseBackdrop;

bool cse_backdrop_build(CseBackdrop *backdrop, const CseSceneConfig *scene, const CseCamera *camera);
void cse_backdrop_shutdown(CseBackdrop *backdrop);

#ifdef __cplusplus
}
#endif

#endif
