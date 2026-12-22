#ifndef ENCORE_DIALOGUE_H
#define ENCORE_DIALOGUE_H

#include "core/system.h"
#include <psptypes.h>

void dialogue_init(void);
void dialogue_start(s16 dialog_id, int npc_idx);
int dialogue_is_active(void);
int dialogue_get_talker_npc(void);
int dialogue_is_talking_anim(void);

void dialogue_update(const InputState *in, float dt);
void dialogue_draw(float anim_time);

int dialogue_get_flag(s16 flag_id);
void dialogue_set_flag(s16 flag_id, int value);

void dialogue_set_item_context(s16 item_id, int receiver_slot);

s16 dialogue_find_id(const char *name);

#endif