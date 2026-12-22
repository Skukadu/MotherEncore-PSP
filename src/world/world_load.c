#include "world/world_load.h"
#include "core/audio.h"
#include "core/gfx.h"
#include "world/npc.h"

#include <malloc.h>
#include <pspkernel.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char g_exe_dir[200] = "";
static u32 g_map_vram_mark = 0;
static int g_last_err = 0;

static NintenAssets g_ninten;
static UiAssets g_ui;
static DialogDb g_dialog;
static WorldMap g_world;

static SceUID open_rel_file(const char *rel_path)
{
    char cand[3][256];
    int n = 0;
    if (g_exe_dir[0] != '\0')
        snprintf(cand[n++], sizeof(cand[0]), "%s%s", g_exe_dir, rel_path);
    snprintf(cand[n++], sizeof(cand[0]), "%s", rel_path);
    snprintf(cand[n++], sizeof(cand[0]), "ms0:/%s", rel_path);

    SceUID fd = -1;
    for (int i = 0; i < n; ++i)
    {
        fd = sceIoOpen(cand[i], PSP_O_RDONLY, 0777);
        if (fd >= 0)
            return fd;
    }
    return fd;
}

static int read_exact(SceUID fd, void *dst, u32 bytes)
{
    u8 *p = (u8 *)dst;
    u32 rem = bytes;
    while (rem > 0)
    {
        int r = sceIoRead(fd, p, rem);
        if (r <= 0)
            return -1;
        p += r;
        rem -= (u32)r;
    }
    return 0;
}

static int cmp_tile_load(const void *a, const void *b)
{
    const WorldTile *ta = (const WorldTile *)a;
    const WorldTile *tb = (const WorldTile *)b;
    if (ta->layer != tb->layer)
        return (int)ta->layer - (int)tb->layer;
    if (ta->sublayer != tb->sublayer)
        return (int)ta->sublayer - (int)tb->sublayer;
    if (ta->layer == 0)
    {
        if (ta->y != tb->y)
            return (int)ta->y - (int)tb->y;
        if (ta->x != tb->x)
            return (int)ta->x - (int)tb->x;
    }
    if (ta->order < tb->order)
        return -1;
    if (ta->order > tb->order)
        return 1;
    return 0;
}

static int load_page_from_fd(SceUID fd, PakPage *pg, u16 w, u16 h)
{
    u32 sz = (u32)w * (u32)h;
    u8 *linear = (u8 *)memalign(16, sz);
    pg->width = w;
    pg->height = h;
    pg->clut = (u32 *)memalign(16, 256 * sizeof(u32));

    void *vram = gfx_vram_alloc(sz);
    if (vram != NULL)
    {
        pg->swizzled = (u8 *)vram;
        pg->in_vram = 1;
    }
    else
    {
        pg->swizzled = (u8 *)memalign(16, sz);
        pg->in_vram = 0;
    }

    if (!linear || !pg->clut || !pg->swizzled)
    {
        free(linear);
        return -1;
    }
    if (read_exact(fd, pg->clut, 256 * sizeof(u32)) < 0 || read_exact(fd, linear, sz) < 0)
    {
        free(linear);
        return -2;
    }
    sceKernelDcacheWritebackRange(pg->clut, 256 * sizeof(u32));
    gfx_swizzle_t8(pg->swizzled, linear, w, h);
    free(linear);
    return 0;
}

static int load_ui_pak(void)
{
    SceUID fd = open_rel_file("maps/ui.pak");
    if (fd < 0)
    {
        g_last_err = fd;
        return -11;
    }
    if (read_exact(fd, &g_ui.hdr, sizeof(g_ui.hdr)) < 0 ||
        g_ui.hdr.magic != UI_MAGIC || g_ui.hdr.version != UI_VERSION)
    {
        sceIoClose(fd);
        g_last_err = -12;
        return -12;
    }
    if (load_page_from_fd(fd, &g_ui.page, g_ui.hdr.page_w, g_ui.hdr.page_h) < 0)
    {
        sceIoClose(fd);
        g_last_err = -13;
        return -13;
    }
    if (g_ui.hdr.glyph_count > 0)
    {
        g_ui.glyphs = (UiGlyph *)malloc((size_t)g_ui.hdr.glyph_count * sizeof(UiGlyph));
        if (!g_ui.glyphs ||
            read_exact(fd, g_ui.glyphs, (u32)g_ui.hdr.glyph_count * (u32)sizeof(UiGlyph)) < 0)
        {
            sceIoClose(fd);
            g_last_err = -14;
            return -14;
        }
    }
    if (g_ui.hdr.field_skill_count > 0)
    {
        g_ui.field_skills = (UiFieldSkill *)malloc((size_t)g_ui.hdr.field_skill_count * sizeof(UiFieldSkill));
        if (!g_ui.field_skills ||
            read_exact(fd, g_ui.field_skills, (u32)g_ui.hdr.field_skill_count * (u32)sizeof(UiFieldSkill)) < 0)
        {
            sceIoClose(fd);
            g_last_err = -15;
            return -15;
        }
    }
    if (g_ui.hdr.battle_skill_count > 0)
    {
        g_ui.battle_skills = (UiBattleSkill *)malloc((size_t)g_ui.hdr.battle_skill_count * sizeof(UiBattleSkill));
        if (!g_ui.battle_skills ||
            read_exact(fd, g_ui.battle_skills, (u32)g_ui.hdr.battle_skill_count * (u32)sizeof(UiBattleSkill)) < 0)
        {
            sceIoClose(fd);
            g_last_err = -16;
            return -16;
        }
    }
    if (g_ui.hdr.item_count > 0)
    {
        g_ui.items = (UiItemDef *)malloc((size_t)g_ui.hdr.item_count * sizeof(UiItemDef));
        if (!g_ui.items ||
            read_exact(fd, g_ui.items, (u32)g_ui.hdr.item_count * (u32)sizeof(UiItemDef)) < 0)
        {
            sceIoClose(fd);
            g_last_err = -17;
            return -17;
        }
    }
    if (g_ui.hdr.status_count > 0)
    {
        g_ui.statuses = (UiStatusDef *)malloc((size_t)g_ui.hdr.status_count * sizeof(UiStatusDef));
        if (!g_ui.statuses ||
            read_exact(fd, g_ui.statuses, (u32)g_ui.hdr.status_count * (u32)sizeof(UiStatusDef)) < 0)
        {
            sceIoClose(fd);
            g_last_err = -18;
            return -18;
        }
    }
    if (g_ui.hdr.str_pool_bytes > 0)
    {
        g_ui.str_pool = (char *)malloc((size_t)g_ui.hdr.str_pool_bytes);
        if (!g_ui.str_pool ||
            read_exact(fd, g_ui.str_pool, g_ui.hdr.str_pool_bytes) < 0)
        {
            sceIoClose(fd);
            g_last_err = -19; // Shifted from -18 to accommodate statuses
            return -19;
        }
    }

    static const SfxId ui_slots[UI_SFX_COUNT] = {
        SFX_MENU_OPEN, SFX_MENU_CLOSE, SFX_CURSOR, SFX_KNOCK,
        SFX_VOICE_KID, SFX_VOICE_FEMALE, SFX_VOICE_ADULT,
        SFX_VOICE_ROBOT, SFX_VOICE_SHY, SFX_VOICE_STRANGE,
        SFX_MENU_OPEN2, SFX_MENU_CLOSE2, SFX_BACK,
        SFX_EQUIP, SFX_CLEAR, SFX_RESTRICTED, SFX_EAT,
        SFX_HEAL_HP, SFX_HEAL_STS, SFX_GIFT_BOX, SFX_SAVE
    };
    for (int i = 0; i < UI_SFX_COUNT; ++i)
    {
        u32 n = g_ui.hdr.sfx_samples[i];
        if (n > 0)
        {
            g_ui.sfx_pcm[i] = (s16 *)malloc((size_t)n * sizeof(s16));
            if (g_ui.sfx_pcm[i] && read_exact(fd, g_ui.sfx_pcm[i], n * (u32)sizeof(s16)) == 0)
                audio_set_sfx_pcm(ui_slots[i], g_ui.sfx_pcm[i], (int)n);
        }
    }

    sceIoClose(fd);
    g_ui.loaded = 1;
    return 0;
}

static int load_dialog_pak(void)
{
    SceUID fd = open_rel_file("maps/dialog.pak");
    if (fd < 0)
    {
        g_last_err = fd;
        return -21;
    }
    if (read_exact(fd, &g_dialog.hdr, sizeof(g_dialog.hdr)) < 0 ||
        g_dialog.hdr.magic != DLG_MAGIC || g_dialog.hdr.version != DLG_VERSION)
    {
        sceIoClose(fd);
        g_last_err = -22;
        return -22;
    }
    if (g_dialog.hdr.dialog_count > 0)
    {
        g_dialog.entries = (DlgEntry *)malloc((size_t)g_dialog.hdr.dialog_count * sizeof(DlgEntry));
        if (!g_dialog.entries ||
            read_exact(fd, g_dialog.entries, (u32)g_dialog.hdr.dialog_count * (u32)sizeof(DlgEntry)) < 0)
        {
            sceIoClose(fd);
            g_last_err = -23;
            return -23;
        }
    }
    if (g_dialog.hdr.node_count > 0)
    {
        g_dialog.nodes = (DlgNode *)malloc((size_t)g_dialog.hdr.node_count * sizeof(DlgNode));
        if (!g_dialog.nodes ||
            read_exact(fd, g_dialog.nodes, (u32)g_dialog.hdr.node_count * (u32)sizeof(DlgNode)) < 0)
        {
            sceIoClose(fd);
            g_last_err = -24;
            return -24;
        }
    }
    if (g_dialog.hdr.option_count > 0)
    {
        g_dialog.options = (DlgOption *)malloc((size_t)g_dialog.hdr.option_count * sizeof(DlgOption));
        if (!g_dialog.options ||
            read_exact(fd, g_dialog.options, (u32)g_dialog.hdr.option_count * (u32)sizeof(DlgOption)) < 0)
        {
            sceIoClose(fd);
            g_last_err = -25;
            return -25;
        }
    }
    if (g_dialog.hdr.cond_count > 0)
    {
        g_dialog.conds = (DlgFlagOp *)malloc((size_t)g_dialog.hdr.cond_count * sizeof(DlgFlagOp));
        if (!g_dialog.conds ||
            read_exact(fd, g_dialog.conds, (u32)g_dialog.hdr.cond_count * (u32)sizeof(DlgFlagOp)) < 0)
        {
            sceIoClose(fd);
            g_last_err = -27;
            return -27;
        }
    }
    if (g_dialog.hdr.set_count > 0)
    {
        g_dialog.sets = (DlgFlagOp *)malloc((size_t)g_dialog.hdr.set_count * sizeof(DlgFlagOp));
        if (!g_dialog.sets ||
            read_exact(fd, g_dialog.sets, (u32)g_dialog.hdr.set_count * (u32)sizeof(DlgFlagOp)) < 0)
        {
            sceIoClose(fd);
            g_last_err = -28;
            return -28;
        }
    }
    if (g_dialog.hdr.str_pool_bytes > 0)
    {
        g_dialog.str_pool = (char *)malloc((size_t)g_dialog.hdr.str_pool_bytes);
        if (!g_dialog.str_pool ||
            read_exact(fd, g_dialog.str_pool, g_dialog.hdr.str_pool_bytes) < 0)
        {
            sceIoClose(fd);
            g_last_err = -26;
            return -26;
        }
    }
    if (g_dialog.hdr.sfx_count > 0)
    {
        g_dialog.sfx_samples = (u32 *)malloc((size_t)g_dialog.hdr.sfx_count * sizeof(u32));
        g_dialog.sfx_pcm = (s16 **)calloc(g_dialog.hdr.sfx_count, sizeof(s16 *));
        if (!g_dialog.sfx_samples || !g_dialog.sfx_pcm ||
            read_exact(fd, g_dialog.sfx_samples, (u32)g_dialog.hdr.sfx_count * (u32)sizeof(u32)) < 0)
        {
            sceIoClose(fd);
            g_last_err = -29;
            return -29;
        }
        for (u16 i = 0; i < g_dialog.hdr.sfx_count; ++i)
        {
            u32 n = g_dialog.sfx_samples[i];
            if (n > 0)
            {
                g_dialog.sfx_pcm[i] = (s16 *)malloc((size_t)n * sizeof(s16));
                if (!g_dialog.sfx_pcm[i] ||
                    read_exact(fd, g_dialog.sfx_pcm[i], n * (u32)sizeof(s16)) < 0)
                {
                    sceIoClose(fd);
                    g_last_err = -30;
                    return -30;
                }
            }
        }
    }

    sceIoClose(fd);
    memset(g_dialog.flags, 0, sizeof(g_dialog.flags));
    g_dialog.loaded = 1;
    return 0;
}

int world_init(const char *exe_path)
{
    g_exe_dir[0] = '\0';
    if (exe_path != NULL && exe_path[0] != '\0')
    {
        const char *slash = strrchr(exe_path, '/');
        const char *bslash = strrchr(exe_path, '\\');
        if (bslash != NULL && (slash == NULL || bslash > slash))
            slash = bslash;
        if (slash != NULL)
        {
            size_t dlen = (size_t)(slash - exe_path + 1);
            if (dlen < sizeof(g_exe_dir))
            {
                memcpy(g_exe_dir, exe_path, dlen);
                g_exe_dir[dlen] = '\0';
            }
        }
    }

    memset(&g_ninten, 0, sizeof(g_ninten));
    memset(&g_ui, 0, sizeof(g_ui));
    memset(&g_dialog, 0, sizeof(g_dialog));
    memset(&g_world, 0, sizeof(g_world));

    int ui_rc = load_ui_pak();
    if (ui_rc != 0)
        return ui_rc;

    int dlg_rc = load_dialog_pak();
    if (dlg_rc != 0)
        return dlg_rc;

    SceUID fd = open_rel_file("maps/ninten.pak");
    if (fd < 0)
    {
        g_last_err = fd;
        return -1;
    }

    NintHeader nh;
    if (read_exact(fd, &nh, sizeof(nh)) < 0 || nh.magic != NINT_MAGIC || nh.version != NINT_VERSION)
    {
        sceIoClose(fd);
        g_last_err = -2;
        return -2;
    }

    if (load_page_from_fd(fd, &g_ninten.page, (u16)nh.page_w, (u16)nh.page_h) < 0)
    {
        sceIoClose(fd);
        g_last_err = -3;
        return -3;
    }
    g_map_vram_mark = gfx_vram_mark();

    g_ninten.sprite_count = nh.sprite_count;
    g_ninten.anim_count = nh.anim_count;
    if (g_ninten.sprite_count > 0)
    {
        g_ninten.sprites = (WorldSpriteFrame *)malloc((size_t)g_ninten.sprite_count * sizeof(WorldSpriteFrame));
        if (!g_ninten.sprites ||
            read_exact(fd, g_ninten.sprites, (u32)g_ninten.sprite_count * (u32)sizeof(WorldSpriteFrame)) < 0)
        {
            sceIoClose(fd);
            return -4;
        }
    }
    if (g_ninten.anim_count > 0)
    {
        g_ninten.anims = (WorldAnim *)malloc((size_t)g_ninten.anim_count * sizeof(WorldAnim));
        if (!g_ninten.anims ||
            read_exact(fd, g_ninten.anims, (u32)g_ninten.anim_count * (u32)sizeof(WorldAnim)) < 0)
        {
            sceIoClose(fd);
            return -5;
        }
    }

    static const SfxId sfx_slots[4] = {SFX_DOOR_OPEN, SFX_DOOR_CLOSE, SFX_STAIRS_UP, SFX_STAIRS_DOWN};
    for (int i = 0; i < 4; ++i)
    {
        u32 n = nh.sfx_samples[i];
        if (n > 0)
        {
            g_ninten.sfx_pcm[i] = (s16 *)malloc((size_t)n * sizeof(s16));
            if (g_ninten.sfx_pcm[i] && read_exact(fd, g_ninten.sfx_pcm[i], n * (u32)sizeof(s16)) == 0)
                audio_set_sfx_pcm(sfx_slots[i], g_ninten.sfx_pcm[i], (int)n);
        }
    }
    for (int i = 0; i < SURF_COUNT; ++i)
    {
        u32 n = nh.step_samples[i];
        if (n > 0)
        {
            g_ninten.step_pcm[i] = (s16 *)malloc((size_t)n * sizeof(s16));
            if (g_ninten.step_pcm[i] && read_exact(fd, g_ninten.step_pcm[i], n * (u32)sizeof(s16)) == 0)
                audio_set_step_pcm(i, g_ninten.step_pcm[i], (int)n);
        }
    }

    sceIoClose(fd);
    return 0;
}

void world_term(void)
{
    audio_clear_external_pcms();
    world_unload_map();

    free(g_ninten.page.clut);
    if (!g_ninten.page.in_vram)
        free(g_ninten.page.swizzled);
    free(g_ninten.sprites);
    free(g_ninten.anims);
    for (int i = 0; i < 4; ++i)
        free(g_ninten.sfx_pcm[i]);
    for (int i = 0; i < SURF_COUNT; ++i)
        free(g_ninten.step_pcm[i]);
    memset(&g_ninten, 0, sizeof(g_ninten));

    free(g_ui.page.clut);
    if (!g_ui.page.in_vram)
        free(g_ui.page.swizzled);
    free(g_ui.glyphs);
    free(g_ui.field_skills);
    free(g_ui.battle_skills);
    free(g_ui.items);
    free(g_ui.statuses);
    free(g_ui.str_pool);
    for (int i = 0; i < UI_SFX_COUNT; ++i)
        free(g_ui.sfx_pcm[i]);
    memset(&g_ui, 0, sizeof(g_ui));

    free(g_dialog.entries);
    free(g_dialog.nodes);
    free(g_dialog.options);
    free(g_dialog.conds);
    free(g_dialog.sets);
    free(g_dialog.str_pool);
    if (g_dialog.sfx_pcm)
    {
        for (u16 i = 0; i < g_dialog.hdr.sfx_count; ++i)
            free(g_dialog.sfx_pcm[i]);
        free(g_dialog.sfx_pcm);
    }
    free(g_dialog.sfx_samples);
    memset(&g_dialog, 0, sizeof(g_dialog));
}

int world_load_map(const char *map_slug)
{
    char rel[128];
    snprintf(rel, sizeof(rel), "maps/%s.pak", map_slug);
    SceUID fd = open_rel_file(rel);
    if (fd < 0)
    {
        g_last_err = fd;
        return -1;
    }

    world_unload_map();
    g_last_err = 0;

    if (read_exact(fd, &g_world.hdr, sizeof(g_world.hdr)) < 0 ||
        g_world.hdr.magic != WRLD_MAGIC || g_world.hdr.version != WRLD_VERSION)
    {
        sceIoClose(fd);
        g_last_err = -2;
        return -2;
    }

    if (g_world.hdr.page_count > 0)
    {
        g_world.pages = (PakPage *)calloc(g_world.hdr.page_count, sizeof(PakPage));
        if (!g_world.pages)
        {
            sceIoClose(fd);
            world_unload_map();
            g_last_err = -3;
            return -3;
        }
        for (u16 i = 0; i < g_world.hdr.page_count; ++i)
        {
            u16 wh[2];
            if (read_exact(fd, wh, sizeof(wh)) < 0 ||
                load_page_from_fd(fd, &g_world.pages[i], wh[0], wh[1]) < 0)
            {
                sceIoClose(fd);
                world_unload_map();
                g_last_err = -4;
                return -4;
            }
        }
    }

    if (g_world.hdr.water_anim_count > 0)
    {
        g_world.water_anims = (WorldWaterAnim *)malloc((size_t)g_world.hdr.water_anim_count * sizeof(WorldWaterAnim));
        if (!g_world.water_anims ||
            read_exact(fd, g_world.water_anims, (u32)g_world.hdr.water_anim_count * (u32)sizeof(WorldWaterAnim)) < 0)
        {
            sceIoClose(fd);
            world_unload_map();
            g_last_err = -5;
            return -5;
        }
    }
    if (g_world.hdr.tile_count > 0)
    {
        g_world.tiles = (WorldTile *)malloc((size_t)g_world.hdr.tile_count * sizeof(WorldTile));
        if (!g_world.tiles)
        {
            sceIoClose(fd);
            world_unload_map();
            g_last_err = -6;
            return -6;
        }
        static WorldTileDisk chunk[512];
        u32 done = 0;
        while (done < g_world.hdr.tile_count)
        {
            u32 batch = g_world.hdr.tile_count - done;
            if (batch > 512u)
                batch = 512u;
            if (read_exact(fd, chunk, batch * (u32)sizeof(WorldTileDisk)) < 0)
            {
                sceIoClose(fd);
                world_unload_map();
                g_last_err = -6;
                return -6;
            }
            for (u32 j = 0; j < batch; ++j)
            {
                const WorldTileDisk *td = &chunk[j];
                WorldTile *dst = &g_world.tiles[done + j];
                dst->x = td->x;
                dst->y = td->y;
                dst->sx0 = scale15_floor(td->x);
                dst->sy0 = scale15_floor(td->y);
                dst->sx1 = scale15_floor((int)td->x + (int)td->w);
                dst->sy1 = scale15_floor((int)td->y + (int)td->h);
                dst->sort_y = td->sort_y;
                dst->w = td->w;
                dst->h = td->h;
                dst->u0 = td->u0;
                dst->v0 = td->v0;
                dst->u1 = td->u1;
                dst->v1 = td->v1;
                dst->water_anim = td->water_anim;
                dst->order = td->order;
                dst->page = td->page;
                dst->layer = td->layer;
                dst->sublayer = td->sublayer;
                dst->flags = td->flags;
            }
            done += batch;
        }
        qsort(g_world.tiles, g_world.hdr.tile_count, sizeof(WorldTile), cmp_tile_load);

        g_world.sub0_count = 0;
        u32 idx = 0;
        while (idx < g_world.hdr.tile_count && g_world.tiles[idx].layer == 0)
        {
            u8 sub = g_world.tiles[idx].sublayer;
            u32 start = idx;
            int mh = 16;
            while (idx < g_world.hdr.tile_count &&
                   g_world.tiles[idx].layer == 0 &&
                   g_world.tiles[idx].sublayer == sub)
            {
                if ((int)g_world.tiles[idx].h > mh)
                    mh = (int)g_world.tiles[idx].h;
                ++idx;
            }
            if (g_world.sub0_count < MAX_GROUND_SUBS)
            {
                g_world.sub0[g_world.sub0_count].start = start;
                g_world.sub0[g_world.sub0_count].end = idx;
                g_world.sub0[g_world.sub0_count].max_h = mh;
                ++g_world.sub0_count;
            }
        }
        g_world.layer1_start = idx;
        while (idx < g_world.hdr.tile_count && g_world.tiles[idx].layer == 1)
            ++idx;
        g_world.layer2_start = idx;
    }
    if (g_world.hdr.poly_count > 0)
    {
        g_world.polys = (WorldPoly *)malloc((size_t)g_world.hdr.poly_count * sizeof(WorldPoly));
        if (!g_world.polys ||
            read_exact(fd, g_world.polys, g_world.hdr.poly_count * (u32)sizeof(WorldPoly)) < 0)
        {
            sceIoClose(fd);
            world_unload_map();
            g_last_err = -7;
            return -7;
        }
    }
    if (g_world.hdr.door_count > 0)
    {
        g_world.doors = (WorldDoor *)malloc((size_t)g_world.hdr.door_count * sizeof(WorldDoor));
        if (!g_world.doors ||
            read_exact(fd, g_world.doors, (u32)g_world.hdr.door_count * (u32)sizeof(WorldDoor)) < 0)
        {
            sceIoClose(fd);
            world_unload_map();
            g_last_err = -8;
            return -8;
        }
    }
    if (g_world.hdr.openable_count > 0)
    {
        g_world.openables = (WorldOpenable *)malloc((size_t)g_world.hdr.openable_count * sizeof(WorldOpenable));
        g_world.openable_state = (u8 *)calloc(g_world.hdr.openable_count, sizeof(u8));
        g_world.openable_timer = (float *)calloc(g_world.hdr.openable_count, sizeof(float));
        if (!g_world.openables || !g_world.openable_state || !g_world.openable_timer ||
            read_exact(fd, g_world.openables, (u32)g_world.hdr.openable_count * (u32)sizeof(WorldOpenable)) < 0)
        {
            sceIoClose(fd);
            world_unload_map();
            g_last_err = -9;
            return -9;
        }
    }
    if (g_world.hdr.camarea_count > 0)
    {
        g_world.camareas = (WorldCamarea *)malloc((size_t)g_world.hdr.camarea_count * sizeof(WorldCamarea));
        if (!g_world.camareas ||
            read_exact(fd, g_world.camareas, (u32)g_world.hdr.camarea_count * (u32)sizeof(WorldCamarea)) < 0)
        {
            sceIoClose(fd);
            world_unload_map();
            g_last_err = -10;
            return -10;
        }
    }
    if (g_world.hdr.stepzone_count > 0)
    {
        g_world.stepzones = (WorldStepZone *)malloc((size_t)g_world.hdr.stepzone_count * sizeof(WorldStepZone));
        if (!g_world.stepzones ||
            read_exact(fd, g_world.stepzones, (u32)g_world.hdr.stepzone_count * (u32)sizeof(WorldStepZone)) < 0)
        {
            sceIoClose(fd);
            world_unload_map();
            g_last_err = -11;
            return -11;
        }
    }
    if (g_world.hdr.threadmill_count > 0)
    {
        g_world.threadmills = (WorldThreadmill *)malloc((size_t)g_world.hdr.threadmill_count * sizeof(WorldThreadmill));
        if (!g_world.threadmills ||
            read_exact(fd, g_world.threadmills, (u32)g_world.hdr.threadmill_count * (u32)sizeof(WorldThreadmill)) < 0)
        {
            sceIoClose(fd);
            world_unload_map();
            g_last_err = -12;
            return -12;
        }
    }
    if (g_world.hdr.npc_count > 0)
    {
        g_world.npcs = (WorldNpc *)malloc((size_t)g_world.hdr.npc_count * sizeof(WorldNpc));
        if (!g_world.npcs ||
            read_exact(fd, g_world.npcs, (u32)g_world.hdr.npc_count * (u32)sizeof(WorldNpc)) < 0)
        {
            sceIoClose(fd);
            world_unload_map();
            g_last_err = -13;
            return -13;
        }
    }
    if (g_world.hdr.interact_count > 0)
    {
        g_world.interacts = (WorldInteract *)malloc((size_t)g_world.hdr.interact_count * sizeof(WorldInteract));
        if (!g_world.interacts ||
            read_exact(fd, g_world.interacts, (u32)g_world.hdr.interact_count * (u32)sizeof(WorldInteract)) < 0)
        {
            sceIoClose(fd);
            world_unload_map();
            g_last_err = -14;
            return -14;
        }
    }
    if (g_world.hdr.npc_sprite_count > 0)
    {
        g_world.npc_sprites = (WorldSpriteFrame *)malloc((size_t)g_world.hdr.npc_sprite_count * sizeof(WorldSpriteFrame));
        if (!g_world.npc_sprites ||
            read_exact(fd, g_world.npc_sprites, (u32)g_world.hdr.npc_sprite_count * (u32)sizeof(WorldSpriteFrame)) < 0)
        {
            sceIoClose(fd);
            world_unload_map();
            g_last_err = -15;
            return -15;
        }
    }
    if (g_world.hdr.npc_anim_count > 0)
    {
        g_world.npc_anims = (WorldAnim *)malloc((size_t)g_world.hdr.npc_anim_count * sizeof(WorldAnim));
        if (!g_world.npc_anims ||
            read_exact(fd, g_world.npc_anims, (u32)g_world.hdr.npc_anim_count * (u32)sizeof(WorldAnim)) < 0)
        {
            sceIoClose(fd);
            world_unload_map();
            g_last_err = -16;
            return -16;
        }
    }
    if (g_world.hdr.present_count > 0)
    {
        g_world.presents = (WorldPresent *)malloc((size_t)g_world.hdr.present_count * sizeof(WorldPresent));
        if (!g_world.presents ||
            read_exact(fd, g_world.presents, (u32)g_world.hdr.present_count * (u32)sizeof(WorldPresent)) < 0)
        {
            sceIoClose(fd);
            world_unload_map();
            g_last_err = -17;
            return -17;
        }
    }

    sceIoClose(fd);
    g_world.is_podunk = (strcmp(g_world.hdr.map_name, "podunk") == 0);
    g_world.need_door_sync = 1;
    g_world.loaded = 1;
    npc_reset_runtime(&g_world);
    audio_play_bgm(g_exe_dir, g_world.hdr.bgm_name);
    return 0;
}

void world_unload_map(void)
{
    audio_set_footstep(0, SURF_GRASS);
    if (g_world.pages)
    {
        for (u16 i = 0; i < g_world.hdr.page_count; ++i)
        {
            free(g_world.pages[i].clut);
            if (!g_world.pages[i].in_vram)
                free(g_world.pages[i].swizzled);
        }
        free(g_world.pages);
    }
    free(g_world.water_anims);
    free(g_world.tiles);
    free(g_world.polys);
    free(g_world.doors);
    free(g_world.openables);
    free(g_world.openable_state);
    free(g_world.openable_timer);
    free(g_world.camareas);
    free(g_world.stepzones);
    free(g_world.threadmills);
    free(g_world.npcs);
    free(g_world.interacts);
    free(g_world.npc_sprites);
    free(g_world.npc_anims);
    free(g_world.presents);
    memset(&g_world, 0, sizeof(g_world));
    gfx_vram_restore(g_map_vram_mark);
}

int world_last_error(void)
{
    return g_last_err;
}

const char *world_current_map_name(void)
{
    return g_world.loaded ? g_world.hdr.map_name : "none";
}

void world_get_spawn(float *out_x, float *out_y)
{
    *out_x = g_world.loaded ? (float)g_world.hdr.spawn_x : 0.0f;
    *out_y = g_world.loaded ? (float)g_world.hdr.spawn_y : 0.0f;
}

WorldMap *world_get_map(void)
{
    return &g_world;
}

const NintenAssets *world_get_ninten(void)
{
    return &g_ninten;
}

const UiAssets *world_get_ui(void)
{
    return &g_ui;
}

DialogDb *world_get_dialog_db(void)
{
    return &g_dialog;
}