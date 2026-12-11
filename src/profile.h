#ifndef FJ_PROFILE_H
#define FJ_PROFILE_H

#include "menu.h"

/*
 * The settings a platform starts with, before the settings file (if there
 * is one) changes any of them: the screen it has, what it can afford.
 *
 *   DOS                       320x200, the game's own size; the middle of
 *                             everything else, as tuned for a 486 DX2-66
 *   PSP, 3DS                  the screen's own size (480x272, 400x240)
 *   Vita                      half its screen (480x272, shown twice as big)
 *   desktop, web, Android     the window's size, with everything at its best
 *
 * The HUD scales by whole numbers on the low-end platforms (crisp) and by
 * any amount on the modern ones.
 */
void profile_apply(settings_t *s);

#endif
