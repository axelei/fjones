#include "game.h"

#include <stdlib.h>
#include <string.h>

#include "gfx.h"
#include "hud.h"
#include "image.h"
#include "pak.h"
#include "platform.h"
#include "play.h"
#include "render.h"
#include "tables.h"

#define FIRST_MAP      "maps/e1m1.map"
#define FADE_TICKS     (GAME_TICK_HZ / 2)
#define BLINK_TICKS    (GAME_TICK_HZ / 2)
#define SLOW_TURN_TICS 6

/* Colors present in both the title and the game palette. */
enum { COL_BLACK = 0, COL_WHITE = 15 };

typedef enum { SCENE_TITLE, SCENE_PLAY } scene_id;

static scene_id scene, next_scene;
static unsigned scene_tick;
static int fade;        /* 0 = black .. FADE_TICKS = full brightness */
static bool leaving;    /* fading out towards next_scene */
static bool quitting;   /* ...or towards exiting */

static image title;
static gfx_color game_palette[256];

static bool keys_down[KEY_COUNT], keys_pressed[KEY_COUNT];
static int turnheld;

static bool show_fps = true;
static int fps = -1;
static unsigned fps_frames;
static uint32_t fps_start;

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

static void enter_scene(scene_id id)
{
    scene = id;
    scene_tick = 0;
    fade = 0;
    leaving = false;
    fps = -1;
    fps_frames = 0;
    fps_start = plat_ticks_ms();
}

static void leave_to(scene_id id)
{
    leaving = true;
    next_scene = id;
}

const char *game_init(void)
{
    const char *err;
    tables_init();
    if ((err = load_palette("palette.pal", game_palette)) ||
        (err = image_load("gfx/title.img", &title)) ||
        (err = r_init()) ||
        (err = hud_init()) ||
        (err = p_setup_level(FIRST_MAP)))
        return err;
    enter_scene(SCENE_TITLE);
    return NULL;
}

void game_shutdown(void)
{
    p_free_level();
    hud_free();
    r_shutdown();
    image_free(&title);
}

static void read_keys(void)
{
    for (int k = 0; k < KEY_COUNT; k++) {
        bool down = plat_key_down(k);
        keys_pressed[k] = down && !keys_down[k];
        keys_down[k] = down;
    }
}

static void build_ticcmd(ticcmd_t *cmd)
{
    static const int forwardmove[2] = { 25, 50 };
    static const int sidemove[2] = { 24, 40 };
    static const int angleturn[3] = { 640, 1280, 320 }; /* normal, run, slow start */

    int speed = keys_down[KEY_LSHIFT] || keys_down[KEY_RSHIFT];
    bool left = keys_down[KEY_LEFT], right = keys_down[KEY_RIGHT];
    memset(cmd, 0, sizeof *cmd);

    turnheld = (left || right) ? turnheld + 1 : 0;
    if (keys_down[KEY_ALT]) {
        /* Alt turns the arrow keys into strafing. */
        if (right)
            cmd->side += sidemove[speed];
        if (left)
            cmd->side -= sidemove[speed];
    } else {
        int turn = turnheld < SLOW_TURN_TICS ? angleturn[2] : angleturn[speed];
        if (right)
            cmd->turn -= turn;
        if (left)
            cmd->turn += turn;
    }
    if (keys_down[KEY_UP] || keys_down[KEY_W])
        cmd->forward += forwardmove[speed];
    if (keys_down[KEY_DOWN] || keys_down[KEY_S])
        cmd->forward -= forwardmove[speed];
    if (keys_down[KEY_D] || keys_down[KEY_PERIOD])
        cmd->side += sidemove[speed];
    if (keys_down[KEY_A] || keys_down[KEY_COMMA])
        cmd->side -= sidemove[speed];
    if (cmd->side > sidemove[1])
        cmd->side = sidemove[1];
    if (cmd->side < -sidemove[1])
        cmd->side = -sidemove[1];
    cmd->use = keys_pressed[KEY_SPACE] || keys_pressed[KEY_E];
}

static void update_play(void)
{
    if (keys_pressed[KEY_F1 + 4]) { /* F5 */
        static const char *const names[DETAIL_COUNT] = {
            "HIGH DETAIL", "LOW DETAIL", "POTATO DETAIL"
        };
        int detail = (r_detail() + 1) % DETAIL_COUNT;
        r_set_detail(detail);
        player.message = names[detail];
        player.message_tics = 2 * GAME_TICK_HZ;
    }
    if (keys_pressed[KEY_F12])
        show_fps = !show_fps;

    ticcmd_t cmd;
    build_ticcmd(&cmd);
    p_ticker(&cmd);
}

bool game_update(void)
{
    read_keys();
    scene_tick++;

    if (leaving) {
        if (--fade <= 0) {
            if (quitting)
                return false;
            enter_scene(next_scene);
        }
        return true;
    }
    if (fade < FADE_TICKS)
        fade++;

    switch (scene) {
    case SCENE_TITLE:
        if (keys_pressed[KEY_ESCAPE]) {
            quitting = true;
            leave_to(SCENE_TITLE);
        } else if (keys_pressed[KEY_ENTER] || keys_pressed[KEY_SPACE]) {
            leave_to(SCENE_PLAY);
        }
        break;
    case SCENE_PLAY:
        if (keys_pressed[KEY_ESCAPE])
            leave_to(SCENE_TITLE);
        else
            update_play();
        break;
    }
    return true;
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

static void draw_play(void)
{
    const mobj_t *mo = player.mo;
    r_render_view(mo->x, mo->y, player.viewz, mo->angle);

    fps_frames++;
    uint32_t now = plat_ticks_ms();
    if (now - fps_start >= 1000) {
        fps = (int)(fps_frames * 1000 / (now - fps_start));
        fps_frames = 0;
        fps_start = now;
    }
    hud_draw(&player, show_fps ? fps : -1);
}

void game_draw(void)
{
    const gfx_color *palette;
    if (scene == SCENE_TITLE) {
        draw_title();
        palette = title.palette;
    } else {
        draw_play();
        palette = game_palette;
    }

    for (int i = 0; i < 256; i++) {
        gfx_palette[i].r = (uint8_t)(palette[i].r * fade / FADE_TICKS);
        gfx_palette[i].g = (uint8_t)(palette[i].g * fade / FADE_TICKS);
        gfx_palette[i].b = (uint8_t)(palette[i].b * fade / FADE_TICKS);
    }
    plat_set_palette(gfx_palette);
}
