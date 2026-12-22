#include "game/save.h"
#include "core/audio.h"
#include "core/gfx.h"
#include "core/system.h"
#include "game/party.h"
#include "ui/dialogue.h"
#include "ui/font.h"
#include "world/pak_types.h"
#include "world/world_load.h"

#include <pspdisplay.h>
#include <pspgu.h>
#include <pspkernel.h>
#include <psputility.h>
#include <psputility_savedata.h>
#include <stdio.h>
#include <string.h>

#define SAVE_MAGIC   0x4556534Du /* 'MSVE' */
#define SAVE_VERSION 1u

typedef struct {
    u32 magic;
    u32 version;
    GameSettings settings;
    u32 cash;
    u32 bank;
    char map_name[32];
    float player_x;
    float player_y;
    int player_dir;
    int party_count;
    PartyMemberState members[MAX_PARTY_MEMBERS];
    int key_count;
    InvSlot key_items[MAX_KEY_SLOTS];
    u8 flags[MAX_FLAGS];
} EncoreSaveBlob;

static EncoreSaveBlob __attribute__((aligned(16))) g_save_blob;
static char g_save_slot_list[][20] = {"SLOT0", "SLOT1", "SLOT2", ""};

static int g_last_save_err = 0;
static PspUtilitySavedataListSaveNewData g_new_data;
static char g_new_data_title[] = "New Save";

static void pack_save_blob(const PlayerState *p)
{
    memset(&g_save_blob, 0, sizeof(g_save_blob));
    g_save_blob.magic = SAVE_MAGIC;
    g_save_blob.version = SAVE_VERSION;
    g_save_blob.settings = *party_settings();
    g_save_blob.cash = party_get_cash();
    g_save_blob.bank = party_get_bank();
    snprintf(g_save_blob.map_name, sizeof(g_save_blob.map_name), "%s", world_current_map_name());
    if (p)
    {
        g_save_blob.player_x = p->x;
        g_save_blob.player_y = p->y;
        g_save_blob.player_dir = p->dir;
    }
    g_save_blob.party_count = party_get_count();
    for (int i = 0; i < MAX_PARTY_MEMBERS; ++i)
    {
        const PartyMemberState *m = party_get_member(i);
        if (m) g_save_blob.members[i] = *m;
    }
    const InvSlot *keys = party_get_raw_key_items(&g_save_blob.key_count);
    memcpy(g_save_blob.key_items, keys, sizeof(g_save_blob.key_items));
    const DialogDb *db = world_get_dialog_db();
    if (db->loaded)
        memcpy(g_save_blob.flags, db->flags, sizeof(g_save_blob.flags));
}

static int apply_save_blob(PlayerState *p)
{
    if (g_save_blob.magic != SAVE_MAGIC || g_save_blob.version != SAVE_VERSION)
        return 0;

    *party_settings() = g_save_blob.settings;
    ui_set_flavor(g_save_blob.settings.menu_flavor);
    audio_set_volumes(g_save_blob.settings.master_vol,
                      g_save_blob.settings.music_vol,
                      g_save_blob.settings.sfx_vol);
    party_set_cash(g_save_blob.cash);
    party_set_bank(g_save_blob.bank);
    party_set_raw_count(g_save_blob.party_count);
    for (int i = 0; i < g_save_blob.party_count && i < MAX_PARTY_MEMBERS; ++i)
    {
        PartyMemberState *dst = party_get_member_mut(i);
        if (dst) *dst = g_save_blob.members[i];
    }
    int cur_k = 0;
    InvSlot *dst_k = party_get_raw_key_items(&cur_k);
    memcpy(dst_k, g_save_blob.key_items, sizeof(g_save_blob.key_items));
    party_set_raw_key_count(g_save_blob.key_count);

    DialogDb *db = world_get_dialog_db();
    if (db->loaded)
        memcpy(db->flags, g_save_blob.flags, sizeof(db->flags));

    if (g_save_blob.map_name[0] != '\0')
        world_load_map(g_save_blob.map_name);
    if (p)
    {
        p->x = g_save_blob.player_x;
        p->y = g_save_blob.player_y;
        p->dir = g_save_blob.player_dir;
        p->anim_state = 0;
        p->frame_idx = 0;
    }
    return 1;
}

int save_last_error(void)
{
    return g_last_save_err;
}

int save_run_dialog(int is_save, PlayerState *player)
{
    SceUtilitySavedataParam param;
    memset(&param, 0, sizeof(param));
    memset(&g_new_data, 0, sizeof(g_new_data));
    g_last_save_err = 0;

    param.base.size = sizeof(param);
    param.base.language = PSP_SYSTEMPARAM_LANGUAGE_ENGLISH;
    param.base.buttonSwap = PSP_UTILITY_ACCEPT_CIRCLE;
    param.base.graphicsThread = 0x11;
    param.base.accessThread = 0x13;
    param.base.fontThread = 0x12;
    param.base.soundThread = 0x10;

    param.mode = is_save ? PSP_UTILITY_SAVEDATA_LISTSAVE : PSP_UTILITY_SAVEDATA_LISTLOAD;
    param.bind = 0;
    param.overwrite = 1;
    snprintf(param.gameName, sizeof(param.gameName), "MENCORE01");
    snprintf(param.saveName, sizeof(param.saveName), "%s", is_save ? "<>" : "");
    param.saveNameList = g_save_slot_list;
    snprintf(param.fileName, sizeof(param.fileName), "DATA.BIN");

    if (is_save)
    {
        g_new_data.title = g_new_data_title;
        param.newData = &g_new_data;
        param.focus = PSP_UTILITY_SAVEDATA_FOCUS_FIRSTEMPTY;
        pack_save_blob(player);
    }
    else
    {
        param.newData = NULL;
        param.focus = PSP_UTILITY_SAVEDATA_FOCUS_LATEST;
        memset(&g_save_blob, 0, sizeof(g_save_blob));
    }

    param.dataBuf = &g_save_blob;
    param.dataBufSize = sizeof(g_save_blob);
    param.dataSize = sizeof(g_save_blob);

    snprintf(param.sfoParam.title, sizeof(param.sfoParam.title), "MOTHER: Encore PSP");
    snprintf(param.sfoParam.savedataTitle, sizeof(param.sfoParam.savedataTitle),
             "%s - %s", world_current_map_name(), party_get_member(0)->nickname);
    snprintf(param.sfoParam.detail, sizeof(param.sfoParam.detail),
             "Level %d  Cash $%u", party_get_member(0)->level, (unsigned int)party_get_cash());

#if defined(_PSP_FW_VERSION) && _PSP_FW_VERSION >= 200
    memcpy(param.key, "MENCORE2026PSP01", 16);
    param.secureVersion = 0;
#endif

    sceKernelDcacheWritebackRange(&g_save_blob, sizeof(g_save_blob));
    int init_rc = sceUtilitySavedataInitStart(&param);
    if (init_rc < 0)
    {
        g_last_save_err = init_rc;
        return 0;
    }

    int done = 0;
    while (!done && sys_running())
    {
        gfx_begin_frame(0xFF000000u);
        sceGuFinish();
        sceGuSync(GU_SYNC_FINISH, GU_SYNC_WHAT_DONE);

        int st = sceUtilitySavedataGetStatus();
        switch (st)
        {
            case PSP_UTILITY_DIALOG_VISIBLE:
                sceUtilitySavedataUpdate(1);
                break;
            case PSP_UTILITY_DIALOG_QUIT:
                sceUtilitySavedataShutdownStart();
                break;
            case PSP_UTILITY_DIALOG_NONE:
            case PSP_UTILITY_DIALOG_FINISHED:
                done = 1;
                break;
            default:
                break;
        }
        sceDisplayWaitVblankStart();
        sceGuSwapBuffers();
    }

    g_last_save_err = param.base.result;
    if (param.base.result == 0)
    {
        if (is_save)
        {
            audio_play_sfx(SFX_SAVE);
            return 1;
        }
        return apply_save_blob(player);
    }
    return 0;
}