#include "image.h"

#include <stdlib.h>
#include <string.h>

#include "pak.h"

#define IMG_HEADER_SIZE (4 + 256 * 3)

const char *image_load(const char *name, image *img)
{
    uint32_t size;
    uint8_t *data = pak_load(name, &size);
    if (!data)
        return pak_error();

    if (size < IMG_HEADER_SIZE) {
        free(data);
        return "image is damaged";
    }
    int width = data[0] | data[1] << 8;
    int height = data[2] | data[3] << 8;
    if (size != IMG_HEADER_SIZE + (uint32_t)width * (uint32_t)height) {
        free(data);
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

void image_free(image *img)
{
    free(img->data);
    memset(img, 0, sizeof *img);
}
