#include "world/npc.h"
#include "core/audio.h"
#include "core/gfx.h"
#include "ui/dialogue.h"
#include "world/camera.h"
#include "world/collision.h"
#include "ui/font.h"
#include "world/world_load.h"
#include "world/world_render.h"
#include "game/party.h"
#include "ui/menu.h"

#include <math.h>
#include <psprtc.h>
#include <string.h>

#define MAX_RUNTIME_NPCS 128
#define MAX_RUNTIME_PRESENTS 64

typedef struct
{
    float x, y;
    float target_x, target_y;
    float wander_timer;
    float frame_timer;
    u8 dir;
    u8 anim_kind; /* 0=idle, 1=walk, 2=talk */
    u8 frame_idx;
    u8 moving;
} NpcRuntime;

typedef struct {
    u8 anim_mode; /* 0=idle (closed/opened per flag), 1=opening (0->4), 2=closing (4->0) */
    u8 frame;
    float timer;
    u8 revert_after_dlg;
} PresentRuntime;

typedef enum
{
    PROMPT_HIDDEN = 0,
    PROMPT_SHOW,
    PROMPT_FLOAT,
    PROMPT_HIDE,
    PROMPT_PRESS
} PromptAnimState;

static NpcRuntime g_npc_rt[MAX_RUNTIME_NPCS];
static PresentRuntime g_pres_rt[MAX_RUNTIME_PRESENTS];
static u32 g_rng_state = 0x19890727u;

static int g_prompt_kind = 0; /* 0=none, 1=npc, 2=interact */
static int g_prompt_idx = -1;

static PromptAnimState g_prompt_anim = PROMPT_HIDDEN;
static float g_prompt_timer = 0.0f;
static int g_prompt_px = 0;
static int g_prompt_py = 0;
static float g_cur_arrow_dy = -6.0f;
static float g_cur_icon_dy = -16.0f;
static float g_cur_alpha = 0.0f;
static float g_hide_arrow_dy = -6.0f;
static float g_hide_icon_dy = -16.0f;
static float g_hide_alpha = 1.0f;

static u32 npc_rand_u32(void)
{
    u32 x = g_rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    g_rng_state = (x != 0u) ? x : 0x19890727u;
    return g_rng_state;
}

static float npc_rand_range(float lo, float hi)
{
    float u = (float)(npc_rand_u32() & 0xFFFFu) / 65535.0f;
    return lo + (hi - lo) * u;
}

static int vec_to_dir4(float dx, float dy)
{
    if (fabsf(dy) >= fabsf(dx))
        return (dy >= 0.0f) ? 0 : 3;
    return (dx < 0.0f) ? 1 : 2;
}

static int vec_to_dir2(float dx)
{
    return (dx < 0.0f) ? 0 : 1;
}

static s16 pick_dialog_id(s16 base_id, const s16 alt_f[4], const s16 alt_d[4])
{
    s16 res = base_id;
    for (int i = 0; i < 4; ++i)
    {
        if (alt_f[i] >= 0 && alt_d[i] >= 0 && dialogue_get_flag(alt_f[i]))
            res = alt_d[i];
    }
    return res;
}

int npc_is_active(const WorldNpc *npc)
{
    if (npc->appear_flag >= 0 && !dialogue_get_flag(npc->appear_flag))
        return 0;
    if (npc->disappear_flag >= 0 && dialogue_get_flag(npc->disappear_flag))
        return 0;
    return 1;
}

int interact_is_active(const WorldInteract *it)
{
    if (it->appear_flag >= 0 && !dialogue_get_flag(it->appear_flag))
        return 0;
    if (it->disappear_flag >= 0 && dialogue_get_flag(it->disappear_flag))
        return 0;
    return 1;
}

int present_is_active(const WorldPresent *pr)
{
    if (pr->appear_flag >= 0 && !dialogue_get_flag(pr->appear_flag))
        return 0;
    if (pr->disappear_flag >= 0 && dialogue_get_flag(pr->disappear_flag))
        return 0;
    return 1;
}

void npc_get_live_pos(const WorldMap *m, int idx, float *out_x, float *out_y)
{
    if (idx >= 0 && idx < MAX_RUNTIME_NPCS && idx < (int)m->hdr.npc_count)
    {
        *out_x = g_npc_rt[idx].x;
        *out_y = g_npc_rt[idx].y;
    }
    else if (idx >= 0 && idx < (int)m->hdr.npc_count)
    {
        *out_x = (float)m->npcs[idx].x;
        *out_y = (float)m->npcs[idx].y;
    }
    else
    {
        *out_x = 0.0f;
        *out_y = 0.0f;
    }
}

void npc_reset_runtime(const WorldMap *m)
{
    u64 tick = 0;
    sceRtcGetCurrentTick(&tick);
    if ((u32)tick != 0u)
        g_rng_state ^= (u32)tick;

    memset(g_npc_rt, 0, sizeof(g_npc_rt));
    memset(g_pres_rt, 0, sizeof(g_pres_rt));
    for (u16 i = 0; i < m->hdr.present_count && i < MAX_RUNTIME_PRESENTS; ++i)
    {
        g_pres_rt[i].frame = dialogue_get_flag(m->presents[i].flag_id) ? 4 : 0;
    }
    g_prompt_kind = 0;
    g_prompt_idx = -1;
    g_prompt_anim = PROMPT_HIDDEN;
    g_prompt_timer = 0.0f;
    g_cur_alpha = 0.0f;

    for (u16 i = 0; i < m->hdr.npc_count && i < MAX_RUNTIME_NPCS; ++i)
    {
        const WorldNpc *npc = &m->npcs[i];
        float wf = (npc->walk_freq_x10 > 0) ? ((float)npc->walk_freq_x10 * 0.1f) : 2.0f;
        g_npc_rt[i].x = (float)npc->x;
        g_npc_rt[i].y = (float)npc->y;
        g_npc_rt[i].target_x = (float)npc->x;
        g_npc_rt[i].target_y = (float)npc->y;
        g_npc_rt[i].wander_timer = npc_rand_range(0.1f, wf);
        g_npc_rt[i].dir = npc->dir;
    }
}

static void find_best_interact(const WorldMap *m, const PlayerState *p, int *out_kind, int *out_idx)
{
    *out_kind = 0;
    *out_idx = -1;

    float px0 = p->x - 10.0f, px1 = p->x + 10.0f;
    float py0 = p->y - 2.0f,  py1 = p->y + 12.0f;
    float best_d2 = 1e9f;

    for (u16 i = 0; i < m->hdr.npc_count && i < MAX_RUNTIME_NPCS; ++i)
    {
        const WorldNpc *npc = &m->npcs[i];
        if (!npc_is_active(npc) || npc->dialog_id < 0)
            continue;

        const NpcRuntime *rt = &g_npc_rt[i];
        float off_x = rt->x - (float)npc->x;
        float off_y = rt->y - (float)npc->y;

        if (px1 <= (float)npc->int_x0 + off_x || px0 >= (float)npc->int_x1 + off_x ||
            py1 <= (float)npc->int_y0 + off_y || py0 >= (float)npc->int_y1 + off_y)
            continue;
        float dx = p->x - rt->x;
        float dy = p->y - rt->y;
        float d2 = dx * dx + dy * dy;
        if (d2 < best_d2)
        {
            best_d2 = d2;
            *out_kind = 1;
            *out_idx = (int)i;
        }
    }

    for (u16 i = 0; i < m->hdr.interact_count; ++i)
    {
        const WorldInteract *it = &m->interacts[i];
        if (!interact_is_active(it) || it->dialog_id < 0)
            continue;
        if (px1 <= (float)it->x0 || px0 >= (float)it->x1 ||
            py1 <= (float)it->y0 || py0 >= (float)it->y1)
            continue;
        float cx = ((float)it->x0 + (float)it->x1) * 0.5f;
        float cy = ((float)it->y0 + (float)it->y1) * 0.5f;
        float d2 = (p->x - cx) * (p->x - cx) + (p->y - cy) * (p->y - cy);
        if (d2 < best_d2)
        {
            best_d2 = d2;
            *out_kind = 2;
            *out_idx = (int)i;
        }
    }

    for (u16 i = 0; i < m->hdr.present_count && i < MAX_RUNTIME_PRESENTS; ++i)
    {
        const WorldPresent *pr = &m->presents[i];
        if (!present_is_active(pr)) continue;
        if (px1 <= (float)pr->int_x0 || px0 >= (float)pr->int_x1 ||
            py1 <= (float)pr->int_y0 || py0 >= (float)pr->int_y1)
            continue;
        float d2 = (p->x - (float)pr->x) * (p->x - (float)pr->x) + (p->y - (float)pr->y) * (p->y - (float)pr->y);
        if (d2 < best_d2)
        {
            best_d2 = d2;
            *out_kind = 3;
            *out_idx = (int)i;
        }
    }
}

static void eval_prompt_anim(float *out_arr_dy, float *out_arr_a,
                             float *out_icon_dy, float *out_icon_a, float *out_white)
{
    float arr_dy = -6.0f, arr_a = 1.0f;
    float ico_dy = -16.0f, ico_a = 1.0f;
    float white = 0.0f;

    if (g_prompt_anim == PROMPT_SHOW)
    {
        float t = g_prompt_timer;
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
    else if (g_prompt_anim == PROMPT_FLOAT)
    {
        arr_dy = -6.0f + (float)lroundf((0.5f - 0.5f * cosf(g_prompt_timer * 6.2831853f)) * -3.0f);
        ico_dy = -15.0f + (float)lroundf((0.5f - 0.5f * cosf((g_prompt_timer - 0.166667f) * 6.2831853f)) * -4.0f);
    }
    else if (g_prompt_anim == PROMPT_HIDE)
    {
        float u = g_prompt_timer / 0.083333f;
        if (u > 1.0f) u = 1.0f;
        arr_dy = g_hide_arrow_dy;
        ico_dy = g_hide_icon_dy;
        arr_a = g_hide_alpha * (1.0f - powf(u, 2.5f));
        ico_a = arr_a;
    }
    else if (g_prompt_anim == PROMPT_PRESS)
    {
        float t = g_prompt_timer;
        if (t < 0.083333f)
        {
            arr_dy = -9.0f;
            ico_dy = -22.0f + 6.0f * (t / 0.083333f);
            white = t / 0.083333f;
        }
        else if (t < 0.166667f)
        {
            float v = (t - 0.083333f) / 0.083334f;
            arr_dy = -9.0f + 5.0f * v;
            ico_dy = -16.0f + 6.0f * v;
            white = 1.0f;
        }
        else
        {
            float v = (t - 0.166667f) / 0.083333f;
            if (v > 1.0f) v = 1.0f;
            arr_dy = -4.0f - 4.0f * v;
            ico_dy = -10.0f - 4.0f * v;
            white = 1.0f;
            arr_a = 1.0f - powf(v, 3.0f);
            if (arr_a < 0.0f) arr_a = 0.0f;
        }
        ico_a = arr_a;
    }
    else
    {
        arr_a = 0.0f;
        ico_a = 0.0f;
    }

    *out_arr_dy = arr_dy;
    *out_arr_a = arr_a;
    *out_icon_dy = ico_dy;
    *out_icon_a = ico_a;
    *out_white = white;
}

void npc_update_all(const WorldMap *m, const PlayerState *p, float dt)
{
    if (!m->loaded)
        return;

    float cam_xf = 0.0f, cam_yf = 0.0f;
    camera_compute(m, p->x, p->y, &cam_xf, &cam_yf);

    int dlg_active = dialogue_is_active();
    int menu_active = menu_is_active();
    int paused = dlg_active || menu_active || (player_get_fade_alpha() > 0.01f);
    int talking_idx = dlg_active ? dialogue_get_talker_npc() : -1;
    int talking_anim = dialogue_is_talking_anim();

    for (u16 i = 0; i < m->hdr.npc_count && i < MAX_RUNTIME_NPCS; ++i)
    {
        const WorldNpc *npc = &m->npcs[i];
        if (!npc_is_active(npc))
            continue;

        NpcRuntime *rt = &g_npc_rt[i];
        int is_talker = ((int)i == talking_idx);
        int want_talk = (is_talker && talking_anim && npc->talk_anim != 0xFFFF);

        float ldx = p->x - rt->x;
        float ldy = (p->y + 6.0f) - (rt->y + 9.0f);
        int is_looking = (npc->staring && !dlg_active && !menu_active && (ldx * ldx + ldy * ldy <= 44.0f * 44.0f));
        int player_nearby = !(p->x + 6.0f <= rt->x - 13.0f || p->x - 7.0f >= rt->x + 12.0f ||
                              p->y + 9.0f <= rt->y - 2.0f  || p->y + 3.0f >= rt->y + 14.0f);

        int on_screen = (rt->x >= cam_xf - 24.0f && rt->x <= cam_xf + (float)VIRT_WIDTH + 24.0f &&
                         rt->y >= cam_yf - 32.0f && rt->y <= cam_yf + (float)VIRT_HEIGHT + 32.0f);

        int want_walk = 0;

        if (npc->wander && !paused)
        {
            float spd = (npc->speed > 0) ? (float)npc->speed : 64.0f;
            float wf = (npc->walk_freq_x10 > 0) ? ((float)npc->walk_freq_x10 * 0.1f) : 2.0f;

            if (!is_talker && !is_looking && !player_nearby && rt->moving)
            {
                float tx_d = rt->target_x - rt->x;
                float ty_d = rt->target_y - rt->y;
                float diff = fmaxf(ceilf(spd * dt), 1.0f);

                if (fabsf(tx_d) > diff || fabsf(ty_d) > diff)
                {
                    float len = sqrtf(tx_d * tx_d + ty_d * ty_d);
                    if (len > 0.001f)
                    {
                        float vx = tx_d / len;
                        float vy = ty_d / len;
                        float old_x = rt->x;
                        float old_y = rt->y;

                        rt->x += vx * spd * dt;
                        rt->y += vy * spd * dt;
                        collision_resolve_npc(m, p, (int)i, &rt->x, &rt->y, old_x, old_y);

                        rt->dir = (npc->dir_count == 2) ? (u8)vec_to_dir2(vx) : (u8)vec_to_dir4(vx, vy);
                        float moved = fabsf(rt->x - old_x) + fabsf(rt->y - old_y);
                        if (moved > 0.25f * spd * dt)
                        {
                            want_walk = 1;
                        }
                        else
                        {
                            rt->moving = 0;
                            rt->x = (float)lroundf(rt->x);
                            rt->y = (float)lroundf(rt->y);
                            rt->target_x = rt->x;
                            rt->target_y = rt->y;
                        }
                    }
                    else
                    {
                        rt->moving = 0;
                    }
                }
                else
                {
                    rt->moving = 0;
                    rt->x = (float)lroundf(rt->x);
                    rt->y = (float)lroundf(rt->y);
                    rt->target_x = rt->x;
                    rt->target_y = rt->y;
                }
            }
            else if (rt->moving)
            {
                rt->moving = 0;
                rt->x = (float)lroundf(rt->x);
                rt->y = (float)lroundf(rt->y);
                rt->target_x = rt->x;
                rt->target_y = rt->y;
            }

            if (!rt->moving && !is_talker && !is_looking && !player_nearby && on_screen)
            {
                rt->wander_timer -= dt;
                if (rt->wander_timer <= 0.0f)
                {
                    for (int tries = 0; tries < 8; ++tries)
                    {
                        float cx = rt->x;
                        float cy = rt->y;
                        if ((npc_rand_u32() & 1u) != 0u)
                            cx = (float)lroundf(npc_rand_range((float)npc->x - 22.0f, (float)npc->x + 22.0f));
                        else
                            cy = (float)lroundf(npc_rand_range((float)npc->y - 22.0f, (float)npc->y + 22.0f));

                        if (fabsf(cx - rt->x) > 8.0f || fabsf(cy - rt->y) > 8.0f)
                        {
                            if (collision_npc_path_clear(m, p, (int)i, rt->x, rt->y, cx, cy))
                            {
                                rt->target_x = cx;
                                rt->target_y = cy;
                                rt->moving = 1;
                                rt->dir = (npc->dir_count == 2)
                                              ? (u8)vec_to_dir2(cx - rt->x)
                                              : (u8)vec_to_dir4(cx - rt->x, cy - rt->y);
                                break;
                            }
                        }
                    }
                    float lo_w = wf - 0.5f;
                    if (lo_w < 0.25f) lo_w = 0.25f;
                    rt->wander_timer = npc_rand_range(lo_w, wf + 0.5f);
                }
            }
        }
        else if (rt->moving)
        {
            rt->moving = 0;
            rt->x = (float)lroundf(rt->x);
            rt->y = (float)lroundf(rt->y);
            rt->target_x = rt->x;
            rt->target_y = rt->y;
        }

        if (is_looking && !want_walk)
        {
            rt->dir = (npc->dir_count == 2) ? (u8)vec_to_dir2(p->x - rt->x)
                                            : (u8)vec_to_dir4(p->x - rt->x, p->y - rt->y);
        }

        if (want_talk)
        {
            if (rt->anim_kind != 2)
            {
                rt->anim_kind = 2;
                rt->frame_idx = 0;
                rt->frame_timer = 0.0f;
            }
        }
        else if (rt->anim_kind == 2)
        {
            if (npc->talk_anim < m->hdr.npc_anim_count)
            {
                const WorldAnim *tanim = &m->npc_anims[npc->talk_anim];
                int td = (npc->dir_count > 1) ? (rt->dir % npc->dir_count) : 0;
                if (td > 7) td = 0;
                if (tanim->dir_len[td] <= 1)
                {
                    rt->anim_kind = (want_walk && npc->walk_anim < m->hdr.npc_anim_count) ? 1 : 0;
                    rt->frame_idx = 0;
                    rt->frame_timer = 0.0f;
                }
            }
            else
            {
                rt->anim_kind = (want_walk && npc->walk_anim < m->hdr.npc_anim_count) ? 1 : 0;
                rt->frame_idx = 0;
                rt->frame_timer = 0.0f;
            }
        }
        else
        {
            u8 next_kind = (want_walk && npc->walk_anim < m->hdr.npc_anim_count) ? 1 : 0;
            if (rt->anim_kind != next_kind)
            {
                rt->anim_kind = next_kind;
                rt->frame_idx = 0;
                rt->frame_timer = 0.0f;
            }
        }

        u16 aid = npc->idle_anim;
        if (rt->anim_kind == 2 && npc->talk_anim < m->hdr.npc_anim_count)
            aid = npc->talk_anim;
        else if (rt->anim_kind == 1 && npc->walk_anim < m->hdr.npc_anim_count)
            aid = npc->walk_anim;

        if (aid < m->hdr.npc_anim_count)
        {
            const WorldAnim *anim = &m->npc_anims[aid];
            int d = (npc->dir_count > 1) ? (rt->dir % npc->dir_count) : 0;
            if (d > 7) d = 0;
            int dlen = (int)anim->dir_len[d];
            if (dlen > 1)
            {
                if (rt->frame_idx >= dlen) rt->frame_idx = 0;
                float dur_s = (float)anim->dur_ms[d][rt->frame_idx] / 1000.0f;
                if (dur_s <= 0.01f) dur_s = 0.2f;
                rt->frame_timer += dt;
                if (rt->frame_timer >= dur_s)
                {
                    rt->frame_timer -= dur_s;
                    if (rt->anim_kind == 2 && !want_talk && rt->frame_idx + 1 >= dlen)
                    {
                        rt->anim_kind = 0;
                        rt->frame_idx = 0;
                        rt->frame_timer = 0.0f;
                    }
                    else
                    {
                        rt->frame_idx = (rt->frame_idx + 1) % dlen;
                    }
                }
            }
        }
    }

    for (u16 i = 0; i < m->hdr.present_count && i < MAX_RUNTIME_PRESENTS; ++i)
    {
        PresentRuntime *rt = &g_pres_rt[i];
        if (rt->anim_mode == 1)
        {
            rt->timer += dt;
            if (rt->timer >= 0.066667f)
            {
                rt->timer -= 0.066667f;
                if (rt->frame < 4) ++rt->frame;
                else rt->anim_mode = 0;
            }
        }
        else if (rt->anim_mode == 2)
        {
            rt->timer += dt;
            if (rt->timer >= 0.066667f)
            {
                rt->timer -= 0.066667f;
                if (rt->frame > 0) --rt->frame;
                else rt->anim_mode = 0;
            }
        }
        if (rt->revert_after_dlg && !dlg_active)
        {
            rt->revert_after_dlg = 0;
            rt->anim_mode = 2;
            rt->timer = 0.0f;
        }
    }

    if (!dlg_active && !menu_active)
        find_best_interact(m, p, &g_prompt_kind, &g_prompt_idx);
    else
        g_prompt_kind = 0;

    int want_show = (!dlg_active && !menu_active && party_should_show_prompt(g_prompt_kind));

    if (g_prompt_anim == PROMPT_PRESS)
    {
        g_prompt_timer += dt;
        if (g_prompt_timer >= 0.25f)
        {
            g_prompt_anim = PROMPT_HIDDEN;
            g_prompt_timer = 0.0f;
        }
    }
    else if (want_show)
    {
        if (g_prompt_kind == 1 && g_prompt_idx >= 0 && g_prompt_idx < (int)m->hdr.npc_count && g_prompt_idx < MAX_RUNTIME_NPCS)
        {
            const WorldNpc *npc = &m->npcs[g_prompt_idx];
            const NpcRuntime *rt = &g_npc_rt[g_prompt_idx];
            g_prompt_px = npc->prompt_x + ((int)lroundf(rt->x) - (int)npc->x);
            g_prompt_py = npc->prompt_y + ((int)lroundf(rt->y) - (int)npc->y);
        }
        else if (g_prompt_kind == 2 && g_prompt_idx >= 0 && g_prompt_idx < (int)m->hdr.interact_count)
        {
            g_prompt_px = m->interacts[g_prompt_idx].prompt_x;
            g_prompt_py = m->interacts[g_prompt_idx].prompt_y;
        }
        else if (g_prompt_kind == 3 && g_prompt_idx >= 0 && g_prompt_idx < (int)m->hdr.present_count)
        {
            g_prompt_px = m->presents[g_prompt_idx].prompt_x;
            g_prompt_py = m->presents[g_prompt_idx].prompt_y;
        }

        if (g_prompt_anim == PROMPT_HIDDEN || g_prompt_anim == PROMPT_HIDE)
        {
            g_prompt_anim = PROMPT_SHOW;
            g_prompt_timer = 0.0f;
        }
        else
        {
            g_prompt_timer += dt;
            if (g_prompt_anim == PROMPT_SHOW && g_prompt_timer >= 0.333333f)
            {
                g_prompt_anim = PROMPT_FLOAT;
                g_prompt_timer -= 0.333333f;
            }
        }
    }
    else
    {
        if (g_prompt_anim == PROMPT_SHOW || g_prompt_anim == PROMPT_FLOAT)
        {
            g_hide_arrow_dy = g_cur_arrow_dy;
            g_hide_icon_dy = g_cur_icon_dy;
            g_hide_alpha = g_cur_alpha;
            g_prompt_anim = PROMPT_HIDE;
            g_prompt_timer = 0.0f;
        }
        else if (g_prompt_anim == PROMPT_HIDE)
        {
            g_prompt_timer += dt;
            if (g_prompt_timer >= 0.083333f)
            {
                g_prompt_anim = PROMPT_HIDDEN;
                g_prompt_timer = 0.0f;
            }
        }
    }

    float dummy_ico_a = 0.0f, dummy_w = 0.0f;
    eval_prompt_anim(&g_cur_arrow_dy, &g_cur_alpha, &g_cur_icon_dy, &dummy_ico_a, &dummy_w);
}

void npc_draw_pre_below(const WorldMap *m, float cam_xf, float cam_yf)
{
    if (!m->loaded)
        return;

    int cam_sx = (int)lroundf(cam_xf * 1.5f);
    int cam_sy = (int)lroundf(cam_yf * 1.5f);
    int cam_ix = (int)floorf(cam_xf);
    int cam_iy = (int)floorf(cam_yf);

    for (u16 i = 0; i < m->hdr.npc_count && i < MAX_RUNTIME_NPCS; ++i)
    {
        const WorldNpc *npc = &m->npcs[i];
        if (!(npc->no_shadow & 2) || !npc_is_active(npc))
            continue;

        const NpcRuntime *rt = &g_npc_rt[i];
        int rx = (int)lroundf(rt->x);
        int ry = (int)lroundf(rt->y);
        if (rx < cam_ix - 48 || rx > cam_ix + VIRT_WIDTH + 48 ||
            ry < cam_iy - 48 || ry > cam_iy + VIRT_HEIGHT + 48)
            continue;

        if (!(npc->no_shadow & 1))
        {
            const NintenAssets *nint = world_get_ninten();
            if (nint->anim_count > 3)
            {
                u16 sh_sid = nint->anims[3].frames[0][0];
                if (sh_sid < nint->sprite_count)
                {
                    const WorldSpriteFrame *sh = &nint->sprites[sh_sid];
                    GfxQuad q;
                    q.x0 = (s16)(scale15_floor(rx + (int)sh->off_x) - cam_sx);
                    q.y0 = (s16)(1 + scale15_floor(ry + (int)sh->off_y) - cam_sy);
                    q.x1 = (s16)(scale15_floor(rx + (int)sh->off_x + (int)sh->w) - cam_sx);
                    q.y1 = (s16)(1 + scale15_floor(ry + (int)sh->off_y + (int)sh->h) - cam_sy);
                    q.u0 = sh->u0; q.v0 = sh->v0; q.u1 = sh->u1; q.v1 = sh->v1;
                    gfx_set_blend(1);
                    gfx_draw_quad_batch(nint->page.swizzled, nint->page.width, nint->page.height,
                                        nint->page.clut, &q, 1, 0xFFFFFFFFu);
                }
            }
        }

        u16 aid = npc->idle_anim;
        if (rt->anim_kind == 2 && npc->talk_anim < m->hdr.npc_anim_count)
            aid = npc->talk_anim;
        else if (rt->anim_kind == 1 && npc->walk_anim < m->hdr.npc_anim_count)
            aid = npc->walk_anim;

        if (aid < m->hdr.npc_anim_count)
        {
            const WorldAnim *anim = &m->npc_anims[aid];
            int d = (npc->dir_count > 1) ? (rt->dir % npc->dir_count) : 0;
            if (d > 7) d = 0;
            int fi = (anim->dir_len[d] > 0) ? (rt->frame_idx % anim->dir_len[d]) : 0;
            u16 sid = anim->frames[d][fi];
            if (sid < m->hdr.npc_sprite_count)
            {
                const WorldSpriteFrame *sf = &m->npc_sprites[sid];
                if (sf->w > 0 && sf->h > 0 && sf->page < m->hdr.page_count)
                {
                    const PakPage *pg = &m->pages[sf->page];
                    GfxQuad q;
                    q.x0 = (s16)(scale15_floor(rx + (int)sf->off_x) - cam_sx);
                    q.y0 = (s16)(1 + scale15_floor(ry + (int)sf->off_y) - cam_sy);
                    q.x1 = (s16)(scale15_floor(rx + (int)sf->off_x + (int)sf->w) - cam_sx);
                    q.y1 = (s16)(1 + scale15_floor(ry + (int)sf->off_y + (int)sf->h) - cam_sy);
                    q.u0 = sf->u0; q.v0 = sf->v0; q.u1 = sf->u1; q.v1 = sf->v1;
                    gfx_set_blend(0);
                    gfx_draw_quad_batch(pg->swizzled, pg->width, pg->height, pg->clut, &q, 1, 0xFFFFFFFFu);
                }
            }
        }
    }
}

void npc_submit_ysort(const WorldMap *m, float cam_xf, float cam_yf)
{
    if (!m->loaded)
        return;

    int cam_sx = (int)lroundf(cam_xf * 1.5f);
    int cam_sy = (int)lroundf(cam_yf * 1.5f);
    int cam_ix = (int)floorf(cam_xf);
    int cam_iy = (int)floorf(cam_yf);

    for (u16 i = 0; i < m->hdr.npc_count && i < MAX_RUNTIME_NPCS; ++i)
    {
        const WorldNpc *npc = &m->npcs[i];
        if ((npc->no_shadow & 2) || !npc_is_active(npc))
            continue;

        const NpcRuntime *rt = &g_npc_rt[i];
        int rx = (int)lroundf(rt->x);
        int ry = (int)lroundf(rt->y);
        if (rx < cam_ix - 48 || rx > cam_ix + VIRT_WIDTH + 48 ||
            ry < cam_iy - 48 || ry > cam_iy + VIRT_HEIGHT + 48)
            continue;

        s16 sort_y = (s16)ry;

        if (!(npc->no_shadow & 1))
        {
            const NintenAssets *nint = world_get_ninten();
            if (nint->anim_count > 3)
            {
                u16 sh_sid = nint->anims[3].frames[0][0];
                if (sh_sid < nint->sprite_count)
                {
                    const WorldSpriteFrame *sh = &nint->sprites[sh_sid];
                    s16 x0 = (s16)(scale15_floor(rx + (int)sh->off_x) - cam_sx);
                    s16 y0 = (s16)(1 + scale15_floor(ry + (int)sh->off_y) - cam_sy);
                    s16 x1 = (s16)(scale15_floor(rx + (int)sh->off_x + (int)sh->w) - cam_sx);
                    s16 y1 = (s16)(1 + scale15_floor(ry + (int)sh->off_y + (int)sh->h) - cam_sy);
                    world_render_push_ysort(
                        sort_y, x0, y0, x1, y1,
                        sh->u0, sh->v0, sh->u1, sh->v1,
                        0x70000000u + (u32)i * 2u, 0, 1, 1
                    );
                }
            }
        }

        u16 aid = npc->idle_anim;
        if (rt->anim_kind == 2 && npc->talk_anim < m->hdr.npc_anim_count)
            aid = npc->talk_anim;
        else if (rt->anim_kind == 1 && npc->walk_anim < m->hdr.npc_anim_count)
            aid = npc->walk_anim;

        if (aid < m->hdr.npc_anim_count)
        {
            const WorldAnim *anim = &m->npc_anims[aid];
            int d = (npc->dir_count > 1) ? (rt->dir % npc->dir_count) : 0;
            if (d > 7) d = 0;
            int fi = (anim->dir_len[d] > 0) ? (rt->frame_idx % anim->dir_len[d]) : 0;
            u16 sid = anim->frames[d][fi];
            if (sid < m->hdr.npc_sprite_count)
            {
                const WorldSpriteFrame *sf = &m->npc_sprites[sid];
                if (sf->w > 0 && sf->h > 0)
                {
                    s16 x0 = (s16)(scale15_floor(rx + (int)sf->off_x) - cam_sx);
                    s16 y0 = (s16)(1 + scale15_floor(ry + (int)sf->off_y) - cam_sy);
                    s16 x1 = (s16)(scale15_floor(rx + (int)sf->off_x + (int)sf->w) - cam_sx);
                    s16 y1 = (s16)(1 + scale15_floor(ry + (int)sf->off_y + (int)sf->h) - cam_sy);
                    world_render_push_ysort(
                        sort_y, x0, y0, x1, y1,
                        sf->u0, sf->v0, sf->u1, sf->v1,
                        0x70000001u + (u32)i * 2u, sf->page, 0, 0
                    );
                }
            }
        }
    }
}

void npc_draw_prompt(const WorldMap *m, const PlayerState *p, float cam_xf, float cam_yf, float anim_time)
{
    (void)m;
    (void)p;
    (void)anim_time;
    if (g_prompt_anim == PROMPT_HIDDEN)
        return;

    const UiAssets *ui = world_get_ui();
    const UiSpriteRect *r_arr = ui_get_sprite(UI_SPR_PROMPT_ARROW);
    const UiSpriteRect *r_btn = ui_get_sprite(UI_SPR_PROMPT_BTN);
    if (!ui->loaded || !r_arr || !r_btn)
        return;

    float arr_dy = 0.0f, arr_a = 0.0f, ico_dy = 0.0f, ico_a = 0.0f, white = 0.0f;
    eval_prompt_anim(&arr_dy, &arr_a, &ico_dy, &ico_a, &white);

    float base_x = (float)(g_prompt_px - (int)lroundf(cam_xf));
    float base_y = (float)(g_prompt_py - (int)lroundf(cam_yf));
    float snap_arr_y = base_y + (float)lroundf(arr_dy);
    float snap_ico_y = base_y + (float)lroundf(ico_dy);

    u32 w_ch = (u32)lroundf(white * 255.0f);
    if (w_ch > 255u) w_ch = 255u;

    if (arr_a > 0.01f)
    {
        u32 a = (u32)(arr_a * 255.0f);
        if (a > 255u) a = 255u;
        if (w_ch > 0u)
        {
            u32 add_col = (a << 24) | (w_ch << 16) | (w_ch << 8) | w_ch;
            ui_draw_sprite_f_add(base_x - 4.0f, snap_arr_y, 11.0f, 6.0f,
                                 r_arr->u0, r_arr->v0, r_arr->u1, r_arr->v1, add_col);
        }
        else
        {
            ui_draw_sprite_f(base_x - 4.0f, snap_arr_y, 11.0f, 6.0f,
                             r_arr->u0, r_arr->v0, r_arr->u1, r_arr->v1,
                             (a << 24) | 0x00FFFFFFu);
        }
    }

    int pw = (int)(r_btn->u1 - r_btn->u0);
    int ph = (int)(r_btn->v1 - r_btn->v0);
    if (pw > 0 && ph > 0 && ico_a > 0.01f)
    {
        u32 a = (u32)(ico_a * 255.0f);
        if (a > 255u) a = 255u;
        ui_draw_sprite_f(base_x - 0.5f - (float)pw * 0.5f, snap_ico_y,
                         (float)pw, (float)ph,
                         r_btn->u0, r_btn->v0, r_btn->u1, r_btn->v1,
                         (a << 24) | 0x00FFFFFFu);
    }
}

int npc_try_interact(const WorldMap *m, PlayerState *p)
{
    if (!m->loaded || dialogue_is_active() || menu_is_active() || g_prompt_kind == 0 || g_prompt_idx < 0)
        return 0;

    if (g_prompt_kind == 1 && g_prompt_idx < (int)m->hdr.npc_count && g_prompt_idx < MAX_RUNTIME_NPCS)
    {
        const WorldNpc *npc = &m->npcs[g_prompt_idx];
        NpcRuntime *rt = &g_npc_rt[g_prompt_idx];
        s16 did = pick_dialog_id(npc->dialog_id, npc->alt_flag, npc->alt_dialog);
        if (did < 0)
            return 0;

        rt->moving = 0;
        rt->target_x = rt->x;
        rt->target_y = rt->y;

        if (npc->turn_npc)
        {
            float dx = p->x - rt->x;
            float dy = p->y - rt->y;
            rt->dir = (npc->dir_count == 2) ? (u8)vec_to_dir2(dx) : (u8)vec_to_dir4(dx, dy);
        }
        if (npc->turn_player)
            p->dir = vec_to_dir4(rt->x - p->x, rt->y - p->y);

        if (party_should_show_prompt(g_prompt_kind))
        {
            g_prompt_anim = PROMPT_PRESS;
            g_prompt_timer = 0.0f;
        }

        dialogue_start(did, g_prompt_idx);
        return 1;
    }

    if (g_prompt_kind == 2 && g_prompt_idx < (int)m->hdr.interact_count)
    {
        const WorldInteract *it = &m->interacts[g_prompt_idx];
        s16 did = pick_dialog_id(it->dialog_id, it->alt_flag, it->alt_dialog);
        if (did < 0)
            return 0;
        if (it->sfx_id == 1)
            audio_play_sfx(SFX_KNOCK);
        if (it->turn_x || it->turn_y)
        {
            float cx = ((float)it->x0 + (float)it->x1) * 0.5f;
            float cy = ((float)it->y0 + (float)it->y1) * 0.5f;
            float dx = it->turn_x ? (cx - p->x) : 0.0f;
            float dy = it->turn_y ? (cy - p->y) : 0.0f;
            p->dir = vec_to_dir4(dx, dy);
        }

        if (party_should_show_prompt(g_prompt_kind))
        {
            g_prompt_anim = PROMPT_PRESS;
            g_prompt_timer = 0.0f;
        }

        dialogue_start(did, -1);
        return 1;
    }

    if (g_prompt_kind == 3 && g_prompt_idx < (int)m->hdr.present_count && g_prompt_idx < MAX_RUNTIME_PRESENTS)
    {
        const WorldPresent *pr = &m->presents[g_prompt_idx];
        PresentRuntime *rt = &g_pres_rt[g_prompt_idx];
        if (party_should_show_prompt(3))
        {
            g_prompt_anim = PROMPT_PRESS;
            g_prompt_timer = 0.0f;
        }
        p->dir = vec_to_dir4((float)pr->x - p->x, (float)pr->y - p->y);

        if (dialogue_get_flag(pr->flag_id))
        {
            dialogue_start(pr->dlg_empty, -1);
            return 1;
        }

        rt->anim_mode = 1;
        rt->frame = 0;
        rt->timer = 0.0f;
        audio_play_sfx(SFX_GIFT_BOX);

        int item_id = party_find_item_id(pr->item_id);
        int rcv_slot = -1;
        if (item_id >= 0 && party_can_add_item(item_id))
        {
            rcv_slot = party_add_item(item_id);
            dialogue_set_flag(pr->flag_id, 1);
            dialogue_set_item_context((s16)item_id, (rcv_slot >= 0) ? rcv_slot : 0);
            dialogue_start(pr->dlg_check, -1);
        }
        else if (item_id < 0)
        {
            rt->revert_after_dlg = 1;
            dialogue_start(pr->dlg_empty, -1);
        }
        else
        {
            rt->revert_after_dlg = 1;
            dialogue_set_item_context((s16)item_id, 0);
            dialogue_start(pr->dlg_full, -1);
        }
        return 1;
    }
    return 0;
}

void present_submit_ysort(const WorldMap *m, float cam_xf, float cam_yf)
{
    const UiAssets *ui = world_get_ui();
    if (!m->loaded || !ui->loaded) return;
    int cam_sx = (int)lroundf(cam_xf * 1.5f);
    int cam_sy = (int)lroundf(cam_yf * 1.5f);
    int cam_ix = (int)floorf(cam_xf);
    int cam_iy = (int)floorf(cam_yf);

    for (u16 i = 0; i < m->hdr.present_count && i < MAX_RUNTIME_PRESENTS; ++i)
    {
        const WorldPresent *pr = &m->presents[i];
        if (!present_is_active(pr)) continue;
        if ((int)pr->x < cam_ix - 32 || (int)pr->x > cam_ix + VIRT_WIDTH + 32 ||
            (int)pr->y < cam_iy - 32 || (int)pr->y > cam_iy + VIRT_HEIGHT + 32)
            continue;

        UiSpriteId sid = (pr->kind == 1) ? UI_SPR_PRESENT_BLUE
                                         : ((pr->kind == 2) ? UI_SPR_PRESENT_CASE : UI_SPR_PRESENT_RED);
        const UiSpriteRect *sr = ui_get_sprite(sid);
        if (!sr) continue;
        int fw = (int)(sr->u1 - sr->u0) / 5;
        int fh = (int)(sr->v1 - sr->v0);
        int fr = g_pres_rt[i].frame;
        if (fr < 0) fr = 0;
        if (fr > 4) fr = 4;

        int tl_x = (int)pr->x + (int)pr->off_x - (fw / 2);
        int tl_y = (int)pr->y + (int)pr->off_y - (fh / 2);
        s16 x0 = (s16)(scale15_floor(tl_x) - cam_sx);
        s16 y0 = (s16)(1 + scale15_floor(tl_y) - cam_sy);
        s16 x1 = (s16)(scale15_floor(tl_x + fw) - cam_sx);
        s16 y1 = (s16)(1 + scale15_floor(tl_y + fh) - cam_sy);
        u16 u0 = (u16)(sr->u0 + fr * fw);
        world_render_push_ysort(pr->y, x0, y0, x1, y1, u0, sr->v0, (u16)(u0 + fw), sr->v1,
                                0x78000000u + (u32)i, 0, 1, 2);
    }
}