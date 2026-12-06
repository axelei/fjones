#ifndef FJ_GAME_H
#define FJ_GAME_H

#include <stdbool.h>

/* Game ticks run at a fixed rate, matching mode 13h's 70 Hz refresh. */
#define GAME_TICK_HZ 70

void game_init(void);
/* Advances one fixed tick. Returns false when the game wants to quit. */
bool game_update(void);
void game_draw(void);

#endif
