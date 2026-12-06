#include "game.h"

#include <stdlib.h>
#include <string.h>

#include "gfx.h"
#include "image.h"
#include "pak.h"
#include "platform.h"

/* Color indices shared by data/palette.pal and the title image. */
enum {
    COL_BLACK      = 0,
    COL_BACKGROUND = 1,
    COL_GREY       = 7,
    COL_WHITE      = 15,
    COL_RAINBOW    = 32, /* 32 entries, rotated every few ticks */
    RAINBOW_LEN    = 32
};

#define FADE_TICKS  (GAME_TICK_HZ / 2)
#define TITLE_TICKS (GAME_TICK_HZ * 6) /* title advances on its own after this */
#define BLINK_TICKS (GAME_TICK_HZ / 2)

typedef enum { SCENE_TITLE, SCENE_HELLO } scene_id;

static scene_id scene;
static unsigned scene_tick;
static int fade;        /* 0 = black .. FADE_TICKS = full brightness */
static bool leaving;    /* fading out towards the next scene */

static image title;
static gfx_color hello_palette[256];

/* Loads a 768-byte file of 256 RGB triplets, 8 bits per channel.
   Returns NULL on success, or an error message. */
static const char *load_palette(const char *name, gfx_color palette[256])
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
        palette[i] = (gfx_color){ rgb[i * 3], rgb[i * 3 + 1], rgb[i * 3 + 2] };
    free(rgb);
    return NULL;
}

static void rotate_rainbow(void)
{
    gfx_color first = hello_palette[COL_RAINBOW];
    memmove(&hello_palette[COL_RAINBOW], &hello_palette[COL_RAINBOW + 1],
            (RAINBOW_LEN - 1) * sizeof(gfx_color));
    hello_palette[COL_RAINBOW + RAINBOW_LEN - 1] = first;
}

static void enter_scene(scene_id id)
{
    scene = id;
    scene_tick = 0;
    fade = 0;
    leaving = false;
}

const char *game_init(void)
{
    const char *err = load_palette("palette.pal", hello_palette);
    if (!err)
        err = image_load("gfx/title.img", &title);
    if (err)
        return err;
    enter_scene(SCENE_TITLE);
    return NULL;
}

void game_shutdown(void)
{
    image_free(&title);
}

bool game_update(void)
{
    if (plat_key_down(KEY_ESCAPE))
        return false;

    scene_tick++;
    if (leaving) {
        if (--fade == 0)
            enter_scene(SCENE_HELLO);
        return true;
    }
    if (fade < FADE_TICKS)
        fade++;

    switch (scene) {
    case SCENE_TITLE:
        if (plat_key_down(KEY_ENTER) || plat_key_down(KEY_SPACE) || scene_tick >= TITLE_TICKS)
            leaving = true;
        break;
    case SCENE_HELLO:
        if (scene_tick % 2 == 0)
            rotate_rainbow();
        break;
    }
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

static void draw_title(void)
{
    gfx_clear(COL_BLACK);
    gfx_blit((SCREEN_W - title.width) / 2, (SCREEN_H - title.height) / 2,
             title.width, title.height, title.pixels);

    if (!leaving && (scene_tick / BLINK_TICKS) % 2 == 0) {
        static const char *prompt = "PRESS ENTER";
        int x = (SCREEN_W - gfx_text_width(prompt, 1)) / 2;
        gfx_text(x + 1, 181, prompt, COL_BLACK, 1);
        gfx_text(x, 180, prompt, COL_WHITE, 1);
    }
}

static void draw_hello(void)
{
    static const char *hello = "HELLO WORLD";

    gfx_clear(COL_BACKGROUND);
    draw_rainbow_bar(48, 6);
    draw_rainbow_bar(146, 6);

    gfx_text((SCREEN_W - gfx_text_width(hello, 3)) / 2 + 2, 90, hello, COL_BLACK, 3);
    draw_centered(88, hello, COL_WHITE, 3);
    draw_centered(184, "PRESS ESC TO QUIT", COL_GREY, 1);
}

void game_draw(void)
{
    const gfx_color *palette;
    if (scene == SCENE_TITLE) {
        draw_title();
        palette = title.palette;
    } else {
        draw_hello();
        palette = hello_palette;
    }

    for (int i = 0; i < 256; i++) {
        gfx_palette[i].r = (uint8_t)(palette[i].r * fade / FADE_TICKS);
        gfx_palette[i].g = (uint8_t)(palette[i].g * fade / FADE_TICKS);
        gfx_palette[i].b = (uint8_t)(palette[i].b * fade / FADE_TICKS);
    }
    plat_set_palette(gfx_palette);
}
