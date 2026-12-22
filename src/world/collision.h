#ifndef ENCORE_COLLISION_H
#define ENCORE_COLLISION_H

#include "world/pak_types.h"
#include "player/player.h"

static inline int collision_poly_active(const WorldMap *m, const WorldPoly *poly)
{
    if (!m->is_podunk)
        return 1;
    if (poly->group_id == 1 && m->bridge_under)
        return 0;
    if (poly->group_id == 2 && !m->bridge_under)
        return 0;
    return 1;
}

void collision_resolve_player(const WorldMap *m, float *px, float *py, float prev_x, float prev_y);
void collision_resolve_npc(const WorldMap *m, const PlayerState *p, int npc_idx,
                           float *nx, float *ny, float prev_x, float prev_y);
int collision_npc_path_clear(const WorldMap *m, const PlayerState *p, int npc_idx,
                             float x0, float y0, float x1, float y1);
int collision_find_surface(const WorldMap *m, float px, float py);
const WorldThreadmill *collision_find_threadmill(const WorldMap *m, float px, float py);
int collision_player_overlaps_door(const PlayerState *p, const WorldDoor *d);
int collision_player_overlaps_openable(const PlayerState *p, const WorldOpenable *o);

#endif