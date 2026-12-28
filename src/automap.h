#ifndef FJ_AUTOMAP_H
#define FJ_AUTOMAP_H

/*
 * The map (Tab): the level from above, north up, showing only the walls the
 * player has seen. WASD moves it; the arrows or the mouse wheel zoom; Tab or
 * Esc go back. The game waits while it is open, unless other people are in it.
 */

#include <stdbool.h>

#include "gfx.h"

/* Opens the map centred on the player. */
void am_open(void);
void am_close(void);
bool am_active(void);
/* Every tic of play, map open (`looking`) or not: keeps track of what the hints show. */
void am_tick(bool looking);
/* One game tic of input: keys just pressed and keys held (by key code). */
void am_update(const bool *pressed, const bool *down);
/* Draws the whole screen: the map, and the level's name and stats over it. */
void am_draw(const gfx_color *palette, int level, const char *level_name);
/* A small map round the player, with no text, for a second screen. */
void am_draw_mini(const gfx_color *palette);

#endif
