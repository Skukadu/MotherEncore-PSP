#ifndef ENCORE_PAK_TYPES_H
#define ENCORE_PAK_TYPES_H

#include <psptypes.h>
#include "core/audio.h"

#define NINT_MAGIC      0x544E494Eu
#define NINT_VERSION    2u
#define WRLD_MAGIC      0x444C5257u
#define WRLD_VERSION    6u
#define UI_MAGIC        0x4B504955u
#define UI_VERSION      5u
#define UI_SPR_COUNT    70
#define UI_SFX_COUNT    21
#define DLG_MAGIC       0x50474C44u
#define DLG_VERSION     2u

#define MAX_GROUND_SUBS 64
#define MAX_ANIM_FRAMES 16
#define MAX_FLAGS       1024
#define STATUS_AIL_COUNT 14

typedef struct
{
    u32 magic;
    u32 version;
    u32 page_w;
    u32 page_h;
    u16 sprite_count;
    u16 anim_count;
    u32 sfx_samples[4];
    u32 step_samples[SURF_COUNT];
} NintHeader;

typedef struct
{
    u32 magic;
    u32 version;
    s32 spawn_x;
    s32 spawn_y;
    u16 page_count;
    u16 water_anim_count;
    u16 door_count;
    u16 openable_count;
    u16 camarea_count;
    u16 stepzone_count;
    u16 threadmill_count;
    u16 present_count;
    u16 npc_count;
    u16 interact_count;
    u16 npc_sprite_count;
    u16 npc_anim_count;
    u32 tile_count;
    u32 poly_count;
    u8 default_surface;
    u8 pad[3];
    char map_name[32];
    char bgm_name[32];
} WorldHeader;

typedef struct
{
    s16 x, y;
    s16 off_x, off_y;
    s16 int_x0, int_y0, int_x1, int_y1;
    s16 prompt_x, prompt_y;
    s16 flag_id;
    s16 appear_flag;
    s16 disappear_flag;
    s16 dlg_check;
    s16 dlg_full;
    s16 dlg_empty;
    u8 kind; /* 0=red, 1=blue, 2=briefcase */
    u8 pad;
    char item_id[32];
} WorldPresent;

typedef struct
{
    u16 u0, v0, u1, v1;
    u8 page;
    u8 pad[3];
} WorldWaterFrame;

typedef struct
{
    u16 frame_count;
    u16 fps_x10;
    WorldWaterFrame frames[MAX_ANIM_FRAMES];
} WorldWaterAnim;

typedef struct
{
    s16 x, y;
    s16 sort_y;
    u16 w, h;
    u16 u0, v0, u1, v1;
    u16 water_anim;
    u32 order;
    u8 page;
    u8 layer;
    u8 sublayer;
    u8 flags;
} WorldTileDisk;

typedef struct
{
    s16 x, y;
    s16 sx0, sy0, sx1, sy1;
    s16 sort_y;
    u16 w, h;
    u16 u0, v0, u1, v1;
    u16 water_anim;
    u32 order;
    u8 page;
    u8 layer;
    u8 sublayer;
    u8 flags;
} WorldTile;

typedef struct
{
    s16 min_x, min_y, max_x, max_y;
    s16 vx[8];
    s16 vy[8];
    u8 vert_count;
    u8 group_id;
    u8 one_way_dir; /* 0=solid, 1=block +Y, 2=block -Y, 3=block +X, 4=block -X */
    u8 pad;
} WorldPoly;

typedef struct
{
    s16 min_x, min_y, max_x, max_y;
    s16 vx[8];
    s16 vy[8];
    u8 vert_count;
    u8 surface_id;
    u8 group_id;
    u8 pad;
} WorldStepZone;

typedef struct
{
    s16 x0, y0, x1, y1;
    s16 vel_x_x100;
    s16 vel_y_x100;
    s8 dir;
    u8 pad[3];
} WorldThreadmill;

typedef struct
{
    u16 u0, v0, u1, v1;
    s16 off_x, off_y, w, h;
    u8 page;
    u8 pad[3];
} WorldSpriteFrame;

typedef struct
{
    char name[16];
    u16 frames[8][8];
    u16 dur_ms[8][8];
    u8 dir_len[8];
    u8 loop;
    u8 pad[3];
} WorldAnim;

typedef struct
{
    s16 x0, y0, x1, y1;
    s16 dest_x, dest_y;
    s8 dir;
    u8 is_same_map;
    u8 sfx_enter; /* 0=none, 1=door_open, 2=stairs_up, 3=stairs_down */
    u8 sfx_exit;  /* 0=none, 1=door_short */
    char target_map[32];
} WorldDoor;

typedef struct
{
    s16 x0, y0, x1, y1;
    s16 sx, sy;
    s16 sort_y;
    u16 sw, sh;
    u16 u0, v0, u1, v1;
    u8 page;
    u8 locked;
    u8 has_alpha;
    u8 pad;
} WorldOpenable;

typedef struct
{
    s16 trig_x0, trig_y0, trig_x1, trig_y1;
    s16 lim_left, lim_top, lim_right, lim_bottom;
    s16 off_x, off_y;
    u8 clamp_only_in_box;
    u8 pad[3];
} WorldCamarea;

typedef struct
{
    s16 x, y;
    s16 col_x0, col_y0, col_x1, col_y1;
    s16 int_x0, int_y0, int_x1, int_y1;
    s16 prompt_x, prompt_y;
    u16 idle_anim, walk_anim, talk_anim, shadow_sid;
    s16 dialog_id;
    s16 appear_flag, disappear_flag;
    s16 alt_flag[4];
    s16 alt_dialog[4];
    u8 dir;
    u8 dir_count;
    u8 staring;
    u8 wander;
    u8 no_shadow;
    u8 no_collision;
    u8 turn_player;
    u8 turn_npc;
    u8 speed;
    u8 walk_freq_x10;
} WorldNpc;

typedef struct
{
    s16 x0, y0, x1, y1;
    s16 prompt_x, prompt_y;
    s16 dialog_id;
    s16 appear_flag, disappear_flag;
    s16 alt_flag[4];
    s16 alt_dialog[4];
    u8 kind;     /* 0=dialog, 1=door_npc */
    u8 turn_x;
    u8 turn_y;
    u8 sfx_id;
    u8 pad[2];
} WorldInteract;

typedef enum
{
    UI_SPR_BOX = 0,
    UI_SPR_TAG,
    UI_SPR_EMPTY,
    UI_SPR_BOX_INSIDE,
    UI_SPR_LABEL_BOX,
    UI_SPR_CURSOR,
    UI_SPR_CURSOR_DOWN,
    UI_SPR_PROMPT_ARROW,
    UI_SPR_PROMPT_BTN,
    UI_SPR_IND_ARROW,
    UI_SPR_CENTS,
    UI_SPR_PLATE_FRAME,
    UI_SPR_PLATE_BG,
    UI_SPR_LABEL_HP,
    UI_SPR_LABEL_PP,
    UI_SPR_CHAR_BAR,
    UI_SPR_NOTE,
    UI_SPR_VOL_SLIDER,
    UI_SPR_MOD_EQUIP,
    UI_SPR_OPT_PRESENT,
    UI_SPR_OPT_WOMAN,
    UI_SPR_PORT_BASE = 21,
    UI_SPR_PORT_HL_BASE = 29,
    UI_SPR_AILMENT_BASE = 37,
    UI_SPR_STATS_BAR = 49,
    UI_SPR_BOX_TITLE = 50,
    UI_SPR_ITEM_ICON_BOX = 51,
    UI_SPR_SCROLL_BG = 52,
    UI_SPR_SCROLL_THUMB = 53,
    UI_SPR_EQUIP_UP = 54,
    UI_SPR_EQUIP_DOWN = 55,
    UI_SPR_EQUIP_EMPTY = 56,
    UI_SPR_MOD_SUITABLE = 57,
    UI_SPR_MOD_EQUIP_BADGE = 58,
    UI_SPR_MOD_BAG_FULL = 59,
    UI_SPR_MOD_BETTER = 60,
    UI_SPR_MOD_LOWER = 61,
    UI_SPR_MOD_STAT_UP = 62,
    UI_SPR_MOD_STAT_DOWN = 63,
    UI_SPR_PORT_KEY = 64,
    UI_SPR_PORT_KEY_HL = 65,
    UI_SPR_PLATE_HL = 66,
    UI_SPR_PRESENT_RED = 67,
    UI_SPR_PRESENT_BLUE = 68,
    UI_SPR_PRESENT_CASE = 69
} UiSpriteId;

typedef struct
{
    u16 u0, v0, u1, v1;
} UiSpriteRect;

typedef struct
{
    u16 codepoint;
    u16 u0, v0, u1, v1;
    s8 xoff, yoff;
    u8 w, h;
    u8 xadvance;
    u8 font_id; /* 0=EBMain, 1=BottleRocket */
} UiGlyph;

typedef struct
{
    u32 magic;
    u32 version;
    u16 page_w, page_h;
    u16 glyph_count;
    u16 eb_line_height;
    u16 br_line_height;
    u16 field_skill_count;
    u16 battle_skill_count;
    u16 item_count;
    u16 status_count;
    u16 pad_hdr;
    u32 str_pool_bytes;
    UiSpriteRect sprites[UI_SPR_COUNT];
    u32 sfx_samples[UI_SFX_COUNT];
} UiHeader;

typedef struct
{
    u32 name_off;
    u32 desc_off;
    u32 flag_off;
    s16 battle_skill_id;
    u8 usable_mask;
    u8 is_skill_button;
} UiFieldSkill;

typedef struct
{
    u32 id_off;
    u32 name_off;
    u32 desc_off;
    u32 desc_ext_off;
    s16 damage_or_heal;
    u16 variance;
    u16 pp_cost;
    u16 sp_cost;
    u16 status_heal_mask;
    u8 skill_type; /* 1=skill, 2=psi */
    u8 level;
    u8 use_cases;
    u8 req_weapon;
    u8 target_type;
    u8 value_type;
    u8 status_amount_healed;
    u8 traits_mask; /* 1=target_unconscious, 2=target_incap, 4=heal_on_revive */
    u8 pad[2];
} UiBattleSkill;

typedef struct
{
    u32 id_off;
    u32 name_off;
    u32 sort_name_off;
    u32 desc_off;
    u32 art3_off;
    u32 act_name_off[2];
    u32 act_fail_off[2];
    u32 map_for_off;
    u32 dialog_off;
    s16 transform_id;
    s16 boost[7];
    s16 hp_recover;
    s16 pp_recover;
    u16 icon_u0, icon_v0, icon_u1, icon_v1;
    u16 cost;
    u16 value;
    u16 status_heal_mask;
    u8 can_use_mask;
    u8 can_consume_mask;
    u8 slot; /* 0..3, 255=none */
    u8 keyitem;
    u8 doses;
    u8 is_food;
    u8 target_all;
    u8 reusable;
    u8 is_battle_usable;
    u8 act_fn[2]; /* 0=none, 1=equip, 2=consume, 3=use, 4=transform */
    u8 act_target_self[2];
    u8 act_target_uncon[2];
    u8 pad[3];
} UiItemDef;

typedef struct
{
    u32 heal_ok_off;
    u32 heal_fail_off;
} UiStatusDef;

typedef struct
{
    u16 width;
    u16 height;
    u32 *clut;
    u8 *swizzled;
    int in_vram;
} PakPage;

typedef struct
{
    UiHeader hdr;
    PakPage page;
    UiGlyph *glyphs;
    UiFieldSkill *field_skills;
    UiBattleSkill *battle_skills;
    UiItemDef *items;
    UiStatusDef *statuses;
    char *str_pool;
    s16 *sfx_pcm[UI_SFX_COUNT];
    int loaded;
} UiAssets;

typedef struct
{
    u32 magic;
    u32 version;
    u16 dialog_count;
    u16 node_count;
    u16 option_count;
    u16 flag_count;
    u16 cond_count;
    u16 set_count;
    u16 sfx_count;
    u16 pad;
    u32 str_pool_bytes;
} DlgHeader;

typedef struct
{
    u32 name_off;
    u16 start_node;
    u16 node_num;
} DlgEntry;

typedef struct
{
    s16 flag_id;
    u8 value;
    u8 pad;
} DlgFlagOp;

typedef struct
{
    u32 speaker_off;
    u32 text_off;
    u16 next_node;
    u16 cond_next_node;
    u16 cond_start;
    u16 set_start;
    u16 opt_start;
    u8 cond_count;
    u8 set_count;
    u8 opt_count;
    u8 voice_id;
    u8 sfx_id;
    u8 pad;
} DlgNode;

typedef struct
{
    u32 label_off;
    u16 target_node;
    u8 is_cancel;
    u8 pad;
} DlgOption;

typedef struct
{
    DlgHeader hdr;
    DlgEntry *entries;
    DlgNode *nodes;
    DlgOption *options;
    DlgFlagOp *conds;
    DlgFlagOp *sets;
    char *str_pool;
    u32 *sfx_samples;
    s16 **sfx_pcm;
    u8 flags[MAX_FLAGS];
    int loaded;
} DialogDb;

typedef struct
{
    u32 start;
    u32 end;
    int max_h;
} GroundSubRange;

typedef struct
{
    PakPage page;
    WorldSpriteFrame *sprites;
    WorldAnim *anims;
    u16 sprite_count;
    u16 anim_count;
    s16 *sfx_pcm[4];
    s16 *step_pcm[SURF_COUNT];
} NintenAssets;

typedef struct
{
    WorldHeader hdr;
    PakPage *pages;
    WorldWaterAnim *water_anims;
    WorldTile *tiles;
    WorldPoly *polys;
    WorldDoor *doors;
    WorldOpenable *openables;
    u8 *openable_state;
    float *openable_timer;
    WorldCamarea *camareas;
    WorldStepZone *stepzones;
    WorldThreadmill *threadmills;
    WorldNpc *npcs;
    WorldInteract *interacts;
    WorldSpriteFrame *npc_sprites;
    WorldAnim *npc_anims;
    WorldPresent *presents;

    GroundSubRange sub0[MAX_GROUND_SUBS];
    int sub0_count;
    u32 layer1_start;
    u32 layer2_start;

    int loaded;
    int is_podunk;
    int bridge_under;
    int need_door_sync;
} WorldMap;

static inline s16 scale15_floor(int v)
{
    int p = v * 3;
    return (s16)((p >= 0) ? (p / 2) : ((p - 1) / 2));
}

#endif