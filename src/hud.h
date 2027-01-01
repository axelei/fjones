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
/* The weapon slots and keycards as on the status bar, HUD_INVENTORY_W x
   HUD_INVENTORY_H, top left at page position (x, y). */
#define HUD_INVENTORY_W 90
#define HUD_INVENTORY_H 27
void hud_draw_inventory(const player_t *pl, int x, int y);
/* Screen rows above the status bar: the 3D view's height. */
int hud_view_height(void);
/* With two screens the status bar is not drawn with the view: the view takes the
   whole screen, and hud_draw_bar draws the bar on the other one. */
void hud_set_split(bool on);
void hud_draw_bar(const player_t *pl);
/* Split screen: the weapon (smaller), the power-ups, and health, ammunition, armour and keys along
   the bottom of one player's view. */
void hud_draw_view_weapon(const player_t *pl); /* (first: a hurt player's view is reddened) */
void hud_draw_view(const player_t *pl, int fps);
/* A spoken line, centred, on one or two rows ending at page row `bottom`
   (the UI anchor is the caller's). */
void hud_subtitle(const char *text, int bottom);

#endif
