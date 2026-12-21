/* Little pictures of gamepad buttons and sticks, as the pad in use shows
   them: PlayStation shapes, Xbox or Nintendo letters. */
#ifndef FJ_PADICONS_H
#define FJ_PADICONS_H

#include "font.h"
#include "gfx.h"

#define PADICON_H 11

/* Picks their colours from this palette. */
void padicons_palette(const gfx_color *pal);

/* Draws button PAD_* in the style PAD_STYLE_* (not NONE) with its left top
   corner at (x, y); returns how wide it is. */
int padicon_button(int x, int y, int style, int button);

/* The same for a stick itself, the left one or the right one. */
int padicon_stick(int x, int y, bool right);

/* What a button PAD_* is called in that style, for running text ("ZR", "CROSS"). */
const char *padicon_name(int style, int button);

/* Hints with pictures in them. The text has {name|words} in it: with a gamepad
   in the player's hands a button's picture goes there, else the words. Names:
   ok (A), back (B), clear (X), alt (Y), start, view, lb, rb (the shoulder buttons), move (the left stick). */
int padhint_width(font_id font, const char *text);
int padhint_draw(font_id font, int x, int y, const char *text, tint_id tint);
int padhint_draw_centered(font_id font, int y, const char *text, tint_id tint);

#endif
