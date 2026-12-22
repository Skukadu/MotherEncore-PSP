#include "system.h"

#include <pspkernel.h>
#include <psppower.h>
#include <string.h>

static volatile int g_running = 1;
static int g_clock_333 = 0;
static u32 g_prev_buttons = 0;

static int exit_callback(int arg1, int arg2, void *common) {
    (void)arg1;
    (void)arg2;
    (void)common;
    g_running = 0;
    return 0;
}

static int callback_thread(SceSize args, void *argp) {
    (void)args;
    (void)argp;
    int cbid = sceKernelCreateCallback("ExitCallback", exit_callback, NULL);
    if (cbid >= 0) {
        sceKernelRegisterExitCallback(cbid);
    }
    sceKernelSleepThreadCB();
    return 0;
}

void sys_init(void) {
    SceUID thid = sceKernelCreateThread("CallbackThread", callback_thread, 0x11, 0xFA0, 0, NULL);
    if (thid >= 0) {
        sceKernelStartThread(thid, 0, NULL);
    }
    sceCtrlSetSamplingCycle(0);
    sceCtrlSetSamplingMode(PSP_CTRL_MODE_ANALOG);
    g_prev_buttons = 0;
}

int sys_running(void) {
    return g_running;
}

static float norm_axis(unsigned char raw) {
    int centered = (int)raw - 128;
    const int deadzone = 24;
    if (centered > -deadzone && centered < deadzone) {
        return 0.0f;
    }
    if (centered < 0) {
        return (float)(centered + deadzone) / (float)(128 - deadzone);
    }
    return (float)(centered - deadzone) / (float)(127 - deadzone);
}

void sys_poll_input(InputState *in) {
    SceCtrlData pad;
    memset(&pad, 0, sizeof(pad));
    sceCtrlPeekBufferPositive(&pad, 1);

    in->held = pad.Buttons;
    in->pressed = pad.Buttons & ~g_prev_buttons;
    g_prev_buttons = pad.Buttons;

    in->stick_x = norm_axis(pad.Lx);
    in->stick_y = norm_axis(pad.Ly);
}

int sys_toggle_clock_333(void) {
    int next = !g_clock_333;
    int rc = next ? scePowerSetClockFrequency(333, 333, 166)
                  : scePowerSetClockFrequency(222, 222, 111);
    if (rc == 0) {
        g_clock_333 = next;
    }
    return g_clock_333;
}

int sys_is_clock_333(void) {
    return g_clock_333;
}

void sys_shutdown_exit(void) {
    sceKernelExitGame();
}

void sys_request_exit(void) {
    g_running = 0;
}