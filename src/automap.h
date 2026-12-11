#ifndef FJ_AUTOMAP_H
#define FJ_AUTOMAP_H

/*
 * The map (Tab): the level from above, north up, showing only the walls the
 * player has seen. The game waits while it is open: the arrows move the
 * map, W/S zoom, Tab or Esc go back.
 */

#include <stdbool.h>

#include "gfx.h"

/* Opens the map centred on the player. */
void am_open(void);
void am_close(void);
bool am_active(void);
/* One game tic of input: keys just pressed and keys held (by key code). */
void am_update(const bool *pressed, const bool *down);
/* Draws the whole screen: the map, and the level's name and stats over it. */
void am_draw(const gfx_color *palette, int level, const char *level_name);
/* A small map round the player, with no text, for a second screen. */
void am_draw_mini(const gfx_color *palette);

#endif
