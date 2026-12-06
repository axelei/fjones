#ifndef FJ_IMAGE_H
#define FJ_IMAGE_H

/*
 * Indexed images loaded from DATA.PAK (*.img, converted from PNG by
 * tools/mkpak.py): u16 width, u16 height, 256 x RGB palette, then
 * width * height pixel bytes.
 */

#include <stdint.h>

#include "gfx.h"

typedef struct {
    int width, height;
    gfx_color palette[256];
    const uint8_t *pixels;
    void *data; /* owns pixels */
} image;

/* Returns NULL on success, or an error message. */
const char *image_load(const char *name, image *img);
void image_free(image *img);

#endif
