#ifndef ENCORE_SYSTEM_H
#define ENCORE_SYSTEM_H

#include <pspctrl.h>
#include <psptypes.h>

typedef struct {
    u32 held;
    u32 pressed;
    float stick_x; /* -1.0f .. 1.0f with deadzone */
    float stick_y; /* -1.0f .. 1.0f with deadzone */
} InputState;

void sys_init(void);
int sys_running(void);
void sys_poll_input(InputState *in);
int sys_toggle_clock_333(void);
int sys_is_clock_333(void);
void sys_shutdown_exit(void);
void sys_request_exit(void);

#endif