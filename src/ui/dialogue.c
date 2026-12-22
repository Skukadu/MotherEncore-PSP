#include "ui/dialogue.h"
#include "core/audio.h"
#include "core/gfx.h"
#include "ui/font.h"
#include "world/pak_types.h"
#include "world/world_load.h"
#include "game/party.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define BOX_X           28
#define BOX_OPEN_Y      120
#define BOX_CLOSED_Y    180
#define BOX_W           264
#define BOX_H           59
#define TEXT_MAX_W      235
#define MAX_LINES       3
#define BLACK_BAR_TOP_H 18
#define BLACK_BAR_BOT_H 28

typedef enum
{
    DLG_IDLE = 0,
    DLG_PRINTING,
    DLG_WAIT_PAUSE,
    DLG_FINISHED,
    DLG_CLOSING
} DlgState;

static DlgState g_state = DLG_IDLE;
static s16 g_cur_dialog = -1;
static u16 g_cur_node = 0xFFFF;
static int g_talker_npc = -1;
static float g_box_y = (float)BOX_CLOSED_Y;
static float g_name_y = 0.0f;

static char g_lines[16][192];
static u8 g_line_bullet[16];
static int g_line_count = 0;
static int g_top_line = 0;

static const char *g_src_ptr = NULL;
static float g_char_timer = 0.0f;
static float g_speed_tag = 1.0f;
static u32 g_cur_color_tok = 0;
static int g_cursor_idx = 0;
static int g_blip_counter = 0;
static int g_skip_line = 0;
static int g_fast_line = 0;
static float g_curd_timer = 0.0f;

static float g_open_t = 0.0f;
static float g_bars_t = 0.0f;

static int g_opening_anim = 0;

static s16 g_ctx_item_id = -1;
static int g_ctx_rcv_slot = 0;
static char g_expanded_src[512];

void dialogue_set_item_context(s16 item_id, int receiver_slot)
{
    g_ctx_item_id = item_id;
    g_ctx_rcv_slot = receiver_slot;
}

static void expand_dlg_text(const char *raw)
{
    const UiAssets *ui = world_get_ui();
    const PartyMemberState *lead = party_get_member(0);
    const PartyMemberState *rcv = party_get_member(g_ctx_rcv_slot);
    const UiItemDef *it = (ui->loaded && g_ctx_item_id >= 0 && g_ctx_item_id < (s16)ui->hdr.item_count)
                              ? &ui->items[g_ctx_item_id]
                              : NULL;
    size_t out = 0;
    for (const char *p = raw; *p != '\0' && out + 1 < sizeof(g_expanded_src); ++p)
    {
        u8 ch = (u8)*p;
        const char *ins = NULL;
        if (ch == 0x08u)      ins = lead ? lead->nickname : "Ninten";
        else if (ch == 0x09u) ins = rcv ? rcv->nickname : (lead ? lead->nickname : "Ninten");
        else if (ch == 0x0Au) ins = (it && ui->loaded) ? &ui->str_pool[it->art3_off] : "";
        else if (ch == 0x0Bu) ins = (it && ui->loaded) ? &ui->str_pool[it->name_off] : "";

        if (ins != NULL)
        {
            while (*ins && out + 1 < sizeof(g_expanded_src))
                g_expanded_src[out++] = *ins++;
        }
        else
        {
            g_expanded_src[out++] = *p;
        }
    }
    g_expanded_src[out] = '\0';
}

static float godot_ease(float u, float trans)
{
    if (u <= 0.0f) return 0.0f;
    if (u >= 1.0f) return 1.0f;
    if (trans < 1.0f && trans > 0.001f)
        return 1.0f - powf(1.0f - u, 1.0f / trans);
    return powf(u, trans);
}

static void append_char_wrapped(char ch)
{
    if (g_line_count == 0)
    {
        g_lines[0][0] = '\0';
        g_line_bullet[0] = 0;
        g_line_count = 1;
    }

    int li = g_line_count - 1;
    size_t len = strlen(g_lines[li]);

    if (ch == '\n')
    {
        if (g_line_count < 16)
        {
            g_lines[g_line_count][0] = '\0';
            g_line_bullet[g_line_count] = 0;
            ++g_line_count;
            if (g_line_count - g_top_line > MAX_LINES)
                g_top_line = g_line_count - MAX_LINES;
        }
        if (g_cur_color_tok)
        {
            g_lines[g_line_count - 1][0] = (char)g_cur_color_tok;
            g_lines[g_line_count - 1][1] = '\0';
        }
        return;
    }

    if (ch == 0x04) /* Bullet '@' */
    {
        if (len > 0)
            append_char_wrapped('\n');
        g_line_bullet[g_line_count - 1] = 1;
        return;
    }

    if (ch == 0x02 || ch == 0x03)
    {
        g_cur_color_tok = (ch == 0x02) ? 0x02u : 0u;
        if (len + 2 < sizeof(g_lines[0]))
        {
            g_lines[li][len] = ch;
            g_lines[li][len + 1] = '\0';
        }
        return;
    }

    if (len + 2 >= sizeof(g_lines[0]))
        return;

    g_lines[li][len] = ch;
    g_lines[li][len + 1] = '\0';

    if (font_measure_width(g_lines[li], -1) > TEXT_MAX_W)
    {
        int split = -1;
        for (int k = (int)len; k >= 0; --k)
        {
            if (g_lines[li][k] == ' ')
            {
                split = k;
                break;
            }
        }
        if (split > 0 && g_line_count < 16)
        {
            char carry[192];
            strcpy(carry, &g_lines[li][split + 1]);
            g_lines[li][split] = '\0';

            g_lines[g_line_count][0] = '\0';
            g_line_bullet[g_line_count] = 0;
            if (g_cur_color_tok)
            {
                g_lines[g_line_count][0] = (char)g_cur_color_tok;
                g_lines[g_line_count][1] = '\0';
            }
            strcat(g_lines[g_line_count], carry);
            ++g_line_count;
            if (g_line_count - g_top_line > MAX_LINES)
                g_top_line = g_line_count - MAX_LINES;
        }
    }
}

static void clear_lines(void)
{
    memset(g_lines, 0, sizeof(g_lines));
    memset(g_line_bullet, 0, sizeof(g_line_bullet));
    g_line_count = 1;
    g_top_line = 0;
    g_cur_color_tok = 0;
}

static int node_conds_match(const DialogDb *db, const DlgNode *n)
{
    if (n->cond_count == 0 || n->cond_next_node == 0xFFFF)
        return 0;
    for (u8 i = 0; i < n->cond_count; ++i)
    {
        u32 idx = (u32)n->cond_start + i;
        if (idx >= db->hdr.cond_count)
            return 0;
        const DlgFlagOp *op = &db->conds[idx];
        if (dialogue_get_flag(op->flag_id) != (op->value ? 1 : 0))
            return 0;
    }
    return 1;
}

static void setup_node(u16 node_idx)
{
    DialogDb *db = world_get_dialog_db();
    while (node_idx < db->hdr.node_count)
    {
        const DlgNode *n = &db->nodes[node_idx];
        if (node_conds_match(db, n))
        {
            node_idx = n->cond_next_node;
            continue;
        }
        for (u8 i = 0; i < n->set_count; ++i)
        {
            u32 sidx = (u32)n->set_start + i;
            if (sidx >= db->hdr.set_count)
                break;
            dialogue_set_flag(db->sets[sidx].flag_id, db->sets[sidx].value);
        }
        if (n->sfx_id > 0)
        {
            u16 sfx_i = (u16)(n->sfx_id - 1);
            if (sfx_i < db->hdr.sfx_count && db->sfx_pcm != NULL && db->sfx_samples != NULL)
            {
                if (db->sfx_pcm[sfx_i] != NULL && db->sfx_samples[sfx_i] > 0)
                    audio_play_pcm(db->sfx_pcm[sfx_i], (int)db->sfx_samples[sfx_i]);
            }
        }

        g_cur_node = node_idx;
        expand_dlg_text(&db->str_pool[n->text_off]);
        g_src_ptr = g_expanded_src;
        g_speed_tag = 1.0f;
        g_char_timer = 0.0f;
        g_cursor_idx = 0;
        g_blip_counter = 0;
        g_skip_line = 0;
        g_fast_line = 0;
        g_curd_timer = 0.0f;

        if (n->text_off == 0 && n->opt_count == 0)
        {
            if (n->next_node != 0xFFFF)
            {
                node_idx = n->next_node;
                continue;
            }
            if (g_cur_node == 0xFFFF)
            {
                g_state = DLG_IDLE;
                g_talker_npc = -1;
            }
            else
            {
                g_state = DLG_CLOSING;
                g_opening_anim = 0;
                g_open_t = 0.0f;
                audio_play_sfx(SFX_MENU_CLOSE);
            }
            return;
        }
        g_state = DLG_PRINTING;
        return;
    }

    if (g_cur_node == 0xFFFF)
    {
        g_state = DLG_IDLE;
        g_talker_npc = -1;
    }
    else
    {
        g_state = DLG_CLOSING;
        g_opening_anim = 0;
        g_open_t = 0.0f;
        audio_play_sfx(SFX_MENU_CLOSE);
    }
}

void dialogue_init(void)
{
    g_state = DLG_IDLE;
    g_cur_dialog = -1;
    g_cur_node = 0xFFFF;
    g_talker_npc = -1;
    g_box_y = (float)BOX_CLOSED_Y;
    g_name_y = 0.0f;
    g_skip_line = 0;
    g_fast_line = 0;
    g_curd_timer = 0.0f;
    g_opening_anim = 0;
    g_open_t = 0.0f;
    g_bars_t = 0.0f;
    clear_lines();
}

void dialogue_start(s16 dialog_id, int npc_idx)
{
    DialogDb *db = world_get_dialog_db();
    if (!db->loaded || dialog_id < 0 || dialog_id >= (s16)db->hdr.dialog_count)
        return;

    g_cur_dialog = dialog_id;
    g_cur_node = 0xFFFF;
    g_talker_npc = npc_idx;
    g_box_y = (float)BOX_CLOSED_Y;
    g_name_y = 0.0f;
    g_skip_line = 0;
    g_fast_line = 0;
    g_curd_timer = 0.0f;
    g_opening_anim = 1;
    g_open_t = 0.0f;
    g_bars_t = 0.0f;
    clear_lines();
    g_state = DLG_PRINTING;
    audio_play_sfx(SFX_MENU_OPEN);
    setup_node(db->entries[dialog_id].start_node);
}

int dialogue_is_active(void)
{
    return g_state != DLG_IDLE;
}

int dialogue_get_talker_npc(void)
{
    return g_talker_npc;
}

int dialogue_is_talking_anim(void)
{
    return (g_state == DLG_PRINTING);
}

int dialogue_get_flag(s16 flag_id)
{
    const DialogDb *db = world_get_dialog_db();
    if (flag_id < 0 || flag_id >= MAX_FLAGS)
        return 0;
    return db->flags[flag_id] != 0;
}

void dialogue_set_flag(s16 flag_id, int value)
{
    DialogDb *db = world_get_dialog_db();
    if (flag_id >= 0 && flag_id < MAX_FLAGS)
        db->flags[flag_id] = value ? 1 : 0;
}

static void advance_after_finish(int force_cancel)
{
    const DialogDb *db = world_get_dialog_db();
    const DlgNode *n = &db->nodes[g_cur_node];

    if (n->opt_count > 0)
    {
        int vis_opts[6];
        int vc = 0;
        u16 cancel_tgt = 0xFFFF;
        for (u8 i = 0; i < n->opt_count; ++i)
        {
            const DlgOption *op = &db->options[n->opt_start + i];
            if (op->is_cancel)
                cancel_tgt = op->target_node;
            else if (vc < 6)
                vis_opts[vc++] = (int)(n->opt_start + i);
        }
        u16 tgt = 0xFFFF;
        if (force_cancel && cancel_tgt != 0xFFFF)
            tgt = cancel_tgt;
        else if (g_cursor_idx >= 0 && g_cursor_idx < vc)
            tgt = db->options[vis_opts[g_cursor_idx]].target_node;

        audio_play_sfx(SFX_CURSOR);
        clear_lines();
        if (tgt != 0xFFFF)
            setup_node(tgt);
        else
        {
            g_state = DLG_CLOSING;
            g_opening_anim = 0;
            g_open_t = 0.0f;
            audio_play_sfx(SFX_MENU_CLOSE);
        }
        return;
    }

    if (n->next_node != 0xFFFF)
    {
        clear_lines();
        setup_node(n->next_node);
        if (g_state != DLG_CLOSING && g_state != DLG_IDLE)
            audio_play_sfx(SFX_CURSOR);
    }
    else
    {
        g_state = DLG_CLOSING;
        g_opening_anim = 0;
        g_open_t = 0.0f;
        audio_play_sfx(SFX_MENU_CLOSE);
    }
}

void dialogue_update(const InputState *in, float dt)
{
    if (g_state == DLG_IDLE)
        return;

    const DialogDb *db = world_get_dialog_db();

    if (g_state == DLG_CLOSING)
    {
        g_open_t += dt;
        g_box_y  = (float)BOX_OPEN_Y + (float)(BOX_CLOSED_Y - BOX_OPEN_Y) * godot_ease(g_open_t / 0.15f, 0.63728f);
        g_name_y = -15.0f * (1.0f - godot_ease(g_open_t / 0.10f, 0.420448f));
        g_bars_t = 1.0f - godot_ease(g_open_t / 0.15f, 2.2974f);
        if (g_open_t >= 0.15f)
        {
            g_box_y = (float)BOX_CLOSED_Y;
            g_name_y = 0.0f;
            g_bars_t = 0.0f;
            g_state = DLG_IDLE;
            g_talker_npc = -1;
        }
        return;
    }

    /* Slide box, namebox, and blackbars in parallel while text prints immediately */
    if (g_opening_anim)
    {
        g_open_t += dt;
        g_box_y  = (float)BOX_CLOSED_Y - (float)(BOX_CLOSED_Y - BOX_OPEN_Y) * godot_ease(g_open_t / 0.30f, 0.25f);
        g_name_y = -15.0f * godot_ease(g_open_t / 0.20f, 0.34151f);
        g_bars_t = godot_ease(g_open_t / 0.20f, 0.287175f);
        if (g_open_t >= 0.30f)
        {
            g_box_y = (float)BOX_OPEN_Y;
            g_name_y = -15.0f;
            g_bars_t = 1.0f;
            g_opening_anim = 0;
        }
    }

    (void)g_cur_dialog;
    const DlgNode *n = &db->nodes[g_cur_node];
    if (g_state == DLG_PRINTING)
    {
        if (!g_opening_anim)
        {
            /* Cross (ui_cancel) skips line; holding Circle (ui_accept) runs 3x fast-forward */
            if (in->pressed & PSP_CTRL_CROSS)
                g_skip_line = 1;
            if (in->pressed & PSP_CTRL_CIRCLE)
                g_fast_line = 1;
            if (!(in->held & PSP_CTRL_CIRCLE))
                g_fast_line = 0;
        }

        float mult = 1.0f;
        if (g_skip_line)
            mult = 1000.0f;
        else if (g_fast_line)
            mult = 3.0f;

        float step = party_get_text_step() / (mult * g_speed_tag);
        if (step < 0.0005f)
            step = 0.0005f;
        g_char_timer += dt;

        while (g_char_timer >= step && g_state == DLG_PRINTING)
        {
            g_char_timer -= step;
            char ch = *g_src_ptr;
            if (ch == '\0')
            {
                g_state = DLG_FINISHED;
                g_skip_line = 0;
                g_fast_line = 0;
                g_curd_timer = 0.0f;
                if (n->opt_count > 0 && g_line_count - g_top_line >= MAX_LINES && g_top_line + MAX_LINES - 1 < g_line_count)
                {
                    append_char_wrapped('\n');
                }
                break;
            }
            ++g_src_ptr;
            if (ch == 0x01) /* TOK_WAIT */
            {
                g_state = DLG_WAIT_PAUSE;
                g_skip_line = 0;
                g_fast_line = 0;
                g_curd_timer = 0.0f;
                break;
            }
            if (ch == 0x05) { g_speed_tag = 0.7f; continue; }
            if (ch == 0x06) { g_speed_tag = 2.0f; continue; }
            if (ch == 0x07) { g_speed_tag = 1.0f; continue; }

            append_char_wrapped(ch);
            if ((unsigned char)ch > 0x20 && n->voice_id >= 1 && n->voice_id <= 6)
            {
                if ((g_blip_counter++ & 1) == 0 && !g_skip_line)
                    audio_play_sfx((SfxId)(SFX_VOICE_KID + (n->voice_id - 1)));
            }
        }
        return;
    }

    if (g_state == DLG_WAIT_PAUSE)
    {
        g_curd_timer += dt;
        if (!g_opening_anim && (in->pressed & (PSP_CTRL_CIRCLE | PSP_CTRL_CROSS)))
        {
            audio_play_sfx(SFX_CURSOR);
            g_skip_line = 0;
            g_fast_line = 0;
            g_state = DLG_PRINTING;
        }
        return;
    }

    if (g_state == DLG_FINISHED)
    {
        g_curd_timer += dt;
        if (g_opening_anim)
            return;

        if (n->opt_count > 0)
        {
            int vc = 0;
            for (u8 i = 0; i < n->opt_count; ++i)
                if (!db->options[n->opt_start + i].is_cancel) ++vc;

            if (vc > 0)
            {
                if (in->pressed & PSP_CTRL_RIGHT) { g_cursor_idx = (g_cursor_idx + 1) % vc; audio_play_sfx(SFX_CURSOR); }
                if (in->pressed & PSP_CTRL_LEFT)  { g_cursor_idx = (g_cursor_idx + vc - 1) % vc; audio_play_sfx(SFX_CURSOR); }
                if (in->pressed & PSP_CTRL_DOWN && vc > 3) { g_cursor_idx = (g_cursor_idx + 3) % vc; audio_play_sfx(SFX_CURSOR); }
                if (in->pressed & PSP_CTRL_UP && vc > 3)   { g_cursor_idx = (g_cursor_idx + vc - 3) % vc; audio_play_sfx(SFX_CURSOR); }
            }
            if (in->pressed & PSP_CTRL_CIRCLE)
                advance_after_finish(0);
            else if (in->pressed & PSP_CTRL_CROSS)
                advance_after_finish(1);
        }
        else if (in->pressed & (PSP_CTRL_CIRCLE | PSP_CTRL_CROSS))
        {
            advance_after_finish(0);
        }
    }
}

void dialogue_draw(float anim_time)
{
    const UiAssets *ui = world_get_ui();
    const DialogDb *db = world_get_dialog_db();
    if (g_state == DLG_IDLE || !ui->loaded || !db->loaded || g_cur_node >= db->hdr.node_count)
        return;

    const UiSpriteRect *r_tag = ui_get_sprite(UI_SPR_TAG);
    const UiSpriteRect *r_box = ui_get_sprite(UI_SPR_BOX);
    const UiSpriteRect *r_cur = ui_get_sprite(UI_SPR_CURSOR);
    const UiSpriteRect *r_curd = ui_get_sprite(UI_SPR_CURSOR_DOWN);
    if (!r_tag || !r_box || !r_cur || !r_curd)
        return;

    /* 1. Cinematic Top (18px) & Bottom (28px -> y=152) Letterbox Bars */
    float top_h = (float)BLACK_BAR_TOP_H * g_bars_t;
    float bot_h = (float)BLACK_BAR_BOT_H * g_bars_t;
    if (top_h > 0.01f)
        gfx_draw_rect_f(0.0f, 0.0f, (float)VIRT_WIDTH, top_h, 0xFF000000u);
    if (bot_h > 0.01f)
        gfx_draw_rect_f(0.0f, (float)VIRT_HEIGHT - bot_h, (float)VIRT_WIDTH, bot_h, 0xFF000000u);

    int by = (int)lroundf(g_box_y);
    const DlgNode *n = &db->nodes[g_cur_node];
    const char *speaker = &db->str_pool[n->speaker_off];

    /* 2. Speaker Namebox behind main Dialoguebox */
    if (speaker[0] != '\0')
    {
        int nw = font_measure_width(speaker, -1) + 20;
        if (nw < 42) nw = 42;
        int nx = BOX_X + 8;
        int ny = by + (int)lroundf(g_name_y);
        ui_draw_ninepatch_v(nx, ny, nw, 47,
                            r_tag->u0, r_tag->v0, r_tag->u1, r_tag->v1,
                            14, 15, 15, 14);
        font_draw_text_v(nx + 5, ny + 3, speaker, -1, 0xFFFFFFFFu);
    }

    /* 3. Main Dialogue NinePatch Box */
    ui_draw_ninepatch_v(BOX_X, by, BOX_W, BOX_H,
                        r_box->u0, r_box->v0, r_box->u1, r_box->v1,
                        8, 8, 8, 8);

    /* 4. Text + DippinDots '@' */
    int bullet_x = BOX_X + 8;
    int text_x = BOX_X + 17;
    int text_y = by + 8;
    int step_y = (int)ui->hdr.eb_line_height;
    int end_l = g_top_line + MAX_LINES;
    if (end_l > g_line_count)
        end_l = g_line_count;

    for (int l = g_top_line; l < end_l; ++l)
    {
        int ly = text_y + (l - g_top_line) * step_y;
        if (g_line_bullet[l])
            font_draw_text_v(bullet_x, ly, "@", 1, 0xFFFFFFFFu);
        font_draw_text_v(text_x, ly, g_lines[l], -1, 0xFFFFFFFFu);
    }

    /* 5. Choice Options Grid or Cursor_Down */
    if (g_state == DLG_FINISHED && n->opt_count > 0)
    {
        int vis = 0;
        for (u8 i = 0; i < n->opt_count; ++i)
        {
            const DlgOption *op = &db->options[n->opt_start + i];
            if (op->is_cancel)
                continue;
            int col = vis % 3;
            int row = vis / 3;
            int ox = BOX_X + 52 + col * 72;
            int oy = by + 38 + row * 16;
            const char *lbl = &db->str_pool[op->label_off];
            font_draw_text_v(ox, oy, lbl, -1, 0xFFFFFFFFu);
            if (vis == g_cursor_idx)
            {
                int cf = ((int)(anim_time * 5.0f)) % 4;
                if (cf == 3) cf = 1;
                u16 cu0 = (u16)(r_cur->u0 + cf * 8);
                ui_draw_sprite_v(ox - 9, oy + 1, 8, 8, cu0, r_cur->v0, (u16)(cu0 + 8), r_cur->v1);
            }
            ++vis;
        }
    }
    else if (g_state == DLG_WAIT_PAUSE || (g_state == DLG_FINISHED && n->opt_count == 0))
    {
        int cf = ((int)(g_curd_timer * 5.0f)) % 4;
        if (cf == 3) cf = 1;
        u16 cdu0 = (u16)(r_curd->u0 + cf * 8);
        ui_draw_sprite_v(BOX_X + 245, by + 49, 8, 8, cdu0, r_curd->v0, (u16)(cdu0 + 8), r_curd->v1);
    }
}

s16 dialogue_find_id(const char *name)
{
    const DialogDb *db = world_get_dialog_db();
    if (!db->loaded || !name || !name[0]) return -1;
    for (u16 i = 0; i < db->hdr.dialog_count; ++i)
    {
        if (strcmp(&db->str_pool[db->entries[i].name_off], name) == 0)
            return (s16)i;
    }
    return -1;
}