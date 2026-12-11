#ifndef FJ_GAME_H
#define FJ_GAME_H

#include <stdbool.h>
#include <stddef.h>

/* Game ticks run at a fixed rate: 35 Hz, half the VGA mode 13h refresh. */
#define GAME_TICK_HZ 35

/* Levels are maps/level01.map .. levelNN.map, played in order. */
#define NUM_LEVELS 32

/* Loads resources from the open DATA.PAK. Returns NULL on success, or an
   error message. */
/* lang: language code from the command line (-lang), or NULL for the
   system's. */
const char *game_init(const char *lang);
void game_shutdown(void);
/* Advances one fixed tick. Returns false when the game wants to quit. */
bool game_update(void);
void game_draw(void);
/* After game_update returned false: why, if it was an error (else NULL). */
const char *game_error(void);

/* Developer benchmark (-bench): starts level 1 in resolution `res` and
   detail `detail` (-1: as set), turns once on the spot over `frames`
   frames, and appends the time per frame to the file at `path`. Call
   instead of the game loop, after plat_init. */
void game_bench(int res, int detail, int skill, int frames, const char *path);
/* A line about what the game is doing, for a crash report. */
void game_describe(char *buf, size_t size);
/* Loads every level, to see that they are all sound: NULL, or what is wrong. */
const char *game_check_maps(void);

#endif
