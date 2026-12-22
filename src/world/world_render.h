#ifndef ENCORE_WORLD_RENDER_H
#define ENCORE_WORLD_RENDER_H

#include "world/pak_types.h"
#include "player/player.h"

void world_render_push_ysort(s16 sort_y, s16 x0, s16 y0, s16 x1, s16 y1,
                             u16 u0, u16 v0, u16 u1, u16 v1,
                             u32 order, u8 page, u8 has_alpha, u8 tex_kind);

void world_render_draw(const WorldMap *m, const PlayerState *p, float anim_time,
                       int show_debug_cols, float fade_alpha);

#endif