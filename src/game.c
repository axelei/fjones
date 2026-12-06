#include "game.h"

#include <stdio.h>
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

#define FADE_TICKS     (GAME_TICK_HZ / 2)
#define BLINK_TICKS    (GAME_TICK_HZ / 2)
#define SLOW_TURN_TICS 6
#define EXIT_DELAY     (GAME_TICK_HZ / 2) /* "level complete" shows this long */

/* Colors present in the title, win and game palettes. */
enum { COL_BLACK = 0, COL_GREY = 7, COL_WHITE = 15 };
/* Game palette only (see tools/gen_placeholder_art.py). */
enum { COL_PANEL = 13 * 16 + 2, COL_HILITE = 10 * 16 + 12 };

typedef enum { SCENE_TITLE, SCENE_PLAY, SCENE_INTERMISSION, SCENE_WIN } scene_id;

static scene_id scene, next_scene;
static unsigned scene_tick;
static int fade;        /* 0 = black .. FADE_TICKS = full brightness */
static bool leaving;    /* fading out towards next_scene */
static bool quitting;   /* ...or towards exiting */

static image title, win;
static gfx_color game_palette[256];

static int level;                         /* 1..NUM_LEVELS, the one played */
static int next_level;                    /* started on entering SCENE_PLAY */
static char level_names[NUM_LEVELS][32];
static player_stats_t carried;            /* kept from the previous level */
static bool new_game;
static int exit_timer;
static const char *fatal_error;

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

static void map_path(int n, char *buf, size_t size)
{
    snprintf(buf, size, "maps/level%02d.map", n);
}

/* Loads next_level, giving the player what they carried from the last one
   (or a fresh kit for a new game). */
static const char *start_level(void)
{
    static char msg[48];
    char path[32];
    level = next_level;
    map_path(level, path, sizeof path);
    const char *err = p_setup_level(path, new_game ? NULL : &carried);
    if (err)
        return err;
    new_game = false;
    snprintf(msg, sizeof msg, "LEVEL %02d: %s", level, level_name);
    player.message = msg;
    player.message_tics = 3 * GAME_TICK_HZ;
    exit_timer = 0;
    return NULL;
}

static void enter_scene(scene_id id)
{
    if (id == SCENE_PLAY && (fatal_error = start_level()) != NULL) {
        /* Every level loaded at startup, so this only fails if the data
           changed underneath us: fade out and report it. */
        quitting = true;
        leaving = true;
        scene = SCENE_TITLE;
        fade = 1;
        return;
    }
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

/* Loads every level once so missing or broken maps are reported at startup,
   and remembers their names for the intermission screen. */
static const char *check_levels(void)
{
    static char error[96];
    for (int n = 1; n <= NUM_LEVELS; n++) {
        char path[32];
        map_path(n, path, sizeof path);
        const char *err = p_setup_level(path, NULL);
        if (err) {
            snprintf(error, sizeof error, "level %02d: %s", n, err);
            return error;
        }
        snprintf(level_names[n - 1], sizeof level_names[n - 1], "%s", level_name);
    }
    p_free_level();
    return NULL;
}

const char *game_init(void)
{
    const char *err;
    tables_init();
    if ((err = load_palette("palette.pal", game_palette)) ||
        (err = image_load("gfx/title.img", &title)) ||
        (err = image_load("gfx/win.img", &win)) ||
        (err = r_init()) ||
        (err = hud_init()) ||
        (err = p_init_weapons()) ||
        (err = check_levels()))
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
    image_free(&win);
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
    cmd->attack = keys_down[KEY_CTRL];
    cmd->weapon = WP_NONE;
    for (int w = 0; w < NUMWEAPONS; w++)
        if (keys_pressed[KEY_1 + w])
            cmd->weapon = (weapontype_t)w;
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
    if (exit_timer) {
        /* Level done: keep the world running briefly, ignore input. */
        memset(&cmd, 0, sizeof cmd);
        cmd.weapon = WP_NONE;
        p_ticker(&cmd);
        hud_tick(&player);
        if (++exit_timer > EXIT_DELAY) {
            carried = player.stats;
            /* A weapon being switched to counts as the one in hand. */
            if (player.pendingweapon != WP_NONE)
                carried.readyweapon = player.pendingweapon;
            leave_to(level == NUM_LEVELS ? SCENE_WIN : SCENE_INTERMISSION);
        }
        return;
    }
    p_ticker(&cmd);
    hud_tick(&player);
    if (level_exited) {
        player.message = "LEVEL COMPLETE";
        player.message_tics = 2 * GAME_TICK_HZ;
        exit_timer = 1;
    }
}

static bool confirm_pressed(void)
{
    return keys_pressed[KEY_ENTER] || keys_pressed[KEY_SPACE];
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
        } else if (confirm_pressed()) {
            new_game = true;
            next_level = 1;
            leave_to(SCENE_PLAY);
        }
        break;
    case SCENE_PLAY:
        if (keys_pressed[KEY_ESCAPE])
            leave_to(SCENE_TITLE);
        else
            update_play();
        break;
    case SCENE_INTERMISSION:
        if (keys_pressed[KEY_ESCAPE]) {
            leave_to(SCENE_TITLE);
        } else if (confirm_pressed()) {
            /* `level` stays as it is while this screen fades out. */
            next_level = level + 1;
            leave_to(SCENE_PLAY);
        }
        break;
    case SCENE_WIN:
        if (keys_pressed[KEY_ESCAPE] || confirm_pressed())
            leave_to(SCENE_TITLE);
        break;
    }
    return true;
}

const char *game_error(void)
{
    return fatal_error;
}

static void draw_centered(int y, const char *text, uint8_t color, int scale)
{
    int x = (SCREEN_W - gfx_text_width(text, scale)) / 2;
    gfx_text(x + scale, y + scale, text, COL_BLACK, scale);
    gfx_text(x, y, text, color, scale);
}

static void draw_prompt(int y)
{
    if (!leaving && (scene_tick / BLINK_TICKS) % 2 == 0)
        draw_centered(y, "PRESS ENTER", COL_WHITE, 1);
}

static void draw_image(const image *img)
{
    gfx_clear(COL_BLACK);
    gfx_blit((SCREEN_W - img->width) / 2, (SCREEN_H - img->height) / 2,
             img->width, img->height, img->pixels);
}

static void draw_title(void)
{
    draw_image(&title);
    draw_prompt(180);
}

static void draw_intermission(void)
{
    char buf[48];
    gfx_clear(COL_PANEL);
    snprintf(buf, sizeof buf, "LEVEL %02d COMPLETE", level);
    draw_centered(40, buf, COL_WHITE, 2);
    draw_centered(64, level_names[level - 1], COL_GREY, 1);
    snprintf(buf, sizeof buf, "HEALTH %d%%   SCORE %ld", carried.health, carried.score);
    draw_centered(92, buf, COL_GREY, 1);
    snprintf(buf, sizeof buf, "NEXT: LEVEL %02d", level + 1);
    draw_centered(124, buf, COL_HILITE, 1);
    draw_centered(136, level_names[level], COL_WHITE, 1);
    draw_prompt(176);
}

static void draw_win(void)
{
    char buf[48];
    draw_image(&win);
    snprintf(buf, sizeof buf, "YOU CLEARED ALL %d LEVELS", NUM_LEVELS);
    draw_centered(156, buf, COL_WHITE, 1);
    snprintf(buf, sizeof buf, "FINAL SCORE %ld", carried.score);
    draw_centered(168, buf, COL_WHITE, 1);
    draw_prompt(184);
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
    const gfx_color *palette = game_palette;
    switch (scene) {
    case SCENE_TITLE:
        draw_title();
        palette = title.palette;
        break;
    case SCENE_PLAY:
        draw_play();
        break;
    case SCENE_INTERMISSION:
        draw_intermission();
        break;
    case SCENE_WIN:
        draw_win();
        palette = win.palette;
        break;
    }

    for (int i = 0; i < 256; i++) {
        gfx_palette[i].r = (uint8_t)(palette[i].r * fade / FADE_TICKS);
        gfx_palette[i].g = (uint8_t)(palette[i].g * fade / FADE_TICKS);
        gfx_palette[i].b = (uint8_t)(palette[i].b * fade / FADE_TICKS);
    }
    plat_set_palette(gfx_palette);
}
