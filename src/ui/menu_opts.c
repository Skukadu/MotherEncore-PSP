#include "ui/menu.h"
#include "core/audio.h"
#include "core/gfx.h"
#include "core/system.h"
#include "ui/font.h"
#include "world/world_load.h"
#include "game/save.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

typedef enum {
    OPT_PAGE_MAIN = 0,
    OPT_PAGE_FILE,
    OPT_PAGE_SETTINGS,
    OPT_PAGE_AUDIO
} OptPage;

typedef enum {
    OPT_SUB_NONE = 0,
    OPT_SUB_TEXT_SPEED,
    OPT_SUB_FLAVOR,
    OPT_SUB_PROMPTS,
    OPT_SUB_CONFIRM_TITLE,
    OPT_SUB_CONFIRM_QUIT
} OptSubPanel;

typedef enum {
    OPT_PR_HIDDEN = 0,
    OPT_PR_SHOW,
    OPT_PR_FLOAT,
    OPT_PR_HIDE
} OptPromptAnimState;

typedef struct {
    OptPromptAnimState anim;
    float timer;
    float cur_arr_dy;
    float cur_alpha;
    float hide_arr_dy;
    float hide_alpha;
} OptPromptPreview;

static int g_opts_open = 0;
static OptPage g_page = OPT_PAGE_MAIN;
static OptSubPanel g_sub = OPT_SUB_NONE;
static int g_cursor = 0;
static int g_sub_cursor = 0;
static int g_saved_flavor = 0;

/* TextSpeed demo typewriter state */
static int g_ts_vis_chars = -1;
static float g_ts_timer = 0.0f;

/* ButtonPrompts preview tween state: [0]=Present, [1]=NPC */
static OptPromptPreview g_pr_prev[2];

static const char *g_spd_items[3] = {"Fast Speed", "Medium Speed", "Slow Speed"};
static const float g_spd_vals_sec[3] = {0.02f, 0.028f, 0.035f};

static void reset_text_speed_demo(int idx)
{
    if (idx < 0 || idx > 2) idx = 0;
    g_ts_vis_chars = 0;
    g_ts_timer = 0.0f;
}

static void init_prompt_preview(OptPromptPreview *p, int visible)
{
    p->anim = visible ? OPT_PR_FLOAT : OPT_PR_HIDDEN;
    p->timer = 0.0f;
    p->cur_arr_dy = -6.0f;
    p->cur_alpha = visible ? 1.0f : 0.0f;
    p->hide_arr_dy = -6.0f;
    p->hide_alpha = p->cur_alpha;
}

static void set_prompt_preview_target(OptPromptPreview *p, int want)
{
    if (want)
    {
        if (p->anim == OPT_PR_HIDDEN || p->anim == OPT_PR_HIDE)
        {
            p->anim = OPT_PR_SHOW;
            p->timer = 0.0f;
        }
    }
    else
    {
        if (p->anim == OPT_PR_SHOW || p->anim == OPT_PR_FLOAT)
        {
            p->hide_arr_dy = p->cur_arr_dy;
            p->hide_alpha = p->cur_alpha;
            p->anim = OPT_PR_HIDE;
            p->timer = 0.0f;
        }
    }
}

static void eval_opt_prompt(const OptPromptPreview *p, float *out_arr_dy, float *out_arr_a,
                            float *out_ico_dy, float *out_ico_a)
{
    float arr_dy = -6.0f, arr_a = 1.0f;
    float ico_dy = -16.0f, ico_a = 1.0f;

    if (p->anim == OPT_PR_SHOW)
    {
        float t = p->timer;
        float u = t / 0.333333f;
        if (u > 1.0f) u = 1.0f;
        arr_dy = -24.0f + 18.0f * powf(u, 0.65f);
        arr_a = (t < 0.083333f) ? (t / 0.083333f) : 1.0f;

        if (t < 0.083333f)
            ico_dy = -22.0f + 2.0f * (t / 0.083333f);
        else
            ico_dy = -20.0f + 4.0f * ((t - 0.083333f) / 0.250000f);

        if (t < 0.083333f)
            ico_a = 0.0f;
        else if (t < 0.166667f)
            ico_a = (t - 0.083333f) / 0.083334f;
        else
            ico_a = 1.0f;
    }
    else if (p->anim == OPT_PR_FLOAT)
    {
        arr_dy = -6.0f + (float)lroundf((0.5f - 0.5f * cosf(p->timer * 6.2831853f)) * -3.0f);
        ico_dy = -15.0f + (float)lroundf((0.5f - 0.5f * cosf((p->timer - 0.166667f) * 6.2831853f)) * -4.0f);
    }
    else if (p->anim == OPT_PR_HIDE)
    {
        float u = p->timer / 0.083333f;
        if (u > 1.0f) u = 1.0f;
        arr_dy = p->hide_arr_dy;
        ico_dy = p->hide_arr_dy - 10.0f;
        arr_a = p->hide_alpha * (1.0f - powf(u, 2.5f));
        if (arr_a < 0.0f) arr_a = 0.0f;
        ico_a = arr_a;
    }
    else
    {
        arr_a = 0.0f;
        ico_a = 0.0f;
    }

    *out_arr_dy = arr_dy;
    *out_arr_a = arr_a;
    *out_ico_dy = ico_dy;
    *out_ico_a = ico_a;
}

static void step_opt_prompt(OptPromptPreview *p, float dt)
{
    if (p->anim == OPT_PR_SHOW)
    {
        p->timer += dt;
        if (p->timer >= 0.333333f)
        {
            p->anim = OPT_PR_FLOAT;
            p->timer -= 0.333333f;
        }
    }
    else if (p->anim == OPT_PR_FLOAT)
    {
        p->timer += dt;
    }
    else if (p->anim == OPT_PR_HIDE)
    {
        p->timer += dt;
        if (p->timer >= 0.083333f)
        {
            p->anim = OPT_PR_HIDDEN;
            p->timer = 0.0f;
        }
    }
    float dummy_idy = 0.0f, dummy_ia = 0.0f;
    eval_opt_prompt(p, &p->cur_arr_dy, &p->cur_alpha, &dummy_idy, &dummy_ia);
}

void menu_opts_open(void)
{
    g_opts_open = 1;
    g_page = OPT_PAGE_MAIN;
    g_sub = OPT_SUB_NONE;
    g_cursor = 0;
    g_sub_cursor = 0;
    g_ts_vis_chars = -1;
    g_ts_timer = 0.0f;
}

int menu_opts_is_open(void)
{
    return g_opts_open;
}

static int page_item_count(OptPage pg)
{
    if (pg == OPT_PAGE_MAIN)     return 6;
    if (pg == OPT_PAGE_FILE)     return 3;
    if (pg == OPT_PAGE_SETTINGS) return 1;
    return 3;
}

static void adjust_volume(int idx, int delta)
{
    GameSettings *st = party_settings();
    int *target = (idx == 0) ? &st->master_vol : ((idx == 1) ? &st->music_vol : &st->sfx_vol);
    int nv = *target + delta;
    if (nv < 0) nv = 0;
    if (nv > 10) nv = 10;
    if (nv != *target)
    {
        *target = nv;
        audio_set_volumes(st->master_vol, st->music_vol, st->sfx_vol);
        audio_play_sfx(SFX_CURSOR);
    }
}

void menu_opts_update(const InputState *in, float dt)
{
    if (!g_opts_open) return;
    GameSettings *st = party_settings();

    if (g_sub == OPT_SUB_TEXT_SPEED)
    {
        int len = (int)strlen(g_spd_items[g_sub_cursor]);
        if (g_ts_vis_chars >= 0 && g_ts_vis_chars < len)
        {
            float spd = g_spd_vals_sec[g_sub_cursor];
            g_ts_timer += dt;
            if (g_ts_timer > spd)
            {
                g_ts_timer = 0.0f;
                ++g_ts_vis_chars;
                if (g_ts_vis_chars >= len)
                    g_ts_vis_chars = -1;
            }
        }

        if (in->pressed & PSP_CTRL_UP)
        {
            g_sub_cursor = (g_sub_cursor + 2) % 3;
            reset_text_speed_demo(g_sub_cursor);
            audio_play_sfx(SFX_CURSOR);
        }
        else if (in->pressed & PSP_CTRL_DOWN)
        {
            g_sub_cursor = (g_sub_cursor + 1) % 3;
            reset_text_speed_demo(g_sub_cursor);
            audio_play_sfx(SFX_CURSOR);
        }
        else if (in->pressed & PSP_CTRL_CIRCLE)
        {
            st->text_speed = g_sub_cursor;
            audio_play_sfx(SFX_CURSOR);
            g_sub = OPT_SUB_NONE;
        }
        else if (in->pressed & PSP_CTRL_CROSS)
        {
            audio_play_sfx(SFX_BACK);
            g_sub = OPT_SUB_NONE;
        }
        return;
    }

    if (g_sub == OPT_SUB_FLAVOR)
    {
        if (in->pressed & PSP_CTRL_UP)
        {
            g_sub_cursor = (g_sub_cursor + MENU_FLAVOR_COUNT - 1) % MENU_FLAVOR_COUNT;
            ui_set_flavor(g_sub_cursor);
            audio_play_sfx(SFX_CURSOR);
        }
        else if (in->pressed & PSP_CTRL_DOWN)
        {
            g_sub_cursor = (g_sub_cursor + 1) % MENU_FLAVOR_COUNT;
            ui_set_flavor(g_sub_cursor);
            audio_play_sfx(SFX_CURSOR);
        }
        else if (in->pressed & PSP_CTRL_CIRCLE)
        {
            st->menu_flavor = g_sub_cursor;
            ui_set_flavor(st->menu_flavor);
            audio_play_sfx(SFX_CURSOR);
            g_sub = OPT_SUB_NONE;
        }
        else if (in->pressed & PSP_CTRL_CROSS)
        {
            ui_set_flavor(g_saved_flavor);
            audio_play_sfx(SFX_BACK);
            g_sub = OPT_SUB_NONE;
        }
        return;
    }

    if (g_sub == OPT_SUB_PROMPTS)
    {
        if (in->pressed & PSP_CTRL_UP)
        {
            g_sub_cursor = (g_sub_cursor + 3) % 4;
            set_prompt_preview_target(&g_pr_prev[0], g_sub_cursor == 0 || g_sub_cursor == 1);
            set_prompt_preview_target(&g_pr_prev[1], g_sub_cursor == 0 || g_sub_cursor == 2);
            audio_play_sfx(SFX_CURSOR);
        }
        else if (in->pressed & PSP_CTRL_DOWN)
        {
            g_sub_cursor = (g_sub_cursor + 1) % 4;
            set_prompt_preview_target(&g_pr_prev[0], g_sub_cursor == 0 || g_sub_cursor == 1);
            set_prompt_preview_target(&g_pr_prev[1], g_sub_cursor == 0 || g_sub_cursor == 2);
            audio_play_sfx(SFX_CURSOR);
        }
        else if (in->pressed & PSP_CTRL_CIRCLE)
        {
            st->button_prompts = g_sub_cursor;
            audio_play_sfx(SFX_CURSOR);
            g_sub = OPT_SUB_NONE;
        }
        else if (in->pressed & PSP_CTRL_CROSS)
        {
            audio_play_sfx(SFX_BACK);
            g_sub = OPT_SUB_NONE;
        }
        step_opt_prompt(&g_pr_prev[0], dt);
        step_opt_prompt(&g_pr_prev[1], dt);
        return;
    }

    if (g_sub == OPT_SUB_CONFIRM_TITLE || g_sub == OPT_SUB_CONFIRM_QUIT)
    {
        if (in->pressed & (PSP_CTRL_LEFT | PSP_CTRL_RIGHT))
        {
            g_sub_cursor ^= 1;
            audio_play_sfx(SFX_CURSOR);
        }
        else if (in->pressed & PSP_CTRL_CIRCLE)
        {
            if (g_sub_cursor == 0)
            {
                if (g_sub == OPT_SUB_CONFIRM_QUIT)
                {
                    sys_request_exit();
                }
                else
                {
                    party_init();
                    world_load_map("podunk");
                    g_opts_open = 0;
                    menu_close(1);
                }
            }
            else
            {
                audio_play_sfx(SFX_CURSOR);
                g_sub = OPT_SUB_NONE;
            }
        }
        else if (in->pressed & PSP_CTRL_CROSS)
        {
            audio_play_sfx(SFX_BACK);
            g_sub = OPT_SUB_NONE;
        }
        return;
    }

    int cnt = page_item_count(g_page);
    if (in->pressed & PSP_CTRL_UP)
    {
        g_cursor = (g_cursor + cnt - 1) % cnt;
        audio_play_sfx(SFX_CURSOR);
    }
    else if (in->pressed & PSP_CTRL_DOWN)
    {
        g_cursor = (g_cursor + 1) % cnt;
        audio_play_sfx(SFX_CURSOR);
    }
    else if (g_page == OPT_PAGE_AUDIO && (in->pressed & PSP_CTRL_LEFT))
    {
        adjust_volume(g_cursor, -1);
    }
    else if (g_page == OPT_PAGE_AUDIO && (in->pressed & PSP_CTRL_RIGHT))
    {
        adjust_volume(g_cursor, 1);
    }
    else if (in->pressed & PSP_CTRL_CROSS)
    {
        audio_play_sfx(SFX_BACK);
        if (g_page == OPT_PAGE_MAIN)
        {
            g_opts_open = 0;
        }
        else if (g_page == OPT_PAGE_AUDIO)
        {
            g_page = OPT_PAGE_SETTINGS;
            g_cursor = 0;
        }
        else
        {
            g_cursor = (g_page == OPT_PAGE_FILE) ? 0 : 1;
            g_page = OPT_PAGE_MAIN;
        }
    }
    else if (in->pressed & PSP_CTRL_CIRCLE)
    {
        audio_play_sfx(SFX_CURSOR);
        if (g_page == OPT_PAGE_MAIN)
        {
            if (g_cursor == 0)      { g_page = OPT_PAGE_FILE; g_cursor = 0; }
            else if (g_cursor == 1) { g_page = OPT_PAGE_SETTINGS; g_cursor = 0; }
            else if (g_cursor == 2) { save_run_dialog(1, menu_get_player()); }
            else if (g_cursor == 3) { if (save_run_dialog(0, menu_get_player())) { g_opts_open = 0; menu_force_close_all(); } }
            else if (g_cursor == 4) { g_sub = OPT_SUB_CONFIRM_TITLE; g_sub_cursor = 1; }
            else if (g_cursor == 5) { g_sub = OPT_SUB_CONFIRM_QUIT; g_sub_cursor = 1; }
        }
        else if (g_page == OPT_PAGE_FILE)
        {
            if (g_cursor == 0)
            {
                g_sub = OPT_SUB_TEXT_SPEED;
                g_sub_cursor = st->text_speed;
                reset_text_speed_demo(g_sub_cursor);
            }
            else if (g_cursor == 1)
            {
                g_sub = OPT_SUB_FLAVOR;
                g_saved_flavor = st->menu_flavor;
                g_sub_cursor = st->menu_flavor;
            }
            else if (g_cursor == 2)
            {
                g_sub = OPT_SUB_PROMPTS;
                g_sub_cursor = st->button_prompts;
                init_prompt_preview(&g_pr_prev[0], g_sub_cursor == 0 || g_sub_cursor == 1);
                init_prompt_preview(&g_pr_prev[1], g_sub_cursor == 0 || g_sub_cursor == 2);
            }
        }
        else if (g_page == OPT_PAGE_SETTINGS)
        {
            g_page = OPT_PAGE_AUDIO;
            g_cursor = 0;
        }
        else if (g_page == OPT_PAGE_AUDIO)
        {
            adjust_volume(g_cursor, 1);
        }
    }
}

static void draw_vol_slider(int vx, int vy, int val, int highlighted)
{
    u32 col_under = ui_get_flavor_color(3);
    u32 col_prog  = ui_get_flavor_color(5);
    u32 col_thumb = ui_get_flavor_color(1);

    ui_draw_sprite_id(UI_SPR_VOL_SLIDER, (float)vx, (float)vy, 50.0f, 10.0f, col_under);
    if (val > 0)
    {
        const UiSpriteRect *sr = ui_get_sprite(UI_SPR_VOL_SLIDER);
        if (sr)
        {
            u16 fw = (u16)(val * 5);
            ui_draw_sprite_f((float)vx, (float)vy, (float)fw, 10.0f,
                             sr->u0, sr->v0, (u16)(sr->u0 + fw), sr->v1, col_prog);
        }
    }
    if (highlighted)
        gfx_draw_rect_f((float)(vx - 5), (float)(vy + 11), 54.0f, 1.0f, col_under);

    /* Matches VolumeSlider.gd: (value - 1) * 5 -> vx - 5 at val == 0 */
    float tx = (float)vx + (float)(val - 1) * 5.0f;
    if (val > 0)
        gfx_draw_rect_f(tx, (float)(vy + 10 - val), 4.0f, (float)val, col_thumb);
    if (highlighted)
        gfx_draw_rect_f(tx, (float)(vy + 11), 4.0f, 1.0f, col_thumb);
}

static void draw_opt_prompt_sprite(const OptPromptPreview *p, float ax, float ay)
{
    float arr_dy = 0.0f, arr_a = 0.0f, ico_dy = 0.0f, ico_a = 0.0f;
    eval_opt_prompt(p, &arr_dy, &arr_a, &ico_dy, &ico_a);

    const UiSpriteRect *pa = ui_get_sprite(UI_SPR_PROMPT_ARROW);
    const UiSpriteRect *pb = ui_get_sprite(UI_SPR_PROMPT_BTN);
    if (!pa || !pb) return;

    float snap_ay = ay + (float)lroundf(arr_dy);
    float snap_iy = ay + (float)lroundf(ico_dy);

    if (arr_a > 0.01f)
    {
        u32 a = (u32)(arr_a * 255.0f);
        if (a > 255u) a = 255u;
        ui_draw_sprite_id(UI_SPR_PROMPT_ARROW, ax - 4.0f, snap_ay, 11.0f, 6.0f, (a << 24) | 0x00FFFFFFu);
    }

    int bw = (int)(pb->u1 - pb->u0);
    int bh = (int)(pb->v1 - pb->v0);
    if (bw > 0 && bh > 0 && ico_a > 0.01f)
    {
        u32 a = (u32)(ico_a * 255.0f);
        if (a > 255u) a = 255u;
        ui_draw_sprite_id(UI_SPR_PROMPT_BTN, ax - 0.5f - (float)bw * 0.5f, snap_iy,
                          (float)bw, (float)bh, (a << 24) | 0x00FFFFFFu);
    }
}

void menu_opts_draw(float anim_time)
{
    if (!g_opts_open) return;
    const GameSettings *st = party_settings();

    static const char *titles[4] = {"Options", "File Settings", "Settings", "Audio Settings"};
    int cnt = page_item_count(g_page);
    /* OptionsUI.tscn Panel (20,40,180) + StyleBox 21 expand_margin(8,9,8,9) -> (12, 31, 176, 37 + cnt*16) */
    int panel_x = 12, panel_y = 31, panel_w = 176;
    int panel_h = 37 + cnt * 16;

    ui_draw_ninepatch_id(UI_SPR_BOX, panel_x, panel_y, panel_w, panel_h, 8, 8, 8, 8);
    font_draw_text_v(panel_x + 12, panel_y + 9, titles[g_page], -1, 0xFFFFFFFFu);
    gfx_draw_rect_f((float)(panel_x + 8), (float)(panel_y + 24), (float)(panel_w - 16), 1.0f, ui_get_flavor_color(3));

    static const char *spd_vals[3] = {"Fast", "Medium", "Slow"};
    static const char *prm_vals[4] = {"Both", "Objects", "NPCs", "None"};

    for (int i = 0; i < cnt; ++i)
    {
        int ry = panel_y + 32 + i * 16;
        int is_cur = (i == g_cursor);
        int is_active = (g_sub == OPT_SUB_NONE);

        if (g_page == OPT_PAGE_MAIN)
        {
            static const char *lbls[6] = {"File Settings", "Settings", "Save Game", "Load Game",
                                            "Return to Title Screen", "Close Game"};
            font_draw_text_v(panel_x + 15, ry, lbls[i], -1, 0xFFFFFFFFu);
        }
        else if (g_page == OPT_PAGE_FILE)
        {
            static const char *lbls[3] = {"Text Speed", "Menu Flavors", "Button Prompts"};
            font_draw_text_v(panel_x + 15, ry, lbls[i], -1, 0xFFFFFFFFu);
            const char *val_s = (i == 0) ? spd_vals[st->text_speed]
                                         : ((i == 1) ? ui_get_flavor_name(st->menu_flavor)
                                                     : prm_vals[st->button_prompts]);
            font_draw_text_aligned_ex(FONT_EBMAIN, panel_x + 92, ry, 75, UI_ALIGN_RIGHT, val_s, 0xFFFFFFFFu);
        }
        else if (g_page == OPT_PAGE_SETTINGS)
        {
            font_draw_text_v(panel_x + 15, ry, "Audio Settings", -1, 0xFFFFFFFFu);
        }
        else
        {
            static const char *lbls[3] = {"Master Volume", "Music Volume", "SFX Volume"};
            int val = (i == 0) ? st->master_vol : ((i == 1) ? st->music_vol : st->sfx_vol);
            font_draw_text_v(panel_x + 15, ry, lbls[i], -1, 0xFFFFFFFFu);
            draw_vol_slider(panel_x + 118, ry, val, is_cur && is_active);
        }

        if (is_cur)
            menu_draw_cursor_ex((float)(panel_x + 7), (float)(ry + 1), anim_time, is_active);
    }

    if (g_sub == OPT_SUB_TEXT_SPEED)
    {
        ui_draw_ninepatch_id(UI_SPR_BOX, 188, 42, 128, 64, 8, 8, 8, 8);
        for (int i = 0; i < 3; ++i)
        {
            int ry = 53 + i * 16;
            int mc = (i == g_sub_cursor) ? g_ts_vis_chars : -1;
            font_draw_text_ex(FONT_EBMAIN, 203, ry, g_spd_items[i], mc, 0xFFFFFFFFu);
            if (i == g_sub_cursor)
                menu_draw_cursor_ex(195.0f, (float)(ry + 1), anim_time, 1);
        }
    }
    else if (g_sub == OPT_SUB_FLAVOR)
    {
        ui_draw_ninepatch_id(UI_SPR_BOX, 188, 11, 103, 128, 8, 8, 8, 8);
        for (int i = 0; i < MENU_FLAVOR_COUNT; ++i)
        {
            int ry = 22 + i * 16;
            if (i == g_sub_cursor)
                menu_draw_highlight_bar(203.0f, (float)ry, 77.0f, 12.0f, 1);
            font_draw_text_v(203, ry, ui_get_flavor_name(i), -1, 0xFFFFFFFFu);
            if (i == g_sub_cursor)
                menu_draw_cursor_ex(195.0f, (float)(ry + 1), anim_time, 1);
        }
    }
    else if (g_sub == OPT_SUB_PROMPTS)
    {
        ui_draw_ninepatch_id(UI_SPR_BOX, 188, 34, 128, 81, 8, 8, 8, 8);
        for (int i = 0; i < 4; ++i)
        {
            int ry = 45 + i * 16;
            font_draw_text_v(203, ry, prm_vals[i], -1, 0xFFFFFFFFu);
            if (i == g_sub_cursor)
                menu_draw_cursor_ex(195.0f, (float)(ry + 1), anim_time, 1);
        }

        ui_draw_sprite_id(UI_SPR_OPT_PRESENT, 188.0f + 75.0f - 9.0f, 34.0f + 57.0f - 8.0f, 18.0f, 16.0f, 0xFFFFFFFFu);
        const UiSpriteRect *wr = ui_get_sprite(UI_SPR_OPT_WOMAN);
        if (wr)
        {
            float ww = (float)(wr->u1 - wr->u0);
            float wh = (float)(wr->v1 - wr->v0);
            ui_draw_sprite_id(UI_SPR_OPT_WOMAN, 188.0f + 104.0f - ww * 0.5f, 34.0f + 50.0f - wh * 0.5f, ww, wh, 0xFFFFFFFFu);
        }

        draw_opt_prompt_sprite(&g_pr_prev[0], 188.0f + 75.0f, 34.0f + 57.0f - 8.0f);
        draw_opt_prompt_sprite(&g_pr_prev[1], 188.0f + 104.0f, 34.0f + 50.0f - 16.0f);
    }
    else if (g_sub == OPT_SUB_CONFIRM_TITLE || g_sub == OPT_SUB_CONFIRM_QUIT)
    {
        ui_draw_ninepatch_id(UI_SPR_BOX, 82, 56, 156, 68, 8, 8, 8, 8);
        const char *q = (g_sub == OPT_SUB_CONFIRM_TITLE) ? "Return to Title Screen?" : "Close Game?";
        font_draw_text_aligned_ex(FONT_EBMAIN, 88, 66, 144, UI_ALIGN_CENTER, q, 0xFFFFFFFFu);
        font_draw_text_aligned_ex(FONT_EBMAIN, 96, 94, 48, UI_ALIGN_CENTER, "Yes", 0xFFFFFFFFu);
        font_draw_text_aligned_ex(FONT_EBMAIN, 176, 94, 48, UI_ALIGN_CENTER, "No", 0xFFFFFFFFu);
        menu_draw_cursor_ex((float)(g_sub_cursor == 0 ? 102 : 182), 95.0f, anim_time, 1);
    }
}