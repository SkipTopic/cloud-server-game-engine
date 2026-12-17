#ifndef CSE_AUDIO_H
#define CSE_AUDIO_H

#include "cse_common.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct CseAudio {
    bool initialized;
    bool audioReady;
    bool musicLoaded;
    bool sfxLoaded;
    float volume;
    bool effectsEnabled;
} CseAudio;

bool cse_audio_init(CseAudio *audio, const char *resourcesRoot, float volume);
void cse_audio_shutdown(CseAudio *audio);
void cse_audio_update(CseAudio *audio);
void cse_audio_play_attack(CseAudio *audio);
void cse_audio_play_click(CseAudio *audio);
void cse_audio_play_save(CseAudio *audio);
void cse_audio_play_load(CseAudio *audio);
void cse_audio_play_selftest(CseAudio *audio);
bool cse_audio_music_playing(const CseAudio *audio);
void cse_audio_set_volume(CseAudio *audio, float volume);
void cse_audio_set_effects_enabled(CseAudio *audio, bool enabled);
bool cse_audio_apply_flags(CseAudio *audio, uint32_t flags);

#ifdef __cplusplus
}
#endif

#endif
