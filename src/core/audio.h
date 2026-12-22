#ifndef ENCORE_AUDIO_H
#define ENCORE_AUDIO_H

#include <psptypes.h>

typedef enum {
    SFX_PSI           = 0,
    SFX_DOOR_OPEN     = 1,
    SFX_DOOR_CLOSE    = 2,
    SFX_STAIRS_UP     = 3,
    SFX_STAIRS_DOWN   = 4,
    SFX_MENU_OPEN     = 5,
    SFX_MENU_CLOSE    = 6,
    SFX_CURSOR        = 7,
    SFX_KNOCK         = 8,
    SFX_VOICE_KID     = 9,
    SFX_VOICE_FEMALE  = 10,
    SFX_VOICE_ADULT   = 11,
    SFX_VOICE_ROBOT   = 12,
    SFX_VOICE_SHY     = 13,
    SFX_VOICE_STRANGE = 14,
    SFX_MENU_OPEN2    = 15,
    SFX_MENU_CLOSE2   = 16,
    SFX_BACK          = 17,
    SFX_EQUIP         = 18,
    SFX_CLEAR         = 19,
    SFX_RESTRICTED    = 20,
    SFX_EAT           = 21,
    SFX_HEAL_HP       = 22,
    SFX_HEAL_STS      = 23,
    SFX_GIFT_BOX      = 24,
    SFX_SAVE          = 25,
    SFX_COUNT         = 26
} SfxId;

typedef enum {
    SURF_GRASS = 0,
    SURF_WOOD  = 1,
    SURF_STONE = 2,
    SURF_SOIL  = 3,
    SURF_SAND  = 4,
    SURF_METAL = 5,
    SURF_WATER = 6,
    SURF_CAVE  = 7,
    SURF_COUNT = 8
} SurfaceId;

void audio_init(const char *exe_path, const char *bgm_filename);
void audio_term(void);

void audio_set_sfx_pcm(SfxId id, const s16 *pcm, int samples);
void audio_set_step_pcm(int surf_id, const s16 *pcm, int samples);
void audio_clear_external_pcms(void);

void audio_play_sfx(SfxId id);
void audio_play_pcm(const s16 *pcm, int samples);
void audio_set_footstep(int active, int surf_id);

void audio_play_bgm(const char *exe_path, const char *bgm_filename);
void audio_toggle_bgm_pause(void);

int audio_is_bgm_active(void);
int audio_is_bgm_paused(void);
const char *audio_get_bgm_status(void);

void audio_set_volumes(int master_0_10, int music_0_10, int sfx_0_10);
void audio_set_bgm_muffle(int level); /* 0=normal, 1=menu, 2=submenu */

#endif