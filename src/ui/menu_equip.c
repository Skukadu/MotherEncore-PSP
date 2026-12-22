#include "ui/menu.h"
#include "core/audio.h"
#include "core/gfx.h"
#include "ui/font.h"
#include "world/world_load.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

typedef enum {
    EQ_CLOSED = 0,
    EQ_OPENING,
    EQ_SLOTS,
    EQ_LIST,
    EQ_CLOSING
} EquipState;

static EquipState g_st = EQ_CLOSED;
static float g_anim_t = 0.0f;
static float g_off_y = -180.0f;
static float g_desc_y = 180.0f;
static float g_desc_t = 0.0f;
static int g_desc_open = 0;

static int g_party_idx = 0;
static int g_slot_cur = 0; /* 0=Weapon, 1=Body, 2=Arms, 3=Other */
static int g_list_inv_idxs[MAX_INV_SLOTS + 1]; /* -1 = "None" */
static int g_list_cnt = 0;
static int g_list_cur = 0;
static int g_list_scroll = 0;

static int get_hovered_item_id(void)
{
    const PartyMemberState *m = party_get_member(g_party_idx);
    if (!m) return -1;
    if (g_st == EQ_LIST)
    {
        int inv_idx = g_list_inv_idxs[g_list_cur];
        return (inv_idx >= 0 && inv_idx < m->item_count) ? (int)m->items[inv_idx].item_id : -1;
    }
    return party_get_equipped_item_id(m, g_slot_cur);
}

static void refresh_desc_visibility(void)
{
    int want = (get_hovered_item_id() >= 0) ? 1 : 0;
    if (want != g_desc_open)
    {
        g_desc_open = want;
        g_desc_t = 0.0f;
    }
}

static void build_slot_item_list(void)
{
    const PartyMemberState *m = party_get_member(g_party_idx);
    g_list_cnt = 0;
    g_list_cur = 0;
    g_list_scroll = 0;
    if (!m) return;

    for (int i = 0; i < m->item_count; ++i)
    {
        if (m->items[i].equipped) continue;
        const UiItemDef *d = party_get_item_def(m->items[i].item_id);
        if (d && (int)d->slot == g_slot_cur && party_can_equip_item(m, m->items[i].item_id))
            g_list_inv_idxs[g_list_cnt++] = i;
    }

    if (party_get_equipped_item_id(m, g_slot_cur) >= 0 || g_list_cnt == 0)
        g_list_inv_idxs[g_list_cnt++] = -1; /* "None" */
}

void menu_equip_open(void)
{
    g_st = EQ_OPENING;
    g_anim_t = 0.0f;
    g_off_y = -180.0f;
    g_desc_y = 180.0f;
    g_desc_t = 0.0f;
    g_desc_open = 0;
    g_party_idx = 0;
    g_slot_cur = 0;
    audio_play_sfx(SFX_MENU_OPEN);
    refresh_desc_visibility();
}

int menu_equip_is_open(void) { return g_st != EQ_CLOSED; }

void menu_equip_update(const InputState *in, float dt)
{
    if (g_st == EQ_CLOSED) return;

    if (g_st == EQ_OPENING)
    {
        g_anim_t += dt;
        g_off_y = menu_eval_bounce_slide(g_anim_t, -180.0f, 2.0f);
        if (g_anim_t >= 0.15f) { g_off_y = 0.0f; g_st = EQ_SLOTS; }
    }
    else if (g_st == EQ_CLOSING)
    {
        g_anim_t += dt;
        float u = g_anim_t / 0.15f;
        if (u > 1.0f) u = 1.0f;
        g_off_y = -140.0f * u;
        g_desc_y = 132.0f + 48.0f * menu_godot_ease(u, 0.4f);
        if (g_anim_t >= 0.15f) { g_off_y = -140.0f; g_desc_y = 180.0f; g_st = EQ_CLOSED; }
        return;
    }

    if (g_desc_open && g_desc_y != 132.0f)
    {
        g_desc_t += dt;
        if (g_desc_t >= 0.15f) g_desc_y = 132.0f;
        else if (g_desc_t < 0.10f) g_desc_y = 180.0f - 52.0f * (g_desc_t / 0.10f);
        else g_desc_y = 128.0f + 4.0f * ((g_desc_t - 0.10f) / 0.05f);
    }
    else if (!g_desc_open && g_desc_y != 180.0f)
    {
        g_desc_t += dt;
        float u = g_desc_t / 0.15f;
        if (u >= 1.0f) g_desc_y = 180.0f;
        else g_desc_y = 132.0f + 48.0f * menu_godot_ease(u, 0.4f);
    }

    if (g_st == EQ_OPENING) return;

    if (g_st == EQ_SLOTS)
    {
        if (in->pressed & PSP_CTRL_LTRIGGER)
        {
            if (party_get_count() > 1)
            {
                g_party_idx = (g_party_idx + party_get_count() - 1) % party_get_count();
                audio_play_sfx(SFX_MENU_OPEN);
                refresh_desc_visibility();
            }
            return;
        }
        if (in->pressed & PSP_CTRL_RTRIGGER)
        {
            if (party_get_count() > 1)
            {
                g_party_idx = (g_party_idx + 1) % party_get_count();
                audio_play_sfx(SFX_MENU_OPEN);
                refresh_desc_visibility();
            }
            return;
        }

        if (in->pressed & PSP_CTRL_UP)
        {
            g_slot_cur = (g_slot_cur + 3) % 4;
            audio_play_sfx(SFX_CURSOR);
            refresh_desc_visibility();
        }
        else if (in->pressed & PSP_CTRL_DOWN)
        {
            g_slot_cur = (g_slot_cur + 1) % 4;
            audio_play_sfx(SFX_CURSOR);
            refresh_desc_visibility();
        }
        else if (in->pressed & PSP_CTRL_CROSS)
        {
            audio_play_sfx(SFX_MENU_CLOSE);
            g_st = EQ_CLOSING;
            g_anim_t = 0.0f;
        }
        else if (in->pressed & PSP_CTRL_CIRCLE)
        {
            build_slot_item_list();
            if (g_list_cnt == 0 || (g_list_cnt == 1 && g_list_inv_idxs[0] < 0 && party_get_equipped_item_id(party_get_member(g_party_idx), g_slot_cur) < 0))
            {
                audio_play_sfx(SFX_RESTRICTED);
            }
            else
            {
                audio_play_sfx(SFX_CURSOR);
                g_st = EQ_LIST;
                refresh_desc_visibility();
            }
        }
        return;
    }

    /* EQ_LIST */
    if (in->pressed & PSP_CTRL_UP)
    {
        g_list_cur = (g_list_cur + g_list_cnt - 1) % g_list_cnt;
        if (g_list_cur < g_list_scroll) g_list_scroll = g_list_cur;
        else if (g_list_cur >= g_list_scroll + 7) g_list_scroll = g_list_cur - 6;
        audio_play_sfx(SFX_CURSOR);
        refresh_desc_visibility();
    }
    else if (in->pressed & PSP_CTRL_DOWN)
    {
        g_list_cur = (g_list_cur + 1) % g_list_cnt;
        if (g_list_cur < g_list_scroll) g_list_scroll = g_list_cur;
        else if (g_list_cur >= g_list_scroll + 7) g_list_scroll = g_list_cur - 6;
        audio_play_sfx(SFX_CURSOR);
        refresh_desc_visibility();
    }
    else if (in->pressed & PSP_CTRL_CROSS)
    {
        audio_play_sfx(SFX_BACK);
        g_st = EQ_SLOTS;
        refresh_desc_visibility();
    }
    else if (in->pressed & PSP_CTRL_CIRCLE)
    {
        PartyMemberState *m = party_get_member_mut(g_party_idx);
        int inv_idx = g_list_inv_idxs[g_list_cur];
        if (inv_idx < 0)
        {
            party_unequip_equip_slot(m, g_slot_cur);
            audio_play_sfx(SFX_CLEAR);
        }
        else
        {
            party_equip_inv_slot(m, inv_idx);
            audio_play_sfx(SFX_EQUIP);
        }
        g_st = EQ_SLOTS;
        refresh_desc_visibility();
    }
}

void menu_equip_draw(float anim_time)
{
    if (g_st == EQ_CLOSED) return;
    const UiAssets *ui = world_get_ui();
    const PartyMemberState *m = party_get_member(g_party_idx);
    if (!ui->loaded || !m) return;

    int oy = (int)lroundf(g_off_y);
    int hov_id = get_hovered_item_id();

    ui_draw_ninepatch_id(UI_SPR_EMPTY, 28, 0 + oy, 264, 133, 8, 8, 8, 8);
    ui_draw_ninepatch_id(UI_SPR_BOX_INSIDE, 38, 25 + oy, 142, 102, 8, 8, 8, 8);
    ui_draw_ninepatch_id(UI_SPR_BOX_INSIDE, 186, 23 + oy, 106, 110, 8, 8, 8, 8);
    menu_draw_party_select_bar_ex(28, 0 + oy, 264, "Equip", g_party_idx, 0, 1, 0,
                                  hov_id, -1, -1, g_st == EQ_SLOTS, anim_time);

    font_draw_text_v(39, 30 + oy, m->nickname, -1, 0xFFFFFFFFu);

    char buf[16];
    snprintf(buf, sizeof(buf), "%d", m->level);
    font_draw_text_aligned_ex(FONT_BOTTLEROCKET, 114, 30 + oy, 26, UI_ALIGN_RIGHT, buf, 0xFFFFFFFFu);

    const UiItemDef *eq_cur = party_get_item_def(party_get_equipped_item_id(m, g_slot_cur));
    const UiItemDef *hov_def = party_get_item_def(hov_id);

    static const char *snames[7] = {"Max HP", "Max PP", "Offense", "Defense", "Speed", "IQ", "Guts"};
    for (int i = 0; i < 7; ++i)
    {
        int ry = 44 + i * 11 + oy;
        int cur_v = party_get_stat(m, (StatId)i);
        int eq_b = eq_cur ? (int)eq_cur->boost[i] : 0;
        int sel_b = hov_def ? (int)hov_def->boost[i] : 0;
        int proj = cur_v - eq_b + sel_b;

        font_draw_text_v(44, ry, snames[i], -1, ui_get_flavor_color(2));
        snprintf(buf, sizeof(buf), "%d", cur_v);
        font_draw_text_aligned_ex(FONT_BOTTLEROCKET, 114, ry - 1, 26, UI_ALIGN_RIGHT, buf, 0xFFFFFFFFu);

        UiSpriteId aid = (proj > cur_v) ? UI_SPR_EQUIP_UP : ((proj < cur_v) ? UI_SPR_EQUIP_DOWN : UI_SPR_EQUIP_EMPTY);
        ui_draw_sprite_id(aid, 143.0f, (float)(ry + 1), 8.0f, 8.0f, 0xFFFFFFFFu);
        if (proj != cur_v)
        {
            snprintf(buf, sizeof(buf), "%d", proj);
            font_draw_text_aligned_ex(FONT_BOTTLEROCKET, 152, ry - 1, 22, UI_ALIGN_RIGHT, buf, 0xFFFFFFFFu);
        }
    }

    if (g_st == EQ_LIST)
    {
        gfx_draw_rect_f(191.0f, (float)(29 + oy), 96.0f, 97.0f, ui_get_flavor_color(4));
        int vis = (g_list_cnt < 7) ? g_list_cnt : 7;
        for (int r = 0; r < vis; ++r)
        {
            int li = g_list_scroll + r;
            if (li >= g_list_cnt) break;
            int ry = 30 + r * 13 + oy;
            int inv_idx = g_list_inv_idxs[li];
            const char *txt = (inv_idx < 0) ? "None" : &ui->str_pool[party_get_item_def(m->items[inv_idx].item_id)->name_off];
            font_draw_text_v(201, ry, txt, -1, 0xFFFFFFFFu);
            if (li == g_list_cur)
                menu_draw_cursor_ex(193.0f, (float)(ry + 1), anim_time, 1);
        }
    }
    else
    {
        static const char *slot_lbls[4] = {"Weapon", "Body", "Arms", "Other"};
        for (int s = 0; s < 4; ++s)
        {
            int sy = 30 + s * 24 + oy;
            int eq_id = party_get_equipped_item_id(m, s);
            const char *eq_nm = (eq_id >= 0) ? &ui->str_pool[party_get_item_def(eq_id)->name_off] : "______";
            font_draw_text_v(196, sy, slot_lbls[s], -1, ui_get_flavor_color(2));
            font_draw_text_v(201, sy + 11, eq_nm, -1, 0xFFFFFFFFu);
            if (s == g_slot_cur)
                menu_draw_cursor_ex(193.0f, (float)(sy + 12), anim_time, g_st == EQ_SLOTS);
        }
    }

    if (g_desc_y < 180.0f)
    {
        int dy = (int)lroundf(g_desc_y);
        ui_draw_ninepatch_id(UI_SPR_BOX, 28, dy, 264, 48, 8, 8, 8, 8);
        if (hov_def)
            menu_draw_item_desc_box(28, dy, 264, hov_def, 1, 1);
    }
}