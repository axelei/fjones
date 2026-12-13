#include "image.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include "pak.h"
#include "zone.h"

#define IMG_HEADER_SIZE (4 + 256 * 3)

static const char *load(const char *name, image *img, bool zone)
{
    uint32_t size;
    uint8_t *data = zone ? z_pak_load(name, &size) : pak_load(name, &size);
    if (!data)
        return pak_find(name) < 0 ? pak_error() : "out of memory";

    if (size < IMG_HEADER_SIZE) {
        z_free(data);
        return "image is damaged";
    }
    int width = data[0] | data[1] << 8;
    int height = data[2] | data[3] << 8;
    if (size != IMG_HEADER_SIZE + (uint32_t)width * (uint32_t)height) {
        z_free(data);
        return "image is damaged";
    }

    img->width = width;
    img->height = height;
    for (int i = 0; i < 256; i++) {
        const uint8_t *rgb = data + 4 + i * 3;
        img->palette[i] = (gfx_color){ rgb[0], rgb[1], rgb[2] };
    }
    img->pixels = data + IMG_HEADER_SIZE;
    img->data = data;
    return NULL;
}

const char *image_load(const char *name, image *img)
{
    return load(name, img, false);
}

const char *image_load_zone(const char *name, image *img)
{
    return load(name, img, true);
}

void image_free(image *img)
{
    z_free(img->data); /* either kind */
    memset(img, 0, sizeof *img);
}
