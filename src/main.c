#include <pspkernel.h>
#include <psprtc.h>
#include <stdio.h>

#include "core/audio.h"
#include "core/gfx.h"
#include "core/system.h"
#include "game/party.h"
#include "player/player.h"
#include "ui/dialogue.h"
#include "ui/menu.h"
#include "world/npc.h"
#include "world/world_load.h"
#include "world/world_render.h"

PSP_MODULE_INFO("EncoreStep3C", 0, 1, 0);
PSP_MAIN_THREAD_ATTR(PSP_THREAD_ATTR_USER);
PSP_HEAP_SIZE_KB(-2048);

int main(int argc, char *argv[])
{
    const char *exe_path = (argc > 0 && argv != NULL) ? argv[0] : NULL;

    sys_init();
    gfx_init();

    gfx_begin_frame(0xFF000000u);
    gfx_draw_text_hud(16, 120, 2, 0xFFFFFFFFu, "LOADING WORLD...");
    gfx_end_frame();

    audio_init(exe_path, "bgm.mp3");

    int init_rc = world_init(exe_path);
    dialogue_init();
    party_init();
    menu_init();
    int load_rc = (init_rc == 0) ? world_load_map("podunk") : init_rc;

    PlayerState player;
    player_init(&player);
    menu_bind_player(&player);

    int noclip = 0;
    int show_cols = 0;

    u64 prev_tick = 0, curr_tick = 0;
    u32 tick_res = sceRtcGetTickResolution();
    sceRtcGetCurrentTick(&prev_tick);

    float anim_time = 0.0f;
    int fps_frames = 0;
    int display_fps = 60;
    float fps_accum = 0.0f;
    char hud[96];

    while (sys_running())
    {
        InputState in;
        sys_poll_input(&in);

        sceRtcGetCurrentTick(&curr_tick);
        float dt = (tick_res > 0) ? ((float)(curr_tick - prev_tick) / (float)tick_res) : (1.0f / 60.0f);
        prev_tick = curr_tick;
        if (dt > 0.1f)
            dt = 0.1f;
        anim_time += dt;

        fps_accum += dt;
        ++fps_frames;
        if (fps_accum >= 0.5f)
        {
            display_fps = (int)((float)fps_frames / fps_accum + 0.5f);
            fps_frames = 0;
            fps_accum = 0.0f;
        }

        WorldMap *map = world_get_map();
        float vx = 0.0f;
        float vy = 0.0f;
        int running = 0;

        if (dialogue_is_active())
        {
            dialogue_update(&in, dt);
        }
        else if (menu_is_active())
        {
            menu_update(&in, dt);
        }
        else
        {
            vx = in.stick_x;
            vy = in.stick_y;
            if (in.held & PSP_CTRL_LEFT)  vx -= 1.0f;
            if (in.held & PSP_CTRL_RIGHT) vx += 1.0f;
            if (in.held & PSP_CTRL_UP)    vy -= 1.0f;
            if (in.held & PSP_CTRL_DOWN)  vy += 1.0f;

            running = ((in.held & PSP_CTRL_TRIANGLE) != 0);
            if ((in.pressed & PSP_CTRL_CIRCLE) && player_get_fade_alpha() <= 0.01f)
            {
                npc_try_interact(map, &player);
            }
            else if ((in.pressed & PSP_CTRL_SQUARE) && player_get_fade_alpha() <= 0.01f)
            {
                menu_open();
            }
            if (in.pressed & PSP_CTRL_LTRIGGER) noclip = !noclip;
            if (in.pressed & PSP_CTRL_RTRIGGER) show_cols = !show_cols;
        }

        if (in.pressed & PSP_CTRL_START)  audio_toggle_bgm_pause();
        if (in.pressed & PSP_CTRL_SELECT) sys_toggle_clock_333();

        player_update(&player, map, vx, vy, running, noclip, dt);
        npc_update_all(map, &player, dt);

        gfx_begin_frame(0xFF1C1C1Cu);
        if (load_rc == 0)
        {
            world_render_draw(map, &player, anim_time, show_cols, player_get_fade_alpha());
            dialogue_draw(anim_time);
            menu_draw(anim_time);
            snprintf(hud, sizeof(hud), "FPS:%d %s %d/%d %s%s BGM:%s",
                     display_fps,
                     world_current_map_name(),
                     (int)player.x, (int)player.y,
                     noclip ? "NC " : "",
                     sys_is_clock_333() ? "333" : "222",
                     audio_get_bgm_status());
        }
        else
        {
            snprintf(hud, sizeof(hud), "ERR LOADING WORLD: %d / %08X", load_rc, (unsigned int)world_last_error());
        }
        if (!menu_is_active() || show_cols)
            gfx_draw_text_hud(8, 8, 2, 0xFFFFFFFFu, hud);
        gfx_end_frame();
    }

    world_term();
    audio_term();
    gfx_term();
    sys_shutdown_exit();
    return 0;
}