#ifndef FJ_GAME_H
#define FJ_GAME_H

#include <stdbool.h>

/* Game ticks run at a fixed rate: 35 Hz, half the VGA mode 13h refresh. */
#define GAME_TICK_HZ 35

/* Loads resources from the open DATA.PAK. Returns NULL on success, or an
   error message. */
const char *game_init(void);
void game_shutdown(void);
/* Advances one fixed tick. Returns false when the game wants to quit. */
bool game_update(void);
void game_draw(void);

#endif
