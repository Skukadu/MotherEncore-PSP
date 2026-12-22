#ifndef ENCORE_FONT_H
#define ENCORE_FONT_H

#include <psptypes.h>
#include "world/pak_types.h"

#define FONT_EBMAIN       0
#define FONT_BOTTLEROCKET 1
#define MENU_FLAVOR_COUNT 7

typedef enum {
    UI_ALIGN_LEFT = 0,
    UI_ALIGN_CENTER,
    UI_ALIGN_RIGHT
} UiTextAlign;

const UiGlyph *font_find_glyph_ex(u8 font_id, u16 cp);
const UiGlyph *font_find_glyph(u16 cp);

int font_measure_width_ex(u8 font_id, const char *text, int max_chars);
int font_measure_width(const char *text, int max_chars);

void font_draw_text_ex(u8 font_id, int vx, int vy, const char *text, int max_chars, u32 default_abgr);
void font_draw_text_aligned_ex(u8 font_id, int vx, int vy, int vw, UiTextAlign align,
                               const char *text, u32 default_abgr);
void font_draw_text_v(int vx, int vy, const char *text, int max_chars, u32 default_abgr);

const UiSpriteRect *ui_get_sprite(UiSpriteId id);
void ui_draw_ninepatch_v(int vx, int vy, int vw, int vh,
                         u16 u0, u16 v0, u16 u1, u16 v1,
                         int ml, int mt, int mr, int mb);
void ui_draw_ninepatch_id(UiSpriteId id, int vx, int vy, int vw, int vh,
                          int ml, int mt, int mr, int mb);
void ui_draw_sprite_v(int vx, int vy, int vw, int vh, u16 u0, u16 v0, u16 u1, u16 v1);
void ui_draw_sprite_f(float vx, float vy, float vw, float vh,
                      u16 u0, u16 v0, u16 u1, u16 v1, u32 tint_abgr);
void ui_draw_sprite_id(UiSpriteId id, float vx, float vy, float vw, float vh, u32 tint_abgr);
void ui_draw_sprite_f_add(float vx, float vy, float vw, float vh,
                          u16 u0, u16 v0, u16 u1, u16 v1, u32 add_abgr);

void ui_set_flavor(int flavor_idx);
u32 ui_get_flavor_color(int slot_1_to_8); /* 0xAABBGGRR ABGR */
const char *ui_get_flavor_name(int flavor_idx);

#endif