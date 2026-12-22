#include "world/world_render.h"
#include "core/gfx.h"
#include "world/camera.h"
#include "world/collision.h"
#include "world/npc.h"
#include "world/world_load.h"

#include <math.h>
#include <stdlib.h>

#define MAX_BATCH       256
#define MAX_YSORT       4096
#define MAX_BRIDGE_OVER 512

typedef struct
{
    s16 sort_y;
    s16 x0, y0, x1, y1;
    u16 u0, v0, u1, v1;
    u32 order;
    u8 page;
    u8 has_alpha;
    u8 tex_kind;
    u8 pad;
} YSortItem;

static YSortItem g_ysort_items[MAX_YSORT];
static int g_ysort_n = 0;
static GfxQuad g_quad_buf[MAX_BATCH];
static const WorldTile *g_bridge_over_list[MAX_BRIDGE_OVER];

static int cmp_ysort_item(const void *a, const void *b)
{
    const YSortItem *ia = (const YSortItem *)a;
    const YSortItem *ib = (const YSortItem *)b;
    if (ia->sort_y != ib->sort_y)
        return (int)ia->sort_y - (int)ib->sort_y;
    if (ia->order < ib->order)
        return -1;
    if (ia->order > ib->order)
        return 1;
    return 0;
}

static void flush_quads(const WorldMap *m, int page, int tex_kind, int has_alpha, int count)
{
    if (count <= 0)
        return;
    const PakPage *pg = NULL;
    if (tex_kind == 1)
        pg = &world_get_ninten()->page;
    else if (tex_kind == 2)
        pg = &world_get_ui()->page;
    else if (page >= 0 && page < (int)m->hdr.page_count)
        pg = &m->pages[page];
    if (pg == NULL)
        return;
    gfx_set_blend(has_alpha);
    gfx_draw_quad_batch(pg->swizzled, pg->width, pg->height, pg->clut, g_quad_buf, count, 0xFFFFFFFFu);
}

static u32 lower_bound_tile_y(const WorldMap *m, u32 lo, u32 hi, int min_y)
{
    while (lo < hi)
    {
        u32 mid = lo + (hi - lo) / 2u;
        if ((int)m->tiles[mid].y < min_y)
            lo = mid + 1u;
        else
            hi = mid;
    }
    return lo;
}

static void resolve_tile_anim(const WorldMap *m, const WorldTile *t, float anim_time,
                              u16 *u0, u16 *v0, u16 *u1, u16 *v1, u8 *page)
{
    *u0 = t->u0; *v0 = t->v0; *u1 = t->u1; *v1 = t->v1;
    *page = t->page;
    if (t->water_anim > 0 && t->water_anim <= m->hdr.water_anim_count)
    {
        const WorldWaterAnim *wa = &m->water_anims[t->water_anim - 1];
        if (wa->frame_count > 0)
        {
            float fps = (float)wa->fps_x10 * 0.1f;
            int fidx = ((int)(anim_time * fps)) % (int)wa->frame_count;
            const WorldWaterFrame *wf = &wa->frames[fidx];
            *u0 = wf->u0; *v0 = wf->v0; *u1 = wf->u1; *v1 = wf->v1;
            *page = wf->page;
        }
    }
}

void world_render_push_ysort(s16 sort_y, s16 x0, s16 y0, s16 x1, s16 y1,
                             u16 u0, u16 v0, u16 u1, u16 v1,
                             u32 order, u8 page, u8 has_alpha, u8 tex_kind)
{
    if (g_ysort_n >= MAX_YSORT)
        return;
    YSortItem *it = &g_ysort_items[g_ysort_n++];
    it->sort_y = sort_y;
    it->x0 = x0;
    it->y0 = y0;
    it->x1 = x1;
    it->y1 = y1;
    it->u0 = u0;
    it->v0 = v0;
    it->u1 = u1;
    it->v1 = v1;
    it->order = order;
    it->page = page;
    it->has_alpha = has_alpha;
    it->tex_kind = tex_kind;
    it->pad = 0;
}

void world_render_draw(const WorldMap *m, const PlayerState *p, float anim_time,
                       int show_debug_cols, float fade_alpha)
{
    if (!m->loaded)
        return;

    float cam_xf = 0.0f, cam_yf = 0.0f;
    camera_compute(m, p->x, p->y, &cam_xf, &cam_yf);
    int cam_ix = (int)floorf(cam_xf);
    int cam_iy = (int)floorf(cam_yf);
    int cam_sx = (int)lroundf(cam_xf * 1.5f);
    int cam_sy = (int)lroundf(cam_yf * 1.5f);

    int cur_page = -1;
    int cur_tk = -1;
    int cur_alpha = -1;
    int batch_n = 0;
    int bridge_over_n = 0;
    int drew_pre_below = 0;

    /* 1. Ground Pass (layer == 0) */
    for (int s = 0; s < m->sub0_count; ++s)
    {
        u32 start = lower_bound_tile_y(m, m->sub0[s].start, m->sub0[s].end, cam_iy - m->sub0[s].max_h - 2);
        int end_y = cam_iy + VIRT_HEIGHT + 2;

        if (!drew_pre_below && m->sub0[s].start < m->hdr.tile_count &&
            (m->tiles[m->sub0[s].start].flags & 8) != 0)
        {
            flush_quads(m, cur_page, cur_tk, cur_alpha, batch_n);
            if (!drew_pre_below)
                npc_draw_pre_below(m, cam_xf, cam_yf);
            batch_n = 0;
            cur_page = -1;
            cur_tk = -1;
            cur_alpha = -1;
            drew_pre_below = 1;
        }

        for (u32 i = start; i < m->sub0[s].end; ++i)
        {
            const WorldTile *t = &m->tiles[i];
            if ((int)t->y >= end_y)
                break;
            if ((int)t->x + (int)t->w <= cam_ix - 1 || (int)t->x >= cam_ix + VIRT_WIDTH + 1)
                continue;

            int grp = (t->flags >> 1) & 3;
            if (m->is_podunk && m->bridge_under && grp == 1)
            {
                if (bridge_over_n < MAX_BRIDGE_OVER)
                    g_bridge_over_list[bridge_over_n++] = t;
                continue;
            }

            u16 u0, v0, u1, v1;
            u8 page;
            resolve_tile_anim(m, t, anim_time, &u0, &v0, &u1, &v1, &page);

            int ha = t->flags & 1;
            if (batch_n >= MAX_BATCH || (int)page != cur_page || cur_tk != 0 || ha != cur_alpha)
            {
                flush_quads(m, cur_page, cur_tk, cur_alpha, batch_n);
                batch_n = 0;
                cur_page = (int)page;
                cur_tk = 0;
                cur_alpha = ha;
            }
            g_quad_buf[batch_n].x0 = (s16)(t->sx0 - cam_sx);
            g_quad_buf[batch_n].y0 = (s16)(1 + t->sy0 - cam_sy);
            g_quad_buf[batch_n].x1 = (s16)(t->sx1 - cam_sx);
            g_quad_buf[batch_n].y1 = (s16)(1 + t->sy1 - cam_sy);
            g_quad_buf[batch_n].u0 = u0;
            g_quad_buf[batch_n].v0 = v0;
            g_quad_buf[batch_n].u1 = u1;
            g_quad_buf[batch_n].v1 = v1;
            ++batch_n;
        }
    }
    flush_quads(m, cur_page, cur_tk, cur_alpha, batch_n);

    /* 2. Y-Sorted Objects + Openable Doors + NPCs + Ninten (layer == 1) */
    g_ysort_n = 0;
    for (u32 i = m->layer1_start; i < m->layer2_start; ++i)
    {
        const WorldTile *t = &m->tiles[i];
        if ((int)t->x + (int)t->w <= cam_ix - 1 || (int)t->x >= cam_ix + VIRT_WIDTH + 1 ||
            (int)t->y + (int)t->h <= cam_iy - 1 || (int)t->y >= cam_iy + VIRT_HEIGHT + 1)
            continue;

        int grp = (t->flags >> 1) & 3;
        if (m->is_podunk && m->bridge_under && grp == 1)
        {
            if (bridge_over_n < MAX_BRIDGE_OVER)
                g_bridge_over_list[bridge_over_n++] = t;
            continue;
        }
        if (g_ysort_n >= MAX_YSORT)
            break;

        u16 u0, v0, u1, v1;
        u8 page;
        resolve_tile_anim(m, t, anim_time, &u0, &v0, &u1, &v1, &page);

        world_render_push_ysort(
            t->sort_y,
            (s16)(t->sx0 - cam_sx),
            (s16)(1 + t->sy0 - cam_sy),
            (s16)(t->sx1 - cam_sx),
            (s16)(1 + t->sy1 - cam_sy),
            u0, v0, u1, v1,
            t->order, page, t->flags & 1, 0
        );
    }

    for (u16 i = 0; i < m->hdr.openable_count && g_ysort_n < MAX_YSORT; ++i)
    {
        if (m->openable_state[i])
            continue;
        const WorldOpenable *o = &m->openables[i];
        if ((int)o->sx + (int)o->sw <= cam_ix - 1 || (int)o->sx >= cam_ix + VIRT_WIDTH + 1 ||
            (int)o->sy + (int)o->sh <= cam_iy - 1 || (int)o->sy >= cam_iy + VIRT_HEIGHT + 1)
            continue;

        world_render_push_ysort(
            o->sort_y,
            (s16)(scale15_floor(o->sx) - cam_sx),
            (s16)(1 + scale15_floor(o->sy) - cam_sy),
            (s16)(scale15_floor((int)o->sx + (int)o->sw) - cam_sx),
            (s16)(1 + scale15_floor((int)o->sy + (int)o->sh) - cam_sy),
            o->u0, o->v0, o->u1, o->v1,
            0x80000000u + (u32)i, o->page, o->has_alpha, 0
        );
    }

    npc_submit_ysort(m, cam_xf, cam_yf);
    present_submit_ysort(m, cam_xf, cam_yf);
    player_submit_ysort(p, cam_xf, cam_yf);

    qsort(g_ysort_items, (size_t)g_ysort_n, sizeof(YSortItem), cmp_ysort_item);

    cur_page = -1;
    cur_tk = -1;
    cur_alpha = -1;
    batch_n = 0;
    for (int i = 0; i < g_ysort_n; ++i)
    {
        const YSortItem *it = &g_ysort_items[i];
        if (batch_n >= MAX_BATCH || (int)it->page != cur_page ||
            (int)it->tex_kind != cur_tk || (int)it->has_alpha != cur_alpha)
        {
            flush_quads(m, cur_page, cur_tk, cur_alpha, batch_n);
            batch_n = 0;
            cur_page = (int)it->page;
            cur_tk = (int)it->tex_kind;
            cur_alpha = (int)it->has_alpha;
        }
        g_quad_buf[batch_n].x0 = it->x0;
        g_quad_buf[batch_n].y0 = it->y0;
        g_quad_buf[batch_n].x1 = it->x1;
        g_quad_buf[batch_n].y1 = it->y1;
        g_quad_buf[batch_n].u0 = it->u0;
        g_quad_buf[batch_n].v0 = it->v0;
        g_quad_buf[batch_n].u1 = it->u1;
        g_quad_buf[batch_n].v1 = it->v1;
        ++batch_n;
    }
    flush_quads(m, cur_page, cur_tk, cur_alpha, batch_n);

    /* 3. AbovePlayer Pass (Bridge1/2/3 when under bridge + layer == 2) */
    cur_page = -1;
    cur_tk = 0;
    cur_alpha = -1;
    batch_n = 0;
    for (int i = 0; i < bridge_over_n; ++i)
    {
        const WorldTile *t = g_bridge_over_list[i];
        u16 u0, v0, u1, v1;
        u8 page;
        resolve_tile_anim(m, t, anim_time, &u0, &v0, &u1, &v1, &page);
        int ha = t->flags & 1;
        if (batch_n >= MAX_BATCH || (int)page != cur_page || ha != cur_alpha)
        {
            flush_quads(m, cur_page, 0, cur_alpha, batch_n);
            batch_n = 0;
            cur_page = (int)page;
            cur_alpha = ha;
        }
        g_quad_buf[batch_n].x0 = (s16)(t->sx0 - cam_sx);
        g_quad_buf[batch_n].y0 = (s16)(1 + t->sy0 - cam_sy);
        g_quad_buf[batch_n].x1 = (s16)(t->sx1 - cam_sx);
        g_quad_buf[batch_n].y1 = (s16)(1 + t->sy1 - cam_sy);
        g_quad_buf[batch_n].u0 = u0;
        g_quad_buf[batch_n].v0 = v0;
        g_quad_buf[batch_n].u1 = u1;
        g_quad_buf[batch_n].v1 = v1;
        ++batch_n;
    }
    for (u32 i = m->layer2_start; i < m->hdr.tile_count; ++i)
    {
        const WorldTile *t = &m->tiles[i];
        if ((int)t->x + (int)t->w <= cam_ix - 1 || (int)t->x >= cam_ix + VIRT_WIDTH + 1 ||
            (int)t->y + (int)t->h <= cam_iy - 1 || (int)t->y >= cam_iy + VIRT_HEIGHT + 1)
            continue;

        u16 u0, v0, u1, v1;
        u8 page;
        resolve_tile_anim(m, t, anim_time, &u0, &v0, &u1, &v1, &page);
        int ha = t->flags & 1;
        if (batch_n >= MAX_BATCH || (int)page != cur_page || ha != cur_alpha)
        {
            flush_quads(m, cur_page, 0, cur_alpha, batch_n);
            batch_n = 0;
            cur_page = (int)page;
            cur_alpha = ha;
        }
        g_quad_buf[batch_n].x0 = (s16)(t->sx0 - cam_sx);
        g_quad_buf[batch_n].y0 = (s16)(1 + t->sy0 - cam_sy);
        g_quad_buf[batch_n].x1 = (s16)(t->sx1 - cam_sx);
        g_quad_buf[batch_n].y1 = (s16)(1 + t->sy1 - cam_sy);
        g_quad_buf[batch_n].u0 = u0;
        g_quad_buf[batch_n].v0 = v0;
        g_quad_buf[batch_n].u1 = u1;
        g_quad_buf[batch_n].v1 = v1;
        ++batch_n;
    }
    flush_quads(m, cur_page, 0, cur_alpha, batch_n);

    /* 4. Floating Interact Prompt Arrow */
    npc_draw_prompt(m, p, cam_xf, cam_yf, anim_time);

    /* 5. Optional Collision + NPC + Door + Threadmill Debug Overlay (R trigger) */
    if (show_debug_cols)
    {
        for (u32 i = 0; i < m->hdr.poly_count; ++i)
        {
            const WorldPoly *poly = &m->polys[i];
            if (!collision_poly_active(m, poly))
                continue;
            float vx = (float)poly->min_x - cam_xf;
            float vy = (float)poly->min_y - cam_yf;
            int vw = (int)(poly->max_x - poly->min_x);
            int vh = (int)(poly->max_y - poly->min_y);
            if (vx + (float)vw <= 0.0f || vx >= (float)VIRT_WIDTH || vy + (float)vh <= 0.0f || vy >= (float)VIRT_HEIGHT)
                continue;
            u32 col = (poly->one_way_dir == 0) ? 0x500000FFu : 0x60FF00FFu;
            gfx_draw_rect_v(vx, vy, vw, vh, col);
        }
        for (u16 i = 0; i < m->hdr.npc_count; ++i)
        {
            const WorldNpc *npc = &m->npcs[i];
            if (!npc_is_active(npc))
                continue;
            float lnx, lny;
            npc_get_live_pos(m, (int)i, &lnx, &lny);
            float vx = ((float)npc->int_x0 + (lnx - (float)npc->x)) - cam_xf;
            float vy = ((float)npc->int_y0 + (lny - (float)npc->y)) - cam_yf;
            int vw = (int)(npc->int_x1 - npc->int_x0);
            int vh = (int)(npc->int_y1 - npc->int_y0);
            if (vx + (float)vw <= 0.0f || vx >= (float)VIRT_WIDTH || vy + (float)vh <= 0.0f || vy >= (float)VIRT_HEIGHT)
                continue;
            gfx_draw_rect_v(vx, vy, vw, vh, 0x50FFFF00u);
        }
        for (u16 i = 0; i < m->hdr.threadmill_count; ++i)
        {
            const WorldThreadmill *tm = &m->threadmills[i];
            float vx = (float)tm->x0 - cam_xf;
            float vy = (float)tm->y0 - cam_yf;
            int vw = (int)(tm->x1 - tm->x0);
            int vh = (int)(tm->y1 - tm->y0);
            if (vx + (float)vw <= 0.0f || vx >= (float)VIRT_WIDTH || vy + (float)vh <= 0.0f || vy >= (float)VIRT_HEIGHT)
                continue;
            gfx_draw_rect_v(vx, vy, vw, vh, 0x6000FFFFu);
        }
        for (u16 i = 0; i < m->hdr.door_count; ++i)
        {
            const WorldDoor *d = &m->doors[i];
            float vx = (float)d->x0 - cam_xf;
            float vy = (float)d->y0 - cam_yf;
            int vw = (int)(d->x1 - d->x0);
            int vh = (int)(d->y1 - d->y0);
            if (vx + (float)vw <= 0.0f || vx >= (float)VIRT_WIDTH || vy + (float)vh <= 0.0f || vy >= (float)VIRT_HEIGHT)
                continue;
            gfx_draw_rect_v(vx, vy, vw, vh, 0x70FF8000u);
        }
        gfx_draw_rect_v((p->x - cam_xf) - 7.0f, (p->y - cam_yf) + 3.0f, 13, 6, 0x8000FF00u);
    }

    /* 6. Screen Door Fade Overlay */
    if (fade_alpha > 0.01f)
    {
        u32 a = (u32)(fade_alpha * 255.0f);
        if (a > 255u) a = 255u;
        gfx_draw_rect_v(0.0f, 0.0f, VIRT_WIDTH, VIRT_HEIGHT, (a << 24));
    }

    gfx_set_blend(1);
}