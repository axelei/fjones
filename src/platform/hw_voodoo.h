#ifndef FJ_HW_VOODOO_H
#define FJ_HW_VOODOO_H

/* The 3dfx Voodoo cards on DOS (the 486 and Pentium builds): the backend of
   hw_scene.c, and the whole picture on the card while it is on. Its driver,
   Glide, is loaded from the GLIDE folder next to the game, and only when a
   card is found. */

#include <stdbool.h>
#include <stdint.h>

#include "gfx.h"

/* A card is there and so is its driver's file, the machine has the memory
   for it (16 MB), and it has not failed. */
bool voodoo_available(void);

/* The card's screen sizes. has: it can be opened (800x600 until that has
   failed); want: the size the next hw_start opens; is: the size open, or
   wanted. */
bool voodoo_has_size(int w, int h);
void voodoo_want_size(int w, int h);
bool voodoo_size_is(int w, int h);

/* How textures are sampled (settings.textures: 0 crisp, 1 balanced, 2 smooth) and whether they
   have mipmaps. Takes effect at once; the textures are made again if the mipmaps changed. */
void voodoo_set_options(int texmode, bool mipmaps);
/* Is the card open, with these options to set? */
bool voodoo_has_filtering(void);

/* For tests: what has been drawn and not yet shown, the top view_h of fb_h
   rows of the screen, as a PPM. */
bool voodoo_shot(const char *path, int view_h, int fb_h);

/* The whole screen, as the next picture will be when it is complete (just
   before it is shown), saved to path as a 24-bit BMP. False if the driver
   can't read the screen back. */
bool voodoo_shot_next(const char *path);

/* The picture over what was drawn in 3D (nothing, in menus and the like),
   stretched to the card's screen, and shown. In the top view_rows rows the
   key colour is see-through, and darkened where dim says (or dim is NULL). */
void voodoo_present(const uint8_t *framebuffer, int w, int h, const gfx_color pal[256], int view_rows,
                    const uint8_t *dim, uint8_t key, bool vsync);

#endif
