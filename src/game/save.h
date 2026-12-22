#ifndef ENCORE_SAVE_H
#define ENCORE_SAVE_H

#include "player/player.h"

int save_run_dialog(int is_save, PlayerState *player); /* 1 = saved/loaded, 0 = cancelled/error */
int save_last_error(void);

#endif