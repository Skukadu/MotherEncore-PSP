#include "gfx.h"

#include <math.h>
#include <pspdisplay.h>
#include <pspge.h>
#include <pspgu.h>
#include <pspkernel.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define VRAM_SIZE_BYTES (2u * 1024u * 1024u)

static u32 __attribute__((aligned(64))) g_gu_list[65536];

static void *g_fbp0 = NULL;
static void *g_fbp1 = NULL;
static u32 g_vram_cursor = 0;
static int g_blend_on = 1;
static int g_tex_add_on = 0;

typedef struct __attribute__((packed))
{
    u16 u, v;
    s16 x, y, z;
} Vertex2D16;

static const u8 g_font_digits[10][6] = {
    {0x6,0x9,0x9,0x9,0x9,0x6}, {0x2,0x6,0x2,0x2,0x2,0x7},
    {0x6,0x9,0x1,0x2,0x4,0xF}, {0xE,0x1,0x6,0x1,0x1,0xE},
    {0x2,0x6,0xA,0xF,0x2,0x2}, {0xF,0x8,0xE,0x1,0x1,0xE},
    {0x6,0x8,0xE,0x9,0x9,0x6}, {0xF,0x1,0x2,0x4,0x4,0x4},
    {0x6,0x9,0x6,0x9,0x9,0x6}, {0x6,0x9,0x7,0x1,0x1,0x6}
};

static const u8 g_font_upper[26][6] = {
    {0x6,0x9,0xF,0x9,0x9,0x9}, {0xE,0x9,0xE,0x9,0x9,0xE},
    {0x7,0x8,0x8,0x8,0x8,0x7}, {0xE,0x9,0x9,0x9,0x9,0xE},
    {0xF,0x8,0xE,0x8,0x8,0xF}, {0xF,0x8,0xE,0x8,0x8,0x8},
    {0x7,0x8,0xB,0x9,0x9,0x7}, {0x9,0x9,0xF,0x9,0x9,0x9},
    {0x7,0x2,0x2,0x2,0x2,0x7}, {0x1,0x1,0x1,0x9,0x9,0x6},
    {0x9,0xA,0xC,0xA,0x9,0x9}, {0x8,0x8,0x8,0x8,0x8,0xF},
    {0x9,0xF,0xF,0x9,0x9,0x9}, {0x9,0xD,0xB,0x9,0x9,0x9},
    {0x6,0x9,0x9,0x9,0x9,0x6}, {0xE,0x9,0xE,0x8,0x8,0x8},
    {0x6,0x9,0x9,0xB,0x7,0x1}, {0xE,0x9,0xE,0xA,0x9,0x9},
    {0x7,0x8,0x6,0x1,0x1,0xE}, {0xE,0x4,0x4,0x4,0x4,0x4},
    {0x9,0x9,0x9,0x9,0x9,0x6}, {0x9,0x9,0x9,0x9,0x6,0x6},
    {0x9,0x9,0x9,0xF,0xF,0x9}, {0x9,0x9,0x6,0x6,0x9,0x9},
    {0x9,0x9,0x6,0x2,0x2,0x2}, {0xF,0x1,0x2,0x4,0x8,0xF}
};

static u8 __attribute__((aligned(16))) g_white_tex[16 * 8];
static u32 __attribute__((aligned(16))) g_white_clut[16];

void gfx_init(void)
{
    g_fbp0 = guGetStaticVramBuffer(BUF_WIDTH, SCR_HEIGHT, GU_PSM_5551);
    g_fbp1 = guGetStaticVramBuffer(BUF_WIDTH, SCR_HEIGHT, GU_PSM_5551);
    g_vram_cursor = (u32)BUF_WIDTH * (u32)SCR_HEIGHT * 2u * 2u;

    memset(g_white_tex, 0, sizeof(g_white_tex));
    memset(g_white_clut, 0, sizeof(g_white_clut));
    g_white_clut[0] = 0xFFFFFFFFu;
    sceKernelDcacheWritebackRange(g_white_tex, sizeof(g_white_tex));
    sceKernelDcacheWritebackRange(g_white_clut, sizeof(g_white_clut));

    sceGuInit();
    sceGuStart(GU_DIRECT, g_gu_list);
    sceGuDrawBuffer(GU_PSM_5551, g_fbp0, BUF_WIDTH);
    sceGuDispBuffer(SCR_WIDTH, SCR_HEIGHT, g_fbp1, BUF_WIDTH);

    sceGuOffset(2048 - (SCR_WIDTH / 2), 2048 - (SCR_HEIGHT / 2));
    sceGuViewport(2048, 2048, SCR_WIDTH, SCR_HEIGHT);
    sceGuScissor(0, 0, SCR_WIDTH, SCR_HEIGHT);
    sceGuEnable(GU_SCISSOR_TEST);

    sceGuDisable(GU_DEPTH_TEST);
    sceGuDepthMask(GU_TRUE);
    sceGuDisable(GU_CULL_FACE);
    sceGuShadeModel(GU_FLAT);

    sceGuEnable(GU_TEXTURE_2D);
    sceGuTexFilter(GU_NEAREST, GU_NEAREST);
    sceGuTexFunc(GU_TFX_MODULATE, GU_TCC_RGBA);

    sceGuAlphaFunc(GU_GREATER, 0, 0xFF);
    sceGuEnable(GU_ALPHA_TEST);

    sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
    sceGuEnable(GU_BLEND);
    g_blend_on = 1;
    g_tex_add_on = 0;

    sceGuClearColor(0xFF000000u);
    sceGuClear(GU_COLOR_BUFFER_BIT);
    sceGuFinish();
    sceGuSync(GU_SYNC_FINISH, GU_SYNC_WHAT_DONE);

    sceDisplayWaitVblankStart();
    sceGuDisplay(GU_TRUE);
}

void gfx_term(void)
{
    sceGuSync(GU_SYNC_FINISH, GU_SYNC_WHAT_DONE);
    sceGuTerm();
}

u32 gfx_vram_mark(void)
{
    return g_vram_cursor;
}

void gfx_vram_restore(u32 mark)
{
    if (mark <= VRAM_SIZE_BYTES)
    {
        g_vram_cursor = mark;
    }
}

void *gfx_vram_alloc(u32 size_bytes)
{
    u32 aligned = (size_bytes + 15u) & ~15u;
    if (g_vram_cursor + aligned > VRAM_SIZE_BYTES)
    {
        return NULL;
    }
    void *ptr = (u8 *)sceGeEdramGetAddr() + (uintptr_t)g_vram_cursor;
    g_vram_cursor += aligned;
    return ptr;
}

void gfx_begin_frame(u32 clear_abgr)
{
    sceGuStart(GU_DIRECT, g_gu_list);
    sceGuScissor(0, 0, SCR_WIDTH, SCR_HEIGHT);
    sceGuClearColor(0xFF000000u);
    sceGuClear(GU_COLOR_BUFFER_BIT);

    sceGuScissor(0, 1, SCR_WIDTH, 270);
    sceGuClearColor(clear_abgr);
    sceGuClear(GU_COLOR_BUFFER_BIT);
}

void gfx_end_frame(void)
{
    sceGuFinish();
    sceGuSync(GU_SYNC_FINISH, GU_SYNC_WHAT_DONE);
    sceDisplayWaitVblankStart();
    sceGuSwapBuffers();
}

void gfx_set_blend(int enable)
{
    int want = enable ? 1 : 0;
    if (want != g_blend_on)
    {
        if (want)
            sceGuEnable(GU_BLEND);
        else
            sceGuDisable(GU_BLEND);
        g_blend_on = want;
    }
}

void gfx_set_tex_add(int enable)
{
    int want = enable ? 1 : 0;
    if (want != g_tex_add_on)
    {
        sceGuTexFunc(want ? GU_TFX_ADD : GU_TFX_MODULATE, GU_TCC_RGBA);
        g_tex_add_on = want;
    }
}

void gfx_swizzle_t8(u8 *dst, const u8 *src, int width, int height)
{
    int width_blocks = width / 16;
    int height_blocks = height / 8;
    int src_pitch = (width - 16) / 4;
    int src_row = width * 8;
    const u8 *ysrc = src;
    u32 *out32 = (u32 *)dst;

    if ((width & 15) != 0 || (height & 7) != 0)
        return;

    for (int by = 0; by < height_blocks; ++by)
    {
        const u8 *xsrc = ysrc;
        for (int bx = 0; bx < width_blocks; ++bx)
        {
            const u32 *in32 = (const u32 *)xsrc;
            for (int row = 0; row < 8; ++row)
            {
                *out32++ = *in32++;
                *out32++ = *in32++;
                *out32++ = *in32++;
                *out32++ = *in32++;
                in32 += src_pitch;
            }
            xsrc += 16;
        }
        ysrc += src_row;
    }
    sceKernelDcacheWritebackRange(dst, (unsigned int)(width * height));
}

void gfx_bind_t8_clut(const u8 *swizzled_tex, int tex_w, int tex_h, const u32 *clut256)
{
    sceGuClutMode(GU_PSM_8888, 0, 0xFF, 0);
    sceGuClutLoad(256 / 8, clut256);
    sceGuTexMode(GU_PSM_T8, 0, 0, GU_TRUE);
    sceGuTexImage(0, tex_w, tex_h, tex_w, swizzled_tex);
    sceGuTexFilter(GU_NEAREST, GU_NEAREST);
    sceGuTexWrap(GU_CLAMP, GU_CLAMP);
}

void gfx_draw_quad_batch(const u8 *swizzled_tex, int tex_w, int tex_h, const u32 *clut256,
                         const GfxQuad *quads, int count, u32 tint_abgr)
{
    if (count <= 0)
        return;

    gfx_bind_t8_clut(swizzled_tex, tex_w, tex_h, clut256);
    sceGuColor(tint_abgr);

    int offset = 0;
    while (offset < count)
    {
        int batch = count - offset;
        if (batch > 256)
            batch = 256;

        Vertex2D16 *verts = (Vertex2D16 *)sceGuGetMemory((size_t)(batch * 2) * sizeof(Vertex2D16));
        for (int i = 0; i < batch; ++i)
        {
            const GfxQuad *q = &quads[offset + i];
            verts[i * 2 + 0].u = q->u0;
            verts[i * 2 + 0].v = q->v0;
            verts[i * 2 + 0].x = q->x0;
            verts[i * 2 + 0].y = q->y0;
            verts[i * 2 + 0].z = 0;

            verts[i * 2 + 1].u = q->u1;
            verts[i * 2 + 1].v = q->v1;
            verts[i * 2 + 1].x = q->x1;
            verts[i * 2 + 1].y = q->y1;
            verts[i * 2 + 1].z = 0;
        }
        sceGuDrawArray(GU_SPRITES, GU_TEXTURE_16BIT | GU_VERTEX_16BIT | GU_TRANSFORM_2D, batch * 2, NULL, verts);
        offset += batch;
    }
}

/* 16-byte vertex: u16 u, v (4 B) + float x, y, z (12 B) — naturally 4-byte aligned on MIPS */
typedef struct
{
    u16 u, v;
    float x, y, z;
} Vertex2D16F;

void gfx_draw_quad_batch_f(const u8 *swizzled_tex, int tex_w, int tex_h, const u32 *clut256,
                           const GfxQuadF *quads, int count, u32 tint_abgr)
{
    if (count <= 0)
        return;

    gfx_bind_t8_clut(swizzled_tex, tex_w, tex_h, clut256);
    sceGuColor(tint_abgr);

    int offset = 0;
    while (offset < count)
    {
        int batch = count - offset;
        if (batch > 256)
            batch = 256;

        Vertex2D16F *verts = (Vertex2D16F *)sceGuGetMemory((size_t)(batch * 2) * sizeof(Vertex2D16F));
        for (int i = 0; i < batch; ++i)
        {
            const GfxQuadF *q = &quads[offset + i];
            verts[i * 2 + 0].u = q->u0;
            verts[i * 2 + 0].v = q->v0;
            verts[i * 2 + 0].x = q->x0;
            verts[i * 2 + 0].y = q->y0;
            verts[i * 2 + 0].z = 0.0f;

            verts[i * 2 + 1].u = q->u1;
            verts[i * 2 + 1].v = q->v1;
            verts[i * 2 + 1].x = q->x1;
            verts[i * 2 + 1].y = q->y1;
            verts[i * 2 + 1].z = 0.0f;
        }
        sceGuDrawArray(GU_SPRITES, GU_TEXTURE_16BIT | GU_VERTEX_32BITF | GU_TRANSFORM_2D, batch * 2, NULL, verts);
        offset += batch;
    }
}

void gfx_draw_rect_v(float vx, float vy, int vw, int vh, u32 color_abgr)
{
    int sx0 = (int)lroundf(vx * 1.5f);
    int sy0 = 1 + (int)lroundf(vy * 1.5f);
    int sx1 = (int)lroundf((vx + (float)vw) * 1.5f);
    int sy1 = 1 + (int)lroundf((vy + (float)vh) * 1.5f);

    Vertex2D16 *verts = (Vertex2D16 *)sceGuGetMemory(2 * sizeof(Vertex2D16));
    sceGuClutMode(GU_PSM_8888, 0, 0xFF, 0);
    sceGuClutLoad(2, g_white_clut);
    sceGuTexMode(GU_PSM_T8, 0, 0, GU_FALSE);
    sceGuTexImage(0, 16, 8, 16, g_white_tex);

    verts[0].u = 0; verts[0].v = 0; verts[0].x = (s16)sx0; verts[0].y = (s16)sy0; verts[0].z = 0;
    verts[1].u = 1; verts[1].v = 1; verts[1].x = (s16)sx1; verts[1].y = (s16)sy1; verts[1].z = 0;

    gfx_set_blend(1);
    sceGuColor(color_abgr);
    sceGuDrawArray(GU_SPRITES, GU_TEXTURE_16BIT | GU_VERTEX_16BIT | GU_TRANSFORM_2D, 2, NULL, verts);
}

void gfx_draw_rect_f(float vx, float vy, float vw, float vh, u32 color_abgr)
{
    Vertex2D16F *verts = (Vertex2D16F *)sceGuGetMemory(2 * sizeof(Vertex2D16F));
    sceGuClutMode(GU_PSM_8888, 0, 0xFF, 0);
    sceGuClutLoad(2, g_white_clut);
    sceGuTexMode(GU_PSM_T8, 0, 0, GU_FALSE);
    sceGuTexImage(0, 16, 8, 16, g_white_tex);

    verts[0].u = 0; verts[0].v = 0;
    verts[0].x = vx * 1.5f;
    verts[0].y = 1.0f + vy * 1.5f;
    verts[0].z = 0.0f;

    verts[1].u = 1; verts[1].v = 1;
    verts[1].x = (vx + vw) * 1.5f;
    verts[1].y = 1.0f + (vy + vh) * 1.5f;
    verts[1].z = 0.0f;

    gfx_set_blend(1);
    sceGuColor(color_abgr);
    sceGuDrawArray(GU_SPRITES, GU_TEXTURE_16BIT | GU_VERTEX_32BITF | GU_TRANSFORM_2D, 2, NULL, verts);
}

static void draw_glyph(int px, int py, int scale, const u8 rows[6])
{
    int count = 0;
    for (int r = 0; r < 6; ++r)
    {
        for (int c = 0; c < 4; ++c)
        {
            if (rows[r] & (8 >> c))
                ++count;
        }
    }
    if (count == 0)
        return;

    Vertex2D16 *verts = (Vertex2D16 *)sceGuGetMemory((size_t)(count * 2) * sizeof(Vertex2D16));
    int i = 0;
    for (int r = 0; r < 6; ++r)
    {
        for (int c = 0; c < 4; ++c)
        {
            if (rows[r] & (8 >> c))
            {
                verts[i + 0].u = 0; verts[i + 0].v = 0;
                verts[i + 0].x = (s16)(px + c * scale);
                verts[i + 0].y = (s16)(py + r * scale);
                verts[i + 0].z = 0;

                verts[i + 1].u = 1; verts[i + 1].v = 1;
                verts[i + 1].x = (s16)(px + (c + 1) * scale);
                verts[i + 1].y = (s16)(py + (r + 1) * scale);
                verts[i + 1].z = 0;
                i += 2;
            }
        }
    }
    sceGuDrawArray(GU_SPRITES, GU_TEXTURE_16BIT | GU_VERTEX_16BIT | GU_TRANSFORM_2D, i, NULL, verts);
}

void gfx_draw_text_hud(int sx, int sy, int scale, u32 color_abgr, const char *text)
{
    static const u8 glyph_colon[6] = {0x0, 0x4, 0x0, 0x0, 0x4, 0x0};
    static const u8 glyph_dot[6]   = {0x0, 0x0, 0x0, 0x0, 0x0, 0x4};
    static const u8 glyph_dash[6]  = {0x0, 0x0, 0xE, 0x0, 0x0, 0x0};
    static const u8 glyph_slash[6] = {0x1, 0x2, 0x2, 0x4, 0x4, 0x8};

    sceGuScissor(0, 0, SCR_WIDTH, SCR_HEIGHT);
    gfx_set_blend(0);
    sceGuClutMode(GU_PSM_8888, 0, 0xFF, 0);
    sceGuClutLoad(2, g_white_clut);
    sceGuTexMode(GU_PSM_T8, 0, 0, GU_FALSE);
    sceGuTexImage(0, 16, 8, 16, g_white_tex);
    sceGuColor(color_abgr);

    int x = sx;
    for (const char *p = text; *p != '\0'; ++p)
    {
        char ch = *p;
        if (ch >= 'a' && ch <= 'z')
            ch = (char)(ch - 'a' + 'A');
        if (ch >= '0' && ch <= '9')
            draw_glyph(x, sy, scale, g_font_digits[ch - '0']);
        else if (ch >= 'A' && ch <= 'Z')
            draw_glyph(x, sy, scale, g_font_upper[ch - 'A']);
        else if (ch == ':')
            draw_glyph(x, sy, scale, glyph_colon);
        else if (ch == '.')
            draw_glyph(x, sy, scale, glyph_dot);
        else if (ch == '-')
            draw_glyph(x, sy, scale, glyph_dash);
        else if (ch == '/')
            draw_glyph(x, sy, scale, glyph_slash);
        x += 5 * scale;
    }
}