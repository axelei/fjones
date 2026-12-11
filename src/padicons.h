/* Little pictures of gamepad buttons and sticks, as the pad in use shows
   them: PlayStation shapes, Xbox or Nintendo letters. */
#ifndef FJ_PADICONS_H
#define FJ_PADICONS_H

#include "gfx.h"

#define PADICON_H 11

/* Picks their colours from this palette. */
void padicons_palette(const gfx_color *pal);

/* Draws button PAD_* in the style PAD_STYLE_* (not NONE) with its left top
   corner at (x, y); returns how wide it is. */
int padicon_button(int x, int y, int style, int button);

/* The same for a stick itself, the left one or the right one. */
int padicon_stick(int x, int y, bool right);

#endif
