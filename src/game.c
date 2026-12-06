#include "game.h"

#include <stdlib.h>
#include <string.h>

#include "gfx.h"
#include "pak.h"
#include "platform.h"

/* Color indices into data/palette.pal. */
enum {
    COL_BLACK      = 0,
    COL_BACKGROUND = 1,
    COL_GREY       = 7,
    COL_WHITE      = 15,
    COL_RAINBOW    = 32, /* 32 entries, rotated every few ticks */
    RAINBOW_LEN    = 32
};

static unsigned tick;

/* Loads a 768-byte file of 256 RGB triplets, 8 bits per channel.
   Returns NULL on success, or an error message. */
static const char *load_palette(const char *name)
{
    uint32_t size;
    uint8_t *rgb = pak_load(name, &size);
    if (!rgb)
        return pak_error();
    if (size != 256 * 3) {
        free(rgb);
        return "palette is not 768 bytes";
    }
    for (int i = 0; i < 256; i++)
        gfx_palette[i] = (gfx_color){ rgb[i * 3], rgb[i * 3 + 1], rgb[i * 3 + 2] };
    free(rgb);
    return NULL;
}

static void rotate_rainbow(void)
{
    gfx_color first = gfx_palette[COL_RAINBOW];
    memmove(&gfx_palette[COL_RAINBOW], &gfx_palette[COL_RAINBOW + 1],
            (RAINBOW_LEN - 1) * sizeof(gfx_color));
    gfx_palette[COL_RAINBOW + RAINBOW_LEN - 1] = first;
}

const char *game_init(void)
{
    const char *err = load_palette("palette.pal");
    if (err)
        return err;
    tick = 0;
    return NULL;
}

bool game_update(void)
{
    if (plat_key_down(KEY_ESCAPE))
        return false;
    if (++tick % 2 == 0)
        rotate_rainbow();
    return true;
}

static void draw_rainbow_bar(int y, int h)
{
    for (int x = 0; x < SCREEN_W; x++)
        gfx_fill_rect(x, y, 1, h, (uint8_t)(COL_RAINBOW + (x / 10) % RAINBOW_LEN));
}

static void draw_centered(int y, const char *text, uint8_t color, int scale)
{
    gfx_text((SCREEN_W - gfx_text_width(text, scale)) / 2, y, text, color, scale);
}

void game_draw(void)
{
    static const char *hello = "HELLO WORLD";

    gfx_clear(COL_BACKGROUND);
    draw_rainbow_bar(48, 6);
    draw_rainbow_bar(146, 6);

    gfx_text((SCREEN_W - gfx_text_width(hello, 3)) / 2 + 2, 90, hello, COL_BLACK, 3);
    draw_centered(88, hello, COL_WHITE, 3);
    draw_centered(184, "PRESS ESC TO QUIT", COL_GREY, 1);

    plat_set_palette(gfx_palette);
}
