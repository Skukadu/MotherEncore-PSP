#ifndef ENCORE_GFX_H
#define ENCORE_GFX_H

#include <psptypes.h>

#define VIRT_WIDTH  320
#define VIRT_HEIGHT 180
#define SCR_WIDTH   480
#define SCR_HEIGHT  272
#define BUF_WIDTH   512

typedef struct
{
    s16 x0, y0, x1, y1;
    u16 u0, v0, u1, v1;
} GfxQuad;

typedef struct
{
    float x0, y0, x1, y1;
    u16 u0, v0, u1, v1;
} GfxQuadF;

void gfx_init(void);
void gfx_term(void);

void *gfx_vram_alloc(u32 size_bytes);
u32 gfx_vram_mark(void);
void gfx_vram_restore(u32 mark);

void gfx_begin_frame(u32 clear_abgr);
void gfx_end_frame(void);
void gfx_set_blend(int enable);
void gfx_set_tex_add(int enable);

void gfx_swizzle_t8(u8 *dst, const u8 *src, int width, int height);
void gfx_bind_t8_clut(const u8 *swizzled_tex, int tex_w, int tex_h, const u32 *clut256);

void gfx_draw_quad_batch(const u8 *swizzled_tex, int tex_w, int tex_h, const u32 *clut256,
                         const GfxQuad *quads, int count, u32 tint_abgr);
void gfx_draw_quad_batch_f(const u8 *swizzled_tex, int tex_w, int tex_h, const u32 *clut256,
                           const GfxQuadF *quads, int count, u32 tint_abgr);
void gfx_draw_rect_v(float vx, float vy, int vw, int vh, u32 color_abgr);

void gfx_draw_rect_f(float vx, float vy, float vw, float vh, u32 color_abgr);

void gfx_draw_text_hud(int sx, int sy, int scale, u32 color_abgr, const char *text);

#endif