#ifndef ENCORE_WORLD_LOAD_H
#define ENCORE_WORLD_LOAD_H

#include "world/pak_types.h"

int world_init(const char *exe_path);
void world_term(void);

int world_load_map(const char *map_slug);
void world_unload_map(void);
int world_last_error(void);
const char *world_current_map_name(void);
void world_get_spawn(float *out_x, float *out_y);

WorldMap *world_get_map(void);
const NintenAssets *world_get_ninten(void);
const UiAssets *world_get_ui(void);
DialogDb *world_get_dialog_db(void);

#endif