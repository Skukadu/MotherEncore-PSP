#ifndef ENCORE_PARTY_H
#define ENCORE_PARTY_H

#include <psptypes.h>
#include "world/pak_types.h"

#define MAX_PARTY_MEMBERS   8
#define MAX_INV_SLOTS       16
#define MAX_KEY_SLOTS       64
#define MAX_MEMBER_SKILLS   32

typedef enum {
    CHAR_NINTEN = 0,
    CHAR_ANA,
    CHAR_LLOYD,
    CHAR_TEDDY,
    CHAR_PIPPI,
    CHAR_FLYINGMAN,
    CHAR_EVE,
    CHAR_CANARYCHICK
} CharId;

typedef enum {
    STAT_MAXHP = 0,
    STAT_MAXPP,
    STAT_OFFENSE,
    STAT_DEFENSE,
    STAT_SPEED,
    STAT_IQ,
    STAT_GUTS
} StatId;

typedef struct {
    s16 item_id;
    u8 equipped;
    u8 doses;
} InvSlot;

typedef struct {
    u8 active;
    u8 char_id;
    char nickname[24];
    int level;
    int exp;
    int hp, pp;
    int base_stats[7];
    int perm_boosts[7];
    u16 ailment_mask; /* bits 0..13 matching STATUS_ORDER */
    InvSlot items[MAX_INV_SLOTS];
    int item_count;
    s16 learned_skills[MAX_MEMBER_SKILLS];
    int learned_count;
} PartyMemberState;

typedef struct {
    int text_speed;     /* 0=Fast, 1=Medium, 2=Slow */
    int menu_flavor;    /* 0..6 */
    int button_prompts; /* 0=Both, 1=Objects, 2=NPCs, 3=None */
    int master_vol;     /* 0..10 */
    int music_vol;      /* 0..10 */
    int sfx_vol;        /* 0..10 */
} GameSettings;

void party_init(void);

int party_get_count(void);
const PartyMemberState *party_get_member(int slot_idx);
PartyMemberState *party_get_member_mut(int slot_idx);
int party_get_stat(const PartyMemberState *m, StatId stat);
int party_exp_for_next_level(const PartyMemberState *m);

/* Key items bag */
int party_get_key_count(void);
const InvSlot *party_get_key_slot(int idx);

/* Items & Inventory helpers */
int party_find_item_id(const char *item_id);
const UiItemDef *party_get_item_def(int item_id);
int party_can_add_item(int item_id);
int party_add_item(int item_id); /* returns receiver slot_idx, or 0 for key item, -1 if full */
int party_can_use_item(const PartyMemberState *m, int item_id);
int party_can_equip_item(const PartyMemberState *m, int item_id);
int party_can_consume_item(const PartyMemberState *m, int item_id);
int party_get_equipped_inv_idx(const PartyMemberState *m, int equip_slot);
int party_get_equipped_item_id(const PartyMemberState *m, int equip_slot);
const char *party_get_equipped_name(const PartyMemberState *m, int equip_slot);
int party_is_item_better(const PartyMemberState *m, int item_id);
int party_equip_inv_slot(PartyMemberState *m, int inv_idx);
int party_unequip_inv_slot(PartyMemberState *m, int inv_idx);
void party_unequip_equip_slot(PartyMemberState *m, int equip_slot);
int party_give_item(PartyMemberState *src, int inv_idx, PartyMemberState *dst);
void party_swap_items(PartyMemberState *src, int src_idx, PartyMemberState *dst, int dst_idx);
void party_switch_slots(PartyMemberState *m, int idx_a, int idx_b);
void party_drop_inv_slot(PartyMemberState *m, int inv_idx);
void party_sort_auto(PartyMemberState *m);
int party_transform_inv_slot(PartyMemberState *m, int inv_idx, char *out_msg, int out_sz);
int party_consume_inv_slot(PartyMemberState *src, int inv_idx, PartyMemberState *dst,
                           char *out_msgs[8], int msg_stride, int *out_msg_count);

/* Skills & PSI */
int party_has_field_skill(const PartyMemberState *m, int field_skill_idx);
int party_is_battle_skill_usable(const PartyMemberState *m, int battle_skill_idx);
int party_is_unconscious(const PartyMemberState *m);
int party_can_psi_target(const PartyMemberState *m, const UiBattleSkill *bs);
int party_cast_overworld_psi(PartyMemberState *caster, int battle_skill_idx, int target_slot,
                             char out_msgs[6][128], int *out_msg_count, int *out_sfx_kind);

/* Cash & Settings */
u32 party_get_cash(void);
void party_set_cash(u32 cash);
u32 party_get_bank(void);
void party_set_bank(u32 bank);
GameSettings *party_settings(void);
float party_get_text_step(void);
int party_should_show_prompt(int prompt_kind);

/* Save serialization helpers */
InvSlot *party_get_raw_key_items(int *out_count);
void party_set_raw_key_count(int count);
void party_set_raw_count(int count);

#endif