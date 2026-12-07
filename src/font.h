#ifndef FJ_FONT_H
#define FJ_FONT_H

/*
 * Bitmap fonts for messages, menus and screens (fonts/small.fnt and
 * fonts/medium.fnt, built by tools/mkpak.py from data/fonts/).
 *
 * Text is UTF-8; characters up to U+00FF (Latin-1) are drawn and anything
 * beyond shows as '?'. Bytes that are not valid UTF-8 are taken as Latin-1.
 * '\n' starts a new line in font_draw_wrapped().
 *
 * Glyphs store a shade (0 dark - 15 light) per pixel, and a tint maps the
 * shades onto colors of the current palette, so any text can take any
 * tint. Each font has a default tint (TINT_DEFAULT): red for the small
 * font, chrome for the medium one.
 */

#include "gfx.h"

typedef enum { FONT_SMALL, FONT_MEDIUM, NUM_FONTS } font_id;

typedef enum {
    TINT_DEFAULT = -1,
    TINT_CHROME, TINT_RED, TINT_GOLD, TINT_GREEN, TINT_BLUE, TINT_GRAY,
    NUM_TINTS
} tint_id;

/* Loads the fonts from the PAK and builds the tints for `palette`.
   Returns NULL on success or an error message. */
const char *font_init(const gfx_color *palette);
void font_shutdown(void);

/* Rebuilds the tint tables for another palette (the title and win screens
   have their own). Cheap, and does nothing if the palette is unchanged. */
void font_set_palette(const gfx_color *palette);

/* Draws text with the top of the capitals at y (accents rise above it).
   Returns the x just past the text. */
int font_draw(font_id font, int x, int y, const char *text, tint_id tint);
/* Draws text centered on the screen; returns its left x. */
int font_draw_centered(font_id font, int y, const char *text, tint_id tint);
/* Draws text word-wrapped to `width` pixels; returns the number of lines. */
int font_draw_wrapped(font_id font, int x, int y, int width, const char *text, tint_id tint);
/* The same, drawing only the lines wholly between rows top and bottom
   (exclusive); still returns the number of lines of the whole text. */
int font_draw_wrapped_clipped(font_id font, int x, int y, int width, const char *text,
                              tint_id tint, int top, int bottom);

int font_width(font_id font, const char *text);
/* Height of the capitals, and the distance between lines of text. */
int font_cap_height(font_id font);
int font_line_height(font_id font);

#endif
