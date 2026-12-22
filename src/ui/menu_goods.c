#include "ui/menu.h"
#include "core/audio.h"
#include "core/gfx.h"
#include "ui/dialogue.h"
#include "ui/font.h"
#include "world/world_load.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

typedef enum {
    GDS_CLOSED = 0,
    GDS_OPENING,
    GDS_GRID,
    GDS_ACTION,
    GDS_TARGET,
    GDS_SORT_TYPE,
    GDS_CONFIRM,
    GDS_DIALOG,
    GDS_CLOSING
} GoodsState;

typedef enum {
    ACT_EQUIP = 1,
    ACT_CONSUME = 2,
    ACT_USE = 3,
    ACT_TRANSFORM = 4,
    ACT_GIVE = 5,
    ACT_SORT = 6,
    ACT_DROP = 7
} ActionKind;

typedef enum {
    CFM_DROP = 0,
    CFM_SWAP,
    CFM_EQUIP_AFTER_SWAP,
    CFM_EQUIP_AFTER_GIVE
} ConfirmKind;

static GoodsState g_st = GDS_CLOSED;
static float g_anim_t = 0.0f;
static float g_off_y = -180.0f;

static int g_party_idx = 0;
static int g_key_tab = 0;
static int g_cursor = 0;
static int g_scroll_row = 0;

/* Sort / Swap modes */
static int g_sort_mode = 0;
static int g_sort_src_idx = 0;
static int g_swap_mode = 0;
static int g_swap_src_party = 0;
static int g_swap_src_idx = 0;
static int g_swap_tgt_party = 0;

/* Action popup */
static ActionKind g_acts[5];
static char g_act_labels[5][32];
static u8 g_act_fn_slot[5];
static int g_act_cnt = 0;
static int g_act_cur = 0;
static int g_act_x = 62;
static int g_act_y = 42;

/* Target popup */
static int g_tgt_slots[MAX_PARTY_MEMBERS];
static int g_tgt_cnt = 0;
static int g_tgt_all = 0;
static int g_tgt_cur = 0;
static int g_tgt_mode = 0; /* 0=consume, 1=give */
static char g_tgt_title[32];

/* Sort / Confirm popup */
static int g_sort_cur = 0;
static ConfirmKind g_cfm_kind = CFM_DROP;
static int g_cfm_cur = 0;
static int g_cfm_target_slot = 0;

/* Bottom StatsBar / DialogBox */
static int g_statsbar_open = 0;
static float g_statsbar_t = 0.0f;
static float g_statsbar_off_y = 48.0f;
static int g_statsbar_char = -1;
static int g_statsbar_item_id = -1;
static int g_statsbar_unequip = 0;

static char g_dlg_msgs[8][128];
static int g_dlg_cnt = 0;
static int g_dlg_idx = 0;
static float g_dlg_timer = 0.0f;
static float g_dlg_box_t = 0.0f;
static float g_dlg_box_y = 48.0f;

static int cur_bag_count(void)
{
    if (g_key_tab) return party_get_key_count();
    const PartyMemberState *m = party_get_member(g_party_idx);
    return m ? m->item_count : 0;
}

static const InvSlot *cur_bag_slot(int idx)
{
    if (g_key_tab) return party_get_key_slot(idx);
    const PartyMemberState *m = party_get_member(g_party_idx);
    return (m && idx >= 0 && idx < m->item_count) ? &m->items[idx] : NULL;
}

static void show_statsbar_for(int char_slot, int item_id, int is_unequip)
{
    g_statsbar_char = char_slot;
    g_statsbar_item_id = item_id;
    g_statsbar_unequip = is_unequip;
    if (!g_statsbar_open)
    {
        g_statsbar_open = 1;
        g_statsbar_t = 0.0f;
        menu_set_plate_slide_hidden(1);
    }
}

static void hide_statsbar(void)
{
    if (g_statsbar_open)
    {
        g_statsbar_open = 0;
        g_statsbar_t = 0.0f;
        menu_set_plate_slide_hidden(0);
    }
}

static void start_goods_dialog(int count)
{
    g_dlg_cnt = count;
    g_dlg_idx = 0;
    g_dlg_timer = 0.0f;
    g_dlg_box_t = 0.0f;
    g_dlg_box_y = 48.0f;
    g_st = GDS_DIALOG;
}

/* GameSettings does not have description_on_dummy; track description toggle directly here */
static int g_show_desc = 1;

static void sync_goods_scroll(void)
{
    int cnt = cur_bag_count();
    if (cnt <= 0) { g_cursor = 0; g_scroll_row = 0; return; }
    if (g_cursor >= cnt) g_cursor = cnt - 1;
    if (g_cursor < 0) g_cursor = 0;

    if (g_show_desc)
    {
        int row = g_cursor >> 1;
        if (row < g_scroll_row) g_scroll_row = row;
        else if (row >= g_scroll_row + 5) g_scroll_row = row - 4;
    }
    else
    {
        g_scroll_row = 0;
    }
}

static void build_actions_for_cur_item(void)
{
    const UiAssets *ui = world_get_ui();
    const PartyMemberState *m = party_get_member(g_party_idx);
    const InvSlot *sl = cur_bag_slot(g_cursor);
    g_act_cnt = 0;
    g_act_cur = 0;
    if (!ui->loaded || !sl) return;
    const UiItemDef *d = party_get_item_def(sl->item_id);
    if (!d) return;

    for (int i = 0; i < 2; ++i)
    {
        u8 fn = d->act_fn[i];
        if (fn == ACT_EQUIP)
        {
            if (!g_key_tab && m && party_can_equip_item(m, sl->item_id))
            {
                g_acts[g_act_cnt] = ACT_EQUIP;
                g_act_fn_slot[g_act_cnt] = (u8)i;
                snprintf(g_act_labels[g_act_cnt], 32, sl->equipped ? "Unequip" : "Equip");
                ++g_act_cnt;
            }
        }
        else if (fn == ACT_CONSUME || fn == ACT_USE || fn == ACT_TRANSFORM)
        {
            g_acts[g_act_cnt] = (ActionKind)fn;
            g_act_fn_slot[g_act_cnt] = (u8)i;
            const char *anm = &ui->str_pool[d->act_name_off[i]];
            snprintf(g_act_labels[g_act_cnt], 32, "%s", anm[0] ? anm : (fn == ACT_USE ? "Use" : "Eat"));
            ++g_act_cnt;
        }
    }

    if (!d->keyitem && !g_key_tab && party_get_count() > 1)
    {
        g_acts[g_act_cnt] = ACT_GIVE;
        g_act_fn_slot[g_act_cnt] = 0;
        snprintf(g_act_labels[g_act_cnt], 32, "Give");
        ++g_act_cnt;
    }

    if (!g_key_tab)
    {
        g_acts[g_act_cnt] = ACT_SORT;
        g_act_fn_slot[g_act_cnt] = 0;
        snprintf(g_act_labels[g_act_cnt], 32, "Sort");
        ++g_act_cnt;
    }

    if (!d->keyitem && !g_key_tab && d->value != 0)
    {
        g_acts[g_act_cnt] = ACT_DROP;
        g_act_fn_slot[g_act_cnt] = 0;
        snprintf(g_act_labels[g_act_cnt], 32, "Drop");
        ++g_act_cnt;
    }

    int col = g_cursor & 1;
    int row = (g_cursor >> 1) - g_scroll_row;
    int side_x = (col == 1) ? -38 : 25;
    g_act_x = (col == 0 ? 49 : 174) + side_x + 40;
    if (g_act_x + 76 > 286) g_act_x = 286 - 76;
    if (g_act_x < 42) g_act_x = 42;
    g_act_y = 29 + row * 11 + 8;
    if (g_act_y > 60) g_act_y = 60;
}

void menu_goods_open(void)
{
    g_st = GDS_OPENING;
    g_anim_t = 0.0f;
    g_off_y = -180.0f;
    g_party_idx = 0;
    g_key_tab = 0;
    g_cursor = 0;
    g_scroll_row = 0;
    g_sort_mode = 0;
    g_swap_mode = 0;
    g_statsbar_open = 0;
    g_statsbar_off_y = 48.0f;
    g_dlg_cnt = 0;
    g_show_desc = 1;
    audio_play_sfx(SFX_MENU_OPEN);
    sync_goods_scroll();
}

int menu_goods_is_open(void) { return g_st != GDS_CLOSED; }

static void execute_consume_on_target(int tgt_slot)
{
    PartyMemberState *src = party_get_member_mut(g_party_idx);
    char *ptrs[8];
    for (int i = 0; i < 8; ++i) ptrs[i] = g_dlg_msgs[i];

    int cnt = 0;
    int ok = 0;
    if (g_tgt_all)
    {
        for (int ti = 0; ti < g_tgt_cnt && cnt < 8; ++ti)
        {
            int sc = 0;
            char *sub_ptrs[8];
            for (int k = 0; k < 8; ++k) sub_ptrs[k] = g_dlg_msgs[(cnt + k < 8) ? (cnt + k) : 7];
            if (party_consume_inv_slot(src, g_cursor, party_get_member_mut(g_tgt_slots[ti]), sub_ptrs, 128, &sc))
                ok = 1;
            cnt += sc;
            if (cnt > 8) cnt = 8;
        }
    }
    else
    {
        ok = party_consume_inv_slot(src, g_cursor, party_get_member_mut(tgt_slot), ptrs, 128, &cnt);
    }

    if (ok) audio_play_sfx(SFX_EAT);
    sync_goods_scroll();
    if (cnt > 0) start_goods_dialog(cnt);
    else g_st = GDS_GRID;
}

void menu_goods_update(const InputState *in, float dt)
{
    if (g_st == GDS_CLOSED) return;

    if (g_statsbar_open && g_statsbar_off_y > 0.0f)
    {
        g_statsbar_t += dt;
        g_statsbar_off_y = menu_eval_bounce_slide(g_statsbar_t, 48.0f, -2.0f);
        if (g_statsbar_t >= 0.125f) g_statsbar_off_y = 0.0f;
    }
    else if (!g_statsbar_open && g_statsbar_off_y < 48.0f)
    {
        g_statsbar_t += dt;
        float u = g_statsbar_t / 0.15f;
        if (u > 1.0f) u = 1.0f;
        g_statsbar_off_y = 48.0f * menu_godot_ease(u, 0.4f);
    }

    if (g_st == GDS_OPENING)
    {
        g_anim_t += dt;
        g_off_y = menu_eval_bounce_slide(g_anim_t, -180.0f, 2.0f);
        if (g_anim_t >= 0.15f) { g_off_y = 0.0f; g_st = GDS_GRID; }
        return;
    }
    if (g_st == GDS_CLOSING)
    {
        g_anim_t += dt;
        float u = g_anim_t / 0.15f;
        if (u > 1.0f) u = 1.0f;
        g_off_y = -180.0f * powf(u, 0.4f);
        if (g_anim_t >= 0.15f) { g_off_y = -180.0f; g_st = GDS_CLOSED; }
        return;
    }

    if (g_st == GDS_DIALOG)
    {
        if (g_dlg_box_y > 0.0f)
        {
            g_dlg_box_t += dt;
            g_dlg_box_y = menu_eval_bounce_slide(g_dlg_box_t, 48.0f, -2.0f);
            if (g_dlg_box_t >= 0.125f) g_dlg_box_y = 0.0f;
        }
        g_dlg_timer += dt;
        if (g_dlg_idx + 1 < g_dlg_cnt && g_dlg_timer >= 0.5f)
        {
            ++g_dlg_idx;
            g_dlg_timer = 0.0f;
        }
        if (g_dlg_idx + 1 >= g_dlg_cnt && (in->pressed & (PSP_CTRL_CIRCLE | PSP_CTRL_CROSS)))
        {
            audio_play_sfx(SFX_CURSOR);
            g_st = GDS_GRID;
        }
        return;
    }

    if (g_st == GDS_CONFIRM)
    {
        if (in->pressed & (PSP_CTRL_UP | PSP_CTRL_DOWN))
        {
            g_cfm_cur ^= 1;
            audio_play_sfx(SFX_CURSOR);
        }
        else if (in->pressed & PSP_CTRL_CROSS)
        {
            audio_play_sfx(SFX_BACK);
            if (g_cfm_kind == CFM_DROP) g_st = GDS_ACTION;
            else if (g_cfm_kind == CFM_EQUIP_AFTER_GIVE)
            {
                party_give_item(party_get_member_mut(g_party_idx), g_cursor, party_get_member_mut(g_cfm_target_slot));
                hide_statsbar();
                sync_goods_scroll();
                g_st = GDS_GRID;
            }
            else
            {
                hide_statsbar();
                g_st = GDS_GRID;
            }
        }
        else if (in->pressed & PSP_CTRL_CIRCLE)
        {
            int yes = (g_cfm_cur == 0);
            if (g_cfm_kind == CFM_DROP)
            {
                if (yes)
                {
                    party_drop_inv_slot(party_get_member_mut(g_party_idx), g_cursor);
                    audio_play_sfx(SFX_CURSOR);
                    sync_goods_scroll();
                    g_st = GDS_GRID;
                }
                else
                {
                    audio_play_sfx(SFX_BACK);
                    g_st = GDS_ACTION;
                }
            }
            else if (g_cfm_kind == CFM_SWAP)
            {
                if (yes)
                {
                    g_swap_mode = 1;
                    g_swap_src_party = g_party_idx;
                    g_swap_src_idx = g_cursor;
                    g_swap_tgt_party = g_cfm_target_slot;
                    g_party_idx = g_cfm_target_slot;
                    g_cursor = 0;
                    g_show_desc = 0;
                    hide_statsbar();
                    sync_goods_scroll();
                    g_st = GDS_GRID;
                }
                else
                {
                    audio_play_sfx(SFX_BACK);
                    hide_statsbar();
                    g_st = GDS_GRID;
                }
            }
            else if (g_cfm_kind == CFM_EQUIP_AFTER_GIVE)
            {
                PartyMemberState *dst = party_get_member_mut(g_cfm_target_slot);
                if (party_give_item(party_get_member_mut(g_party_idx), g_cursor, dst) && yes && dst->item_count > 0)
                {
                    party_equip_inv_slot(dst, dst->item_count - 1);
                    audio_play_sfx(SFX_EQUIP);
                }
                else
                {
                    audio_play_sfx(SFX_CURSOR);
                }
                hide_statsbar();
                sync_goods_scroll();
                g_st = GDS_GRID;
            }
            else if (g_cfm_kind == CFM_EQUIP_AFTER_SWAP)
            {
                PartyMemberState *dst = party_get_member_mut(g_cfm_target_slot);
                if (yes && dst && dst->item_count > 0)
                {
                    party_equip_inv_slot(dst, dst->item_count - 1);
                    audio_play_sfx(SFX_EQUIP);
                }
                else
                {
                    audio_play_sfx(SFX_CURSOR);
                }
                hide_statsbar();
                sync_goods_scroll();
                g_st = GDS_GRID;
            }
        }
        return;
    }

    if (g_st == GDS_SORT_TYPE)
    {
        if (in->pressed & (PSP_CTRL_UP | PSP_CTRL_DOWN))
        {
            g_sort_cur ^= 1;
            audio_play_sfx(SFX_CURSOR);
        }
        else if (in->pressed & PSP_CTRL_CROSS)
        {
            audio_play_sfx(SFX_BACK);
            g_st = GDS_ACTION;
        }
        else if (in->pressed & PSP_CTRL_CIRCLE)
        {
            audio_play_sfx(SFX_CURSOR);
            if (g_sort_cur == 0)
            {
                g_sort_mode = 1;
                g_sort_src_idx = g_cursor;
                g_show_desc = 0;
                sync_goods_scroll();
                g_st = GDS_GRID;
            }
            else
            {
                party_sort_auto(party_get_member_mut(g_party_idx));
                g_cursor = 0;
                sync_goods_scroll();
                g_st = GDS_GRID;
            }
        }
        return;
    }

    if (g_st == GDS_TARGET)
    {
        int cnt = g_tgt_all ? 1 : g_tgt_cnt;
        if (cnt > 1 && (in->pressed & PSP_CTRL_UP))
        {
            g_tgt_cur = (g_tgt_cur + cnt - 1) % cnt;
            audio_play_sfx(SFX_CURSOR);
        }
        else if (cnt > 1 && (in->pressed & PSP_CTRL_DOWN))
        {
            g_tgt_cur = (g_tgt_cur + 1) % cnt;
            audio_play_sfx(SFX_CURSOR);
        }
        else if (in->pressed & PSP_CTRL_CROSS)
        {
            audio_play_sfx(SFX_BACK);
            menu_set_plate_highlight_mask(0);
            hide_statsbar();
            g_st = GDS_ACTION;
            return;
        }
        else if (in->pressed & PSP_CTRL_CIRCLE)
        {
            menu_set_plate_highlight_mask(0);
            const InvSlot *sl = cur_bag_slot(g_cursor);
            if (!sl) { g_st = GDS_GRID; return; }
            int tgt_slot = g_tgt_slots[g_tgt_all ? 0 : g_tgt_cur];
            if (g_tgt_mode == 1) /* Give */
            {
                PartyMemberState *dst = party_get_member_mut(tgt_slot);
                if (dst->item_count >= MAX_INV_SLOTS)
                {
                    g_cfm_kind = CFM_SWAP;
                    g_cfm_cur = 0;
                    g_cfm_target_slot = tgt_slot;
                    g_st = GDS_CONFIRM;
                    audio_play_sfx(SFX_CURSOR);
                }
                else if (party_can_equip_item(dst, sl->item_id))
                {
                    g_cfm_kind = CFM_EQUIP_AFTER_GIVE;
                    g_cfm_cur = 0;
                    g_cfm_target_slot = tgt_slot;
                    g_st = GDS_CONFIRM;
                    audio_play_sfx(SFX_CURSOR);
                }
                else
                {
                    party_give_item(party_get_member_mut(g_party_idx), g_cursor, dst);
                    hide_statsbar();
                    sync_goods_scroll();
                    audio_play_sfx(SFX_CURSOR);
                    g_st = GDS_GRID;
                }
            }
            else
            {
                hide_statsbar();
                execute_consume_on_target(tgt_slot);
            }
            return;
        }

        /* Update StatsBar / PartyInfo plate highlight while hovering target */
        const InvSlot *sl = cur_bag_slot(g_cursor);
        if (sl && !g_tgt_all && g_tgt_cur < g_tgt_cnt)
        {
            int tslot = g_tgt_slots[g_tgt_cur];
            const PartyMemberState *tm = party_get_member(tslot);
            if (tm && party_can_equip_item(tm, sl->item_id))
            {
                menu_set_plate_highlight_mask(0);
                show_statsbar_for(tslot, sl->item_id, 0);
            }
            else
            {
                hide_statsbar();
                menu_set_plate_highlight_mask((u8)(1u << tslot));
            }
        }
        else if (g_tgt_all)
        {
            u8 msk = 0;
            for (int i = 0; i < g_tgt_cnt; ++i) msk |= (u8)(1u << g_tgt_slots[i]);
            menu_set_plate_highlight_mask(msk);
        }
        return;
    }

    if (g_st == GDS_ACTION)
    {
        if (g_act_cnt > 1 && (in->pressed & PSP_CTRL_UP))
        {
            g_act_cur = (g_act_cur + g_act_cnt - 1) % g_act_cnt;
            audio_play_sfx(SFX_CURSOR);
        }
        else if (g_act_cnt > 1 && (in->pressed & PSP_CTRL_DOWN))
        {
            g_act_cur = (g_act_cur + 1) % g_act_cnt;
            audio_play_sfx(SFX_CURSOR);
        }
        else if (in->pressed & PSP_CTRL_CROSS)
        {
            audio_play_sfx(SFX_BACK);
            hide_statsbar();
            g_st = GDS_GRID;
            return;
        }
        else if (in->pressed & PSP_CTRL_CIRCLE)
        {
            const InvSlot *sl = cur_bag_slot(g_cursor);
            if (!sl || g_act_cnt == 0) { g_st = GDS_GRID; return; }
            const UiItemDef *d = party_get_item_def(sl->item_id);
            ActionKind ak = g_acts[g_act_cur];
            if (ak == ACT_EQUIP)
            {
                PartyMemberState *m = party_get_member_mut(g_party_idx);
                if (sl->equipped) { party_unequip_inv_slot(m, g_cursor); audio_play_sfx(SFX_CLEAR); }
                else              { party_equip_inv_slot(m, g_cursor);   audio_play_sfx(SFX_EQUIP); }
                hide_statsbar();
                g_st = GDS_GRID;
            }
            else if (ak == ACT_TRANSFORM)
            {
                if (party_transform_inv_slot(party_get_member_mut(g_party_idx), g_cursor, g_dlg_msgs[0], 128))
                {
                    audio_play_sfx(SFX_CURSOR);
                    start_goods_dialog(1);
                }
                else
                {
                    g_st = GDS_GRID;
                }
            }
            else if (ak == ACT_USE)
            {
                const UiAssets *ui = world_get_ui();
                const char *dlg_n = (d && ui->loaded) ? &ui->str_pool[d->dialog_off] : "";
                if (dlg_n[0] != '\0')
                {
                    s16 did = dialogue_find_id(dlg_n);
                    if (did >= 0)
                    {
                        menu_force_close_all();
                        g_st = GDS_CLOSED;
                        dialogue_start(did, -1);
                        return;
                    }
                }
                audio_play_sfx(SFX_RESTRICTED);
            }
            else if (ak == ACT_CONSUME)
            {
                u8 fs = g_act_fn_slot[g_act_cur];
                if (d && d->act_target_self[fs])
                {
                    execute_consume_on_target(g_party_idx);
                }
                else
                {
                    g_tgt_cnt = 0;
                    for (int i = 0; i < party_get_count(); ++i)
                    {
                        const PartyMemberState *pm = party_get_member(i);
                        int can_uncon = (d && (d->act_target_uncon[fs] || (d->status_heal_mask & (1u << 13))));
                        if (pm && (!party_is_unconscious(pm) || can_uncon))
                            g_tgt_slots[g_tgt_cnt++] = i;
                    }
                    g_tgt_all = (d && d->target_all) ? 1 : 0;
                    g_tgt_mode = 0;
                    g_tgt_cur = 0;
                    for (int i = 0; i < g_tgt_cnt; ++i)
                        if (g_tgt_slots[i] == g_party_idx) g_tgt_cur = i;
                    snprintf(g_tgt_title, sizeof(g_tgt_title),
                             (strcmp(g_act_labels[g_act_cur], "Use") == 0) ? "On whom?" : "Who?");
                    audio_play_sfx(SFX_CURSOR);
                    g_st = GDS_TARGET;
                }
            }
            else if (ak == ACT_GIVE)
            {
                g_tgt_cnt = 0;
                for (int i = 0; i < party_get_count(); ++i)
                    if (i != g_party_idx) g_tgt_slots[g_tgt_cnt++] = i;
                g_tgt_all = 0;
                g_tgt_mode = 1;
                g_tgt_cur = 0;
                snprintf(g_tgt_title, sizeof(g_tgt_title), "To whom?");
                audio_play_sfx(SFX_CURSOR);
                g_st = GDS_TARGET;
            }
            else if (ak == ACT_SORT)
            {
                g_sort_cur = 0;
                audio_play_sfx(SFX_CURSOR);
                g_st = GDS_SORT_TYPE;
            }
            else if (ak == ACT_DROP)
            {
                g_cfm_kind = CFM_DROP;
                g_cfm_cur = 0;
                audio_play_sfx(SFX_CURSOR);
                g_st = GDS_CONFIRM;
            }
            return;
        }

        const InvSlot *sl = cur_bag_slot(g_cursor);
        if (sl && g_acts[g_act_cur] == ACT_EQUIP)
            show_statsbar_for(g_party_idx, sl->item_id, sl->equipped);
        else
            hide_statsbar();
        return;
    }

    /* GDS_GRID */
    if (!g_sort_mode && !g_swap_mode)
    {
        if (in->pressed & PSP_CTRL_LTRIGGER)
        {
            if (g_key_tab) { g_key_tab = 0; g_party_idx = party_get_count() - 1; }
            else if (g_party_idx == 0) g_key_tab = 1;
            else --g_party_idx;
            g_cursor = 0;
            sync_goods_scroll();
            audio_play_sfx(SFX_MENU_OPEN);
            return;
        }
        if (in->pressed & PSP_CTRL_RTRIGGER)
        {
            if (g_key_tab) { g_key_tab = 0; g_party_idx = 0; }
            else if (g_party_idx + 1 >= party_get_count()) g_key_tab = 1;
            else ++g_party_idx;
            g_cursor = 0;
            sync_goods_scroll();
            audio_play_sfx(SFX_MENU_OPEN);
            return;
        }
        if (in->pressed & PSP_CTRL_TRIANGLE)
        {
            g_show_desc = !g_show_desc;
            sync_goods_scroll();
            audio_play_sfx(SFX_CURSOR);
            return;
        }
    }

    if (in->pressed & PSP_CTRL_CROSS)
    {
        if (g_sort_mode)
        {
            g_sort_mode = 0;
            g_show_desc = 1;
            sync_goods_scroll();
            audio_play_sfx(SFX_BACK);
        }
        else if (g_swap_mode)
        {
            g_swap_mode = 0;
            g_party_idx = g_swap_src_party;
            g_cursor = g_swap_src_idx;
            g_show_desc = 1;
            sync_goods_scroll();
            audio_play_sfx(SFX_BACK);
        }
        else
        {
            audio_play_sfx(SFX_MENU_CLOSE);
            g_st = GDS_CLOSING;
            g_anim_t = 0.0f;
        }
        return;
    }

    int cnt = cur_bag_count();
    if (cnt <= 0) return;

    int prev = g_cursor;
    if (in->pressed & (PSP_CTRL_LEFT | PSP_CTRL_RIGHT))
    {
        int cand = g_cursor ^ 1;
        if (cand < cnt) g_cursor = cand;
    }
    else if (in->pressed & PSP_CTRL_UP)
    {
        if (g_cursor >= 2) g_cursor -= 2;
        else
        {
            int col = g_cursor & 1;
            int cand = ((cnt - 1) & ~1) | col;
            if (cand >= cnt) cand -= 2;
            if (cand >= 0) g_cursor = cand;
        }
    }
    else if (in->pressed & PSP_CTRL_DOWN)
    {
        if (g_cursor + 2 < cnt) g_cursor += 2;
        else g_cursor = g_cursor & 1;
    }
    if (g_cursor != prev)
    {
        sync_goods_scroll();
        audio_play_sfx(SFX_CURSOR);
    }

    if (in->pressed & PSP_CTRL_CIRCLE)
    {
        if (g_sort_mode)
        {
            party_switch_slots(party_get_member_mut(g_party_idx), g_sort_src_idx, g_cursor);
            g_sort_mode = 0;
            g_show_desc = 1;
            sync_goods_scroll();
            audio_play_sfx(SFX_CURSOR);
        }
        else if (g_swap_mode)
        {
            PartyMemberState *src = party_get_member_mut(g_swap_src_party);
            PartyMemberState *dst = party_get_member_mut(g_swap_tgt_party);
            party_swap_items(src, g_swap_src_idx, dst, g_cursor);
            int moved_item = (dst && dst->item_count > 0) ? dst->items[dst->item_count - 1].item_id : -1;
            g_swap_mode = 0;
            g_party_idx = g_swap_src_party;
            g_cursor = g_swap_src_idx;
            g_show_desc = 1;
            sync_goods_scroll();
            if (moved_item >= 0 && dst && party_can_equip_item(dst, moved_item))
            {
                g_cfm_kind = CFM_EQUIP_AFTER_SWAP;
                g_cfm_cur = 0;
                g_cfm_target_slot = g_swap_tgt_party;
                g_st = GDS_CONFIRM;
                show_statsbar_for(g_swap_tgt_party, moved_item, 0);
            }
            audio_play_sfx(SFX_CURSOR);
        }
        else
        {
            build_actions_for_cur_item();
            if (g_act_cnt > 0)
            {
                audio_play_sfx(SFX_CURSOR);
                g_st = GDS_ACTION;
            }
        }
    }
}

static void draw_goods_statsbar(void)
{
    if (g_statsbar_off_y >= 48.0f) return;
    const PartyMemberState *m = party_get_member(g_statsbar_char);
    if (!m) return;

    int by = 132 + (int)lroundf(g_statsbar_off_y);
    ui_draw_ninepatch_id(UI_SPR_STATS_BAR, 31, by, 257, 48, 45, 16, 8, 8);

    UiSpriteId pid = (UiSpriteId)(UI_SPR_PORT_BASE + (m->char_id & 7));
    ui_draw_sprite_id(pid, 43.0f, (float)(by + 13), 21.0f, 21.0f, 0xFFFFFFFFu);

    static const char *hdrs[7] = {"HP", "PP", "OFE", "DEF", "SPD", "IQ", "GUT"};
    static const StatId sids[7] = {STAT_MAXHP, STAT_MAXPP, STAT_OFFENSE, STAT_DEFENSE, STAT_SPEED, STAT_IQ, STAT_GUTS};

    const UiItemDef *it = party_get_item_def(g_statsbar_item_id);
    const UiItemDef *eq = (it && it->slot < 4) ? party_get_item_def(party_get_equipped_item_id(m, it->slot)) : NULL;

    for (int i = 0; i < 7; ++i)
    {
        int cx = 74 + i * 30;
        font_draw_text_aligned_ex(FONT_BOTTLEROCKET, cx, by + 2, 28, UI_ALIGN_RIGHT, hdrs[i], 0xFFFFFFFFu);
        if (i < 6)
        {
            gfx_draw_rect_f((float)(cx + 29), (float)(by + 5), 1.0f, 8.0f, ui_get_flavor_color(4));
            gfx_draw_rect_f((float)(cx + 29), (float)(by + 16), 1.0f, 24.0f, ui_get_flavor_color(3));
        }

        int cur_v = party_get_stat(m, sids[i]);
        char buf[12];
        snprintf(buf, sizeof(buf), "%d", cur_v);
        font_draw_text_aligned_ex(FONT_BOTTLEROCKET, cx, by + 14, 27, UI_ALIGN_RIGHT, buf, 0xFFFFFFFFu);

        if (it && it->boost[i] != 0)
        {
            int cur_b = eq ? (int)eq->boost[i] : 0;
            int add_b = g_statsbar_unequip ? 0 : (int)it->boost[i];
            int proj = cur_v - cur_b + add_b;
            snprintf(buf, sizeof(buf), "%d", proj);
            font_draw_text_aligned_ex(FONT_BOTTLEROCKET, cx, by + 28, 27, UI_ALIGN_RIGHT, buf, 0xFFFFFFFFu);
            if (proj > cur_v)
                ui_draw_sprite_id(UI_SPR_MOD_STAT_UP, (float)(cx + 3), (float)(by + 30), 7.0f, 9.0f, 0xFFFFFFFFu);
            else if (proj < cur_v)
                ui_draw_sprite_id(UI_SPR_MOD_STAT_DOWN, (float)(cx + 3), (float)(by + 30), 7.0f, 9.0f, 0xFFFFFFFFu);
        }
    }
}

void menu_goods_draw(float anim_time)
{
    if (g_st == GDS_CLOSED) return;
    int oy = (int)lroundf(g_off_y);

    int bar_active = (g_st == GDS_GRID && !g_sort_mode && !g_swap_mode);
    const InvSlot *sel_sl = cur_bag_slot(g_cursor);
    int mod_iid = (sel_sl && !g_swap_mode) ? (int)sel_sl->item_id : -1;

    ui_draw_ninepatch_id(UI_SPR_BOX, 31, 23 + oy, 257, 109, 8, 8, 8, 8);
    menu_draw_party_select_bar_ex(
        31, 0 + oy, 257, g_swap_mode ? "Swap Items" : "",
        g_party_idx, g_key_tab, 0, 0, mod_iid,
        g_swap_mode ? g_swap_src_party : -1,
        g_swap_mode ? g_swap_tgt_party : -1,
        bar_active, anim_time
    );

    int cnt = cur_bag_count();
    int div_h = g_show_desc ? 55 : 94;
    gfx_draw_rect_f(158.0f, (float)(30 + oy), 1.0f, (float)div_h, ui_get_flavor_color(3));

    int vis_rows = g_show_desc ? 5 : 8;
    for (int r = 0; r < vis_rows; ++r)
    {
        for (int c = 0; c < 2; ++c)
        {
            int idx = ((g_scroll_row + r) << 1) | c;
            if (idx >= cnt) break;
            const InvSlot *sl = cur_bag_slot(idx);
            const UiItemDef *d = sl ? party_get_item_def(sl->item_id) : NULL;
            if (!d) continue;

            int lx = (c == 0) ? 49 : 174;
            int ly = 29 + r * 11 + oy;
            int is_sel = (idx == g_cursor);
            int is_blink = (g_sort_mode && idx == g_sort_src_idx) || (g_swap_mode && is_sel);
            int show_hl = is_blink ? ((((int)(anim_time * 6.0f)) & 1) == 0) : is_sel;

            if (show_hl)
                menu_draw_highlight_bar((float)(lx - 1), (float)ly, 100.0f, 12.0f, 1);
            if (sl->equipped && !show_hl)
                ui_draw_sprite_id(UI_SPR_MOD_EQUIP, (float)(lx - 8), (float)(ly + 2), 8.0f, 7.0f, 0xFFFFFFFFu);

            font_draw_text_v(lx, ly, &world_get_ui()->str_pool[d->name_off], -1, 0xFFFFFFFFu);
            if (is_sel && cnt > 0)
                menu_draw_cursor_ex((float)(lx - 9), (float)(ly + 1), anim_time, g_st == GDS_GRID);
        }
    }

    int total_rows = (cnt + 1) >> 1;
    menu_draw_scrollbar(271, 29 + oy, g_show_desc ? 56 : 94, total_rows, vis_rows, g_scroll_row);

    if (g_show_desc)
    {
        gfx_draw_rect_f(37.0f, (float)(90 + oy), 244.0f, 36.0f, ui_get_flavor_color(4));
        gfx_draw_rect_f(41.0f, (float)(89 + oy), 236.0f, 1.0f, ui_get_flavor_color(3));
        if (sel_sl)
            menu_draw_item_desc_box(31, 84 + oy, 257, party_get_item_def(sel_sl->item_id), sel_sl->doses, 1);
    }

    /* Description [TRIANGLE] hint at bottom-right */
    if (!g_sort_mode && !g_swap_mode)
    {
        const UiSpriteRect *rb = ui_get_sprite(UI_SPR_PROMPT_BTN);
        int dw = font_measure_width_ex(FONT_BOTTLEROCKET, "Description", -1);
        font_draw_text_ex(FONT_BOTTLEROCKET, 272 - dw - 12, 126 + oy, "Description", -1, 0xFFFFFFFFu);
        if (rb)
            ui_draw_sprite_id(UI_SPR_PROMPT_BTN, 272.0f - 8.0f, (float)(127 + oy),
                              (float)(rb->u1 - rb->u0), (float)(rb->v1 - rb->v0), 0xFF2C8BEAu);
    }

    if (g_st >= GDS_ACTION && g_st <= GDS_CONFIRM)
    {
        int ah = 14 + g_act_cnt * 14;
        ui_draw_ninepatch_id(UI_SPR_BOX, g_act_x, g_act_y + oy, 76, ah, 8, 8, 8, 8);
        for (int i = 0; i < g_act_cnt; ++i)
        {
            int ay = g_act_y + 6 + i * 14 + oy;
            font_draw_text_v(g_act_x + 14, ay, g_act_labels[i], -1, 0xFFFFFFFFu);
            if (i == g_act_cur)
                menu_draw_cursor_ex((float)(g_act_x + 5), (float)(ay + 1), anim_time, g_st == GDS_ACTION);
        }
    }

    if (g_st == GDS_TARGET || (g_st == GDS_CONFIRM && g_cfm_kind != CFM_DROP))
    {
        int tx = g_act_x + 75;
        int ty = g_act_y + oy;
        int rows = g_tgt_all ? 1 : g_tgt_cnt;
        int th = 22 + rows * 14;
        ui_draw_ninepatch_id(UI_SPR_BOX_TITLE, tx, ty, 66, th, 8, 16, 8, 8);
        font_draw_text_v(tx + 6, ty + 2, g_tgt_title, -1, 0xFF000000u);
        for (int i = 0; i < rows; ++i)
        {
            int ry = ty + 15 + i * 14;
            const char *nm = g_tgt_all ? "All" : party_get_member(g_tgt_slots[i])->nickname;
            font_draw_text_v(tx + 14, ry, nm, -1, 0xFFFFFFFFu);
            if (i == g_tgt_cur)
                menu_draw_cursor_ex((float)(tx + 6), (float)(ry + 1), anim_time, g_st == GDS_TARGET);
        }
    }

    if (g_st == GDS_SORT_TYPE)
    {
        int sx = g_act_x + 75;
        if (sx + 68 > 316) sx = 316 - 68;
        int sy = g_act_y + oy;
        ui_draw_ninepatch_id(UI_SPR_BOX_TITLE, sx, sy, 68, 50, 8, 16, 8, 8);
        font_draw_text_v(sx + 6, sy + 2, "How?", -1, 0xFF000000u);
        font_draw_text_v(sx + 14, sy + 15, "Manual", -1, 0xFFFFFFFFu);
        font_draw_text_v(sx + 14, sy + 29, "Auto", -1, 0xFFFFFFFFu);
        menu_draw_cursor_ex((float)(sx + 6), (float)(sy + 16 + g_sort_cur * 14), anim_time, 1);
    }

    if (g_st == GDS_CONFIRM)
    {
        int cx = (g_cfm_kind == CFM_DROP) ? (g_act_x + 75) : (g_act_x + 136);
        if (cx + 66 > 316) cx = 316 - 66;
        int cy = g_act_y + oy;
        const char *q = (g_cfm_kind == CFM_DROP) ? "Drop?" : ((g_cfm_kind == CFM_SWAP) ? "Swap?" : "Equip?");
        ui_draw_ninepatch_id(UI_SPR_BOX_TITLE, cx, cy, 66, 48, 8, 16, 8, 8);
        font_draw_text_v(cx + 6, cy + 2, q, -1, 0xFF000000u);
        font_draw_text_v(cx + 14, cy + 15, "Yes", -1, 0xFFFFFFFFu);
        font_draw_text_v(cx + 14, cy + 29, "No", -1, 0xFFFFFFFFu);
        menu_draw_cursor_ex((float)(cx + 6), (float)(cy + 16 + g_cfm_cur * 14), anim_time, 1);
    }

    draw_goods_statsbar();

    if (g_st == GDS_DIALOG && g_dlg_cnt > 0)
    {
        int dy = 132 + (int)lroundf(g_dlg_box_y);
        ui_draw_ninepatch_id(UI_SPR_BOX, 31, dy, 257, 48, 8, 8, 8, 8);
        menu_draw_wrapped_eb_box(40, dy + 8, dy + 40, 238, g_dlg_msgs[g_dlg_idx], 0xFFFFFFFFu, 1);
    }
}