#ifndef FJ_HUD_H
#define FJ_HUD_H

#include "play.h"

/* Loads the status bar, face and icon graphics. Returns NULL on success, or
   an error message. */
const char *hud_init(void);
void hud_free(void);

/* Advances the face animation; call once per game tic while playing. */
void hud_tick(const player_t *pl);

/* Draws the weapon over the 3D view and the status bar below it.
   fps < 0 hides the frame counter. */
void hud_draw(const player_t *pl, int fps);
/* Screen rows above the status bar: the 3D view's height. */
int hud_view_height(void);

#endif
