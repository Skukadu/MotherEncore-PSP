#include "player/player.h"
#include "core/audio.h"
#include "ui/dialogue.h"
#include "world/collision.h"
#include "world/world_load.h"
#include "world/world_render.h"
#include "ui/menu.h"

#include <math.h>
#include <string.h>

#define PLAYER_WALK_SPEED 60.0f
#define PLAYER_RUN_SPEED  120.0f
#define MAX_DOORS         256
#define OPENABLE_CLOSE_DELAY 0.30f

typedef enum
{
    FADE_NONE = 0,
    FADE_OUT  = 1,
    FADE_IN   = 2
} FadeState;

static u8 g_door_was_inside[MAX_DOORS];
static FadeState g_fade_state = FADE_NONE;
static float g_fade_alpha = 0.0f;
static WorldDoor g_pending_door;

static int vec_to_dir8(float dx, float dy)
{
    int sx = (dx > 0.25f) ? 1 : ((dx < -0.25f) ? -1 : 0);
    int sy = (dy > 0.25f) ? 1 : ((dy < -0.25f) ? -1 : 0);

    if (sx == 0 && sy > 0) return 0;
    if (sx < 0 && sy == 0) return 1;
    if (sx > 0 && sy == 0) return 2;
    if (sx == 0 && sy < 0) return 3;
    if (sx < 0 && sy > 0)  return 4;
    if (sx > 0 && sy > 0)  return 5;
    if (sx < 0 && sy < 0)  return 6;
    return 7;
}

static void sync_door_overlap_state(const PlayerState *p, WorldMap *m)
{
    memset(g_door_was_inside, 0, sizeof(g_door_was_inside));
    for (u16 i = 0; i < m->hdr.door_count && i < MAX_DOORS; ++i)
    {
        if (collision_player_overlaps_door(p, &m->doors[i]))
            g_door_was_inside[i] = 1;
    }
    if (m->openable_state && m->openable_timer)
    {
        for (u16 i = 0; i < m->hdr.openable_count; ++i)
        {
            const WorldOpenable *o = &m->openables[i];
            m->openable_state[i] = (!o->locked && collision_player_overlaps_openable(p, o)) ? 1 : 0;
            m->openable_timer[i] = 0.0f;
        }
    }
    m->need_door_sync = 0;
}

static void update_openables(const PlayerState *p, WorldMap *m, float dt)
{
    if (!m->openable_state || !m->openable_timer)
        return;

    for (u16 i = 0; i < m->hdr.openable_count; ++i)
    {
        const WorldOpenable *o = &m->openables[i];
        if (o->locked)
            continue;

        int inside = collision_player_overlaps_openable(p, o);
        u8 st = m->openable_state[i];

        if (st == 0)
        {
            if (inside)
            {
                m->openable_state[i] = 1;
                m->openable_timer[i] = 0.0f;
                audio_play_sfx(SFX_DOOR_OPEN);
            }
        }
        else if (st == 1)
        {
            if (!inside)
            {
                m->openable_state[i] = 2;
                m->openable_timer[i] = OPENABLE_CLOSE_DELAY;
            }
        }
        else /* st == 2: 0.3s one-shot countdown before closing */
        {
            m->openable_timer[i] -= dt;
            if (m->openable_timer[i] <= 0.0f)
            {
                m->openable_timer[i] = 0.0f;
                if (inside)
                {
                    m->openable_state[i] = 1;
                }
                else
                {
                    m->openable_state[i] = 0;
                    audio_play_sfx(SFX_DOOR_CLOSE);
                }
            }
        }
    }
}

void player_init(PlayerState *p)
{
    memset(p, 0, sizeof(*p));
    world_get_spawn(&p->x, &p->y);
    memset(g_door_was_inside, 0, sizeof(g_door_was_inside));
    g_fade_state = FADE_NONE;
    g_fade_alpha = 0.0f;
    memset(&g_pending_door, 0, sizeof(g_pending_door));
}

void player_update(PlayerState *p, WorldMap *m, float move_x, float move_y, int running, int noclip, float dt)
{
    if (!m->loaded)
        return;

    if (m->need_door_sync)
        sync_door_overlap_state(p, m);

    if (dialogue_is_active() || menu_is_active())
    {
        audio_set_footstep(0, m->hdr.default_surface);
        p->was_diag = 0;
        if (p->anim_state != 0)
        {
            p->anim_state = 0;
            p->frame_idx = 0;
            p->frame_timer = 0.0f;
        }
        return;
    }

    if (g_fade_state == FADE_OUT)
    {
        audio_set_footstep(0, m->hdr.default_surface);
        g_fade_alpha += dt * 4.5f;
        if (g_fade_alpha >= 1.0f)
        {
            g_fade_alpha = 1.0f;
            if (!g_pending_door.is_same_map && g_pending_door.target_map[0] != '\0')
            {
                if (world_load_map(g_pending_door.target_map) == 0)
                {
                    p->x = (float)g_pending_door.dest_x;
                    p->y = (float)g_pending_door.dest_y;
                }
            }
            else
            {
                p->x = (float)g_pending_door.dest_x;
                p->y = (float)g_pending_door.dest_y;
            }
            if (g_pending_door.dir >= 0 && g_pending_door.dir <= 3)
                p->dir = g_pending_door.dir;
            p->anim_state = 0;
            p->frame_idx = 0;
            p->frame_timer = 0.0f;
            p->was_diag = 0;
            sync_door_overlap_state(p, m);
            g_fade_state = FADE_IN;
        }
        return;
    }

    if (g_fade_state == FADE_IN)
    {
        audio_set_footstep(0, m->hdr.default_surface);
        g_fade_alpha -= dt * 4.5f;
        if (g_fade_alpha <= 0.0f)
        {
            g_fade_alpha = 0.0f;
            g_fade_state = FADE_NONE;
            if (g_pending_door.sfx_exit)
                audio_play_sfx(SFX_DOOR_CLOSE);
        }
        return;
    }

    if (move_x > 1.0f) move_x = 1.0f;
    if (move_x < -1.0f) move_x = -1.0f;
    if (move_y > 1.0f) move_y = 1.0f;
    if (move_y < -1.0f) move_y = -1.0f;

    float old_x = p->x, old_y = p->y;
    const WorldThreadmill *active_tm = noclip ? NULL : collision_find_threadmill(m, p->x, p->y);

    if (active_tm != NULL)
    {
        p->was_diag = 0;
        p->x += ((float)active_tm->vel_x_x100 * 0.01f) * dt;
        p->y += ((float)active_tm->vel_y_x100 * 0.01f) * dt;
        collision_resolve_player(m, &p->x, &p->y, old_x, old_y);
        if (active_tm->dir >= 0 && active_tm->dir <= 3)
            p->dir = active_tm->dir;
        if (p->anim_state != 0)
        {
            p->anim_state = 0;
            p->frame_idx = 0;
            p->frame_timer = 0.0f;
        }
        audio_set_footstep(0, m->hdr.default_surface);
    }
    else
    {
        int moving = (fabsf(move_x) > 0.15f || fabsf(move_y) > 0.15f);
        if (moving)
        {
            int is_diag45 = (fabsf(move_x) > 0.25f && fabsf(move_y) > 0.25f &&
                             fabsf(fabsf(move_x) - fabsf(move_y)) < 0.08f);
            if (is_diag45)
            {
                move_x = (move_x >= 0.0f) ? 1.0f : -1.0f;
                move_y = (move_y >= 0.0f) ? 1.0f : -1.0f;
                if (!p->was_diag)
                {
                    p->x = (float)lroundf(p->x * 1.5f) / 1.5f;
                    p->y = (float)lroundf(p->y * 1.5f) / 1.5f;
                }
            }
            p->was_diag = is_diag45;

            float speed = running ? PLAYER_RUN_SPEED : PLAYER_WALK_SPEED;
            p->x += move_x * speed * dt;
            p->y += move_y * speed * dt;

            if (m->is_podunk)
            {
                if ((p->x >= 2988.0f && p->x <= 3128.0f && p->y >= -1824.0f && p->y <= -1808.0f) ||
                    (p->x >= 3179.0f && p->x <= 3259.0f && p->y >= -1457.0f && p->y <= -1441.0f))
                {
                    m->bridge_under = 1;
                }
                else if ((p->x >= 2992.0f && p->x <= 3132.0f && p->y >= -1864.0f && p->y <= -1848.0f) ||
                         p->y > -1100.0f || p->x < 2600.0f || p->x > 3450.0f)
                {
                    m->bridge_under = 0;
                }
            }

            if (!noclip)
                collision_resolve_player(m, &p->x, &p->y, old_x, old_y);

            p->dir = vec_to_dir8(move_x, move_y);
            int next_state = running ? 2 : 1;
            if (p->anim_state != next_state)
            {
                p->anim_state = next_state;
                p->frame_idx = 0;
                p->frame_timer = 0.0f;
            }
        }
        else
        {
            p->was_diag = 0;
            if (p->anim_state != 0)
            {
                p->anim_state = 0;
                p->frame_idx = 0;
                p->frame_timer = 0.0f;
            }
        }

        int surf = collision_find_surface(m, p->x, p->y);
        int moved_dist = (fabsf(p->x - old_x) > 0.05f || fabsf(p->y - old_y) > 0.05f);
        audio_set_footstep(moving && running && moved_dist, surf);
    }

    update_openables(p, m, dt);

    for (u16 i = 0; i < m->hdr.door_count && i < MAX_DOORS; ++i)
    {
        const WorldDoor *d = &m->doors[i];
        int inside = collision_player_overlaps_door(p, d);
        if (!inside)
        {
            g_door_was_inside[i] = 0;
        }
        else if (!g_door_was_inside[i] && g_fade_state == FADE_NONE)
        {
            g_door_was_inside[i] = 1;
            g_pending_door = *d;
            g_fade_state = FADE_OUT;
            g_fade_alpha = 0.0f;
            audio_set_footstep(0, m->hdr.default_surface);
            if (d->sfx_enter == 1)      audio_play_sfx(SFX_DOOR_OPEN);
            else if (d->sfx_enter == 2) audio_play_sfx(SFX_STAIRS_UP);
            else if (d->sfx_enter == 3) audio_play_sfx(SFX_STAIRS_DOWN);
            break;
        }
    }

    const NintenAssets *nint = world_get_ninten();
    if (nint->anim_count > 0)
    {
        int a_idx = p->anim_state;
        if (a_idx >= 3 || a_idx >= (int)nint->anim_count)
            a_idx = 0;
        const WorldAnim *anim = &nint->anims[a_idx];
        int d = p->dir & 7;
        int dlen = (int)anim->dir_len[d];
        if (dlen > 0)
        {
            if (p->frame_idx >= dlen)
                p->frame_idx = 0;
            float dur_s = (float)anim->dur_ms[d][p->frame_idx] / 1000.0f;
            if (dur_s <= 0.01f)
                dur_s = 0.15f;
            p->frame_timer += dt;
            if (p->frame_timer >= dur_s)
            {
                p->frame_timer -= dur_s;
                p->frame_idx = (p->frame_idx + 1) % dlen;
            }
        }
    }
}

void player_submit_ysort(const PlayerState *p, float cam_xf, float cam_yf)
{
    const NintenAssets *nint = world_get_ninten();
    s16 sort_y = (s16)lroundf(p->y);

    if (nint->anim_count > 3)
    {
        u16 sh_sid = nint->anims[3].frames[0][0];
        if (sh_sid < nint->sprite_count)
        {
            const WorldSpriteFrame *sh = &nint->sprites[sh_sid];
            s16 x0 = (s16)lroundf((p->x + (float)sh->off_x - cam_xf) * 1.5f);
            s16 y0 = (s16)(1 + lroundf((p->y + (float)sh->off_y - cam_yf) * 1.5f));
            world_render_push_ysort(
                sort_y,
                x0, y0,
                (s16)(x0 + scale15_floor(sh->w)),
                (s16)(y0 + scale15_floor(sh->h)),
                sh->u0, sh->v0, sh->u1, sh->v1,
                0xFFFFFFFEu, 0, 1, 1
            );
        }
    }

    if (nint->anim_count > 0)
    {
        int a_idx = p->anim_state;
        if (a_idx >= 3 || a_idx >= (int)nint->anim_count)
            a_idx = 0;
        const WorldAnim *anim = &nint->anims[a_idx];
        int d = p->dir & 7;
        int fi = (anim->dir_len[d] > 0) ? (p->frame_idx % anim->dir_len[d]) : 0;
        u16 sid = anim->frames[d][fi];

        if (sid < nint->sprite_count)
        {
            const WorldSpriteFrame *sf = &nint->sprites[sid];
            s16 x0 = (s16)lroundf((p->x + (float)sf->off_x - cam_xf) * 1.5f);
            s16 y0 = (s16)(1 + lroundf((p->y + (float)sf->off_y - cam_yf) * 1.5f));
            world_render_push_ysort(
                sort_y,
                x0, y0,
                (s16)(x0 + scale15_floor(sf->w)),
                (s16)(y0 + scale15_floor(sf->h)),
                sf->u0, sf->v0, sf->u1, sf->v1,
                0xFFFFFFFFu, 0, 0, 1
            );
        }
    }
}

float player_get_fade_alpha(void)
{
    return (g_fade_state != FADE_NONE) ? g_fade_alpha : 0.0f;
}