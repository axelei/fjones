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

/* The picture over what was drawn in 3D (nothing, in menus and the like),
   stretched to the card's screen, and shown. In the top view_rows rows the
   key colour is see-through, and darkened where dim says (or dim is NULL). */
void voodoo_present(const uint8_t *framebuffer, int w, int h, const gfx_color pal[256], int view_rows,
                    const uint8_t *dim, uint8_t key, bool vsync);

#endif
