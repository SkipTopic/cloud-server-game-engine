#include "cse_audio.h"
#include "cse_save.h"

#include "raylib.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

typedef struct CseAudioImpl {
    CseAudio pub;
    Music music;
    Sound attack;
    Sound click;
    Sound save;
    Sound load;
    Sound selftest;
    bool haveMusic;
    bool haveAttack;
    bool haveClick;
    bool haveSave;
    bool haveLoad;
    bool haveSelftest;
    float musicGain;
    float sfxGain;
} CseAudioImpl;

static CseAudioImpl g_audio;

bool cse_audio_init(CseAudio *audio, const char *resourcesRoot, float volume)
{
    memset(&g_audio, 0, sizeof(g_audio));
    if (audio == NULL || resourcesRoot == NULL) return false;
    memset(audio, 0, sizeof(*audio));
    audio->initialized = true;
    audio->volume = CSE_CLAMP(volume, 0.0f, 1.0f);
    audio->effectsEnabled = true;
    InitAudioDevice();
    g_audio.pub = *audio;
    g_audio.musicGain = 1.0f;
    g_audio.sfxGain = 1.0f;
    g_audio.pub.audioReady = IsAudioDeviceReady();
    if (!g_audio.pub.audioReady) {
        CSE_LOG_WARN("audio device is not ready; demo will continue silently");
        g_audio.pub.initialized = true;
        *audio = g_audio.pub;
        return false;
    }
    char path[768];
    snprintf(path, sizeof(path), "%s/audio/theme_loop.wav", resourcesRoot);
    g_audio.music = LoadMusicStream(path);
    g_audio.haveMusic = g_audio.music.frameCount > 0 && g_audio.music.ctxData != NULL;
    if (g_audio.haveMusic) {
        g_audio.music.looping = true;
        SetMusicVolume(g_audio.music, g_audio.pub.volume * g_audio.musicGain);
        PlayMusicStream(g_audio.music);
    }
#define LOAD_ONE_SFX(field, flag, file) do { \
        snprintf(path, sizeof(path), "%s/audio/%s", resourcesRoot, file); \
        g_audio.field = LoadSound(path); \
        g_audio.flag = g_audio.field.frameCount > 0; \
        if (g_audio.flag) SetSoundVolume(g_audio.field, 0.62f * g_audio.sfxGain); \
    } while (0)
    LOAD_ONE_SFX(attack, haveAttack, "attack.wav");
    LOAD_ONE_SFX(click, haveClick, "ui_click.wav");
    LOAD_ONE_SFX(save, haveSave, "save.wav");
    LOAD_ONE_SFX(load, haveLoad, "save.wav");
    LOAD_ONE_SFX(selftest, haveSelftest, "selftest.wav");
#undef LOAD_ONE_SFX
    g_audio.pub.musicLoaded = g_audio.haveMusic;
    g_audio.pub.sfxLoaded = g_audio.haveAttack && g_audio.haveClick && g_audio.haveSave && g_audio.haveSelftest;
    *audio = g_audio.pub;
    return g_audio.pub.audioReady && g_audio.pub.musicLoaded;
}

void cse_audio_shutdown(CseAudio *audio)
{
    if (audio == NULL) return;
    if (g_audio.pub.audioReady) {
        if (g_audio.haveMusic) UnloadMusicStream(g_audio.music);
        if (g_audio.haveAttack) UnloadSound(g_audio.attack);
        if (g_audio.haveClick) UnloadSound(g_audio.click);
        if (g_audio.haveSave) UnloadSound(g_audio.save);
        if (g_audio.haveLoad) UnloadSound(g_audio.load);
        if (g_audio.haveSelftest) UnloadSound(g_audio.selftest);
        CloseAudioDevice();
    }
    memset(&g_audio, 0, sizeof(g_audio));
    audio->initialized = false;
}

void cse_audio_update(CseAudio *audio)
{
    if (audio == NULL || !g_audio.pub.audioReady || !g_audio.haveMusic) return;
    UpdateMusicStream(g_audio.music);
    if (!IsMusicStreamPlaying(g_audio.music)) PlayMusicStream(g_audio.music);
}

static void play_sound(Sound *sound, bool have)
{
    if (have && g_audio.pub.audioReady && g_audio.sfxGain > 0.001f) PlaySound(*sound);
}

void cse_audio_play_attack(CseAudio *audio) { (void)audio; play_sound(&g_audio.attack, g_audio.haveAttack); }
void cse_audio_play_click(CseAudio *audio) { (void)audio; play_sound(&g_audio.click, g_audio.haveClick); }
void cse_audio_play_save(CseAudio *audio) { (void)audio; play_sound(&g_audio.save, g_audio.haveSave); }
void cse_audio_play_load(CseAudio *audio) { (void)audio; play_sound(&g_audio.load, g_audio.haveLoad); }
void cse_audio_play_selftest(CseAudio *audio) { (void)audio; play_sound(&g_audio.selftest, g_audio.haveSelftest); }

bool cse_audio_music_playing(const CseAudio *audio)
{
    if (audio == NULL || !g_audio.pub.audioReady || !g_audio.haveMusic) return false;
    return IsMusicStreamPlaying(g_audio.music);
}

void cse_audio_set_volume(CseAudio *audio, float volume)
{
    if (audio == NULL) return;
    audio->volume = CSE_CLAMP(volume, 0.0f, 1.0f);
    g_audio.pub.volume = audio->volume;
    if (g_audio.haveMusic) SetMusicVolume(g_audio.music, audio->volume * g_audio.musicGain);
}

void cse_audio_set_effects_enabled(CseAudio *audio, bool enabled)
{
    if (audio == NULL) return;
    audio->effectsEnabled = enabled;
    g_audio.sfxGain = enabled ? 1.0f : 0.0f;
    g_audio.pub.effectsEnabled = enabled;
}

bool cse_audio_apply_flags(CseAudio *audio, uint32_t flags)
{
    if (audio == NULL) return false;
    g_audio.musicGain = (flags & CSE_SAVE_FLAG_MUSIC) ? 1.0f : 0.0f;
    if (g_audio.haveMusic) SetMusicVolume(g_audio.music, audio->volume * g_audio.musicGain);
    cse_audio_set_effects_enabled(audio, (flags & CSE_SAVE_FLAG_EFFECTS) != 0);
    audio->effectsEnabled = (flags & CSE_SAVE_FLAG_EFFECTS) != 0;
    return true;
}
