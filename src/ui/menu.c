#include "ui/menu.h"
#include "core/audio.h"
#include "core/gfx.h"
#include "ui/font.h"
#include "world/world_load.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

typedef enum {
    MENU_CLOSED = 0,
    MENU_OPENING,
    MENU_HUB,
    MENU_GOODS,
    MENU_PSI,
    MENU_EQUIP,
    MENU_STATUS_OPENING,
    MENU_STATUS,
    MENU_STATUS_CLOSING,
    MENU_SKILLS,
    MENU_OPTIONS,
    MENU_CLOSING
} MenuState;

typedef enum {
    SK_TAB_FIELD = 0,
    SK_TAB_BATTLE,
    SK_TAB_PSI
} SkillTab;

#define MAX_LIST_SKILLS 64

static MenuState g_state = MENU_CLOSED;
static float g_anim_t = 0.0f;
static float g_hub_y = -80.0f;
static float g_plate_off_y = 49.0f;
static float g_bars_t = 0.0f;
static float g_status_off_y = -180.0f;
static int g_hub_cursor = 0;
static int g_plate_anim_mode = 0; /* 0=none, 1=hiding, 2=showing */
static float g_plate_anim_t = 0.0f;
static int g_bars_anim_mode = 0; /* 0=none, 1=opening (0.20s), 2=closing (0.15s) */
static float g_bars_anim_t = 0.0f;
static float g_bars_close_from = 1.0f;
static PlayerState *g_bound_player = NULL;
static u8 g_plate_hl_mask = 0;


/* Status & Skills state */
static int g_sel_party_idx = 0;
static int g_skill_tab = SK_TAB_FIELD;
static int g_skill_on_grid = 0;
static int g_skill_cursor = 0;
static int g_skill_psi_lvl_idx = 0;
static int g_skill_scroll_row = 0;

typedef struct {
    int is_psi_group;
    int primary_id;
    int usable;
    int psi_ids[4];
    int psi_cnt;
    char name[48];
} SkillListEntry;

static SkillListEntry g_sk_list[MAX_LIST_SKILLS];
static int g_sk_count = 0;

float menu_godot_ease(float u, float trans)
{
    if (u <= 0.0f) return 0.0f;
    if (u >= 1.0f) return 1.0f;
    if (trans < 1.0f && trans > 0.001f)
        return 1.0f - powf(1.0f - u, 1.0f / trans);
    return powf(u, trans);
}

float menu_eval_bounce_slide(float t, float start_v, float over_v)
{
    if (t <= 0.0f) return start_v;
    if (t >= 0.15f) return 0.0f;
    if (t < 0.10f)
        return start_v + (over_v - start_v) * (t / 0.10f);
    return over_v * (1.0f - (t - 0.10f) / 0.05f);
}

void menu_init(void)
{
    g_state = MENU_CLOSED;
    g_anim_t = 0.0f;
    g_hub_y = -80.0f;
    g_plate_off_y = 49.0f;
    g_bars_t = 0.0f;
    g_status_off_y = -180.0f;
    g_hub_cursor = 0;
    g_sel_party_idx = 0;
    g_skill_tab = SK_TAB_FIELD;
    g_skill_on_grid = 0;
    g_skill_cursor = 0;
    g_skill_psi_lvl_idx = 0;
    g_skill_scroll_row = 0;
    g_sk_count = 0;
    g_plate_anim_mode = 0;
    g_plate_anim_t = 0.0f;
    g_bars_anim_mode = 0;
    g_bars_anim_t = 0.0f;
    g_bars_close_from = 1.0f;
    g_plate_hl_mask = 0;
}

int menu_is_active(void)
{
    return g_state != MENU_CLOSED;
}

void menu_open(void)
{
    if (g_state != MENU_CLOSED)
        return;
    g_state = MENU_OPENING;
    g_anim_t = 0.0f;
    g_hub_y = -80.0f;
    g_plate_off_y = 49.0f;
    g_bars_t = 0.0f;
    g_status_off_y = -180.0f;
    g_sel_party_idx = 0;
    g_plate_anim_mode = 0;
    g_plate_anim_t = 0.0f;
    g_bars_anim_mode = 1;
    g_bars_anim_t = 0.0f;
    g_plate_hl_mask = 0;
    audio_play_sfx(SFX_MENU_OPEN2);
    audio_set_bgm_muffle(1);
}

void menu_close(int silent)
{
    if (g_state == MENU_CLOSED || g_state == MENU_CLOSING)
        return;
    g_state = MENU_CLOSING;
    g_anim_t = 0.0f;
    g_bars_close_from = g_bars_t;
    g_bars_anim_mode = 2;
    g_bars_anim_t = 0.0f;
    if (!silent)
        audio_play_sfx(SFX_MENU_CLOSE2);
    audio_set_bgm_muffle(0);
}

void menu_draw_cursor_ex(float vx, float vy, float anim_time, int animate)
{
    const UiSpriteRect *rc = ui_get_sprite(UI_SPR_CURSOR);
    if (!rc) return;
    int cf = 0;
    if (animate)
    {
        cf = ((int)(anim_time * 5.0f)) % 4;
        if (cf == 3) cf = 1;
    }
    u16 cu0 = (u16)(rc->u0 + cf * 8);
    ui_draw_sprite_f(vx, vy, 8.0f, 8.0f, cu0, rc->v0, (u16)(cu0 + 8), rc->v1, 0xFFFFFFFFu);
}

void menu_draw_cursor(float vx, float vy, float anim_time)
{
    menu_draw_cursor_ex(vx, vy, anim_time, 1);
}

void menu_draw_highlight_bar(float vx, float vy, float vw, float vh, int active)
{
    if (!active) return;
    gfx_draw_rect_f(vx, vy, vw, vh, ui_get_flavor_color(5));
}

static void rebuild_skill_list(void)
{
    const UiAssets *ui = world_get_ui();
    const PartyMemberState *m = party_get_member(g_sel_party_idx);
    g_sk_count = 0;
    if (!ui->loaded || !m)
        return;

    if (g_skill_tab == SK_TAB_FIELD)
    {
        for (u16 i = 0; i < ui->hdr.field_skill_count && g_sk_count < MAX_LIST_SKILLS; ++i)
        {
            if (party_has_field_skill(m, (int)i))
            {
                SkillListEntry *e = &g_sk_list[g_sk_count++];
                memset(e, 0, sizeof(*e));
                e->primary_id = (int)i;
                e->usable = 1;
                snprintf(e->name, sizeof(e->name), "%s", &ui->str_pool[ui->field_skills[i].name_off]);
            }
        }
    }
    else if (g_skill_tab == SK_TAB_BATTLE)
    {
        for (int i = 0; i < m->learned_count && g_sk_count < MAX_LIST_SKILLS; ++i)
        {
            int bsid = m->learned_skills[i];
            if (bsid < 0 || bsid >= (int)ui->hdr.battle_skill_count) continue;
            const UiBattleSkill *bs = &ui->battle_skills[bsid];
            if (bs->skill_type != 1) continue;
            SkillListEntry *e = &g_sk_list[g_sk_count++];
            memset(e, 0, sizeof(*e));
            e->primary_id = bsid;
            e->usable = party_is_battle_skill_usable(m, bsid);
            snprintf(e->name, sizeof(e->name), "%s", &ui->str_pool[bs->name_off]);
        }
    }
    else
    {
        for (int i = 0; i < m->learned_count; ++i)
        {
            int bsid = m->learned_skills[i];
            if (bsid < 0 || bsid >= (int)ui->hdr.battle_skill_count) continue;
            const UiBattleSkill *bs = &ui->battle_skills[bsid];
            if (bs->skill_type != 2) continue;
            const char *sname = &ui->str_pool[bs->name_off];
            int lvl = bs->level & 3;
            int found = -1;
            for (int k = 0; k < g_sk_count; ++k)
            {
                if (strcmp(g_sk_list[k].name, sname) == 0)
                {
                    found = k;
                    break;
                }
            }
            if (found < 0)
            {
                if (g_sk_count >= MAX_LIST_SKILLS) continue;
                found = g_sk_count++;
                memset(&g_sk_list[found], 0, sizeof(SkillListEntry));
                g_sk_list[found].is_psi_group = 1;
                g_sk_list[found].usable = 1;
                g_sk_list[found].primary_id = bsid;
                for (int l = 0; l < 4; ++l)
                    g_sk_list[found].psi_ids[l] = -1;
                snprintf(g_sk_list[found].name, sizeof(g_sk_list[found].name), "%s", sname);
            }
            if (g_sk_list[found].psi_ids[lvl] < 0)
            {
                g_sk_list[found].psi_ids[lvl] = bsid;
                ++g_sk_list[found].psi_cnt;
            }
        }
    }

    if (g_skill_cursor >= g_sk_count)
        g_skill_cursor = (g_sk_count > 0) ? (g_sk_count - 1) : 0;
    g_skill_psi_lvl_idx = 0;
    g_skill_scroll_row = 0;
}

static int cycle_party_member(int dir)
{
    int cnt = party_get_count();
    if (cnt <= 1) return 0;
    g_sel_party_idx = (g_sel_party_idx + dir + cnt) % cnt;
    audio_play_sfx(SFX_MENU_OPEN);
    return 1;
}

static void update_status(const InputState *in)
{
    if (in->pressed & PSP_CTRL_LTRIGGER)
        cycle_party_member(-1);
    else if (in->pressed & PSP_CTRL_RTRIGGER)
        cycle_party_member(1);

    if (in->pressed & PSP_CTRL_CIRCLE)
    {
        audio_play_sfx(SFX_MENU_OPEN);
        g_state = MENU_SKILLS;
        g_skill_tab = SK_TAB_FIELD;
        g_skill_on_grid = 0;
        g_skill_cursor = 0;
        g_skill_psi_lvl_idx = 0;
        g_skill_scroll_row = 0;
        rebuild_skill_list();
    }
    else if (in->pressed & PSP_CTRL_CROSS)
    {
        audio_play_sfx(SFX_MENU_CLOSE);
        g_state = MENU_STATUS_CLOSING;
        g_anim_t = 0.0f;
        audio_set_bgm_muffle(1);
    }
}

static int get_selected_psi_bsid(const SkillListEntry *e, int sel_idx)
{
    int c = 0;
    for (int l = 0; l < 4; ++l)
    {
        if (e->psi_ids[l] >= 0)
        {
            if (c == sel_idx) return e->psi_ids[l];
            ++c;
        }
    }
    return e->primary_id;
}

static void update_skills(const InputState *in)
{
    if (in->pressed & PSP_CTRL_LTRIGGER)
    {
        if (cycle_party_member(-1))
        {
            g_skill_on_grid = 0;
            rebuild_skill_list();
        }
        return;
    }
    if (in->pressed & PSP_CTRL_RTRIGGER)
    {
        if (cycle_party_member(1))
        {
            g_skill_on_grid = 0;
            rebuild_skill_list();
        }
        return;
    }

    if (!g_skill_on_grid)
    {
        if (in->pressed & PSP_CTRL_LEFT)
        {
            g_skill_tab = (g_skill_tab + 2) % 3;
            audio_play_sfx(SFX_CURSOR);
            rebuild_skill_list();
        }
        else if (in->pressed & PSP_CTRL_RIGHT)
        {
            g_skill_tab = (g_skill_tab + 1) % 3;
            audio_play_sfx(SFX_CURSOR);
            rebuild_skill_list();
        }
        else if (in->pressed & (PSP_CTRL_CIRCLE | PSP_CTRL_DOWN))
        {
            if (g_sk_count > 0)
            {
                audio_play_sfx(SFX_CURSOR);
                g_skill_on_grid = 1;
                g_skill_cursor = 0;
                g_skill_psi_lvl_idx = 0;
                g_skill_scroll_row = 0;
            }
            else if (in->pressed & PSP_CTRL_CIRCLE)
            {
                audio_play_sfx(SFX_BACK);
            }
        }
        else if (in->pressed & PSP_CTRL_CROSS)
        {
            audio_play_sfx(SFX_BACK);
            g_state = MENU_STATUS;
        }
        return;
    }

    if (in->pressed & PSP_CTRL_CROSS)
    {
        audio_play_sfx(SFX_BACK);
        g_skill_on_grid = 0;
        return;
    }

    if (g_sk_count == 0)
        return;

    if (g_skill_tab == SK_TAB_PSI)
    {
        const SkillListEntry *cur = &g_sk_list[g_skill_cursor];
        if (in->pressed & PSP_CTRL_UP)
        {
            g_skill_cursor = (g_skill_cursor + g_sk_count - 1) % g_sk_count;
            g_skill_psi_lvl_idx = 0;
            audio_play_sfx(SFX_CURSOR);
        }
        else if (in->pressed & PSP_CTRL_DOWN)
        {
            g_skill_cursor = (g_skill_cursor + 1) % g_sk_count;
            g_skill_psi_lvl_idx = 0;
            audio_play_sfx(SFX_CURSOR);
        }
        else if ((in->pressed & PSP_CTRL_RIGHT) && cur->psi_cnt > 1)
        {
            g_skill_psi_lvl_idx = (g_skill_psi_lvl_idx + 1) % cur->psi_cnt;
            audio_play_sfx(SFX_CURSOR);
        }
        else if ((in->pressed & PSP_CTRL_LEFT) && cur->psi_cnt > 1)
        {
            g_skill_psi_lvl_idx = (g_skill_psi_lvl_idx + cur->psi_cnt - 1) % cur->psi_cnt;
            audio_play_sfx(SFX_CURSOR);
        }
        int vis_rows = 5;
        if (g_skill_cursor < g_skill_scroll_row)
            g_skill_scroll_row = g_skill_cursor;
        else if (g_skill_cursor >= g_skill_scroll_row + vis_rows)
            g_skill_scroll_row = g_skill_cursor - vis_rows + 1;
    }
    else
    {
        int col = g_skill_cursor & 1;
        int row = g_skill_cursor >> 1;
        int total_rows = (g_sk_count + 1) >> 1;
        if ((in->pressed & PSP_CTRL_LEFT) || (in->pressed & PSP_CTRL_RIGHT))
        {
            int cand = (row << 1) | (col ^ 1);
            if (cand < g_sk_count)
            {
                g_skill_cursor = cand;
                audio_play_sfx(SFX_CURSOR);
            }
        }
        else if (in->pressed & PSP_CTRL_UP)
        {
            int nr = (row + total_rows - 1) % total_rows;
            int cand = (nr << 1) | col;
            if (cand >= g_sk_count) cand = g_sk_count - 1;
            if (cand != g_skill_cursor)
            {
                g_skill_cursor = cand;
                audio_play_sfx(SFX_CURSOR);
            }
        }
        else if (in->pressed & PSP_CTRL_DOWN)
        {
            int nr = (row + 1) % total_rows;
            int cand = (nr << 1) | col;
            if (cand >= g_sk_count) cand = (nr << 1);
            if (cand < g_sk_count && cand != g_skill_cursor)
            {
                g_skill_cursor = cand;
                audio_play_sfx(SFX_CURSOR);
            }
        }
        int cur_row = g_skill_cursor >> 1;
        int vis_rows = 4;
        if (cur_row < g_skill_scroll_row)
            g_skill_scroll_row = cur_row;
        else if (cur_row >= g_skill_scroll_row + vis_rows)
            g_skill_scroll_row = cur_row - vis_rows + 1;
    }
}

void menu_update(const InputState *in, float dt)
{
    if (g_state == MENU_CLOSED)
        return;

    if (g_plate_anim_mode != 0)
    {
        g_plate_anim_t += dt;
        if (g_plate_anim_mode == 1)
        {
            float u = g_plate_anim_t / 0.15f;
            if (u >= 1.0f) { u = 1.0f; g_plate_anim_mode = 0; }
            g_plate_off_y = 49.0f * u;
        }
        else
        {
            g_plate_off_y = menu_eval_bounce_slide(g_plate_anim_t, 49.0f, -2.0f);
            if (g_plate_anim_t >= 0.15f)
            {
                g_plate_off_y = 0.0f;
                g_plate_anim_mode = 0;
            }
        }
    }

    if (g_bars_anim_mode != 0)
    {
        g_bars_anim_t += dt;
        if (g_bars_anim_mode == 1)
        {
            float u = g_bars_anim_t / 0.20f;
            if (u >= 1.0f)
            {
                g_bars_t = 1.0f;
                g_bars_anim_mode = 0;
            }
            else
            {
                g_bars_t = menu_godot_ease(u, 0.287175f);
            }
        }
        else
        {
            float u = g_bars_anim_t / 0.15f;
            if (u >= 1.0f)
            {
                g_bars_t = 0.0f;
                g_bars_anim_mode = 0;
            }
            else
            {
                g_bars_t = g_bars_close_from * (1.0f - menu_godot_ease(u, 2.2974f));
            }
        }
    }

    if (g_state == MENU_OPENING)
    {
        g_anim_t += dt;
        g_hub_y = menu_eval_bounce_slide(g_anim_t, -80.0f, 2.0f);
        g_plate_off_y = menu_eval_bounce_slide(g_anim_t, 49.0f, -2.0f);
        if (g_anim_t >= 0.15f)
        {
            g_hub_y = 0.0f;
            g_plate_off_y = 0.0f;
            g_state = MENU_HUB;
        }
        return;
    }

    if (g_state == MENU_CLOSING)
    {
        g_anim_t += dt;
        float u_hub = g_anim_t / 0.10f;
        if (u_hub > 1.0f) u_hub = 1.0f;
        g_hub_y = -80.0f * powf(u_hub, 0.4f);

        float u_pl = g_anim_t / 0.15f;
        if (u_pl > 1.0f) u_pl = 1.0f;
        g_plate_off_y = 49.0f * u_pl;

        if (g_anim_t >= 0.15f && g_bars_anim_mode == 0)
        {
            g_hub_y = -80.0f;
            g_plate_off_y = 49.0f;
            g_bars_t = 0.0f;
            g_state = MENU_CLOSED;
        }
        return;
    }

    if (g_state == MENU_STATUS_OPENING)
    {
        g_anim_t += dt;
        g_status_off_y = menu_eval_bounce_slide(g_anim_t, -180.0f, 2.0f);
        float u = g_anim_t / 0.15f;
        if (u > 1.0f) u = 1.0f;
        g_plate_off_y = 49.0f * u;
        if (g_anim_t >= 0.15f)
        {
            g_status_off_y = 0.0f;
            g_plate_off_y = 49.0f;
            g_state = MENU_STATUS;
        }
        return;
    }

    if (g_state == MENU_STATUS_CLOSING)
    {
        g_anim_t += dt;
        float u = g_anim_t / 0.15f;
        if (u > 1.0f) u = 1.0f;
        g_status_off_y = -180.0f * powf(u, 0.4f);
        g_plate_off_y = menu_eval_bounce_slide(g_anim_t, 49.0f, -2.0f);
        if (g_anim_t >= 0.15f)
        {
            g_status_off_y = -180.0f;
            g_plate_off_y = 0.0f;
            g_state = MENU_HUB;
        }
        return;
    }

    if (g_state == MENU_HUB)
    {
        if (in->pressed & (PSP_CTRL_SQUARE | PSP_CTRL_CROSS))
        {
            menu_close(0);
            return;
        }
        int col = g_hub_cursor & 1;
        int row = g_hub_cursor >> 1;
        if (in->pressed & (PSP_CTRL_LEFT | PSP_CTRL_RIGHT))
        {
            g_hub_cursor = (row << 1) | (col ^ 1);
            audio_play_sfx(SFX_CURSOR);
        }
        else if (in->pressed & PSP_CTRL_UP)
        {
            row = (row + 2) % 3;
            g_hub_cursor = (row << 1) | col;
            audio_play_sfx(SFX_CURSOR);
        }
        else if (in->pressed & PSP_CTRL_DOWN)
        {
            row = (row + 1) % 3;
            g_hub_cursor = (row << 1) | col;
            audio_play_sfx(SFX_CURSOR);
        }
        else if (in->pressed & PSP_CTRL_CIRCLE)
        {
            if (g_hub_cursor == 0) /* Goods */
            {
                audio_set_bgm_muffle(2);
                menu_goods_open();
                g_state = MENU_GOODS;
            }
            else if (g_hub_cursor == 1) /* PSI */
            {
                audio_set_bgm_muffle(2);
                menu_psi_open();
                g_state = MENU_PSI;
            }
            else if (g_hub_cursor == 2) /* Equip */
            {
                audio_set_bgm_muffle(2);
                g_plate_anim_mode = 1;
                g_plate_anim_t = 0.0f;
                menu_equip_open();
                g_state = MENU_EQUIP;
            }
            else if (g_hub_cursor == 3) /* Status */
            {
                g_sel_party_idx = 0;
                g_anim_t = 0.0f;
                g_status_off_y = -180.0f;
                audio_play_sfx(SFX_MENU_OPEN);
                audio_set_bgm_muffle(2);
                g_state = MENU_STATUS_OPENING;
            }
            else if (g_hub_cursor == 5) /* Options */
            {
                audio_play_sfx(SFX_CURSOR);
                audio_set_bgm_muffle(2);
                g_plate_anim_mode = 1;
                g_plate_anim_t = 0.0f;
                menu_opts_open();
                g_state = MENU_OPTIONS;
            }
            else
            {
                audio_play_sfx(SFX_BACK);
            }
        }
        return;
    }

    if (g_state == MENU_STATUS)
    {
        update_status(in);
        return;
    }

    if (g_state == MENU_SKILLS)
    {
        update_skills(in);
        return;
    }

    if (g_state == MENU_OPTIONS)
    {
        menu_opts_update(in, dt);
        if (!menu_opts_is_open())
        {
            g_state = MENU_HUB;
            g_plate_anim_mode = 2;
            g_plate_anim_t = 0.0f;
            audio_set_bgm_muffle(1);
        }
    }

    if (g_state == MENU_GOODS)
    {
        menu_goods_update(in, dt);
        if (g_state == MENU_GOODS && !menu_goods_is_open())
        {
            g_state = MENU_HUB;
            g_plate_hl_mask = 0;
            audio_set_bgm_muffle(1);
        }
        return;
    }
    if (g_state == MENU_PSI)
    {
        menu_psi_update(in, dt);
        if (g_state == MENU_PSI && !menu_psi_is_open())
        {
            g_state = MENU_HUB;
            g_plate_hl_mask = 0;
            audio_set_bgm_muffle(1);
        }
        return;
    }
    if (g_state == MENU_EQUIP)
    {
        menu_equip_update(in, dt);
        if (g_state == MENU_EQUIP && !menu_equip_is_open())
        {
            g_state = MENU_HUB;
            g_plate_anim_mode = 2;
            g_plate_anim_t = 0.0f;
            audio_set_bgm_muffle(1);
        }
        return;
    }
}

void menu_draw_party_select_bar_ex(int vx, int vy, int vw, const char *title,
                                   int cur_party_idx, int key_selected, int no_key, int psi_only,
                                   int mod_item_id, int swap_src_slot, int swap_tgt_slot,
                                   int active, float anim_time)
{
    ui_draw_ninepatch_id(UI_SPR_CHAR_BAR, vx, vy, vw, 26, 8, 25, 75, 0);

    int title_left  = vx + vw - 77;
    int title_right = vx + vw - 1;
    int title_top   = vy + 0;
    int title_bot   = vy + 28;
    int title_w = title_right - title_left;
    int title_h = title_bot - title_top;
    ui_draw_ninepatch_id(UI_SPR_BOX_INSIDE, title_left, title_top, title_w, title_h, 8, 8, 8, 8);
    font_draw_text_aligned_ex(FONT_EBMAIN, title_left + 1, vy + 8, title_w, UI_ALIGN_CENTER, title, 0xFFFFFFFFu);

    int cnt = party_get_count();
    int vis_count = 0;
    for (int i = 0; i < cnt; ++i)
    {
        const PartyMemberState *m = party_get_member(i);
        if (!m) continue;
        if (psi_only && party_get_stat(m, STAT_MAXPP) == 0) continue;
        ++vis_count;
    }
    if (!no_key) ++vis_count;

    int show_ind = (vis_count > 1 && active && swap_src_slot < 0);
    int px = vx + 7;
    if (show_ind)
    {
        const UiSpriteRect *ra = ui_get_sprite(UI_SPR_IND_ARROW);
        if (ra)
        {
            float bob = 2.0f * sinf(anim_time * 7.0f);
            ui_draw_sprite_f((float)px - bob, (float)(vy + 8), 6.0f, 11.0f,
                             ra->u1, ra->v0, ra->u0, ra->v1, 0xFFFFFFFFu);
        }
        px += 10;
    }

    for (int i = 0; i < cnt; ++i)
    {
        const PartyMemberState *m = party_get_member(i);
        if (!m) continue;
        if (psi_only && party_get_stat(m, STAT_MAXPP) == 0) continue;

        int is_hl = (swap_src_slot >= 0) ? (i == swap_tgt_slot) : (!key_selected && i == cur_party_idx);
        UiSpriteId pid = (UiSpriteId)((is_hl ? UI_SPR_PORT_HL_BASE : UI_SPR_PORT_BASE) + (m->char_id & 7));
        const UiSpriteRect *pr = ui_get_sprite(pid);
        if (pr)
        {
            int pw = (int)(pr->u1 - pr->u0);
            int ph = (int)(pr->v1 - pr->v0);
            u32 ptint = (swap_src_slot >= 0 && i == swap_src_slot) ? 0xFFA0A0A0u : 0xFFFFFFFFu;
            ui_draw_sprite_id(pid, (float)px, (float)(vy + (is_hl ? 3 : 4)), (float)pw, (float)ph, ptint);
        }

        if (mod_item_id >= 0 && m->char_id < 5)
        {
            const UiItemDef *it = party_get_item_def(mod_item_id);
            int cx = px + 10;
            if (it && it->act_fn[0] != 0 && party_can_equip_item(m, mod_item_id))
            {
                int is_eq = (party_get_equipped_item_id(m, it->slot) == mod_item_id && i == cur_party_idx);
                if (is_eq)
                {
                    ui_draw_sprite_id(UI_SPR_MOD_EQUIP_BADGE, (float)(cx - 4), (float)(vy + 1), 9.0f, 7.0f, 0xFFFFFFFFu);
                }
                else
                {
                    int cmp = party_is_item_better(m, mod_item_id);
                    if (cmp > 0)      ui_draw_sprite_id(UI_SPR_MOD_BETTER, (float)(cx - 5), (float)(vy + 1), 11.0f, 7.0f, 0xFFFFFFFFu);
                    else if (cmp < 0) ui_draw_sprite_id(UI_SPR_MOD_LOWER,  (float)(cx - 5), (float)(vy + 1), 11.0f, 7.0f, 0xFFFFFFFFu);
                    if (m->item_count < MAX_INV_SLOTS)
                        ui_draw_sprite_id(UI_SPR_MOD_SUITABLE, (float)(cx - 6), (float)(vy + 21), 13.0f, 7.0f, 0xFFFFFFFFu);
                }
            }
        }
        px += 22;
    }

    if (!no_key)
    {
        UiSpriteId kid = key_selected ? UI_SPR_PORT_KEY_HL : UI_SPR_PORT_KEY;
        const UiSpriteRect *kr = ui_get_sprite(kid);
        if (kr)
        {
            int kw = (int)(kr->u1 - kr->u0);
            int kh = (int)(kr->v1 - kr->v0);
            ui_draw_sprite_id(kid, (float)px, (float)(vy + (key_selected ? 3 : 4)), (float)kw, (float)kh, 0xFFFFFFFFu);
        }
        px += 22;
    }

    if (show_ind)
    {
        const UiSpriteRect *ra = ui_get_sprite(UI_SPR_IND_ARROW);
        if (ra)
        {
            float bob = 2.0f * sinf(anim_time * 7.0f);
            ui_draw_sprite_f((float)px + 2.0f + bob, (float)(vy + 8), 6.0f, 11.0f,
                             ra->u0, ra->v0, ra->u1, ra->v1, 0xFFFFFFFFu);
        }
    }
}

void menu_draw_party_select_bar(int vx, int vy, int vw, const char *title,
                                int cur_party_idx, int active, float anim_time)
{
    menu_draw_party_select_bar_ex(vx, vy, vw, title, cur_party_idx, 0, 1, 0, -1, -1, -1, active, anim_time);
}

void menu_draw_scrollbar(int vx, int vy, int height, int total_rows, int vis_rows, int pos)
{
    if (total_rows <= vis_rows || height < 24) return;
    const UiSpriteRect *ra = ui_get_sprite(UI_SPR_PROMPT_ARROW);
    if (ra)
    {
        ui_draw_sprite_f((float)(vx - 1), (float)(vy + 1), 11.0f, 6.0f,
                         ra->u0, ra->v1, ra->u1, ra->v0, 0xFFFFFFFFu);
        ui_draw_sprite_f((float)(vx - 1), (float)(vy + height - 7), 11.0f, 6.0f,
                         ra->u0, ra->v0, ra->u1, ra->v1, 0xFFFFFFFFu);
    }

    int track_y = vy + 9;
    int track_h = height - 18;
    ui_draw_ninepatch_id(UI_SPR_SCROLL_BG, vx + 2, track_y, 4, track_h, 2, 2, 2, 2);

    int thumb_h = (track_h * vis_rows) / total_rows;
    if (thumb_h < 10) thumb_h = 10;
    if (thumb_h > track_h) thumb_h = track_h;
    int max_pos = total_rows - vis_rows;
    int thumb_y = track_y + ((max_pos > 0) ? ((track_h - thumb_h) * pos) / max_pos : 0);
    ui_draw_ninepatch_id(UI_SPR_SCROLL_THUMB, vx + 1, thumb_y, 6, thumb_h, 2, 2, 2, 2);
}

void menu_draw_wrapped_eb_box(int vx, int area_top, int area_bot, int max_w, const char *text, u32 col, int center_v)
{
    if (!text || !text[0]) return;
    char lines[4][192];
    int line_count = 0;
    const char *p = text;
    u8 cur_tok = 0;

    while (*p && line_count < 4)
    {
        int len = 0, last_space = -1;
        const char *last_space_p = NULL;
        u8 last_space_tok = cur_tok;
        char *line = lines[line_count];
        line[0] = '\0';
        if (cur_tok != 0) { line[len++] = (char)cur_tok; line[len] = '\0'; }

        while (*p && *p != '\n' && len < (int)sizeof(lines[0]) - 2)
        {
            u8 ch = (u8)*p;
            if (ch == 0x02u) cur_tok = 0x02u;
            else if (ch == 0x03u) cur_tok = 0u;
            line[len++] = (char)ch;
            line[len] = '\0';
            if (ch == ' ') { last_space = len - 1; last_space_p = p + 1; last_space_tok = cur_tok; }
            if (ch >= 0x20u && font_measure_width(line, -1) > max_w && last_space > 0 && last_space_p != NULL)
            {
                line[last_space] = '\0';
                p = last_space_p;
                cur_tok = last_space_tok;
                break;
            }
            ++p;
        }
        if (*p == '\n') ++p;
        ++line_count;
    }

    if (line_count <= 0) return;
    int line_step = 13;
    int total_h = (line_count - 1) * line_step + 12;
    int start_y = center_v ? ((area_top + area_bot - total_h) / 2) : area_top;
    if (start_y < area_top) start_y = area_top;
    for (int i = 0; i < line_count; ++i)
        font_draw_text_v(vx, start_y + i * line_step, lines[i], -1, col);
}

void menu_draw_item_desc_box(int vx, int vy, int vw, const UiItemDef *it, int doses_cur, int center_v)
{
    const UiAssets *ui = world_get_ui();
    if (!ui->loaded || !it) return;

    ui_draw_ninepatch_id(UI_SPR_ITEM_ICON_BOX, vx + 10, vy + 12, 24, 24, 2, 2, 2, 2);
    int iw = (int)(it->icon_u1 - it->icon_u0);
    int ih = (int)(it->icon_v1 - it->icon_v0);
    if (iw > 0 && ih > 0)
    {
        ui_draw_sprite_f((float)(vx + 22) - (float)iw * 0.5f,
                         (float)(vy + 24) - (float)ih * 0.5f,
                         (float)iw, (float)ih,
                         it->icon_u0, it->icon_v0, it->icon_u1, it->icon_v1, 0xFFFFFFFFu);
    }

    const char *raw_desc = &ui->str_pool[it->desc_off];
    char full_desc[320];
    if (it->doses > 1)
    {
        if (doses_cur > 0 && doses_cur < (int)it->doses)
            snprintf(full_desc, sizeof(full_desc), "%s (%d use%s left.)", raw_desc, doses_cur, (doses_cur == 1) ? "" : "s");
        else
            snprintf(full_desc, sizeof(full_desc), "%s (%u uses.)", raw_desc, (unsigned int)it->doses);
    }
    else
    {
        snprintf(full_desc, sizeof(full_desc), "%s", raw_desc);
    }

    menu_draw_wrapped_eb_box(vx + 38, vy + 7, vy + 42, vw - 46, full_desc, 0xFFFFFFFFu, center_v);
}

static void draw_party_plates(void)
{
    int py = 131 + (int)lroundf(g_plate_off_y);
    if (py >= VIRT_HEIGHT) return;

    int cnt = party_get_count();
    if (cnt <= 0) return;

    int total_w = cnt * 77 - (cnt - 1);
    int start_x = (VIRT_WIDTH - total_w) / 2;
    const UiAssets *ui = world_get_ui();
    const UiSpriteRect *rbg = ui_get_sprite(UI_SPR_PLATE_BG);

    for (int i = 0; i < cnt; ++i)
    {
        const PartyMemberState *m = party_get_member(i);
        if (!m) continue;
        int px = start_x + i * 76;

        /* 1. Tiled 6x6 checkerboard (bottom edge +1 px up -> bh = 29) */
        if (ui->loaded && rbg)
        {
            GfxQuadF bg_quads[80];
            int bqn = 0;
            int bw = 71, bh = 29;
            int tw = (int)(rbg->u1 - rbg->u0);
            int th = (int)(rbg->v1 - rbg->v0);
            if (tw > 0 && th > 0)
            {
                for (int ty = 0; ty < bh; ty += th)
                {
                    int ch = (ty + th > bh) ? (bh - ty) : th;
                    for (int tx = 0; tx < bw; tx += tw)
                    {
                        int cw = (tx + tw > bw) ? (bw - tx) : tw;
                        if (bqn >= 80) break;
                        bg_quads[bqn].x0 = (float)(px + 3 + tx) * 1.5f;
                        bg_quads[bqn].y0 = 1.0f + (float)(py + 16 + ty) * 1.5f;
                        bg_quads[bqn].x1 = (float)(px + 3 + tx + cw) * 1.5f;
                        bg_quads[bqn].y1 = 1.0f + (float)(py + 16 + ty + ch) * 1.5f;
                        bg_quads[bqn].u0 = rbg->u0;
                        bg_quads[bqn].v0 = rbg->v0;
                        bg_quads[bqn].u1 = (u16)(rbg->u0 + cw);
                        bg_quads[bqn].v1 = (u16)(rbg->v0 + ch);
                        ++bqn;
                    }
                }
                if (bqn > 0)
                {
                    gfx_set_blend(1);
                    gfx_draw_quad_batch_f(ui->page.swizzled, ui->page.width, ui->page.height,
                                          ui->page.clut, bg_quads, bqn, 0xFFFFFFFFu);
                }
            }
        }

        /* 2. Frame (bottom edge +1 px up -> h = 48), Name (+1 px down -> py + 2), HP/PP */
        ui_draw_ninepatch_id(UI_SPR_PLATE_FRAME, px, py, 77, 48, 9, 17, 9, 9);
        if (g_plate_hl_mask & (1u << i))
        {
            const UiSpriteRect *rhl = ui_get_sprite(UI_SPR_PLATE_HL);
            if (rhl)
                ui_draw_ninepatch_v(px, py, 77, 48, rhl->u0, rhl->v0, rhl->u1, rhl->v1, 5, 5, 5, 5);
        }
        font_draw_text_aligned_ex(FONT_EBMAIN, px + 1, py + 2, 75, UI_ALIGN_CENTER, m->nickname, 0xFF000000u);

        int max_hp = party_get_stat(m, STAT_MAXHP);
        int max_pp = party_get_stat(m, STAT_MAXPP);
        char buf[24];
        ui_draw_sprite_id(UI_SPR_LABEL_HP, (float)(px + 11), (float)(py + 20), 13.0f, 9.0f, 0xFFFFFFFFu);
        snprintf(buf, sizeof(buf), "%d/%d", m->hp, max_hp);
        /* Numbers -2 px up (py + 17) and -4 px left (px + 22, w = 45 -> right edge px + 67) */
        font_draw_text_aligned_ex(FONT_BOTTLEROCKET, px + 22, py + 17, 45, UI_ALIGN_RIGHT, buf, 0xFFFFFFFFu);

        if (max_pp > 0)
        {
            ui_draw_sprite_id(UI_SPR_LABEL_PP, (float)(px + 11), (float)(py + 32), 13.0f, 9.0f, 0xFFFFFFFFu);
            snprintf(buf, sizeof(buf), "%d/%d", m->pp, max_pp);
            font_draw_text_aligned_ex(FONT_BOTTLEROCKET, px + 22, py + 29, 45, UI_ALIGN_RIGHT, buf, 0xFFFFFFFFu);
        }
    }
}

static void draw_pause_hub(float anim_time)
{
    int oy = (int)lroundf(g_hub_y);
    if (oy <= -80) return;

    static const char *cmd_names[6] = {"Goods", "PSI", "Equip", "Status", "Map", "Options"};
    int col0_w = 0, col1_w = 0;
    for (int i = 0; i < 6; ++i)
    {
        int w = font_measure_width(cmd_names[i], -1);
        if ((i & 1) == 0 && w > col0_w) col0_w = w;
        if ((i & 1) == 1 && w > col1_w) col1_w = w;
    }
    int col1_off = col0_w + 10;
    int box_w = 11 + col1_off + col1_w + 8;
    if (box_w < 87) box_w = 87;

    ui_draw_ninepatch_id(UI_SPR_EMPTY, 4, 4 + oy, box_w, 72, 8, 8, 8, 8);
    ui_draw_ninepatch_id(UI_SPR_BOX_INSIDE, 4, 4 + oy, box_w, 63, 8, 8, 8, 8); /* +4 px bottom */

    /* Header right edge +10 px right (tw + 13) */
    int tw = font_measure_width("Menu", -1);
    gfx_draw_rect_f(14.0f, (float)(5 + oy), (float)(tw + 13), 8.0f, ui_get_flavor_color(4));
    font_draw_text_v(18, 3 + oy, "Menu", -1, 0xFFFFFFFFu);

    for (int i = 0; i < 6; ++i)
    {
        int col = i & 1;
        int row = i >> 1;
        int lx = 15 + (col ? col1_off : 0);
        int ly = 15 + row * 15 + oy;
        font_draw_text_v(lx, ly, cmd_names[i], -1, 0xFFFFFFFFu);
        if (i == g_hub_cursor && g_state == MENU_HUB)
            menu_draw_cursor((float)(lx - 9), (float)(ly + 1), anim_time);
    }

    /* $ moved -6 px left (9), Cash divider rendered in front of $ */
    font_draw_text_v(9, 63 + oy, "$", -1, 0xFF000000u);
    char cbuf[16];
    snprintf(cbuf, sizeof(cbuf), "%u", (unsigned int)party_get_cash());
    font_draw_text_aligned_ex(FONT_EBMAIN, 22, 63 + oy, box_w - 33, UI_ALIGN_RIGHT, cbuf, 0xFF000000u);
    ui_draw_sprite_id(UI_SPR_CENTS, (float)(box_w - 10), (float)(64 + oy), 9.0f, 7.0f, 0xFFFFFFFFu);
    gfx_draw_rect_f(8.0f, (float)(73 + oy), (float)(box_w - 8), 1.0f, ui_get_flavor_color(2));
}

static void draw_status_menu(float anim_time)
{
    const PartyMemberState *m = party_get_member(g_sel_party_idx);
    if (!m) return;

    int sy_off = (int)lroundf(g_status_off_y);
    int bar_active = (g_state == MENU_STATUS);

    ui_draw_ninepatch_id(UI_SPR_BOX, 33, 23 + sy_off, 256, 143, 8, 8, 8, 8);
    menu_draw_party_select_bar(33, 0 + sy_off, 256, "Status", g_sel_party_idx, bar_active, anim_time);

    font_draw_text_v(43, 33 + sy_off, m->nickname, -1, 0xFFFFFFFFu);
    int ax = 43 + font_measure_width(m->nickname, -1) + 8;
    for (int a = 0; a < 12; ++a)
    {
        if (m->ailment_mask & (1u << a))
        {
            const UiSpriteRect *ar = ui_get_sprite((UiSpriteId)(UI_SPR_AILMENT_BASE + a));
            if (ar)
            {
                int aw = (int)(ar->u1 - ar->u0);
                int ah = (int)(ar->v1 - ar->v0);
                ui_draw_sprite_id((UiSpriteId)(UI_SPR_AILMENT_BASE + a), (float)ax, (float)(31 + sy_off),
                                  (float)aw, (float)ah, 0xFFFFFFFFu);
                ax += aw + 3;
            }
        }
    }
    if (m->hp <= 0)
        font_draw_text_v(ax + 4, 33 + sy_off, "Unconscious", -1, 0xFFFFFFFFu);

    u32 lbl_col = ui_get_flavor_color(2);
    char buf[32];

    font_draw_text_v(43, 49 + sy_off, "HP", -1, lbl_col);
    font_draw_text_v(43, 63 + sy_off, "PP", -1, lbl_col);
    snprintf(buf, sizeof(buf), "%d/%d", m->hp, party_get_stat(m, STAT_MAXHP));
    font_draw_text_aligned_ex(FONT_BOTTLEROCKET, 86, 47 + sy_off, 68, UI_ALIGN_RIGHT, buf, 0xFFFFFFFFu);
    snprintf(buf, sizeof(buf), "%d/%d", m->pp, party_get_stat(m, STAT_MAXPP));
    font_draw_text_aligned_ex(FONT_BOTTLEROCKET, 86, 62 + sy_off, 68, UI_ALIGN_RIGHT, buf, 0xFFFFFFFFu);

    static const char *stat_lbls[5] = {"Offense", "Defense", "Speed", "IQ", "Guts"};
    static const StatId stat_ids[5] = {STAT_OFFENSE, STAT_DEFENSE, STAT_SPEED, STAT_IQ, STAT_GUTS};
    for (int i = 0; i < 5; ++i)
    {
        int sy = 77 + i * 14 + sy_off;
        font_draw_text_v(43, sy, stat_lbls[i], -1, lbl_col);
        snprintf(buf, sizeof(buf), "%d", party_get_stat(m, stat_ids[i]));
        font_draw_text_aligned_ex(FONT_BOTTLEROCKET, 112, sy - 2, 42, UI_ALIGN_RIGHT, buf, 0xFFFFFFFFu);
    }

    font_draw_text_v(169, 49 + sy_off, "Level", -1, lbl_col);
    font_draw_text_v(169, 63 + sy_off, "EXP", -1, lbl_col);
    snprintf(buf, sizeof(buf), "%d", m->level);
    font_draw_text_aligned_ex(FONT_BOTTLEROCKET, 224, 47 + sy_off, 56, UI_ALIGN_RIGHT, buf, 0xFFFFFFFFu);
    snprintf(buf, sizeof(buf), "%d/%d", m->exp, party_exp_for_next_level(m));
    font_draw_text_aligned_ex(FONT_BOTTLEROCKET, 210, 61 + sy_off, 70, UI_ALIGN_RIGHT, buf, 0xFFFFFFFFu);

    static const char *slot_lbls[4] = {"Weapon", "Body", "Arms", "Other"};
    for (int s = 0; s < 4; ++s)
    {
        int sy = 77 + s * 14 + sy_off;
        font_draw_text_v(169, sy, slot_lbls[s], -1, lbl_col);
        font_draw_text_v(212, sy, party_get_equipped_name(m, s), -1, 0xFFFFFFFFu);
    }

    const UiSpriteRect *rb = ui_get_sprite(UI_SPR_PROMPT_BTN);
    int sw = font_measure_width_ex(FONT_BOTTLEROCKET, "Skills", -1);
    int bw = rb ? (int)(rb->u1 - rb->u0) : 0;
    int bh = rb ? (int)(rb->v1 - rb->v0) : 0;
    int sx = 33 + (256 - (sw + 4 + bw)) / 2;
    font_draw_text_ex(FONT_BOTTLEROCKET, sx - 1, 145 + sy_off, "Skills", -1, 0xFFFFFFFFu);
    if (rb && bw > 0 && bh > 0)
        ui_draw_sprite_id(UI_SPR_PROMPT_BTN, (float)(sx + sw + 4), 148.0f + (float)sy_off, (float)bw, (float)bh, 0xFF2C8BEAu);
}

static void draw_skills_menu(float anim_time)
{
    const UiAssets *ui = world_get_ui();
    const PartyMemberState *m = party_get_member(g_sel_party_idx);
    if (!ui->loaded || !m) return;

    ui_draw_ninepatch_id(UI_SPR_EMPTY, 33, 0, 256, 166, 8, 8, 8, 8);
    ui_draw_ninepatch_id(UI_SPR_BOX_INSIDE, 33, 23, 256, 143, 8, 8, 8, 8);
    menu_draw_party_select_bar(33, 0, 256, "Skills", g_sel_party_idx, !g_skill_on_grid, anim_time);

    static const char *tab_names[3] = {"Field", "Battle", "PSI"};
    static const int tab_x[3] = {51, 126, 216};
    static const int tab_w[3] = {59, 71, 50};
    int has_pp = party_get_stat(m, STAT_MAXPP) > 0;
    for (int t = 0; t < 3; ++t)
    {
        u32 tc = (t == SK_TAB_PSI && !has_pp) ? ui_get_flavor_color(3) : 0xFFFFFFFFu;
        font_draw_text_aligned_ex(FONT_EBMAIN, tab_x[t], 30, tab_w[t], UI_ALIGN_CENTER, tab_names[t], tc);
        if (t == g_skill_tab)
        {
            int tw = font_measure_width(tab_names[t], -1);
            int cx = tab_x[t] + (tab_w[t] - tw) / 2 - 9;
            menu_draw_cursor_ex((float)cx, 31.0f, anim_time, !g_skill_on_grid);
        }
    }

    int top_div_y = 42;
    int list_h = (g_skill_tab == SK_TAB_PSI) ? 82 : 68;
    int div_bot_y = 45 + list_h; /* (or whatever bottom Y you set) */

    gfx_draw_rect_f(43.0f, (float)top_div_y, 236.0f, 1.0f, ui_get_flavor_color(3));
    if (g_skill_tab != SK_TAB_PSI)
        gfx_draw_rect_f(157.0f, (float)(top_div_y + 1), 1.0f, (float)(div_bot_y - (top_div_y + 1)), ui_get_flavor_color(3));
    gfx_draw_rect_f(43.0f, (float)div_bot_y, 236.0f, 1.0f, ui_get_flavor_color(3));

    static const char *lvl_glyphs[4] = {"\xCE\xB1", "\xCE\xB2", "\xCE\xB3", "\xCE\xA9"};
    if (g_skill_tab == SK_TAB_PSI)
    {
        int vis_rows = 5;
        for (int r = 0; r < vis_rows; ++r)
        {
            int idx = g_skill_scroll_row + r;
            if (idx >= g_sk_count) break;
            const SkillListEntry *e = &g_sk_list[idx];
            int ry = 45 + r * 15;
            font_draw_text_v(49, ry, e->name, -1, 0xFFFFFFFFu);

            int gx = 191;
            int opt_i = 0;
            for (int l = 0; l < 4; ++l)
            {
                if (e->psi_ids[l] >= 0)
                {
                    int is_sel = (g_skill_on_grid && idx == g_skill_cursor && opt_i == g_skill_psi_lvl_idx);
                    if (is_sel)
                        menu_draw_cursor((float)(gx - 8), (float)(ry + 1), anim_time);
                    font_draw_text_v(gx, ry, lvl_glyphs[l], -1, 0xFFFFFFFFu);
                    gx += 20;
                    ++opt_i;
                }
            }
        }
    }
    else
    {
        int vis_rows = 4;
        for (int r = 0; r < vis_rows; ++r)
        {
            for (int c = 0; c < 2; ++c)
            {
                int idx = ((g_skill_scroll_row + r) << 1) | c;
                if (idx >= g_sk_count) break;
                const SkillListEntry *e = &g_sk_list[idx];
                int sx = (c == 0) ? 49 : 169;
                int sy = 44 + r * 14;
                int is_sel = (g_skill_on_grid && idx == g_skill_cursor);
                if (is_sel)
                    menu_draw_cursor((float)(sx - 9), (float)(sy + 1), anim_time);
                u32 tc = e->usable ? 0xFFFFFFFFu : ui_get_flavor_color(3);
                font_draw_text_v(sx, sy, e->name, -1, tc);
            }
        }
    }

    if (g_skill_on_grid && g_skill_cursor >= 0 && g_skill_cursor < g_sk_count)
    {
        const SkillListEntry *cur = &g_sk_list[g_skill_cursor];
        int desc_top = div_bot_y + 2;
        int desc_bot = 160;
        if (g_skill_tab == SK_TAB_FIELD)
        {
            menu_draw_wrapped_eb_box(41, desc_top, desc_bot, 238, &ui->str_pool[ui->field_skills[cur->primary_id].desc_off], 0xFFFFFFFFu, 1);
        }
        else
        {
            int bsid = (g_skill_tab == SK_TAB_PSI) ? get_selected_psi_bsid(cur, g_skill_psi_lvl_idx) : cur->primary_id;
            const UiBattleSkill *bs = &ui->battle_skills[bsid];
            char dtext[256];
            const char *d0 = &ui->str_pool[bs->desc_off];
            const char *d1 = &ui->str_pool[bs->desc_ext_off];
            if (d1[0] != '\0')
                snprintf(dtext, sizeof(dtext), "%s\n%s", d0, d1);
            else
                snprintf(dtext, sizeof(dtext), "%s", d0);
            menu_draw_wrapped_eb_box(41, desc_top, desc_bot, 238, dtext, 0xFFFFFFFFu, 1);

            int cost_x = 236;
            int cost_y = 156;
            int cost_w = 40;
            int cost_h = 18;
            ui_draw_ninepatch_id(UI_SPR_LABEL_BOX, cost_x, cost_y, cost_w, cost_h, 4, 4, 4, 4);

            const char *clbl = (bs->skill_type == 2) ? "PP" : "SP";
            char cnum[12];
            snprintf(cnum, sizeof(cnum), "%u", (unsigned int)((bs->skill_type == 2) ? bs->pp_cost : bs->sp_cost));
            font_draw_text_ex(FONT_BOTTLEROCKET, cost_x + 5, cost_y + 2, clbl, -1, 0xFFFFFFFFu);
            font_draw_text_aligned_ex(FONT_BOTTLEROCKET, cost_x + 20, cost_y + 2, 15, UI_ALIGN_RIGHT, cnum, 0xFFFFFFFFu);
        }
    }
}

void menu_draw(float anim_time)
{
    if (g_state == MENU_CLOSED)
        return;

    float top_h = 18.0f * g_bars_t;
    float bot_h = 28.0f * g_bars_t;
    if (top_h > 0.01f)
        gfx_draw_rect_f(0.0f, 0.0f, (float)VIRT_WIDTH, (float)top_h, 0xFF000000u);
    if (bot_h > 0.01f)
        gfx_draw_rect_f(0.0f, (float)(VIRT_HEIGHT - bot_h), (float)VIRT_WIDTH, (float)bot_h, 0xFF000000u);

    draw_party_plates();
    draw_pause_hub(anim_time);

    if (g_state == MENU_STATUS_OPENING || g_state == MENU_STATUS || g_state == MENU_STATUS_CLOSING)
        draw_status_menu(anim_time);
    else if (g_state == MENU_SKILLS)
        draw_skills_menu(anim_time);
    else if (g_state == MENU_OPTIONS)
        menu_opts_draw(anim_time);
    else if (g_state == MENU_GOODS)
        menu_goods_draw(anim_time);
    else if (g_state == MENU_PSI)
        menu_psi_draw(anim_time);
    else if (g_state == MENU_EQUIP)
        menu_equip_draw(anim_time);
}

void menu_bind_player(PlayerState *p) { g_bound_player = p; }
PlayerState *menu_get_player(void) { return g_bound_player; }

void menu_set_plate_highlight_mask(u8 mask) { g_plate_hl_mask = mask; }

void menu_set_plate_slide_hidden(int hidden)
{
    g_plate_anim_mode = hidden ? 1 : 2;
    g_plate_anim_t = 0.0f;
}

void menu_force_close_all(void)
{
    g_state = MENU_CLOSED;
    g_plate_anim_mode = 0;
    g_bars_anim_mode = 0;
    g_bars_t = 0.0f;
    g_hub_y = -80.0f;
    g_plate_off_y = 49.0f;
    g_plate_hl_mask = 0;
    audio_set_bgm_muffle(0);
}