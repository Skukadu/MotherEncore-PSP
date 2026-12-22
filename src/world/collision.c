#include "world/collision.h"
#include "world/npc.h"

#include <math.h>

static int poly_one_way_allows(const WorldPoly *poly, float prev_x, float prev_y, float cur_x, float cur_y)
{
    if (poly->one_way_dir == 0)
        return 1;
    if (poly->one_way_dir == 1)
        return (cur_y - prev_y > 0.0f) && ((prev_y + 9.0f) <= (float)poly->min_y + 2.0f);
    if (poly->one_way_dir == 2)
        return (cur_y - prev_y < 0.0f) && ((prev_y + 3.0f) >= (float)poly->max_y - 2.0f);
    if (poly->one_way_dir == 3)
        return (cur_x - prev_x > 0.0f) && ((prev_x + 6.0f) <= (float)poly->min_x + 2.0f);
    if (poly->one_way_dir == 4)
        return (cur_x - prev_x < 0.0f) && ((prev_x - 7.0f) >= (float)poly->max_x - 2.0f);
    return 1;
}

static int sat_poly_overlap(const float *ax, const float *ay, int na,
                            const WorldPoly *poly, float *push_x, float *push_y)
{
    float min_overlap = 1e9f;
    float best_nx = 0.0f, best_ny = 0.0f;

    for (int pass = 0; pass < 2; ++pass)
    {
        int n = (pass == 0) ? na : (int)poly->vert_count;
        for (int i = 0; i < n; ++i)
        {
            int j = (i + 1) % n;
            float ex = (pass == 0) ? (ax[j] - ax[i]) : (float)(poly->vx[j] - poly->vx[i]);
            float ey = (pass == 0) ? (ay[j] - ay[i]) : (float)(poly->vy[j] - poly->vy[i]);
            float len = sqrtf(ex * ex + ey * ey);
            if (len < 1e-5f)
                continue;

            float nx = -ey / len;
            float ny = ex / len;

            float min_a = 1e9f, max_a = -1e9f;
            for (int k = 0; k < na; ++k)
            {
                float p = ax[k] * nx + ay[k] * ny;
                if (p < min_a) min_a = p;
                if (p > max_a) max_a = p;
            }
            float min_b = 1e9f, max_b = -1e9f;
            for (int k = 0; k < (int)poly->vert_count; ++k)
            {
                float p = (float)poly->vx[k] * nx + (float)poly->vy[k] * ny;
                if (p < min_b) min_b = p;
                if (p > max_b) max_b = p;
            }

            if (max_a <= min_b || max_b <= min_a)
                return 0;

            float overlap = (max_a < max_b ? max_a : max_b) - (min_a > min_b ? min_a : min_b);
            if (overlap < min_overlap)
            {
                min_overlap = overlap;
                float cax = (min_a + max_a) * 0.5f;
                float cbx = (min_b + max_b) * 0.5f;
                float sign = (cax < cbx) ? -1.0f : 1.0f;
                best_nx = nx * sign;
                best_ny = ny * sign;
            }
        }
    }

    *push_x = best_nx * min_overlap;
    *push_y = best_ny * min_overlap;
    return 1;
}

static void make_aabb_poly(WorldPoly *box, s16 x0, s16 y0, s16 x1, s16 y1)
{
    box->min_x = x0;
    box->min_y = y0;
    box->max_x = x1;
    box->max_y = y1;
    box->vx[0] = x0; box->vy[0] = y0;
    box->vx[1] = x1; box->vy[1] = y0;
    box->vx[2] = x1; box->vy[2] = y1;
    box->vx[3] = x0; box->vy[3] = y1;
    box->vert_count = 4;
    box->group_id = 0;
    box->one_way_dir = 0;
    box->pad = 0;
}

void collision_resolve_player(const WorldMap *m, float *px, float *py, float prev_x, float prev_y)
{
    static const float hx[8] = {6.0f, 4.0f, -5.0f, -7.0f, -7.0f, -5.0f, 4.0f, 6.0f};
    static const float hy[8] = {7.0f, 9.0f,  9.0f,  7.0f,  5.0f,  3.0f, 3.0f, 5.0f};

    for (int iter = 0; iter < 3; ++iter)
    {
        float ax[8], ay[8];
        for (int k = 0; k < 8; ++k)
        {
            ax[k] = *px + hx[k];
            ay[k] = *py + hy[k];
        }
        int bmin_x = (int)floorf(*px - 7.0f);
        int bmax_x = (int)ceilf(*px + 6.0f);
        int bmin_y = (int)floorf(*py + 3.0f);
        int bmax_y = (int)ceilf(*py + 9.0f);

        int hit = 0;
        for (u32 i = 0; i < m->hdr.poly_count; ++i)
        {
            const WorldPoly *poly = &m->polys[i];
            if (!collision_poly_active(m, poly))
                continue;
            if (!poly_one_way_allows(poly, prev_x, prev_y, *px, *py))
                continue;
            if (poly->max_x <= bmin_x || poly->min_x >= bmax_x ||
                poly->max_y <= bmin_y || poly->min_y >= bmax_y)
                continue;

            float push_x = 0.0f, push_y = 0.0f;
            if (sat_poly_overlap(ax, ay, 8, poly, &push_x, &push_y))
            {
                *px += push_x;
                *py += push_y;
                for (int k = 0; k < 8; ++k)
                {
                    ax[k] = *px + hx[k];
                    ay[k] = *py + hy[k];
                }
                bmin_x = (int)floorf(*px - 7.0f);
                bmax_x = (int)ceilf(*px + 6.0f);
                bmin_y = (int)floorf(*py + 3.0f);
                bmax_y = (int)ceilf(*py + 9.0f);
                hit = 1;
            }
        }

        for (u16 i = 0; i < m->hdr.npc_count; ++i)
        {
            const WorldNpc *npc = &m->npcs[i];
            if (!npc_is_active(npc) || npc->no_collision)
                continue;
            float lnx, lny;
            npc_get_live_pos(m, (int)i, &lnx, &lny);
            int dx = (int)lroundf(lnx) - (int)npc->x;
            int dy = (int)lroundf(lny) - (int)npc->y;
            s16 cx0 = (s16)(npc->col_x0 + dx);
            s16 cy0 = (s16)(npc->col_y0 + dy);
            s16 cx1 = (s16)(npc->col_x1 + dx);
            s16 cy1 = (s16)(npc->col_y1 + dy);
            if (cx1 <= bmin_x || cx0 >= bmax_x || cy1 <= bmin_y || cy0 >= bmax_y)
                continue;

            WorldPoly box;
            make_aabb_poly(&box, cx0, cy0, cx1, cy1);

            float push_x = 0.0f, push_y = 0.0f;
            if (sat_poly_overlap(ax, ay, 8, &box, &push_x, &push_y))
            {
                *px += push_x;
                *py += push_y;
                for (int k = 0; k < 8; ++k)
                {
                    ax[k] = *px + hx[k];
                    ay[k] = *py + hy[k];
                }
                bmin_x = (int)floorf(*px - 7.0f);
                bmax_x = (int)ceilf(*px + 6.0f);
                bmin_y = (int)floorf(*py + 3.0f);
                bmax_y = (int)ceilf(*py + 9.0f);
                hit = 1;
            }
        }

        if (!hit)
            break;
    }
}

static void npc_box_verts(const WorldNpc *npc, float nx, float ny, float ax[4], float ay[4],
                          int *bmin_x, int *bmin_y, int *bmax_x, int *bmax_y)
{
    float dx = nx - (float)npc->x;
    float dy = ny - (float)npc->y;
    float x0 = (float)npc->col_x0 + dx;
    float y0 = (float)npc->col_y0 + dy;
    float x1 = (float)npc->col_x1 + dx;
    float y1 = (float)npc->col_y1 + dy;
    ax[0] = x0; ay[0] = y0;
    ax[1] = x1; ay[1] = y0;
    ax[2] = x1; ay[2] = y1;
    ax[3] = x0; ay[3] = y1;
    *bmin_x = (int)floorf(x0);
    *bmin_y = (int)floorf(y0);
    *bmax_x = (int)ceilf(x1);
    *bmax_y = (int)ceilf(y1);
}

void collision_resolve_npc(const WorldMap *m, const PlayerState *p, int npc_idx,
                           float *nx, float *ny, float prev_x, float prev_y)
{
    if (npc_idx < 0 || npc_idx >= (int)m->hdr.npc_count)
        return;
    const WorldNpc *self = &m->npcs[npc_idx];
    if (self->no_collision)
        return;

    (void)prev_x;
    (void)prev_y;

    for (int iter = 0; iter < 3; ++iter)
    {
        float ax[4], ay[4];
        int bmin_x, bmin_y, bmax_x, bmax_y;
        npc_box_verts(self, *nx, *ny, ax, ay, &bmin_x, &bmin_y, &bmax_x, &bmax_y);
        int hit = 0;

        for (u32 i = 0; i < m->hdr.poly_count; ++i)
        {
            const WorldPoly *poly = &m->polys[i];
            if (!collision_poly_active(m, poly) || poly->one_way_dir != 0)
                continue;
            if (poly->max_x <= bmin_x || poly->min_x >= bmax_x ||
                poly->max_y <= bmin_y || poly->min_y >= bmax_y)
                continue;
            float push_x = 0.0f, push_y = 0.0f;
            if (sat_poly_overlap(ax, ay, 4, poly, &push_x, &push_y))
            {
                *nx += push_x;
                *ny += push_y;
                npc_box_verts(self, *nx, *ny, ax, ay, &bmin_x, &bmin_y, &bmax_x, &bmax_y);
                hit = 1;
            }
        }

        if (p != NULL)
        {
            s16 px0 = (s16)floorf(p->x - 7.0f), py0 = (s16)floorf(p->y + 3.0f);
            s16 px1 = (s16)ceilf(p->x + 6.0f),  py1 = (s16)ceilf(p->y + 9.0f);
            if (!(px1 <= bmin_x || px0 >= bmax_x || py1 <= bmin_y || py0 >= bmax_y))
            {
                WorldPoly pbox;
                make_aabb_poly(&pbox, px0, py0, px1, py1);
                float push_x = 0.0f, push_y = 0.0f;
                if (sat_poly_overlap(ax, ay, 4, &pbox, &push_x, &push_y))
                {
                    *nx += push_x;
                    *ny += push_y;
                    npc_box_verts(self, *nx, *ny, ax, ay, &bmin_x, &bmin_y, &bmax_x, &bmax_y);
                    hit = 1;
                }
            }
        }

        for (u16 i = 0; i < m->hdr.npc_count; ++i)
        {
            if ((int)i == npc_idx)
                continue;
            const WorldNpc *other = &m->npcs[i];
            if (!npc_is_active(other) || other->no_collision)
                continue;
            float onx, ony;
            npc_get_live_pos(m, (int)i, &onx, &ony);
            int odx = (int)lroundf(onx) - (int)other->x;
            int ody = (int)lroundf(ony) - (int)other->y;
            s16 cx0 = (s16)(other->col_x0 + odx), cy0 = (s16)(other->col_y0 + ody);
            s16 cx1 = (s16)(other->col_x1 + odx), cy1 = (s16)(other->col_y1 + ody);
            if (cx1 <= bmin_x || cx0 >= bmax_x || cy1 <= bmin_y || cy0 >= bmax_y)
                continue;

            WorldPoly obox;
            make_aabb_poly(&obox, cx0, cy0, cx1, cy1);
            float push_x = 0.0f, push_y = 0.0f;
            if (sat_poly_overlap(ax, ay, 4, &obox, &push_x, &push_y))
            {
                *nx += push_x;
                *ny += push_y;
                npc_box_verts(self, *nx, *ny, ax, ay, &bmin_x, &bmin_y, &bmax_x, &bmax_y);
                hit = 1;
            }
        }

        if (!hit)
            break;
    }
}

int collision_npc_path_clear(const WorldMap *m, const PlayerState *p, int npc_idx,
                             float x0, float y0, float x1, float y1)
{
    if (npc_idx < 0 || npc_idx >= (int)m->hdr.npc_count)
        return 0;
    const WorldNpc *self = &m->npcs[npc_idx];
    float dist = sqrtf((x1 - x0) * (x1 - x0) + (y1 - y0) * (y1 - y0));
    int steps = (int)ceilf(dist / 6.0f);
    if (steps < 1)
        steps = 1;

    for (int s = 1; s <= steps; ++s)
    {
        float t = (float)s / (float)steps;
        float cx = x0 + (x1 - x0) * t;
        float cy = y0 + (y1 - y0) * t;

        float ax[4], ay[4];
        int bmin_x, bmin_y, bmax_x, bmax_y;
        npc_box_verts(self, cx, cy, ax, ay, &bmin_x, &bmin_y, &bmax_x, &bmax_y);

        for (u32 i = 0; i < m->hdr.poly_count; ++i)
        {
            const WorldPoly *poly = &m->polys[i];
            if (!collision_poly_active(m, poly) || poly->one_way_dir != 0)
                continue;
            if (poly->max_x <= bmin_x || poly->min_x >= bmax_x ||
                poly->max_y <= bmin_y || poly->min_y >= bmax_y)
                continue;
            float px, py;
            if (sat_poly_overlap(ax, ay, 4, poly, &px, &py))
                return 0;
        }
        if (p != NULL && !(p->x + 6.0f <= bmin_x || p->x - 7.0f >= bmax_x ||
                           p->y + 9.0f <= bmin_y || p->y + 3.0f >= bmax_y))
            return 0;
        for (u16 i = 0; i < m->hdr.npc_count; ++i)
        {
            if ((int)i == npc_idx)
                continue;
            const WorldNpc *other = &m->npcs[i];
            if (!npc_is_active(other) || other->no_collision)
                continue;
            float onx, ony;
            npc_get_live_pos(m, (int)i, &onx, &ony);
            int odx = (int)lroundf(onx) - (int)other->x;
            int ody = (int)lroundf(ony) - (int)other->y;
            if (!(other->col_x1 + odx <= bmin_x || other->col_x0 + odx >= bmax_x ||
                  other->col_y1 + ody <= bmin_y || other->col_y0 + ody >= bmax_y))
                return 0;
        }
    }
    return 1;
}

static int point_in_step_zone(float px, float py, const WorldStepZone *z)
{
    int n = (int)z->vert_count;
    if (n < 3)
        return 0;
    if (px < (float)z->min_x || px > (float)z->max_x || py < (float)z->min_y || py > (float)z->max_y)
        return 0;
    int pos = 0, neg = 0;
    for (int i = 0; i < n; ++i)
    {
        int j = (i + 1) % n;
        float x0 = (float)z->vx[i], y0 = (float)z->vy[i];
        float x1 = (float)z->vx[j], y1 = (float)z->vy[j];
        float cr = (x1 - x0) * (py - y0) - (y1 - y0) * (px - x0);
        if (cr > 0.01f) pos = 1;
        else if (cr < -0.01f) neg = 1;
        if (pos && neg)
            return 0;
    }
    return 1;
}

int collision_find_surface(const WorldMap *m, float px, float py)
{
    float fx = px;
    float fy = py + 6.0f;
    int def_surf = (int)m->hdr.default_surface;

    for (u16 i = 0; i < m->hdr.stepzone_count; ++i)
    {
        const WorldStepZone *z = &m->stepzones[i];
        if (m->is_podunk && z->group_id == 1 && m->bridge_under)
            continue;
        if ((int)z->surface_id == def_surf)
            continue;
        if (point_in_step_zone(fx, fy, z))
            return (int)z->surface_id;
    }
    return def_surf;
}

const WorldThreadmill *collision_find_threadmill(const WorldMap *m, float px, float py)
{
    float px0 = px - 7.0f, px1 = px + 6.0f;
    float py0 = py + 3.0f, py1 = py + 9.0f;

    for (u16 i = 0; i < m->hdr.threadmill_count; ++i)
    {
        const WorldThreadmill *tm = &m->threadmills[i];
        if (!(px1 <= (float)tm->x0 || px0 >= (float)tm->x1 ||
              py1 <= (float)tm->y0 || py0 >= (float)tm->y1))
        {
            return tm;
        }
    }
    return NULL;
}

int collision_player_overlaps_door(const PlayerState *p, const WorldDoor *d)
{
    float px0 = p->x - 7.0f, px1 = p->x + 6.0f;
    float py0 = p->y + 2.0f, py1 = p->y + 9.0f;
    return !(px1 <= (float)d->x0 || px0 >= (float)d->x1 ||
             py1 <= (float)d->y0 || py0 >= (float)d->y1);
}

int collision_player_overlaps_openable(const PlayerState *p, const WorldOpenable *o)
{
    float px0 = p->x - 7.0f, px1 = p->x + 6.0f;
    float py0 = p->y + 3.0f, py1 = p->y + 9.0f;
    return !(px1 <= (float)o->x0 || px0 >= (float)o->x1 ||
             py1 <= (float)o->y0 || py0 >= (float)o->y1);
}