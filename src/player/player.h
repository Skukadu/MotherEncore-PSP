#ifndef ENCORE_PLAYER_H
#define ENCORE_PLAYER_H

#include "world/pak_types.h"

typedef struct
{
    float x, y;
    int dir;        /* 0..7 */
    int anim_state; /* 0=Idle, 1=Walk, 2=Run */
    int frame_idx;
    float frame_timer;
    int was_diag;
} PlayerState;

void player_init(PlayerState *p);
void player_update(PlayerState *p, WorldMap *m, float move_x, float move_y, int running, int noclip, float dt);
void player_submit_ysort(const PlayerState *p, float cam_xf, float cam_yf);
float player_get_fade_alpha(void);

#endif