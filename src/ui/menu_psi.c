#include "ui/menu.h"
#include "core/audio.h"
#include "core/gfx.h"
#include "ui/font.h"
#include "world/world_load.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

typedef enum {
    PSI_CLOSED = 0,
    PSI_OPENING,
    PSI_SELECT,
    PSI_TARGET,
    PSI_MSG,
    PSI_CLOSING
} PsiState;

typedef struct {
    char name[48];
    int bsid[4];
    int cnt;
} PsiRow;

static PsiState g_st = PSI_CLOSED;
static float g_anim_t = 0.0f;
static float g_off_y = -180.0f;

static int g_party_idx = 0;
static PsiRow g_rows[16];
static int g_row_cnt = 0;
static int g_row_cur = 0;
static int g_lvl_cur = 0;
static int g_scroll = 0;

static int g_tgt_slots[MAX_PARTY_MEMBERS];
static int g_tgt_cnt = 0;
static int g_tgt_all = 0;
static int g_tgt_cur = 0;

static char g_msgs[6][128];
static int g_msg_cnt = 0;
static int g_msg_idx = 0;
static float g_msg_timer = 0.0f;

static void build_overworld_psi_list(void)
{
    const UiAssets *ui = world_get_ui();
    const PartyMemberState *m = party_get_member(g_party_idx);
    g_row_cnt = 0;
    g_row_cur = 0;
    g_lvl_cur = 0;
    g_scroll = 0;
    if (!ui->loaded || !m) return;

    for (int i = 0; i < m->learned_count; ++i)
    {
        int bsid = m->learned_skills[i];
        if (bsid < 0 || bsid >= (int)ui->hdr.battle_skill_count) continue;
        const UiBattleSkill *bs = &ui->battle_skills[bsid];
        if (bs->skill_type != 2 || (bs->use_cases != 0 && bs->use_cases != 255)) continue;

        const char *sn = &ui->str_pool[bs->name_off];
        int lvl = bs->level & 3;
        int found = -1;
        for (int k = 0; k < g_row_cnt; ++k)
            if (strcmp(g_rows[k].name, sn) == 0) { found = k; break; }
        if (found < 0)
        {
            if (g_row_cnt >= 16) continue;
            found = g_row_cnt++;
            memset(&g_rows[found], 0, sizeof(PsiRow));
            for (int l = 0; l < 4; ++l) g_rows[found].bsid[l] = -1;
            snprintf(g_rows[found].name, sizeof(g_rows[found].name), "%s", sn);
        }
        if (g_rows[found].bsid[lvl] < 0)
        {
            g_rows[found].bsid[lvl] = bsid;
            ++g_rows[found].cnt;
        }
    }
}

static int get_selected_psi_bsid(void)
{
    if (g_row_cur < 0 || g_row_cur >= g_row_cnt) return -1;
    const PsiRow *r = &g_rows[g_row_cur];
    int c = 0;
    for (int l = 0; l < 4; ++l)
    {
        if (r->bsid[l] >= 0)
        {
            if (c == g_lvl_cur) return r->bsid[l];
            ++c;
        }
    }
    return -1;
}

static int can_afford_psi(const PartyMemberState *m, const UiBattleSkill *bs)
{
    if (!m || !bs) return 0;
    if (m->ailment_mask & (1u << 5)) return 0; /* forgetful */
    return m->pp >= (int)bs->pp_cost;
}

void menu_psi_open(void)
{
    g_st = PSI_OPENING;
    g_anim_t = 0.0f;
    g_off_y = -180.0f;
    g_party_idx = 0;
    for (int i = 0; i < party_get_count(); ++i)
    {
        if (party_get_stat(party_get_member(i), STAT_MAXPP) > 0)
        {
            g_party_idx = i;
            break;
        }
    }
    build_overworld_psi_list();
    audio_play_sfx(SFX_MENU_OPEN);
}

int menu_psi_is_open(void) { return g_st != PSI_CLOSED; }

static void update_psi_plate_hl(void)
{
    if (g_st != PSI_TARGET) { menu_set_plate_highlight_mask(0); return; }
    u8 msk = 0;
    if (g_tgt_all)
    {
        for (int i = 0; i < g_tgt_cnt; ++i) msk |= (u8)(1u << g_tgt_slots[i]);
    }
    else if (g_tgt_cur < g_tgt_cnt)
    {
        msk = (u8)(1u << g_tgt_slots[g_tgt_cur]);
    }
    menu_set_plate_highlight_mask(msk);
}

void menu_psi_update(const InputState *in, float dt)
{
    if (g_st == PSI_CLOSED) return;

    if (g_st == PSI_OPENING)
    {
        g_anim_t += dt;
        g_off_y = menu_eval_bounce_slide(g_anim_t, -180.0f, 2.0f);
        if (g_anim_t >= 0.15f) { g_off_y = 0.0f; g_st = PSI_SELECT; }
        return;
    }
    if (g_st == PSI_CLOSING)
    {
        g_anim_t += dt;
        float u = g_anim_t / 0.15f;
        if (u > 1.0f) u = 1.0f;
        g_off_y = -180.0f * menu_godot_ease(u, 0.4f);
        if (g_anim_t >= 0.15f) { g_off_y = -180.0f; g_st = PSI_CLOSED; }
        return;
    }

    if (g_st == PSI_MSG)
    {
        g_msg_timer += dt;
        if (g_msg_idx + 1 < g_msg_cnt && g_msg_timer >= 0.5f)
        {
            ++g_msg_idx;
            g_msg_timer = 0.0f;
        }
        if (g_msg_idx + 1 >= g_msg_cnt && (in->pressed & (PSP_CTRL_CIRCLE | PSP_CTRL_CROSS)))
        {
            audio_play_sfx(SFX_CURSOR);
            menu_set_plate_highlight_mask(0);
            g_st = PSI_SELECT;
        }
        return;
    }

    if (g_st == PSI_TARGET)
    {
        int cnt = g_tgt_all ? 1 : g_tgt_cnt;
        if (cnt > 1 && (in->pressed & PSP_CTRL_UP))
        {
            g_tgt_cur = (g_tgt_cur + cnt - 1) % cnt;
            audio_play_sfx(SFX_CURSOR);
            update_psi_plate_hl();
        }
        else if (cnt > 1 && (in->pressed & PSP_CTRL_DOWN))
        {
            g_tgt_cur = (g_tgt_cur + 1) % cnt;
            audio_play_sfx(SFX_CURSOR);
            update_psi_plate_hl();
        }
        else if (in->pressed & PSP_CTRL_CROSS)
        {
            audio_play_sfx(SFX_BACK);
            menu_set_plate_highlight_mask(0);
            g_st = PSI_SELECT;
        }
        else if (in->pressed & PSP_CTRL_CIRCLE)
        {
            int bsid = get_selected_psi_bsid();
            int tslot = g_tgt_all ? -1 : g_tgt_slots[g_tgt_cur];
            int sfx_kind = 0;
            party_cast_overworld_psi(party_get_member_mut(g_party_idx), bsid, tslot, g_msgs, &g_msg_cnt, &sfx_kind);
            if (sfx_kind == 1) audio_play_sfx(SFX_HEAL_HP);
            else if (sfx_kind == 2) audio_play_sfx(SFX_HEAL_STS);
            menu_set_plate_highlight_mask(0);
            g_msg_idx = 0;
            g_msg_timer = 0.0f;
            g_st = (g_msg_cnt > 0) ? PSI_MSG : PSI_SELECT;
        }
        return;
    }

    /* PSI_SELECT */
    if (in->pressed & (PSP_CTRL_LTRIGGER | PSP_CTRL_RTRIGGER))
    {
        int dir = (in->pressed & PSP_CTRL_RTRIGGER) ? 1 : -1;
        int cnt = party_get_count();
        for (int s = 1; s < cnt; ++s)
        {
            int cand = (g_party_idx + dir * s + cnt * 2) % cnt;
            if (party_get_stat(party_get_member(cand), STAT_MAXPP) > 0)
            {
                g_party_idx = cand;
                build_overworld_psi_list();
                audio_play_sfx(SFX_MENU_OPEN);
                break;
            }
        }
        return;
    }

    if (in->pressed & PSP_CTRL_CROSS)
    {
        audio_play_sfx(SFX_MENU_CLOSE);
        g_st = PSI_CLOSING;
        g_anim_t = 0.0f;
        return;
    }

    if (g_row_cnt <= 0) return;

    if (in->pressed & PSP_CTRL_UP)
    {
        g_row_cur = (g_row_cur + g_row_cnt - 1) % g_row_cnt;
        if (g_lvl_cur >= g_rows[g_row_cur].cnt) g_lvl_cur = g_rows[g_row_cur].cnt - 1;
        if (g_row_cur < g_scroll) g_scroll = g_row_cur;
        else if (g_row_cur >= g_scroll + 4) g_scroll = g_row_cur - 3;
        audio_play_sfx(SFX_CURSOR);
    }
    else if (in->pressed & PSP_CTRL_DOWN)
    {
        g_row_cur = (g_row_cur + 1) % g_row_cnt;
        if (g_lvl_cur >= g_rows[g_row_cur].cnt) g_lvl_cur = g_rows[g_row_cur].cnt - 1;
        if (g_row_cur < g_scroll) g_scroll = g_row_cur;
        else if (g_row_cur >= g_scroll + 4) g_scroll = g_row_cur - 3;
        audio_play_sfx(SFX_CURSOR);
    }
    else if ((in->pressed & PSP_CTRL_LEFT) && g_rows[g_row_cur].cnt > 1)
    {
        g_lvl_cur = (g_lvl_cur + g_rows[g_row_cur].cnt - 1) % g_rows[g_row_cur].cnt;
        audio_play_sfx(SFX_CURSOR);
    }
    else if ((in->pressed & PSP_CTRL_RIGHT) && g_rows[g_row_cur].cnt > 1)
    {
        g_lvl_cur = (g_lvl_cur + 1) % g_rows[g_row_cur].cnt;
        audio_play_sfx(SFX_CURSOR);
    }
    else if (in->pressed & PSP_CTRL_CIRCLE)
    {
        const UiAssets *ui = world_get_ui();
        PartyMemberState *m = party_get_member_mut(g_party_idx);
        int bsid = get_selected_psi_bsid();
        if (bsid < 0 || !ui->loaded) return;
        const UiBattleSkill *bs = &ui->battle_skills[bsid];
        if (!can_afford_psi(m, bs))
        {
            audio_play_sfx(SFX_RESTRICTED);
            if (m->ailment_mask & (1u << 5))
                snprintf(g_msgs[0], 128, "%s forgot how to use PSI moves!", m->nickname);
            else
                snprintf(g_msgs[0], 128, "Not enough PP!");
            g_msg_cnt = 1;
            g_msg_idx = 0;
            g_msg_timer = 0.0f;
            g_st = PSI_MSG;
            return;
        }

        const char *sid_str = &ui->str_pool[bs->id_off];
        if (bs->target_type == 5) /* SELF (Telepathy / Teleport) */
        {
            m->pp -= (int)bs->pp_cost;
            if (strcmp(sid_str, "telepathy") == 0)
            {
                snprintf(g_msgs[0], 128, "%s focused on nearby thoughts...", m->nickname);
                g_msg_cnt = 1;
                g_msg_idx = 0;
                g_msg_timer = 0.0f;
                audio_play_sfx(SFX_PSI);
                g_st = PSI_MSG;
            }
            else
            {
                menu_force_close_all();
                g_st = PSI_CLOSED;
                audio_play_sfx(SFX_PSI);
            }
            return;
        }

        g_tgt_cnt = 0;
        for (int i = 0; i < party_get_count(); ++i)
        {
            const PartyMemberState *pm = party_get_member(i);
            if (pm && party_can_psi_target(pm, bs))
                g_tgt_slots[g_tgt_cnt++] = i;
        }
        g_tgt_all = (bs->target_type == 7) ? 1 : 0;
        g_tgt_cur = 0;
        audio_play_sfx(SFX_CURSOR);
        g_st = PSI_TARGET;
        update_psi_plate_hl();
    }
}

void menu_psi_draw(float anim_time)
{
    if (g_st == PSI_CLOSED) return;
    const UiAssets *ui = world_get_ui();
    const PartyMemberState *m = party_get_member(g_party_idx);
    if (!ui->loaded || !m) return;

    int oy = (int)lroundf(g_off_y);

    ui_draw_ninepatch_id(UI_SPR_BOX, 31, 23 + oy, 255, 100, 8, 8, 8, 8);
    menu_draw_party_select_bar_ex(31, 0 + oy, 255, "PSI", g_party_idx, 0, 1, 1, -1, -1, -1, g_st == PSI_SELECT, anim_time);

    int bsid = get_selected_psi_bsid();
    const char *desc_str = (g_st == PSI_MSG && g_msg_idx < g_msg_cnt)
                               ? g_msgs[g_msg_idx]
                               : ((bsid >= 0) ? &ui->str_pool[ui->battle_skills[bsid].desc_off] : "");
    int two_line = (desc_str[0] != '\0' && font_measure_width(desc_str, -1) > 224);
    int vis_rows = two_line ? 3 : 4;

    static const char *lvl_glyphs[4] = {"\xCE\xB1", "\xCE\xB2", "\xCE\xB3", "\xCE\xA9"};
    for (int r = 0; r < vis_rows; ++r)
    {
        int idx = g_scroll + r;
        if (idx >= g_row_cnt) break;
        const PsiRow *row = &g_rows[idx];
        int ry = 31 + r * 14 + oy;

        int any_ok = 0;
        for (int l = 0; l < 4; ++l)
            if (row->bsid[l] >= 0 && can_afford_psi(m, &ui->battle_skills[row->bsid[l]])) any_ok = 1;
        font_draw_text_v(47, ry, row->name, -1, any_ok ? 0xFFFFFFFFu : ui_get_flavor_color(3));

        int gx = 180;
        int opt_i = 0;
        for (int l = 0; l < 4; ++l)
        {
            if (row->bsid[l] >= 0)
            {
                int ok = can_afford_psi(m, &ui->battle_skills[row->bsid[l]]);
                int is_sel = (idx == g_row_cur && opt_i == g_lvl_cur);
                if (is_sel)
                    menu_draw_cursor_ex((float)(gx - 8), (float)(ry + 1), anim_time, g_st == PSI_SELECT);
                font_draw_text_v(gx, ry, lvl_glyphs[l], -1, ok ? 0xFFFFFFFFu : ui_get_flavor_color(3));
                gx += 20;
                ++opt_i;
            }
        }
    }

    menu_draw_scrollbar(271, 31 + oy, two_line ? 44 : 56, g_row_cnt, vis_rows, g_scroll);

    int div_y = two_line ? (80 + oy) : (92 + oy);
    gfx_draw_rect_f(41.0f, (float)div_y, 235.0f, 1.0f, ui_get_flavor_color(3));
    menu_draw_wrapped_eb_box(42, div_y + 4, 118 + oy, 232, desc_str, 0xFFFFFFFFu, 0);

    if (bsid >= 0 && g_st != PSI_MSG)
    {
        int cost_x = 236, cost_y = 113 + oy, cost_w = 40, cost_h = 18;
        ui_draw_ninepatch_id(UI_SPR_LABEL_BOX, cost_x, cost_y, cost_w, cost_h, 4, 4, 4, 4);
        char cnum[12];
        snprintf(cnum, sizeof(cnum), "%u", (unsigned int)ui->battle_skills[bsid].pp_cost);
        font_draw_text_ex(FONT_BOTTLEROCKET, cost_x + 5, cost_y + 2, "PP", -1, 0xFFFFFFFFu);
        font_draw_text_aligned_ex(FONT_BOTTLEROCKET, cost_x + 20, cost_y + 2, 15, UI_ALIGN_RIGHT, cnum, 0xFFFFFFFFu);
    }

    if (g_st == PSI_TARGET)
    {
        int rows = g_tgt_all ? 1 : g_tgt_cnt;
        int tx = 146, ty = 48 + oy, tw = 64, th = 22 + rows * 14;
        ui_draw_ninepatch_id(UI_SPR_BOX_TITLE, tx, ty, tw, th, 8, 16, 8, 8);
        font_draw_text_v(tx + 6, ty + 2, "To whom?", -1, 0xFF000000u);
        for (int i = 0; i < rows; ++i)
        {
            int ry = ty + 15 + i * 14;
            const char *nm = g_tgt_all ? "All" : party_get_member(g_tgt_slots[i])->nickname;
            font_draw_text_v(tx + 14, ry, nm, -1, 0xFFFFFFFFu);
            if (i == g_tgt_cur)
                menu_draw_cursor_ex((float)(tx + 6), (float)(ry + 1), anim_time, 1);
        }
    }
}