#ifndef ENCORE_NPC_H
#define ENCORE_NPC_H

#include "world/pak_types.h"
#include "player/player.h"

void npc_reset_runtime(const WorldMap *m);
int npc_is_active(const WorldNpc *npc);
int interact_is_active(const WorldInteract *it);
void npc_get_live_pos(const WorldMap *m, int idx, float *out_x, float *out_y);

void npc_update_all(const WorldMap *m, const PlayerState *p, float dt);
void npc_submit_ysort(const WorldMap *m, float cam_xf, float cam_yf);
void npc_draw_prompt(const WorldMap *m, const PlayerState *p, float cam_xf, float cam_yf, float anim_time);

int npc_try_interact(const WorldMap *m, PlayerState *p);
void npc_draw_pre_below(const WorldMap *m, float cam_xf, float cam_yf);

void present_submit_ysort(const WorldMap *m, float cam_xf, float cam_yf);

#endif