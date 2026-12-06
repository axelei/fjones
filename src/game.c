#include "game.h"

#include <string.h>

#include "gfx.h"
#include "platform.h"

enum {
    COL_BLACK      = 0,
    COL_BACKGROUND = 1,
    COL_GREY       = 7,
    COL_WHITE      = 15,
    COL_RAINBOW    = 32, /* 32 entries, rotated every few ticks */
    RAINBOW_LEN    = 32
};

static unsigned tick;

static gfx_color hue(int i, int n)
{
    /* Six 256-step segments around the color wheel. */
    int h = i * 6 * 256 / n;
    uint8_t f = (uint8_t)(h & 255), q = (uint8_t)(255 - f);
    switch (h >> 8) {
    case 0:  return (gfx_color){ 255, f, 0 };
    case 1:  return (gfx_color){ q, 255, 0 };
    case 2:  return (gfx_color){ 0, 255, f };
    case 3:  return (gfx_color){ 0, q, 255 };
    case 4:  return (gfx_color){ f, 0, 255 };
    default: return (gfx_color){ 255, 0, q };
    }
}

static void rotate_rainbow(void)
{
    gfx_color first = gfx_palette[COL_RAINBOW];
    memmove(&gfx_palette[COL_RAINBOW], &gfx_palette[COL_RAINBOW + 1],
            (RAINBOW_LEN - 1) * sizeof(gfx_color));
    gfx_palette[COL_RAINBOW + RAINBOW_LEN - 1] = first;
}

void game_init(void)
{
    memset(gfx_palette, 0, sizeof gfx_palette);
    gfx_palette[COL_BACKGROUND] = (gfx_color){ 16, 24, 72 };
    gfx_palette[COL_GREY] = (gfx_color){ 170, 170, 170 };
    gfx_palette[COL_WHITE] = (gfx_color){ 255, 255, 255 };
    for (int i = 0; i < RAINBOW_LEN; i++)
        gfx_palette[COL_RAINBOW + i] = hue(i, RAINBOW_LEN);
    tick = 0;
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
