#include "world/pak_types.h"
#include "ui/font.h"
#include "core/gfx.h"
#include "world/world_load.h"

#include <pspkernel.h>
#include <string.h>

#define MAX_FONT_BATCH 256

static GfxQuadF g_font_quads[MAX_FONT_BATCH];

/* 7 MenuFlavors (ABGR 0xAABBGGRR) matching uiManager.gd */
static const u32 g_flavors_abgr[MENU_FLAVOR_COUNT][8] = {
    /* 0: Plain */
    {0xFFF4F2F3u, 0xFFCDB4BFu, 0xFF866C7Au, 0xFF171114u, 0xFFE453BAu, 0xFFDFCED6u, 0xFF432933u, 0xFF5F28FFu},
    /* 1: Mint */
    {0xFFF1FFA9u, 0xFFB0A84Cu, 0xFFA56F5Du, 0xFF240C23u, 0xFFFA5F94u, 0xFFC4C369u, 0xFF2E1836u, 0xFF5F28FFu},
    /* 2: Strawberry */
    {0xFFB5A2FFu, 0xFF8970E4u, 0xFF5A42B8u, 0xFF151136u, 0xFF5CC02Fu, 0xFF9983EEu, 0xFF151E4Fu, 0xFF5F28FFu},
    /* 3: Banana */
    {0xFF52D1FFu, 0xFF2C72D4u, 0xFF2F55ADu, 0xFF070A22u, 0xFF2351D8u, 0xFF378BE0u, 0xFF141A3Cu, 0xFF5F28FFu},
    /* 4: Peanut */
    {0xFF528AFAu, 0xFF3C47C2u, 0xFF313199u, 0xFF1A1633u, 0xFF2727C9u, 0xFF4661D8u, 0xFF222843u, 0xFF5F28FFu},
    /* 5: Grape */
    {0xFFFFB3EAu, 0xFFC669A6u, 0xFFA15C47u, 0xFF321B17u, 0xFF9539DEu, 0xFFD67EB9u, 0xFF43272Eu, 0xFF2D2DB4u},
    /* 6: Melon */
    {0xFF6EE081u, 0xFF67B34Bu, 0xFF483996u, 0xFF1C1029u, 0xFF754FFFu, 0xFF69C4A8u, 0xFF262136u, 0xFF2D2DB4u}
};

static const char *g_flavor_names[MENU_FLAVOR_COUNT] = {
    "Plain", "Mint", "Strawberry", "Banana", "Peanut", "Grape", "Melon"
};

static int g_cur_flavor = 0;

static u16 next_codepoint(const u8 **pp)
{
    const u8 *p = *pp;
    u8 b0 = p[0];
    if (b0 >= 0xC0u && b0 <= 0xDFu && (p[1] & 0xC0u) == 0x80u)
    {
        *pp += 2;
        return (u16)(((b0 & 0x1Fu) << 6) | (p[1] & 0x3Fu));
    }
    *pp += 1;
    return (u16)b0;
}

const UiGlyph *font_find_glyph_ex(u8 font_id, u16 cp)
{
    const UiAssets *ui = world_get_ui();
    if (!ui->loaded)
        return NULL;
    for (u16 i = 0; i < ui->hdr.glyph_count; ++i)
    {
        if (ui->glyphs[i].font_id == font_id && ui->glyphs[i].codepoint == cp)
            return &ui->glyphs[i];
    }
    return NULL;
}

const UiGlyph *font_find_glyph(u16 cp)
{
    return font_find_glyph_ex(FONT_EBMAIN, cp);
}

int font_measure_width_ex(u8 font_id, const char *text, int max_chars)
{
    if (!text) return 0;
    int w = 0, vis = 0;
    const u8 *p = (const u8 *)text;
    while (*p != '\0')
    {
        u16 cp = next_codepoint(&p);
        if (cp < 0x20u)
            continue;
        if (max_chars >= 0 && vis >= max_chars)
            break;
        const UiGlyph *g = font_find_glyph_ex(font_id, cp);
        w += g ? (int)g->xadvance : 6;
        ++vis;
    }
    return w;
}

int font_measure_width(const char *text, int max_chars)
{
    return font_measure_width_ex(FONT_EBMAIN, text, max_chars);
}

static void flush_font_batch(const UiAssets *ui, int *qn, u32 col)
{
    if (*qn > 0)
    {
        gfx_draw_quad_batch_f(ui->page.swizzled, ui->page.width, ui->page.height,
                              ui->page.clut, g_font_quads, *qn, col);
        *qn = 0;
    }
}

void font_draw_text_ex(u8 font_id, int vx, int vy, const char *text, int max_chars, u32 default_abgr)
{
    const UiAssets *ui = world_get_ui();
    if (!ui->loaded || !text)
        return;

    static const s8 out_off[8][2] = {
        {-1, 0}, {1, 0}, {0, -1}, {0, 1}, {-1, -1}, {1, -1}, {-1, 1}, {1, 1}
    };
    float lh = (float)((font_id == FONT_BOTTLEROCKET) ? ui->hdr.br_line_height : ui->hdr.eb_line_height);
    int passes = (font_id == FONT_BOTTLEROCKET) ? 2 : 1;
    gfx_set_blend(1);

    for (int pass = 0; pass < passes; ++pass)
    {
        int is_outline = (passes == 2 && pass == 0);
        float x_start = (float)vx * 1.5f;
        float x_cur = x_start;
        float sy_base = 1.0f + (float)vy * 1.5f;
        int vis = 0;
        int qn = 0;
        u32 cur_col = is_outline ? (default_abgr & 0xFF000000u) : default_abgr;

        const u8 *p = (const u8 *)text;
        while (*p != '\0')
        {
            u16 cp = next_codepoint(&p);
            if (cp == '\n')
            {
                x_cur = x_start;
                sy_base += lh * 1.5f;
                continue;
            }
            if (cp == 0x02u || cp == 0x03u)
            {
                if (!is_outline)
                {
                    flush_font_batch(ui, &qn, cur_col);
                    cur_col = (cp == 0x02u) ? 0xFF2C8BEAu : default_abgr;
                }
                continue;
            }
            if (cp < 0x20u)
                continue;
            if (max_chars >= 0 && vis >= max_chars)
                break;
            ++vis;

            const UiGlyph *g = font_find_glyph_ex(font_id, cp);
            if (!g)
            {
                x_cur += 9.0f;
                continue;
            }
            if (g->w > 0 && g->h > 0)
            {
                float gx = x_cur + (float)g->xoff * 1.5f;
                float gy = sy_base + (float)g->yoff * 1.5f;
                float gw = (float)g->w * 1.5f;
                float gh = (float)g->h * 1.5f;
                if (is_outline)
                {
                    for (int k = 0; k < 8; ++k)
                    {
                        if (qn >= MAX_FONT_BATCH)
                            flush_font_batch(ui, &qn, cur_col);
                        float ox = gx + (float)out_off[k][0] * 1.5f;
                        float oy = gy + (float)out_off[k][1] * 1.5f;
                        g_font_quads[qn].x0 = ox;
                        g_font_quads[qn].y0 = oy;
                        g_font_quads[qn].x1 = ox + gw;
                        g_font_quads[qn].y1 = oy + gh;
                        g_font_quads[qn].u0 = g->u0;
                        g_font_quads[qn].v0 = g->v0;
                        g_font_quads[qn].u1 = g->u1;
                        g_font_quads[qn].v1 = g->v1;
                        ++qn;
                    }
                }
                else
                {
                    if (qn >= MAX_FONT_BATCH)
                        flush_font_batch(ui, &qn, cur_col);
                    g_font_quads[qn].x0 = gx;
                    g_font_quads[qn].y0 = gy;
                    g_font_quads[qn].x1 = gx + gw;
                    g_font_quads[qn].y1 = gy + gh;
                    g_font_quads[qn].u0 = g->u0;
                    g_font_quads[qn].v0 = g->v0;
                    g_font_quads[qn].u1 = g->u1;
                    g_font_quads[qn].v1 = g->v1;
                    ++qn;
                }
            }
            x_cur += (float)g->xadvance * 1.5f;
        }
        flush_font_batch(ui, &qn, cur_col);
    }
}

void font_draw_text_aligned_ex(u8 font_id, int vx, int vy, int vw, UiTextAlign align,
                               const char *text, u32 default_abgr)
{
    if (!text) return;
    int tw = font_measure_width_ex(font_id, text, -1);
    int ox = vx;
    if (align == UI_ALIGN_CENTER)
        ox = vx + (vw - tw) / 2;
    else if (align == UI_ALIGN_RIGHT)
        ox = vx + vw - tw;
    font_draw_text_ex(font_id, ox, vy, text, -1, default_abgr);
}

void font_draw_text_v(int vx, int vy, const char *text, int max_chars, u32 default_abgr)
{
    font_draw_text_ex(FONT_EBMAIN, vx, vy, text, max_chars, default_abgr);
}

const UiSpriteRect *ui_get_sprite(UiSpriteId id)
{
    const UiAssets *ui = world_get_ui();
    if (!ui->loaded || (unsigned int)id >= UI_SPR_COUNT)
        return NULL;
    return &ui->hdr.sprites[id];
}

void ui_draw_ninepatch_v(int vx, int vy, int vw, int vh,
                         u16 u0, u16 v0, u16 u1, u16 v1,
                         int ml, int mt, int mr, int mb)
{
    const UiAssets *ui = world_get_ui();
    if (!ui->loaded)
        return;

    int xs[4] = {vx, vx + ml, vx + vw - mr, vx + vw};
    int ys[4] = {vy, vy + mt, vy + vh - mb, vy + vh};
    u16 us[4] = {u0, (u16)(u0 + ml), (u16)(u1 - mr), u1};
    u16 vs[4] = {v0, (u16)(v0 + mt), (u16)(v1 - mb), v1};

    int qn = 0;
    for (int r = 0; r < 3; ++r)
    {
        if (ys[r + 1] <= ys[r]) continue;
        for (int c = 0; c < 3; ++c)
        {
            if (xs[c + 1] <= xs[c]) continue;
            g_font_quads[qn].x0 = (float)xs[c] * 1.5f;
            g_font_quads[qn].y0 = 1.0f + (float)ys[r] * 1.5f;
            g_font_quads[qn].x1 = (float)xs[c + 1] * 1.5f;
            g_font_quads[qn].y1 = 1.0f + (float)ys[r + 1] * 1.5f;
            g_font_quads[qn].u0 = us[c];
            g_font_quads[qn].v0 = vs[r];
            g_font_quads[qn].u1 = us[c + 1];
            g_font_quads[qn].v1 = vs[r + 1];
            ++qn;
        }
    }
    gfx_set_blend(1);
    gfx_draw_quad_batch_f(ui->page.swizzled, ui->page.width, ui->page.height,
                          ui->page.clut, g_font_quads, qn, 0xFFFFFFFFu);
}

void ui_draw_ninepatch_id(UiSpriteId id, int vx, int vy, int vw, int vh,
                          int ml, int mt, int mr, int mb)
{
    const UiSpriteRect *r = ui_get_sprite(id);
    if (r)
        ui_draw_ninepatch_v(vx, vy, vw, vh, r->u0, r->v0, r->u1, r->v1, ml, mt, mr, mb);
}

void ui_draw_sprite_f(float vx, float vy, float vw, float vh,
                      u16 u0, u16 v0, u16 u1, u16 v1, u32 tint_abgr)
{
    const UiAssets *ui = world_get_ui();
    if (!ui->loaded)
        return;

    GfxQuadF q;
    q.x0 = vx * 1.5f;
    q.y0 = 1.0f + vy * 1.5f;
    q.x1 = (vx + vw) * 1.5f;
    q.y1 = 1.0f + (vy + vh) * 1.5f;
    q.u0 = u0;
    q.v0 = v0;
    q.u1 = u1;
    q.v1 = v1;

    gfx_set_blend(1);
    gfx_draw_quad_batch_f(ui->page.swizzled, ui->page.width, ui->page.height,
                          ui->page.clut, &q, 1, tint_abgr);
}

void ui_draw_sprite_v(int vx, int vy, int vw, int vh, u16 u0, u16 v0, u16 u1, u16 v1)
{
    ui_draw_sprite_f((float)vx, (float)vy, (float)vw, (float)vh, u0, v0, u1, v1, 0xFFFFFFFFu);
}

void ui_draw_sprite_id(UiSpriteId id, float vx, float vy, float vw, float vh, u32 tint_abgr)
{
    const UiSpriteRect *r = ui_get_sprite(id);
    if (r)
        ui_draw_sprite_f(vx, vy, vw, vh, r->u0, r->v0, r->u1, r->v1, tint_abgr);
}

void ui_draw_sprite_f_add(float vx, float vy, float vw, float vh,
                          u16 u0, u16 v0, u16 u1, u16 v1, u32 add_abgr)
{
    const UiAssets *ui = world_get_ui();
    if (!ui->loaded)
        return;

    GfxQuadF q;
    q.x0 = vx * 1.5f;
    q.y0 = 1.0f + vy * 1.5f;
    q.x1 = (vx + vw) * 1.5f;
    q.y1 = 1.0f + (vy + vh) * 1.5f;
    q.u0 = u0;
    q.v0 = v0;
    q.u1 = u1;
    q.v1 = v1;

    gfx_set_blend(1);
    gfx_set_tex_add(1);
    gfx_draw_quad_batch_f(ui->page.swizzled, ui->page.width, ui->page.height,
                          ui->page.clut, &q, 1, add_abgr);
    gfx_set_tex_add(0);
}

void ui_set_flavor(int flavor_idx)
{
    if (flavor_idx < 0 || flavor_idx >= MENU_FLAVOR_COUNT)
        flavor_idx = 0;
    g_cur_flavor = flavor_idx;
    const UiAssets *ui = world_get_ui();
    if (ui->loaded && ui->page.clut != NULL)
    {
        for (int i = 0; i < 8; ++i)
            ui->page.clut[1 + i] = g_flavors_abgr[flavor_idx][i];
        sceKernelDcacheWritebackRange(ui->page.clut, 256 * sizeof(u32));
    }
}

u32 ui_get_flavor_color(int slot_1_to_8)
{
    int idx = slot_1_to_8 - 1;
    if (idx < 0 || idx >= 8)
        return 0xFFFFFFFFu;
    return g_flavors_abgr[g_cur_flavor][idx];
}

const char *ui_get_flavor_name(int flavor_idx)
{
    if (flavor_idx < 0 || flavor_idx >= MENU_FLAVOR_COUNT)
        return g_flavor_names[0];
    return g_flavor_names[flavor_idx];
}