#ifndef ENCORE_MENU_H
#define ENCORE_MENU_H

#include "core/system.h"
#include "game/party.h"
#include "player/player.h"

void menu_init(void);
void menu_bind_player(PlayerState *p);
PlayerState *menu_get_player(void);

void menu_open(void);
void menu_close(int silent);
void menu_force_close_all(void);
int menu_is_active(void);

void menu_update(const InputState *in, float dt);
void menu_draw(float anim_time);

/* Shared UI widgets & helpers */
float menu_eval_bounce_slide(float t, float start_v, float over_v);
float menu_godot_ease(float u, float trans);
void menu_set_plate_highlight_mask(u8 mask);
void menu_set_plate_slide_hidden(int hidden);

void menu_draw_party_select_bar(int vx, int vy, int vw, const char *title,
                                int cur_party_idx, int active, float anim_time);
void menu_draw_party_select_bar_ex(int vx, int vy, int vw, const char *title,
                                   int cur_party_idx, int key_selected, int no_key, int psi_only,
                                   int mod_item_id, int swap_src_slot, int swap_tgt_slot,
                                   int active, float anim_time);
void menu_draw_cursor(float vx, float vy, float anim_time);
void menu_draw_cursor_ex(float vx, float vy, float anim_time, int animate);
void menu_draw_highlight_bar(float vx, float vy, float vw, float vh, int active);
void menu_draw_scrollbar(int vx, int vy, int height, int total_rows, int vis_rows, int pos);
void menu_draw_item_desc_box(int vx, int vy, int vw, const UiItemDef *it, int doses_cur, int center_v);
void menu_draw_wrapped_eb_box(int vx, int area_top, int area_bot, int max_w, const char *text, u32 col, int center_v);

/* Submenus */
void menu_goods_open(void);
int menu_goods_is_open(void);
void menu_goods_update(const InputState *in, float dt);
void menu_goods_draw(float anim_time);

void menu_equip_open(void);
int menu_equip_is_open(void);
void menu_equip_update(const InputState *in, float dt);
void menu_equip_draw(float anim_time);

void menu_psi_open(void);
int menu_psi_is_open(void);
void menu_psi_update(const InputState *in, float dt);
void menu_psi_draw(float anim_time);

void menu_opts_open(void);
int menu_opts_is_open(void);
void menu_opts_update(const InputState *in, float dt);
void menu_opts_draw(float anim_time);

#endif