#ifndef FJ_HUD_H
#define FJ_HUD_H

#include "play.h"

/* Loads the status bar and weapon graphics. Returns NULL on success, or an
   error message. */
const char *hud_init(void);
void hud_free(void);

/* Draws the weapon over the 3D view and the status bar below it.
   fps < 0 hides the frame counter. */
void hud_draw(const player_t *pl, int fps);

#endif
