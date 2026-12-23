#include "scores.h"
#include "bots.h"
#include "frankie.h"
#include "game.h"
#include "net_test.h"
#include "net_guest.h"
#include "net_browse.h"
#include "textpad.h"
#include "net_server.h"
#include "net_link.h"
#include "padicons.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef __DJGPP__
#include <dpmi.h>
#include <unistd.h>
#include <go32.h>
#endif

#include "font.h"
#include "gfx.h"
#include "hud.h"
#include "image.h"
#include "input.h"
#include "lang.h"
#include "menu.h"
#include "automap.h"
#include "music.h"
#include "zone.h"
#include "sound.h"
#include "pak.h"
#include "platform.h"
#include "profile.h"
#include "ambient.h"
#include "fx.h"
#include "marks.h"
#include "play.h"
#include "render.h"
#include "tables.h"

/* Set by the build from the CMake project version. */
#ifndef FJ_VERSION
#define FJ_VERSION "dev"
#endif

#define FADE_TICKS     (GAME_TICK_HZ * 3 / 5) /* each way of a change of scene */
#define BLINK_TICKS    (GAME_TICK_HZ / 2)
#define SLOW_TURN_TICS 6
#define EXIT_DELAY     (GAME_TICK_HZ / 2) /* "level complete" shows this long */
#define LOGO_Y         0                  /* top of the game's name on the title */
#define MATCH_END_TICS (7 * GAME_TICK_HZ)  /* a deathmatch is over this long before the next starts */
#define DEATH_WAIT     GAME_TICK_HZ       /* dead this long before a restart */

/* Colors present in the title, win and game palettes. */
enum { COL_BLACK = 0 };
/* Game palette only (see tools/gen_placeholder_art.py). */
enum { COL_PANEL = 13 * 16 + 2 };

/* How often the host sends a picture to each guest: every tic where there is bandwidth and speed to spare (desktop,
   Android, the web), every second one on DOS and the handhelds. */
#if MAXPLAYERS > 8
#define NET_UPDATE_TICS 1
#else
#define NET_UPDATE_TICS 2
#endif

typedef enum { SCENE_TITLE, SCENE_PLAY, SCENE_INTERMISSION, SCENE_COMIC, SCENE_WIN } scene_id;

/* After every so many levels, a page of comic tells how it is going. */
#define COMIC_EVERY 8

static scene_id scene, next_scene;
static unsigned scene_tick;
static int fade;        /* the star curtain: 0 = shut .. FADE_TICKS = open */
static bool leaving;    /* fading out towards next_scene */
static bool quitting;   /* ...or towards exiting */

static image title, logo, win;
static char *ending_text; /* text/ending.txt: scrolls over the ending picture */
static uint8_t *half_logo; /* the logo at half size, made when first needed */
static gfx_color game_palette[256];

/* The red diskette shown while loading, with its colours in the game
   palette, and the palette's darkest colour for the screen around it. */
static image disk;
static uint8_t disk_map[256], black;
#define DISK_MARGIN 6 /* from the bottom left corner, page pixels */
/* Saving and loading a game are over in a blink on most machines, so the
   diskette stays up at least this long. */
#define DISK_MIN_MS 1000
static int disk_tics; /* left to show it over the screen */
static const uint8_t *disk_over; /* its colours in that screen's palette */
static uint8_t busy_map[256];
/* The sound devices are open: from then on, changing one takes a moment. */
static bool devices_ready, applied_sound_on;
static int applied_sound_device;

static int level;                         /* 1..NUM_LEVELS, the one played */
static int next_level;                    /* started on entering SCENE_PLAY */

/* The level that follows the one just finished: the next, unless its exit led elsewhere. */
static int level_after(void);
static char map_names[NUM_LEVELS][32];
static const char *level_names[NUM_LEVELS]; /* translated, or the map's */
static player_stats_t carried;            /* kept from the previous level */
static bool new_game;
/* The level just finished, for the intermission: percentages. */
static int inter_kills, inter_treasure, inter_secrets;
static bool inter_record; /* the level just finished beat a high score */
/* A cheat was used in this game: kept apart from the player's stats so
   that dying (which goes back to the save made on entering the level)
   doesn't undo it. */
static bool game_cheated;

static int exit_timer;
static const char *fatal_error;
#define NO_LOAD (-2)
static int pending_load = NO_LOAD;  /* slot loaded on entering SCENE_PLAY */
static bool net_left;               /* a network game was left: the players and rules it set go when its level is freed */
static int autosave_level;          /* level the hidden save holds, or 0 */
/* Playing with others: this program hosts (it runs the game, and plays too), or is a guest in somebody's. */
/* Deathmatch is played on maps of its own (maps/dm01.map ...): the number of the one being played (0: the campaign).
   `level` is then the campaign level whose music and weather it borrows: one of levels 1-31 picked at random each time
   (on every machine for itself: music and weather are not part of the game's state, so nobody has to agree). */
static int dm_theme_level(void)
{
    static uint32_t rng;
    static int last;
    if (!rng)
        rng = plat_ticks_ms() * 2654435761u + 12345u;
    int pick;
    do {
        rng ^= rng << 13; /* xorshift32: not p_random, which the game's state depends on */
        rng ^= rng >> 17;
        rng ^= rng << 5;
        pick = 1 + (int)(rng % 31u);
    } while (pick == last);
    return last = pick;
}
static int dm_map;
static enum { NET_OFF, NET_HOST, NET_GUEST } net_role;
static net_transport_t *net_tr;

/* What a host with no network at all plays over (a DOS PC with neither IPX nor a cable): nobody but bots. */
static bool nobody_send(net_transport_t *t, const net_addr_t *to, const void *data, int len)
{
    (void)t, (void)to, (void)data, (void)len;
    return true;
}

static int nobody_recv(net_transport_t *t, net_addr_t *from, void *buf, int size)
{
    (void)t, (void)from, (void)buf, (void)size;
    return 0;
}

static net_transport_t nobody = { "bots", 1400, 100000, MAXPLAYERS, nobody_send, nobody_recv, NULL, NULL };

static void close_link(void)
{
    if (net_tr != &nobody)
        net_link_close(net_tr);
}
static const char *test_guest_load(const char *map);
static const char *title_note;      /* shown on the title for a while */

static bool keys_down[KEY_COUNT], keys_pressed[KEY_COUNT];
static int turnheld;

settings_t settings = {
    .detail = DETAIL_HIGH,
    .music_device = MUS_AUTO,
    .music_volume = 12,
    .sound_on = true,
    .sound_volume = 12,
    .sound_channels = 4,
    .sound_rate = 11025,
    .sound_stereo = true,
    .frankie = true,
    .voice_volume = 12,
    .resolution = RES_320X200,
    .hud_scale = UI_SCALE_INTEGER,
    .fov = 90,
    .floor_textures = true,
    .vsync = true,
    .textures = 2,
    .mipmaps = true,
    .effects = true,
    .antialias = true,
    .motion_blur = false,
    .stereo3d = true,
    .mouse = true,
    .mouse_look = true,
    .mouse_sensitivity = 5,
#ifndef FJ_PLATFORM_DOS
    /* On DOS the game port is only read if asked to. */
    .gamepad = true,
#endif
    .pad_sensitivity = 5,
    .rumble = true,
    .pad_look = 5,
    .pad_deadzone = 4,
    .auto_aim = true,
    .auto_switch = true,
    .blood = true,
    .net_name = "PLAYER",
    .marks = MARKS_NORMAL,
};
static image comic; /* the page showing, only while it does */
static char *comic_text;
/* For tools/test_hardware.py: where the next 3D view drawn is to be saved,
   without what is laid over it. Empty for none. */
static char view_shot[300];
static int screen_res = -1; /* the resolution set, once the screen is up */
static bool screen_gpu;     /* ... and whether the card was drawing then */
static int software_res = -1; /* to go back to, when the card needed another */
static int saved_res = -1;  /* written instead of settings.resolution, if set */

void game_resolution_on_trial(int res)
{
    saved_res = res;
}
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

/* Loads are done between fades, on a black screen: this shows the
   diskette in its bottom left corner meanwhile (in the game palette, at
   full brightness). The scene after it fades in as usual. */
static void draw_disk(const uint8_t *map)
{
    if (!disk.pixels)
        return;
    gfx_ui_anchor(0, 2);
    gfx_draw(DISK_MARGIN, SCREEN_H - DISK_MARGIN - disk.height, disk.width, disk.height,
             disk.pixels, disk.width, map, 0);
    gfx_ui_anchor(1, 1);
}

static void show_loading(void)
{
    if (!disk.pixels)
        return;
    gfx_clear(black);
    draw_disk(disk_map);
    memcpy(gfx_palette, game_palette, sizeof gfx_palette);
    plat_set_palette(gfx_palette);
    plat_present(gfx_framebuffer, gfx_width, gfx_height);
}

static int nearest_color(const gfx_color *pal, gfx_color c)
{
    int best = 0, best_d = 1 << 30;
    /* Not 255: over the hardware renderer's 3D view that index is see-through. */
    for (int i = 0; i < 255; i++) {
        int dr = pal[i].r - c.r, dg = pal[i].g - c.g, db = pal[i].b - c.b;
        int d = dr * dr * 3 + dg * dg * 4 + db * db * 2;
        if (d < best_d) {
            best_d = d;
            best = i;
        }
    }
    return best;
}

/* Loads the diskette and shows it: the rest of the startup loads behind it. */
static const char *loading_screen(void)
{
    const char *err = image_load("gfx/disk.img", &disk);
    if (err)
        return err;
    for (int i = 0; i < 256; i++)
        disk_map[i] = (uint8_t)nearest_color(game_palette, disk.palette[i]);
    black = (uint8_t)nearest_color(game_palette, (gfx_color){ 0, 0, 0 });
#ifndef FJ_PLATFORM_DOS /* there the text screen's report shows the loading */
    show_loading();
#endif
    return NULL;
}

static void map_path(int n, char *buf, size_t size)
{
    snprintf(buf, size, "maps/level%02d.map", n);
}

/* The weather of a level, seen where it is open to the sky. */
static int level_weather(int n)
{
    switch (n) {
    case 2: case 3: case 7: case 11: case 17: case 21: case 23: case 27:
        return WEATHER_RAIN;
    case 15: case 29: case 30:
        return WEATHER_SNOW;
    default:
        return WEATHER_CLEAR;
    }
}

/* Loads next_level, giving the player what they carried from the last one
   (or a fresh kit for a new game). */
static void drop_pictures(scene_id id);

/* --- messages ------------------------------------------------------------------------------------
   The game's own (red: pickups, doors, the level) and the chat (white) are one list at the top left:
   each new one goes under those still there, and each stays at least MSG_SHOWN. */

#define MSG_LINES 5
#define MSG_SHOWN (5 * GAME_TICK_HZ)
#define MSG_LEN   160
static struct {
    char text[MSG_LEN];
    int tics;
    tint_id tint;
} msgs[MSG_LINES]; /* the newest last */

static void message_add(const char *text, tint_id tint, int tics)
{
    int last = MSG_LINES - 1;
    if (tics < MSG_SHOWN)
        tics = MSG_SHOWN;
    /* The same again while it is still up (a locked door tried again, ammunition box after box): kept up,
       not repeated. */
    if (msgs[last].tics > 0 && msgs[last].tint == tint && strncmp(msgs[last].text, text, MSG_LEN - 1) == 0) {
        if (msgs[last].tics < tics)
            msgs[last].tics = tics;
        return;
    }
    memmove(msgs, msgs + 1, last * sizeof msgs[0]);
    snprintf(msgs[last].text, MSG_LEN, "%s", text);
    msgs[last].tics = tics;
    msgs[last].tint = tint;
}

/* Is it up now? */
static bool message_shown(const char *text)
{
    for (int i = 0; i < MSG_LINES; i++)
        if (msgs[i].tics > 0 && strcmp(msgs[i].text, text) == 0)
            return true;
    return false;
}

/* Once a tic of play: what the game has told this player joins the list, and what has had its time goes. */
static void messages_tick(void)
{
    for (int i = 0; i < MSG_LINES; i++)
        if (msgs[i].tics > 0)
            msgs[i].tics--;
    if (CONPLAYER->message && CONPLAYER->message_tics > 0) {
        message_add(CONPLAYER->message, TINT_DEFAULT, CONPLAYER->message_tics);
        CONPLAYER->message = NULL;
        CONPLAYER->message_tics = 0;
    }
}

/* A level starts: what was said about the last one goes; `all`, the chat too. */
static void messages_clear(bool all)
{
    for (int i = 0; i < MSG_LINES; i++)
        if (all || msgs[i].tint == TINT_DEFAULT)
            msgs[i].tics = 0, msgs[i].text[0] = '\0';
}

static void chat_add(int slot, const char *text)
{
    char line[MSG_LEN];
    if (slot == NET_SAY_SYSTEM) /* the game's own: who killed whom */
        snprintf(line, sizeof line, "%s", text);
    else
        snprintf(line, sizeof line, "%s: %s",
                 slot >= 0 && slot < MAXPLAYERS && players[slot].name[0] ? players[slot].name : "?", text);
    message_add(line, TINT_CHROME, MSG_SHOWN);
}

static const char *start_level(void)
{
    drop_pictures(SCENE_PLAY);
    static char msg[80];
    char path[32];
    if (dm_map) {
        level = dm_theme_level();
        snprintf(path, sizeof path, "maps/dm%02d.map", dm_map);
    } else {
        level = next_level;
        map_path(level, path, sizeof path);
    }
    const char *err = p_setup_level(path, new_game ? NULL : &carried);
    if (err)
        return err;
    p_set_weather(level_weather(level));
    new_game = false;
    carried = CONPLAYER->stats; /* what a restart after dying starts with */
    messages_clear(false);
    if (dm_map) { /* (a deathmatch has no hidden save, and its title is the map's own) */
        snprintf(msg, sizeof msg, "%s", level_name);
        CONPLAYER->message = msg;
        CONPLAYER->message_tics = 3 * GAME_TICK_HZ;
        exit_timer = 0;
        if (net_role == NET_HOST)
            sv_level_changed(path);
        return NULL;
    }
    /* The hidden save: dying brings the player back here. */
    char save[512];
    game_save_path(AUTO_SLOT, save, sizeof save);
    autosave_level = p_save_game(save, "", level, &carried) ? level : 0;
    snprintf(msg, sizeof msg, T(TXT_LEVEL_START), level, level_names[level - 1]);
    CONPLAYER->message = msg;
    CONPLAYER->message_tics = 3 * GAME_TICK_HZ;
    exit_timer = 0;
    if (net_role == NET_HOST)
        sv_level_changed(path);
    return NULL;
}

/* Loads a saved game (pending_load). On failure the level is gone, and the
   title shows what happened. */
static bool load_level(void)
{
    static char msg[80];
    char path[512];
    int slot = pending_load, lvl;
    player_stats_t entered;
    pending_load = NO_LOAD;
    drop_pictures(SCENE_PLAY);
    game_save_path(slot, path, sizeof path);
    if (p_load_game(path, &lvl, &entered) != NULL || lvl > NUM_LEVELS) {
        p_free_level();
        title_note = T(TXT_GAME_LOAD_FAILED);
        return false;
    }
    level = lvl;
    p_set_weather(level_weather(level));
    if (slot == AUTO_SLOT) {
        /* Back after dying: a cheat used since entering the level still counts. */
        entered.cheated |= game_cheated;
        CONPLAYER->stats.cheated |= game_cheated;
    } else {
        game_cheated = entered.cheated;
        p_cheats = 0;
    }
    carried = entered;
    new_game = false;
    exit_timer = 0;
    messages_clear(false);
    if (slot == AUTO_SLOT) {
        snprintf(msg, sizeof msg, T(TXT_LEVEL_START), level, level_names[level - 1]);
        CONPLAYER->message = msg;
    } else {
        /* The hidden save is of another level or game now: dying restarts
           this level from what the player entered it with. */
        autosave_level = 0;
        CONPLAYER->message = T(TXT_GAME_LOADED);
    }
    CONPLAYER->message_tics = 3 * GAME_TICK_HZ;
    return true;
}

static void play_scene_music(void)
{
    char name[16];
    switch (scene) {
    case SCENE_TITLE:
        music_play("title");
        break;
    case SCENE_PLAY:
        snprintf(name, sizeof name, "level%02d", level);
        music_play(name);
        break;
    case SCENE_INTERMISSION:
    case SCENE_COMIC:
        music_play("inter");
        break;
    case SCENE_WIN:
        music_play("ending");
        break;
    }
}

/* A text file of the data pack (text/..., translatable), without the CRs. */
static char *load_text(const char *name)
{
    uint32_t size;
    uint8_t *data = pak_load(name, &size);
    if (!data)
        return NULL;
    char *text = malloc(size + 1);
    if (text) {
        size_t n = 0;
        for (uint32_t i = 0; i < size; i++)
            if (data[i] != '\r')
                text[n++] = (char)data[i];
        text[n] = '\0';
    }
    free(data);
    return text;
}

/* Loads the ending text; NULL, or an error message. */
/* The full-screen pictures are in memory only while their screen is up: a
   level needs their room. Lets go of those that `id` doesn't show. */
static void drop_pictures(scene_id id)
{
    if (id != SCENE_TITLE) {
        image_free(&title);
        image_free(&logo);
        z_free(half_logo);
        half_logo = NULL;
    }
    if (id != SCENE_WIN)
        image_free(&win);
}

/* Loads those `id` shows; NULL, or an error message. */
static const char *load_pictures(scene_id id)
{
    const char *err = NULL;
    if (id == SCENE_TITLE && !title.data)
        err = image_load_zone("gfx/title.img", &title);
    if (!err && id == SCENE_TITLE && !logo.data)
        err = image_load_zone("gfx/logo.img", &logo);
    if (!err && id == SCENE_WIN && !win.data)
        err = image_load_zone("gfx/win.img", &win);
    return err;
}

static const char *load_ending(void)
{
    free(ending_text);
    ending_text = load_text("text/ending.txt");
    return ending_text ? NULL : pak_error();
}

static void free_comic(void)
{
    image_free(&comic);
    free(comic_text);
    comic_text = NULL;
}

/* The page that follows level n: gfx/comicN.img and text/comicN.txt. */
static bool load_comic(int n)
{
    char picture[32], words[32];
    snprintf(picture, sizeof picture, "gfx/comic%d.img", n / COMIC_EVERY);
    snprintf(words, sizeof words, "text/comic%d.txt", n / COMIC_EVERY);
    free_comic();
    if (image_load(picture, &comic))
        return false;
    comic_text = load_text(words);
    if (!comic_text) {
        free_comic();
        return false;
    }
    return true;
}

static void enter_scene(scene_id id)
{
    am_close();
    if (id == SCENE_TITLE)
        messages_clear(true);
    if (id == SCENE_COMIC && !load_comic(level))
        id = SCENE_PLAY; /* no page to show: on with the game */
    else if (id != SCENE_COMIC)
        free_comic();
    disk_tics = 0;
    if (id == SCENE_PLAY)
        show_loading();
    if (net_role == NET_HOST && id != SCENE_PLAY)
        sv_level_changed(NULL);
    if (id == SCENE_PLAY && net_role == NET_GUEST) {
        /* The host says which level: it is loaded when it comes (guest_tick). */
    } else if (id == SCENE_PLAY && pending_load != NO_LOAD) {
        /* A saved game, not the restart after dying. */
        bool chosen = pending_load != AUTO_SLOT;
        uint32_t since = plat_ticks_ms();
        if (!load_level())
            id = SCENE_TITLE;
        else if (chosen)
            while (plat_ticks_ms() - since < DISK_MIN_MS)
                plat_sleep_ms(10);
    } else if (id == SCENE_PLAY && (fatal_error = start_level()) != NULL) {
        /* Every level loaded at startup, so this only fails if the data
           changed underneath us: fade out and report it. */
        quitting = true;
        leaving = true;
        scene = SCENE_TITLE;
        fade = 1;
        return;
    }
    drop_pictures(id);
    if (id == SCENE_TITLE || id == SCENE_WIN) {
        /* No level is played here: its room is given back first, so the pictures
           always go into an empty zone rather than between a level's blocks. */
        p_free_level();
        r_purge_level();
        if (net_left && net_role == NET_OFF) { /* (a single game after a network one starts as any other) */
            net_left = false;
            memset(playeringame, 0, sizeof playeringame);
            consoleplayer = displayplayer = 0;
            p_rules = (p_rules_t){ .respawn_tics = 5 * GAME_TICK_HZ };
            p_guest_level = false;
            dm_map = 0;
        }
    }
    if ((fatal_error = load_pictures(id)) != NULL) {
        quitting = true;
        leaving = true;
        scene = SCENE_TITLE;
        fade = 1;
        return;
    }
    scene = id;
    scene_tick = 0;
    menu_close();
    if (id == SCENE_INTERMISSION)
        frankie_level_done();
    play_scene_music();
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

/* The levels' names: level.01.name in the language file, else the name
   in the map. */
static void name_levels(void)
{
    for (int n = 1; n <= NUM_LEVELS; n++) {
        char key[24];
        snprintf(key, sizeof key, "level.%02d.name", n);
        level_names[n - 1] = lang_get(key) ? lang_get(key) : map_names[n - 1];
    }
}

/* Loads every level once so missing or broken maps are reported at startup,
   and remembers their names for the intermission screen. */
/* At startup only the levels' headers are read, for their names: loading
   32 big maps would take a while, and the memory. `-checkmaps` loads them
   all (game_check_maps). */
static const char *check_levels(void)
{
    static char error[96];
    for (int n = 1; n <= NUM_LEVELS; n++) {
        char path[32];
        map_path(n, path, sizeof path);
        const char *err = level_peek_name(path, map_names[n - 1]);
        if (err) {
            snprintf(error, sizeof error, "level %02d: %s", n, err);
            return error;
        }
    }
    name_levels();
    return NULL;
}

void game_describe(char *buf, size_t size)
{
    snprintf(buf, size, "level %d, %s, tic %u, player at %d,%d, %dx%d, detail %d", level,
             scene == SCENE_PLAY ? "playing" : "not playing", leveltime,
             CONPLAYER->mo ? (int)(CONPLAYER->mo->x >> FRACBITS) : 0,
             CONPLAYER->mo ? (int)(CONPLAYER->mo->y >> FRACBITS) : 0, gfx_width, gfx_height,
             (int)settings.detail);
}

const char *game_check_maps(void)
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
    }
    for (int n = 1; n <= NUM_DM_MAPS; n++) {
        char path[32];
        snprintf(path, sizeof path, "maps/dm%02d.map", n);
        const char *err = p_setup_level(path, NULL);
        if (err) {
            snprintf(error, sizeof error, "deathmatch map %02d: %s", n, err);
            return error;
        }
    }
    p_free_level();
    r_purge_level();
    return NULL;
}

/* --- settings and saves ----------------------------------------------------------- */

static void settings_path(char *buf, size_t size)
{
    snprintf(buf, size, "%sFJONES.CFG", plat_save_dir());
}

/* The language chosen in the options, read before anything else so the
   startup is already in it. */
static void load_language_setting(void)
{
    char path[512], line[64], code[8];
    settings_path(path, sizeof path);
    FILE *f = fopen(path, "r");
    if (!f)
        return;
    while (fgets(line, sizeof line, f))
        if (sscanf(line, "language = %7[A-Za-z]", code) == 1)
            snprintf(settings.language, sizeof settings.language, "%s", code);
    fclose(f);
}

/* The settings file has a name and a uniform colour (else the profile's were made up: saved when first used). */
static bool name_in_file, color_in_file;

static void load_settings(void)
{
    char path[512], line[64];
    /* What this platform starts with; the file, if any, changes it. */
    profile_apply(&settings);
    input_default_bindings();
    settings_path(path, sizeof path);
    FILE *f = fopen(path, "r");
    if (f) {
        while (fgets(line, sizeof line, f)) {
            int v;
            if (sscanf(line, "detail = %d", &v) == 1 && v >= 0 && v < DETAIL_COUNT)
                settings.detail = v;
            else if (sscanf(line, "always_run = %d", &v) == 1)
                settings.always_run = v != 0;
            else if (sscanf(line, "show_fps = %d", &v) == 1)
                settings.show_fps = v != 0;
            else if (sscanf(line, "fullscreen = %d", &v) == 1)
                settings.fullscreen = v != 0;
            else if (sscanf(line, "music_device = %d", &v) == 1 && v >= 0 && v < NUM_MUSIC_DEVICES)
                settings.music_device = v;
            else if (sscanf(line, "music_volume = %d", &v) == 1 && v >= 0 && v <= MUSIC_VOLUME_MAX)
                settings.music_volume = v;
            else if (sscanf(line, "sound = %d", &v) == 1)
                settings.sound_on = v != 0;
            else if (sscanf(line, "sound_device = %d", &v) == 1 && v >= 0)
                settings.sound_device = v;
            else if (sscanf(line, "sound_volume = %d", &v) == 1 && v >= 0 && v <= SOUND_VOLUME_MAX)
                settings.sound_volume = v;
            else if (sscanf(line, "sound_channels = %d", &v) == 1 && v >= 1 && v <= SOUND_CHANNELS_MAX)
                settings.sound_channels = v;
            else if (sscanf(line, "sound_rate = %d", &v) == 1 && v >= sound_rates[0] &&
                     v <= sound_rates[SOUND_NUM_RATES - 1])
                settings.sound_rate = v;
            else if (sscanf(line, "sound_stereo = %d", &v) == 1)
                settings.sound_stereo = v != 0;
            else if (sscanf(line, "frankie = %d", &v) == 1)
                settings.frankie = v != 0;
            else if (sscanf(line, "resolution = %d", &v) == 1 && v >= 0 && v < NUM_RES)
                settings.resolution = v;
            else if (sscanf(line, "hud_scale = %d", &v) == 1 && v >= 0 && v < UI_SCALE_COUNT)
                settings.hud_scale = v;
            else if (sscanf(line, "mouse = %d", &v) == 1)
                settings.mouse = v != 0;
            else if (sscanf(line, "mouse_look = %d", &v) == 1)
                settings.mouse_look = v != 0;
            else if (sscanf(line, "mouse_sensitivity = %d", &v) == 1 && v >= 1 &&
                     v <= MOUSE_SENSITIVITY_MAX)
                settings.mouse_sensitivity = v;
            else if (sscanf(line, "mouse_invert = %d", &v) == 1)
                settings.mouse_invert = v != 0;
            else if (sscanf(line, "crosshair = %d", &v) == 1 && v >= 0 && v < NUM_CROSSHAIRS)
                settings.crosshair = v;
            else if (sscanf(line, "crosshair_color = %d", &v) == 1 && v >= 0 &&
                     v < NUM_CROSSHAIR_COLORS)
                settings.crosshair_color = v;
            else if (sscanf(line, "auto_aim = %d", &v) == 1)
                settings.auto_aim = v != 0;
            else if (sscanf(line, "auto_switch = %d", &v) == 1)
                settings.auto_switch = v != 0;
            else if (sscanf(line, "blood = %d", &v) == 1)
                settings.blood = v != 0;
            else if (sscanf(line, "net_com = %d", &v) == 1 && v >= 0 && v <= 4)
                settings.net_com = v;
            else if (sscanf(line, "net_baud = %d", &v) == 1 && (v == 0 || (v >= 1200 && v <= 115200)))
                settings.net_baud = v;
            else if (sscanf(line, "player_color = %d", &v) == 1 && v >= 0 && v < NUM_PLAYER_COLORS)
                settings.net_color = v, color_in_file = true;
            /* Older files wrote 0 whether or not a colour had been chosen: only another one counts. */
            else if (sscanf(line, "net_color = %d", &v) == 1 && v > 0 && v < NUM_PLAYER_COLORS)
                settings.net_color = v, color_in_file = true;
            else if (strncmp(line, "net_name = ", 11) == 0 && line[11] > ' ' && (name_in_file = true))
                snprintf(settings.net_name, sizeof settings.net_name, "%.*s", (int)strcspn(line + 11, "\r\n"), line + 11);
            else if (strncmp(line, "net_password = ", 15) == 0)
                snprintf(settings.net_password, sizeof settings.net_password, "%.*s", (int)strcspn(line + 15, "\r\n"), line + 15);
            else if (strncmp(line, "net_host = ", 11) == 0)
                snprintf(settings.net_host, sizeof settings.net_host, "%.*s", (int)strcspn(line + 11, "\r\n"), line + 11);
            else if (sscanf(line, "marks = %d", &v) == 1 && v >= 0 && v < MARKS_COUNT)
                settings.marks = v;
            else if (sscanf(line, "gamma = %d", &v) == 1 && v >= 0 && v <= GAMMA_MAX)
                settings.gamma = v;
            else if (sscanf(line, "fov = %d", &v) == 1 && v >= FOV_MIN && v <= FOV_MAX)
                settings.fov = v;
            else if (sscanf(line, "floor_textures = %d", &v) == 1)
                settings.floor_textures = v != 0;
            else if (sscanf(line, "vsync = %d", &v) == 1)
                settings.vsync = v != 0;
            else if (sscanf(line, "hardware = %d", &v) == 1)
                settings.hardware = v != 0;
            else if (sscanf(line, "gpu_api = %23s", settings.gpu_api) == 1)
                ; /* read straight into the setting */
            else if (sscanf(line, "smooth = %d", &v) == 1) /* older files */
                settings.textures = v ? 2 : 0;
            else if (sscanf(line, "textures = %d", &v) == 1 && v >= 0 && v <= 2)
                settings.textures = v;
            else if (sscanf(line, "effects = %d", &v) == 1)
                settings.effects = v != 0;
            else if (sscanf(line, "antialias = %d", &v) == 1)
                settings.antialias = v != 0;
            else if (sscanf(line, "motionblur = %d", &v) == 1)
                settings.motion_blur = v != 0;
            else if (sscanf(line, "stereo3d = %d", &v) == 1)
                settings.stereo3d = v != 0;
            else if (sscanf(line, "mipmaps = %d", &v) == 1)
                settings.mipmaps = v != 0;
            else if (sscanf(line, "fps_cap = %d", &v) == 1 && v >= 0 && v <= 1000)
                settings.fps_cap = v;
            else if (sscanf(line, "voice_volume = %d", &v) == 1 && v >= 0 && v <= SOUND_VOLUME_MAX)
                settings.voice_volume = v;
            else if (sscanf(line, "subtitles = %d", &v) == 1)
                settings.subtitles = v != 0;
            else if (sscanf(line, "gamepad = %d", &v) == 1)
                settings.gamepad = v != 0;
            else if (sscanf(line, "rumble = %d", &v) == 1)
                settings.rumble = v != 0;
            else if (sscanf(line, "pad_look = %d", &v) == 1 && v >= 1 && v <= MOUSE_SENSITIVITY_MAX)
                settings.pad_look = v;
            else if (sscanf(line, "pad_invert = %d", &v) == 1)
                settings.pad_invert = v != 0;
            else if (sscanf(line, "pad_swap = %d", &v) == 1)
                settings.pad_swap = v != 0;
            else if (sscanf(line, "pad_deadzone = %d", &v) == 1 && v >= 1 && v <= PAD_DEADZONE_MAX)
                settings.pad_deadzone = v;
            else if (sscanf(line, "pad_sensitivity = %d", &v) == 1 && v >= 1 &&
                     v <= MOUSE_SENSITIVITY_MAX)
                settings.pad_sensitivity = v;
            else
                input_load_line(line);
        }
        fclose(f);
    }
    r_set_detail(settings.detail);
    p_set_marks(settings.marks);
    r_set_fov(settings.fov);
    if (plat_gpu_active()) { /* asked for on the command line: that wins */
        settings.hardware = true;
        settings.textures = plat_gpu_mode() - 1;
    }
    if (*plat_gpu_api_request()) /* the command line's wins here, too */
        snprintf(settings.gpu_api, sizeof settings.gpu_api, "%s", plat_gpu_api_request());
    plat_set_gpu_api(settings.gpu_api, settings.textures, settings.mipmaps, settings.effects, settings.antialias);
    settings.hardware = plat_set_gpu(settings.hardware, settings.textures, settings.mipmaps, settings.effects, settings.antialias);
    plat_gpu_motion_blur(settings.motion_blur);
    plat_set_stereo(settings.stereo3d);
    r_set_flat_floors(!settings.floor_textures);
    plat_set_vsync(settings.vsync);
    input_set_rumble(settings.gamepad && settings.rumble);
    sound_set_voice_volume(settings.voice_volume);
    gfx_set_ui_scaling(settings.hud_scale);
    /* Full screen and the resolution are set on the first update: the
       window isn't open yet. */
}

/* Switches to settings.resolution, or back to the one set if it can't. */
static void set_resolution(void)
{
    /* Another renderer may have other resolutions (a Voodoo card on DOS starts
       at 640x480), and leaves the screen to be set again. */
    if (plat_gpu_active() != screen_gpu) {
        screen_gpu = plat_gpu_active();
        screen_res = -1;
        if (!screen_gpu && software_res >= 0) {
            settings.resolution = software_res;
            software_res = -1;
        } else if (screen_gpu && !plat_res_available(settings.resolution)) {
            software_res = settings.resolution;
            settings.resolution = RES_640X480;
        }
    }
    if (settings.resolution == screen_res)
        return;
    if (plat_res_available(settings.resolution) && plat_set_res(settings.resolution))
        screen_res = settings.resolution;
    else if (screen_res >= 0)
        settings.resolution = screen_res;
    else {
        /* At startup: 320x200 always works. */
        const int res = plat_gpu_active() ? RES_640X480 : RES_320X200;
        settings.resolution = screen_res = res;
        plat_set_res(res);
    }
}

/* Puts the diskette over what is on screen, in the colours it is shown with,
   before something that keeps the game busy for a moment. */
static void show_busy(void)
{
    if (!disk.pixels)
        return;
    for (int i = 0; i < 256; i++)
        busy_map[i] = (uint8_t)nearest_color(gfx_palette, disk.palette[i]);
    draw_disk(busy_map);
    plat_present(gfx_framebuffer, gfx_width, gfx_height);
    disk_over = busy_map;
    disk_tics = DISK_MIN_MS * GAME_TICK_HZ / 1000;
}

void game_apply_settings(void)
{
    r_set_detail(settings.detail);
    p_set_marks(settings.marks);
    r_set_fov(settings.fov);
    if (*plat_gpu_api_request()) /* the command line's wins here, too */
        snprintf(settings.gpu_api, sizeof settings.gpu_api, "%s", plat_gpu_api_request());
    plat_set_gpu_api(settings.gpu_api, settings.textures, settings.mipmaps, settings.effects, settings.antialias);
    settings.hardware = plat_set_gpu(settings.hardware, settings.textures, settings.mipmaps, settings.effects, settings.antialias);
    plat_gpu_motion_blur(settings.motion_blur);
    plat_set_stereo(settings.stereo3d);
    r_set_flat_floors(!settings.floor_textures);
    plat_set_vsync(settings.vsync);
    input_set_rumble(settings.gamepad && settings.rumble);
    sound_set_voice_volume(settings.voice_volume);
    gfx_set_ui_scaling(settings.hud_scale);
    if (screen_res >= 0)
        set_resolution();
    bool new_music = (music_device)settings.music_device != music_device_chosen();
    /* Another device, or sound coming on: the sounds are read again. */
    bool new_sound = settings.sound_on &&
                     (!applied_sound_on || settings.sound_device != applied_sound_device);
    applied_sound_on = settings.sound_on;
    applied_sound_device = settings.sound_device;
    if (devices_ready && ((new_music && settings.music_device != MUS_NONE) || new_sound))
        show_busy();
    if (new_music)
        music_set_device((music_device)settings.music_device);
    music_set_volume(settings.music_volume);
    sound_set_device(settings.sound_device);
    sound_configure(settings.sound_on, settings.sound_rate, settings.sound_stereo,
                    settings.sound_channels, settings.sound_volume);
    if (plat_fullscreen() >= 0 && settings.fullscreen != (plat_fullscreen() == 1))
        plat_set_fullscreen(settings.fullscreen);
    char path[512];
    settings_path(path, sizeof path);
    FILE *f = fopen(path, "w");
    if (f) {
        fprintf(f, "detail = %d\nalways_run = %d\nshow_fps = %d\nfullscreen = %d\n"
                   "music_device = %d\nmusic_volume = %d\nsound = %d\nsound_volume = %d\n"
                   "sound_channels = %d\nsound_rate = %d\nsound_stereo = %d\nsound_device = %d\n"
                   "resolution = %d\nhud_scale = %d\n",
                settings.detail, settings.always_run, settings.show_fps, settings.fullscreen,
                settings.music_device, settings.music_volume, settings.sound_on,
                settings.sound_volume, settings.sound_channels, settings.sound_rate,
                settings.sound_stereo, settings.sound_device,
                saved_res >= 0 ? saved_res : settings.resolution,
                settings.hud_scale);
        fprintf(f, "mouse = %d\nmouse_look = %d\nmouse_sensitivity = %d\nmouse_invert = %d\n"
                   "crosshair = %d\nfrankie = %d\n",
                settings.mouse, settings.mouse_look, settings.mouse_sensitivity,
                settings.mouse_invert, settings.crosshair, settings.frankie);
        fprintf(f, "crosshair_color = %d\nauto_aim = %d\nauto_switch = %d\nblood = %d\n"
                   "gamma = %d\nfov = %d\nvsync = %d\nfps_cap = %d\nfloor_textures = %d\n",
                settings.crosshair_color, settings.auto_aim, settings.auto_switch, settings.blood,
                settings.gamma, settings.fov, settings.vsync, settings.fps_cap, settings.floor_textures);
        fprintf(f, "marks = %d\nhardware = %d\ntextures = %d\nmipmaps = %d\neffects = %d\nantialias = %d\nmotionblur = %d\n",
                settings.marks, settings.hardware, settings.textures, settings.mipmaps, settings.effects,
                settings.antialias, settings.motion_blur);
        fprintf(f, "stereo3d = %d\n", settings.stereo3d);
        if (settings.gpu_api[0])
            fprintf(f, "gpu_api = %s\n", settings.gpu_api);
        fprintf(f, "voice_volume = %d\nsubtitles = %d\ngamepad = %d\npad_sensitivity = %d\n",
                settings.voice_volume, settings.subtitles, settings.gamepad,
                settings.pad_sensitivity);
        fprintf(f, "rumble = %d\n", settings.rumble);
        fprintf(f, "net_com = %d\nnet_baud = %d\nplayer_color = %d\nnet_name = %s\nnet_host = %s\nnet_password = %s\n", settings.net_com, settings.net_baud, settings.net_color, settings.net_name, settings.net_host, settings.net_password);
        fprintf(f, "pad_look = %d\npad_invert = %d\npad_swap = %d\npad_deadzone = %d\n",
                settings.pad_look, settings.pad_invert, settings.pad_swap, settings.pad_deadzone);
        input_save(f);
        if (settings.language[0])
            fprintf(f, "language = %s\n", settings.language);
        fclose(f);
        plat_save_committed(path, NULL);
    }
}

void game_save_path(int slot, char *buf, size_t size)
{
    if (slot == AUTO_SLOT)
        snprintf(buf, size, "%sFJAUTO.SAV", plat_save_dir());
    else
        snprintf(buf, size, "%sFJSAVE%d.SAV", plat_save_dir(), slot);
}

bool game_in_level(void)
{
    return scene == SCENE_PLAY;
}

bool game_can_save(void)
{
    return net_role == NET_OFF && scene == SCENE_PLAY && !CONPLAYER->dead && !exit_timer;
}

int game_level_number(void)
{
    return level >= 1 ? level : 0;
}

const char *game_level_name(void)
{
    return level >= 1 ? level_names[level - 1] : "";
}

const char *game_level_title(int n)
{
    return n >= 1 && n <= NUM_LEVELS ? level_names[n - 1] : "";
}

void game_new_game(int skill)
{
    menu_close();
    if (net_role != NET_HOST)
        dm_map = 0;
    p_skill = skill >= 0 && skill < NUM_SKILLS ? skill : SKILL_NORMAL;
    new_game = true;
    game_cheated = false;
    p_cheats = 0;
    next_level = 1;
    pending_load = NO_LOAD;
    leave_to(SCENE_PLAY);
}

static void chat_add(int slot, const char *text);
static bool test_show_scores; /* FJ_SHOT_UI: the test guest's pictures of the scoreboard and the chat line */
static bool chat_typing;

void game_keep_net_player(void)
{
    if (!name_in_file || !color_in_file) {
        name_in_file = color_in_file = true;
        game_apply_settings(); /* (saves them) */
    }
}

bool game_net_host(unsigned port, int max_players, int skill, int respawn, int respawn_secs, int deathmatch,
                   int time_limit_minutes, int frag_limit, bool friendly_fire, int dm_start_map)
{
    if (net_role != NET_OFF)
        return false;
    game_keep_net_player();
    dm_map = deathmatch ? (dm_start_map >= 1 && dm_start_map <= NUM_DM_MAPS ? dm_start_map : 1) : 0;
    net_tr = net_link_open(port, getenv("FJ_NET_LOCAL") != NULL);
    const bool bots = bots_configured() > 0;
    if (!net_tr && !bots)
        return false;
    if (!net_tr)
        net_tr = &nobody;
#ifndef FJ_PLATFORM_DOS
    if (net_tr != &nobody) { /* browsers join through a WebSocket (net_ws.h); if its port is taken, the game goes on without */
        net_transport_t *both = net_ws_wrap(net_tr, NET_WS_PORT, getenv("FJ_NET_LOCAL") != NULL);
        if (both)
            net_tr = both;
    }
#endif
    sv_info_t info;
    memset(&info, 0, sizeof info);
    info.mode = deathmatch ? GAME_DEATHMATCH : GAME_COOP;
    info.time_limit = time_limit_minutes;
    info.frag_limit = frag_limit;
    info.friendly_fire = friendly_fire || deathmatch;
    info.max_players = max_players > 1 && max_players <= MAXPLAYERS ? max_players : deathmatch ? 8 : 4;
    if (info.max_players > net_tr->max_peers + 1)
        info.max_players = net_tr->max_peers + 1; /* (a cable: two) */
    info.update_tics = NET_UPDATE_TICS;
    info.skill = skill;
    if (!sv_start(net_tr, &info)) { /* (out of memory) */
        close_link();
        net_tr = NULL;
        dm_map = 0;
        return false;
    }
    sv_set_password(settings.net_password);
    sv_say_hook = chat_add;
    chat_typing = false;
    p_rules.friendly_fire = info.friendly_fire != 0;
    p_rules.frag_limit = frag_limit;
    p_rules.time_limit = time_limit_minutes * 60 * GAME_TICK_HZ;
    p_rules.respawn = (respawn_t)respawn;
    p_rules.respawn_tics = respawn_secs * GAME_TICK_HZ;
    net_role = NET_HOST;
    snprintf(players[consoleplayer].name, sizeof players[consoleplayer].name, "%s", settings.net_name);
    players[consoleplayer].color = settings.net_color;
    if (bots) { /* (up to the players asked for, even on a cable: a person joining takes a bot's place) */
        playeringame[consoleplayer] = true;
        int most = deathmatch ? MAXPLAYERS : 4;
        int limit = max_players > 1 ? max_players : deathmatch ? 8 : 4;
        if (net_tr != &nobody && settings.net_com)
            limit = most; /* (the cable's two ends are people: bots are not on it) */
        bots_add(limit < most ? limit : most);
    }
    game_new_game(skill);
    return true;
}

bool game_net_hosting(void)
{
    return net_role == NET_HOST;
}

bool game_networked(void)
{
    return net_role != NET_OFF;
}

bool game_net_join(const char *host)
{
    net_addr_t addr;
    if (net_role != NET_OFF)
        return false;
    game_keep_net_player();
    net_tr = net_link_open(0, getenv("FJ_NET_LOCAL") != NULL); /* (first: sockets start up here) */
    if (!net_tr)
        return false;
    if (!net_link_resolve(host, NET_DEFAULT_PORT, &addr)) {
        close_link();
        net_tr = NULL;
        return false;
    }
    guest_set_password(settings.net_password);
    if (!guest_start(net_tr, &addr, settings.net_name, settings.net_color, test_guest_load)) {
        close_link();
        net_tr = NULL;
        return false;
    }
    net_role = NET_GUEST;
    menu_close();
    new_game = true;
    leave_to(SCENE_PLAY);
    return true;
}

void game_load(int slot)
{
    menu_close();
    if (net_role != NET_OFF)
        return; /* (not while others are playing) */
    pending_load = slot;
    leave_to(SCENE_PLAY);
}

void game_save(int slot, const char *description)
{
    char path[512];
    game_save_path(slot, path, sizeof path);
    /* The diskette goes up before writing, for slow disks. */
    draw_disk(disk_map);
    disk_over = disk_map;
    plat_present(gfx_framebuffer, gfx_width, gfx_height);
    disk_tics = DISK_MIN_MS * GAME_TICK_HZ / 1000;
    bool ok = p_save_game(path, description, level, &carried);
    if (ok)
        plat_save_committed(path, description);
    CONPLAYER->message = T(ok ? TXT_GAME_SAVED : TXT_GAME_SAVE_FAILED);
    CONPLAYER->message_tics = 2 * GAME_TICK_HZ;
}

void game_quit(void)
{
    menu_close();
    quitting = true;
    leave_to(scene);
}

/* What must be free as the game starts. Played through to the end it takes
   up to about 4.4 MB more (measured on the 8 MB profile: tools/test_game.py
   dosbox, the biggest level), which is nearly all of an 8 MB PC: with a disk
   cache or the like taking its share it would crash halfway through, so it
   says so now instead. The margin left over is about a quarter of a MB (the
   multiplayer code took some 100 KB of what the single-player game had). */
#define NEEDED_KB 4700

static const char *check_memory(void)
{
    static char msg[240];
    uint32_t have = plat_free_kb();
    if (have >= NEEDED_KB)
        return NULL;
    snprintf(msg, sizeof msg, T(TXT_ERR_MEMORY), (unsigned)NEEDED_KB, (unsigned)have);
    return msg;
}

const char *game_init(const char *lang)
{
    const char *err;
    tables_init();
    /* -lang wins over the options, for this run. */
    load_language_setting();
    if ((err = lang_init(lang ? lang : settings.language)) ||
        (plat_boot_hardware(), false) ||
        (err = check_memory()) ||
        (plat_boot_line(T(TXT_BOOT_LOADING), NULL), false) ||
        (err = load_palette("palette.pal", game_palette)) ||
        (memcpy(gfx_base_palette, game_palette, sizeof gfx_base_palette), false) ||
        (err = loading_screen()) ||
        (err = font_init(game_palette)) ||
        (plat_boot_line(T(TXT_BOOT_FONTS), "OK"), false) ||
        (err = load_ending()) ||
        (err = r_init()) ||
        (err = hud_init()) ||
        (plat_boot_line(T(TXT_BOOT_GRAPHICS), "OK"), false) ||
        (err = p_init_weapons()) ||
        (err = p_init_effects()) ||
        (err = p_init_marks()) ||
        (err = p_init_fx()) ||
        (plat_boot_line(T(TXT_BOOT_WEAPONS), "OK"), false) ||
        /* The monsters' pictures are only checked here: a level reads the
           ones it has when it starts (r_purge_level). */
        (r_sprite_mode(R_SPRITES_CHECK), 0) ||
        (err = p_init_monsters()) ||
        (r_sprite_mode(R_SPRITES_LEVEL), 0) ||
        (plat_boot_line(T(TXT_BOOT_MONSTERS), "OK"), false) ||
        (err = menu_init()) ||
        (plat_boot_line(T(TXT_BOOT_MENUS), "OK"), false) ||
        (err = check_levels()) ||
        (plat_boot_line(T(TXT_BOOT_LEVELS), "OK"), false))
        return err;
    plat_boot_end();
    load_settings();
    enter_scene(SCENE_TITLE);
    return NULL;
}

/* Loads a picture again (after a change of language), keeping the old one
   if that fails. */
static void reload_image(const char *name, image *img)
{
    image fresh;
    if (image_load(name, &fresh) == NULL) {
        image_free(img);
        *img = fresh;
    }
}

void game_set_language(const char *code)
{
    if (lang_init(code) != NULL)
        return; /* only if en.ini went missing: keep going as we are */
    snprintf(settings.language, sizeof settings.language, "%s", lang_code());
    if (title.data)
        reload_image("gfx/title.img", &title);
    if (logo.data)
        reload_image("gfx/logo.img", &logo);
    if (win.data)
        reload_image("gfx/win.img", &win);
    if (scene == SCENE_COMIC)
        load_comic(level);
    char *ending = load_text("text/ending.txt");
    if (ending) {
        free(ending_text);
        ending_text = ending;
    }
    z_free(half_logo);
    half_logo = NULL;
    hud_free();
    if ((fatal_error = hud_init()) != NULL) {
        /* Loaded at startup, so the data changed underneath us. */
        quitting = true;
        leave_to(scene);
        return;
    }
    menu_reload_texts();
    r_reload_localized();
    name_levels();
}

void game_shutdown(void)
{
    guest_stop();
    sv_stop();
    close_link();
    net_tr = NULL;
    net_role = NET_OFF;
    z_free(half_logo);
    half_logo = NULL;
    music_shutdown();
    p_free_level();
    sound_shutdown();
    menu_shutdown();
    hud_free();
    r_shutdown();
    image_free(&title);
    image_free(&logo);
    image_free(&win);
    free_comic();
    free(ending_text);
    ending_text = NULL;
    image_free(&disk);
    font_shutdown();
    lang_shutdown();
}

/* The gamepad in the menus and between levels, where it stands in for the
   keys: the stick or the d-pad for the arrows, A for Enter, B for Escape.
   Start is Escape everywhere. */
static void pad_keys(bool *held)
{
    if (input_down(IN_PAD + PAD_START))
        held[KEY_ESCAPE] = true;
    /* While playing, and while a binding waits, the buttons are the pad's. */
    if (menu_capturing() ||
        (scene == SCENE_PLAY && !menu_active() && !am_active() && !CONPLAYER->dead && !chat_typing))
        return;
    const plat_pad_t *p = input_pad();
    const int far = PAD_AXIS_MAX / 2;
    if (input_down(IN_PAD + PAD_UP) || p->ly < -far)
        held[KEY_UP] = true;
    if (input_down(IN_PAD + PAD_DOWN) || p->ly > far)
        held[KEY_DOWN] = true;
    if (input_down(IN_PAD + PAD_LEFT) || p->lx < -far)
        held[KEY_LEFT] = true;
    if (input_down(IN_PAD + PAD_RIGHT) || p->lx > far)
        held[KEY_RIGHT] = true;
    if (input_down(IN_PAD + PAD_A))
        held[KEY_ENTER] = true;
    if (input_down(IN_PAD + PAD_B))
        held[KEY_ESCAPE] = true;
    if (input_down(IN_PAD + PAD_X)) /* clears a binding */
        held[KEY_DELETE] = true;
}

static void read_keys(void)
{
    input_update(settings.gamepad);
    bool held[KEY_COUNT];
    for (int k = 0; k < KEY_COUNT; k++)
        held[k] = plat_key_down(k);
    pad_keys(held);
    for (int k = 0; k < KEY_COUNT; k++) {
        keys_pressed[k] = held[k] && !keys_down[k];
        keys_down[k] = held[k];
    }
}

/* A stick's deflection, past the dead zone round the middle and gentler
   near it: -PAD_AXIS_MAX..PAD_AXIS_MAX. */
static int stick(int v)
{
    const int dead = PAD_AXIS_MAX / 20 * settings.pad_deadzone;
    int a = v < 0 ? -v : v;
    if (a <= dead)
        return 0;
    a = (a - dead) * PAD_AXIS_MAX / (PAD_AXIS_MAX - dead);
    if (a > PAD_AXIS_MAX)
        a = PAD_AXIS_MAX;
    return v < 0 ? -a : a;
}

static void build_ticcmd(ticcmd_t *cmd)
{
    static const int forwardmove[2] = { 25, 50 }; /* (the most: NET_MOVE_FORWARD) */
    static const int sidemove[2] = { 24, 40 };
    static const int angleturn[3] = { 640, 1280, 320 }; /* normal, run, slow start */

    /* Shift runs, or walks with "always run" on. */
    int speed = action_down(ACT_RUN) != settings.always_run;
    bool left = action_down(ACT_TURN_LEFT), right = action_down(ACT_TURN_RIGHT);
    memset(cmd, 0, sizeof *cmd);

    turnheld = (left || right) ? turnheld + 1 : 0;
    if (action_down(ACT_STRAFE)) {
        /* Turns the turning keys into strafing. */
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
    int forward = 0;
    if (action_down(ACT_FORWARD))
        forward += forwardmove[speed];
    if (action_down(ACT_BACK))
        forward -= forwardmove[speed];
    if (action_down(ACT_STRAFE_RIGHT))
        cmd->side += sidemove[speed];
    if (action_down(ACT_STRAFE_LEFT))
        cmd->side -= sidemove[speed];

    /* The sticks: how far they are pushed is how fast. With one (a PC
       joystick) it moves and turns; with two, one moves and strafes (the
       left, unless swapped) and the other turns and looks. */
    const plat_pad_t *pad = input_pad();
    bool swap = pad->two_sticks && settings.pad_swap;
    int move_x = swap ? pad->rx : pad->lx, move_y = swap ? pad->ry : pad->ly;
    int look_x = swap ? pad->lx : pad->rx, look_y = swap ? pad->ly : pad->ry;
    if (!pad->two_sticks)
        look_x = pad->lx;
    forward -= stick(move_y) * forwardmove[1] / PAD_AXIS_MAX;
    if (pad->two_sticks)
        cmd->side += stick(move_x) * sidemove[1] / PAD_AXIS_MAX;
    cmd->turn -= stick(look_x) * (settings.pad_sensitivity * 256) / PAD_AXIS_MAX;
    if (pad->two_sticks) {
        int look = stick(look_y) * (LOOK_KEY_STEP * settings.pad_look / 5) / PAD_AXIS_MAX;
        cmd->look += settings.pad_invert ? look : -look;
    }
    cmd->forward = forward > forwardmove[1] ? forwardmove[1]
                 : forward < -forwardmove[1] ? -forwardmove[1] : forward;
    if (cmd->side > sidemove[1])
        cmd->side = sidemove[1];
    if (cmd->side < -sidemove[1])
        cmd->side = -sidemove[1];
    cmd->use = action_pressed(ACT_USE);
    cmd->attack = action_down(ACT_FIRE);

    if (action_down(ACT_LOOK_UP))
        cmd->look += LOOK_KEY_STEP;
    if (action_down(ACT_LOOK_DOWN))
        cmd->look -= LOOK_KEY_STEP;
    cmd->center_view = action_pressed(ACT_LOOK_AHEAD);
    /* A count of the mouse turns about a tenth of a degree at the middle
       sensitivity, and looks up or down by as much. */
    const plat_mouse_t *mouse = input_mouse();
    cmd->turn -= mouse->dx * settings.mouse_sensitivity * 4;
    if (settings.mouse_look)
        cmd->look += (settings.mouse_invert ? mouse->dy : -mouse->dy) *
                     settings.mouse_sensitivity * 25;
    cmd->weapon = WP_NONE;
    if (action_pressed(ACT_NEXT_WEAPON))
        cmd->weapon = p_cycle_weapon(CONPLAYER, 1);
    if (action_pressed(ACT_PREV_WEAPON))
        cmd->weapon = p_cycle_weapon(CONPLAYER, -1);
    for (int w = 0; w < NUMWEAPONS && ACT_WEAPON1 + w <= ACT_WEAPON6; w++)
        if (action_pressed((action_t)(ACT_WEAPON1 + w)))
            cmd->weapon = (weapontype_t)w;
}

static bool confirm_pressed(void);

/* Marks the game as cheated: the score is 0 for the rest of it. */
/* No cheats in a deathmatch. */
static bool cheats_allowed(void)
{
    return !(p_rules.net && p_rules.deathmatch);
}

static void mark_cheated(void)
{
    game_cheated = true;
    CONPLAYER->stats.cheated = carried.cheated = true;
    CONPLAYER->stats.score = carried.score = 0;
}

void game_cheat_jump(int to)
{
    if (to < 1 || to > NUM_LEVELS || CONPLAYER->dead || exit_timer || !cheats_allowed())
        return;
    mark_cheated();
    carried = CONPLAYER->stats;
    next_level = to;
    leave_to(SCENE_PLAY);
}

/* The cheats that toggle or give something; shows its message. */
static void apply_cheat(int which)
{
    if (!cheats_allowed())
        return;
    text_id msg;
    switch (which) {
    case 1:
        p_cheats ^= CHEAT_GOD;
        if (p_cheats & CHEAT_GOD) {
            CONPLAYER->stats.health = 100;
            msg = TXT_CHEAT_GOD_ON;
        } else {
            msg = TXT_CHEAT_GOD_OFF;
        }
        break;
    case 2:
        for (int w = 0; w < NUMWEAPONS; w++)
            CONPLAYER->stats.weaponowned[w] = true;
        for (int a = 0; a < NUMAMMO; a++)
            CONPLAYER->stats.ammo[a] = maxammo[a];
        msg = TXT_CHEAT_ARMS;
        break;
    default:
        p_cheats ^= CHEAT_NOCLIP;
        msg = p_cheats & CHEAT_NOCLIP ? TXT_CHEAT_NOCLIP_ON : TXT_CHEAT_NOCLIP_OFF;
        break;
    }
    mark_cheated();
    CONPLAYER->message = T(msg);
    CONPLAYER->message_tics = 2 * GAME_TICK_HZ;
}

/* On a pad the same cheats are button sequences, as on Doom's consoles: the
   d-pad (U D L R) and the face buttons (A B X Y). Each starts with Down, which
   nothing does while playing (Up and Down are bound to nothing on any pad), so
   ordinary play can't start one by accident; then 8 presses. The level
   cheat opens a list of the levels. Only on platforms with no keyboard. */
static void check_pad_cheats(void)
{
    static const struct { int button; char c; } buttons[] = {
        { PAD_UP, 'U' }, { PAD_DOWN, 'D' }, { PAD_LEFT, 'L' }, { PAD_RIGHT, 'R' },
        { PAD_A, 'A' }, { PAD_B, 'B' }, { PAD_X, 'X' }, { PAD_Y, 'Y' },
    };
    static const struct { const char *code; int which; } cheats[] = {
        { "DUUDDLRLR", 1 }, { "DXXYYABAB", 2 }, { "DLLRRUDUD", 3 }, { "DABXYUDLR", 4 },
    };
    static char typed[16];
    if (plat_has_keyboard() || !cheats_allowed())
        return; /* the typed cheats are for these; the sequences only where there is no keyboard */
    for (size_t b = 0; b < sizeof buttons / sizeof buttons[0]; b++) {
        if (!input_pressed(IN_PAD + buttons[b].button))
            continue;
        size_t n = strlen(typed);
        if (n == sizeof typed - 1) {
            memmove(typed, typed + 1, n);
            n--;
        }
        typed[n] = buttons[b].c;
        typed[n + 1] = '\0';
        for (size_t i = 0; i < sizeof cheats / sizeof cheats[0]; i++) {
            size_t len = strlen(cheats[i].code), have = strlen(typed);
            if (have < len || strcmp(typed + have - len, cheats[i].code) != 0)
                continue;
            typed[0] = '\0';
            if (cheats[i].which == 4)
                menu_open_level_select();
            else
                apply_cheat(cheats[i].which);
            return;
        }
    }
}

/* Cheats, typed during play as in Doom. Any of them sets the score to 0
   for the rest of the game. */
static void check_cheats(void)
{
    static char typed[16];
    static const struct { const char *code; int which; } cheats[] = {
        { "KRSGOD", 1 }, { "KRSARMS", 2 }, { "KRSGHOST", 3 },
    };
    if (!cheats_allowed())
        return;
    check_pad_cheats();
    if (menu_active())
        return;
    for (int k = 0; k < KEY_COUNT; k++) {
        char c = keys_pressed[k] ? key_char(k, false) : 0;
        if ((c < 'A' || c > 'Z') && (c < '0' || c > '9'))
            continue;
        size_t n = strlen(typed);
        if (n == sizeof typed - 1) {
            memmove(typed, typed + 1, n);
            n--;
        }
        typed[n] = c;
        typed[n + 1] = '\0';
        /* KRSMAPnn: go to level nn (01-32), keeping what the player has. */
        size_t tl = strlen(typed);
        if (tl >= 8 && strncmp(typed + tl - 8, "KRSMAP", 6) == 0 && typed[tl - 2] >= '0' && typed[tl - 2] <= '9' &&
            typed[tl - 1] >= '0' && typed[tl - 1] <= '9') {
            int to = (typed[tl - 2] - '0') * 10 + (typed[tl - 1] - '0');
            typed[0] = '\0';
            if (to >= 1 && to <= NUM_LEVELS && !CONPLAYER->dead && !exit_timer) {
                game_cheat_jump(to);
                return;
            }
            continue;
        }
        for (size_t i = 0; i < sizeof cheats / sizeof cheats[0]; i++) {
            size_t len = strlen(cheats[i].code), have = strlen(typed);
            if (have < len || strcmp(typed + have - len, cheats[i].code) != 0)
                continue;
            apply_cheat(cheats[i].which);
            typed[0] = '\0';
            break;
        }
    }
}

/* One tic of the game: alone, as host (guests included), or as the guest. */
static void net_play_tick(const ticcmd_t *cmd)
{
    if (net_role == NET_HOST)
        sv_tick(cmd);
    else
        p_tick_one(cmd);
}

static int match_leader = -1;

static void net_lost(const char *why)
{
    static char note[96]; /* (why may point into the client, which guest_stop frees) */
    if (why) {
        snprintf(note, sizeof note, "%s", why);
        why = note;
    }
    net_left = true;
    if (getenv("FJ_NET_QUIT"))
        fprintf(stderr, "NETRESULT lost: %s\n", why ? why : "-");
    guest_stop();
    sv_stop();
    close_link();
    net_tr = NULL;
    net_role = NET_OFF; /* (the level goes when the screen has faded out) */
    dm_map = 0;
    title_note = why;
    leave_to(SCENE_TITLE);
}

void game_net_leave(void)
{
    if (net_role == NET_OFF)
        return;
    menu_close();
    net_lost(NULL);
}

/* The guest's tic: what the player does goes to the host and is played here at once. */
static void update_guest(bool idle)
{
    ticcmd_t cmd;
    if (idle) {
        memset(&cmd, 0, sizeof cmd);
        cmd.weapon = WP_NONE;
    } else {
        build_ticcmd(&cmd);
    }
    if (!guest_tick(&cmd)) {
        const net_client_t *cl = guest_client();
        const char *why = cl && cl->reject[0] ? cl->reject : "Disconnected";
        static char hint[96];
        if (net_tr && net_tr->name[0] == 's' && strncmp(why, "No answer", 9) == 0) { /* a cable: the speeds may differ */
            snprintf(hint, sizeof hint, "%s. Cable: both PCs need the same speed (-baud)", why);
            why = hint;
        }
        net_lost(why);
        return;
    }
    if (guest_playing())
        hud_tick(CONPLAYER);
}

/* --- chat: T, a line, Enter --- */

#define KEY_CHAT   0x14
static char chat_buf[NET_SAY_LEN + 1];
static textpad_t chat_pad; /* without a keyboard */

/* Runs each tic of a network game; true while a line is being typed (the player stands still). */
static bool update_chat(void)
{
    int slot;
    char said[NET_SAY_LEN + 1];
    while (net_role == NET_GUEST && guest_take_say(&slot, said, sizeof said))
        chat_add(slot, said);
    if (!chat_typing) {
        /* T; with no keyboard, the d-pad's down (a button on a touch screen) */
        if ((keys_pressed[KEY_CHAT] && plat_has_keyboard()) ||
            (!plat_has_keyboard() && input_pressed(IN_PAD + PAD_DOWN))) {
            chat_typing = true;
            chat_buf[0] = '\0';
            textpad_start(&chat_pad);
            return true;
        }
        return false;
    }
    if (!plat_has_keyboard()) {
        textpad_result_t r = textpad_update(&chat_pad, chat_buf, sizeof chat_buf, keys_pressed);
        if (r != TEXTPAD_EDITING) {
            chat_typing = false;
            if (r == TEXTPAD_DONE && chat_buf[0]) {
                if (net_role == NET_HOST)
                    sv_say(consoleplayer, chat_buf);
                else
                    guest_say(chat_buf);
            }
        }
        return true;
    }
    size_t len = strlen(chat_buf);
    if (keys_pressed[KEY_ESCAPE]) {
        chat_typing = false;
    } else if (keys_pressed[KEY_ENTER]) {
        chat_typing = false;
        if (len) {
            if (net_role == NET_HOST)
                sv_say(consoleplayer, chat_buf);
            else
                guest_say(chat_buf);
        }
    } else if (keys_pressed[KEY_BACKSPACE] && len) {
        chat_buf[len - 1] = '\0';
    } else {
        bool shift = keys_down[KEY_LSHIFT] || keys_down[KEY_RSHIFT];
        for (int k = 0; k < KEY_COUNT; k++) {
            char c = keys_pressed[k] ? key_char(k, shift) : 0;
            if (k == 0x27 && shift && keys_pressed[k])
                c = ':';
            if (k == KEY_SLASH && shift && keys_pressed[k])
                c = '?';
            if (c && len + 1 < sizeof chat_buf) {
                chat_buf[len++] = c;
                chat_buf[len] = '\0';
            }
        }
    }
    return true;
}

static void draw_messages(void)
{
    int y = 4, line = font_line_height(FONT_SMALL);
    gfx_ui_anchor(0, 0); /* top left */
    for (int i = 0; i < MSG_LINES; i++)
        if ((msgs[i].tics > 0 || chat_typing) && msgs[i].text[0]) /* (typing shows what was said before too) */
            y += line * font_draw_wrapped(FONT_SMALL, 2, y, R_VIEW_W - 60, msgs[i].text, msgs[i].tint);
    gfx_ui_anchor(1, 1);
    if (chat_typing) {
        char buf[NET_SAY_LEN + 8];
        if (plat_has_keyboard())
            snprintf(buf, sizeof buf, "> %s%s", chat_buf, (leveltime / 12) % 2 ? "_" : "");
        else
            snprintf(buf, sizeof buf, "> %s[%c]", chat_buf, textpad_char(&chat_pad));
        font_draw(FONT_SMALL, 4, R_VIEW_H - line - 2, buf, TINT_GOLD);
    }
}

static void update_play(void)
{
    if (net_role != NET_OFF && update_chat()) {
        if (net_role == NET_GUEST) {
            update_guest(true);
        } else {
            ticcmd_t idle;
            memset(&idle, 0, sizeof idle);
            idle.weapon = WP_NONE;
            net_play_tick(&idle);
            hud_tick(CONPLAYER);
        }
        return;
    }
    if (net_role == NET_GUEST) {
        update_guest(false);
        return;
    }
    if (keys_pressed[KEY_F1 + 5]) { /* F6: quick save */
        if (game_can_save()) {
            menu_quick_save();
            return;
        }
        CONPLAYER->message = T(TXT_QUICK_NO_SAVE);
        CONPLAYER->message_tics = 2 * GAME_TICK_HZ;
    }
    if (keys_pressed[KEY_F1 + 8] && net_role == NET_OFF) { /* F9: quick load */
        if (menu_quick_load())
            return;
        CONPLAYER->message = T(TXT_QUICK_NO_SLOT);
        CONPLAYER->message_tics = 2 * GAME_TICK_HZ;
    }
    if (!CONPLAYER->dead && !exit_timer)
        check_cheats();
    if (keys_pressed[KEY_F1 + 4]) { /* F5 */
        static const text_id names[DETAIL_COUNT] = {
            TXT_DETAIL_HIGH, TXT_DETAIL_LOW, TXT_DETAIL_POTATO
        };
        settings.detail = (settings.detail + 1) % DETAIL_COUNT;
        game_apply_settings();
        CONPLAYER->message = T(names[settings.detail]);
        CONPLAYER->message_tics = 2 * GAME_TICK_HZ;
    }
    if (keys_pressed[KEY_F12]) {
        settings.show_fps = !settings.show_fps;
        game_apply_settings();
    }

    ticcmd_t cmd;
    build_ticcmd(&cmd);
    if (exit_timer && net_role == NET_HOST && p_rules.deathmatch) {
        /* The match is over: the world runs on a few seconds (the winner is named), then it starts again. */
        memset(&cmd, 0, sizeof cmd);
        cmd.weapon = WP_NONE;
        net_play_tick(&cmd);
        hud_tick(CONPLAYER);
        if (exit_timer % 10 == 1) /* (said again and again: an event can be lost) */
            for (int i = 0; i < MAXPLAYERS; i++)
                if (playeringame[i] && i != consoleplayer)
                    net_ev_match(i, match_leader);
        if (++exit_timer > MATCH_END_TICS) {
            for (int i = 0; i < MAXPLAYERS; i++)
                players[i].frags = players[i].deaths = players[i].kills = 0;
            new_game = true; /* everybody starts with the new-game kit */
            if (dm_map)
                dm_map = dm_map % NUM_DM_MAPS + 1; /* and the next arena */
            next_level = level;
            exit_timer = 0;
            leave_to(SCENE_PLAY);
        }
        return;
    }
    if (exit_timer) {
        /* Level done: keep the world running briefly, ignore input. */
        memset(&cmd, 0, sizeof cmd);
        cmd.weapon = WP_NONE;
        net_play_tick(&cmd);
        hud_tick(CONPLAYER);
        if (++exit_timer > EXIT_DELAY) {
            int k, tk, i, ti, f, tf, s, ts;
            p_level_counts(&k, &tk, &i, &ti);
            p_treasure_counts(&f, &tf);
            p_secret_counts(&s, &ts);
            inter_secrets = ts ? s * 100 / ts : 100;
            inter_kills = tk ? k * 100 / tk : 100; /* nothing to find: all of it */
            inter_treasure = tf ? f * 100 / tf : 100;
            /* `carried` still has what the player came in with. A cheated
               game sets no records. */
            record_t run = { .done = true,
                             .score = CONPLAYER->stats.score - carried.score,
                             .kills = inter_kills,
                             .treasure = inter_treasure,
                             .secrets = inter_secrets,
                             /* The world ran on for exit_timer - 1 tics after
                                the exit was reached. */
                             .seconds = (int)((leveltime - (unsigned)(exit_timer - 1)) / GAME_TICK_HZ) };
            inter_record = !CONPLAYER->stats.cheated && scores_submit(p_skill, level, &run);
            if (net_role == NET_HOST)
                p_remember_players();
            carried = CONPLAYER->stats;
            /* A weapon being switched to counts as the one in hand. */
            if (CONPLAYER->pendingweapon != WP_NONE)
                carried.readyweapon = CONPLAYER->pendingweapon;
            leave_to(level == NUM_LEVELS ? SCENE_WIN : SCENE_INTERMISSION);
        }
        return;
    }
    net_play_tick(&cmd);
    hud_tick(CONPLAYER);
    if (net_role == NET_OFF && CONPLAYER->dead && CONPLAYER->deadtics > DEATH_WAIT) {
        /* Dead: the level starts again, with what the player had on
           entering it. */
        if (confirm_pressed() || action_pressed(ACT_FIRE) || action_pressed(ACT_USE)) {
            /* Back to the hidden save made on entering the level; if it
               isn't this level's (a saved game was loaded since), the
               level starts again with what the player entered it with. */
            if (autosave_level == level)
                pending_load = AUTO_SLOT;
            else
                next_level = level;
            leave_to(SCENE_PLAY);
        }
        return;
    }
    if (net_role == NET_HOST && p_rules.deathmatch) {
        int leader;
        if (p_match_status(&leader) != 0) {
            static char won[96];
            snprintf(won, sizeof won, T(TXT_MATCH_WINNER), leader >= 0 ? players[leader].name : "-");
            CONPLAYER->message = won;
            CONPLAYER->message_tics = MATCH_END_TICS;
            exit_timer = 1;
            match_leader = leader;
        }
        return; /* (a deathmatch is not left by the map's exit) */
    }
    if (level_exited) {
        CONPLAYER->message = T(TXT_LEVEL_DONE);
        CONPLAYER->message_tics = 2 * GAME_TICK_HZ;
        exit_timer = 1;
    }
}

static bool confirm_pressed(void)
{
    return keys_pressed[KEY_ENTER] || keys_pressed[KEY_SPACE];
}

/* Writes the screen as an 8-bit BMP (bottom-up rows padded to 4 bytes). */
static bool save_bmp(const char *path, const uint8_t *pixels, int w, int h, const gfx_color *pal)
{
    FILE *f = fopen(path, "wb");
    if (!f)
        return false;
    const int stride = (w + 3) & ~3;
    const uint32_t offset = 14 + 40 + 1024, size = offset + (uint32_t)stride * (uint32_t)h;
    uint8_t head[14 + 40] = { 'B', 'M' };
    const uint32_t fields[] = { size, 0, offset, 40, (uint32_t)w, (uint32_t)h, 1u | (8u << 16), 0,
                                (uint32_t)stride * (uint32_t)h, 2835, 2835, 256, 0 };
    /* Each field is little-endian whatever the machine: BMP header offsets 2, 6, 10, 14, ... */
    static const int at[] = { 2, 6, 10, 14, 18, 22, 26, 30, 34, 38, 42, 46, 50 };
    for (int i = 0; i < 13; i++)
        for (int b = 0; b < 4; b++)
            head[at[i] + b] = (uint8_t)(fields[i] >> (8 * b));
    uint8_t table[1024];
    for (int i = 0; i < 256; i++) {
        table[i * 4 + 0] = pal[i].b;
        table[i * 4 + 1] = pal[i].g;
        table[i * 4 + 2] = pal[i].r;
        table[i * 4 + 3] = 0;
    }
    bool ok = fwrite(head, sizeof head, 1, f) == 1 && fwrite(table, sizeof table, 1, f) == 1;
    static const uint8_t pad[3];
    for (int y = h - 1; ok && y >= 0; y--)
        ok = fwrite(pixels + (size_t)y * (size_t)w, (size_t)w, 1, f) == 1 &&
             (stride == w || fwrite(pad, (size_t)(stride - w), 1, f) == 1);
    return fclose(f) == 0 && ok;
}

/* Print Screen: the picture as FJSHOT<n>.BMP where the saves are (the next
   number not taken): the one shown next with the hardware renderer, which has
   the 3D view, else the one last shown. */
static const char *shot_note; /* what to say about it */
static int shot_note_wait;

static void take_screenshot(void)
{
    /* One the note of a shot still shows would be in this one. */
    if (shot_note || message_shown(T(TXT_SHOT_SAVED)) || message_shown(T(TXT_SHOT_FAILED)))
        return;
    char path[512];
    for (int n = 1; n < 10000; n++) {
        snprintf(path, sizeof path, "%sFJSHOT%d.BMP", plat_save_dir(), n);
        FILE *f = fopen(path, "rb");
        if (!f)
            break;
        fclose(f);
    }
    /* The hardware renderer has the 3D view: it saves the whole picture itself. */
    const bool ok = plat_shot_next(path) ||
                    save_bmp(path, gfx_framebuffer, gfx_width, gfx_height, gfx_palette);
    plat_save_sync();
    /* Said two pictures from now: the hardware renderer saves the next one
       shown, and the note is not to be in it. */
    shot_note = T(ok ? TXT_SHOT_SAVED : TXT_SHOT_FAILED);
    shot_note_wait = 2;
}

/* Called as each picture is drawn: the screenshot's note, once it is safe. */
static void say_shot_note(void)
{
    if (!shot_note || --shot_note_wait > 0)
        return;
    if (scene == SCENE_PLAY && !menu_active()) {
        CONPLAYER->message = shot_note;
        CONPLAYER->message_tics = 2 * GAME_TICK_HZ;
    }
    shot_note = NULL;
}

bool game_update(void)
{
    /* (developer runs: FJ_NET_QUIT=N stops a network game after N tics, with a line of what happened) */
    static int quit_after = -1;
    if (quit_after < 0)
        quit_after = getenv("FJ_NET_QUIT") ? atoi(getenv("FJ_NET_QUIT")) : 0;
    if (quit_after > 0 && --quit_after == 0) {
        if (net_role == NET_OFF)
            fprintf(stderr, "NETRESULT no network game (%s)\n", title_note ? title_note : "-");
        if (net_role == NET_GUEST && guest_client()) {
            fixed_t worst;
            unsigned corr, fr;
            guest_prediction_stats(&worst, &corr, &fr);
            fprintf(stderr, "NETRESULT guest: slot %d, playing %d, %u frames in, %u corrected, tic %u, pos %d %d\n",
                    guest_client()->slot, guest_playing(), fr, corr, leveltime, CONPLAYER->mo ? CONPLAYER->mo->x >> 16 : -1,
                    CONPLAYER->mo ? CONPLAYER->mo->y >> 16 : -1);
        } else if (net_role == NET_HOST) {
            int n = 0;
            for (int i = 1; i < MAXPLAYERS; i++)
                n += sv_guest_active(i);
            fprintf(stderr, "NETRESULT host: %d guests, level %d, tic %u, %u frames sent\n", n, level, leveltime,
                    sv_stats()->frames_sent);
        }
        return false;
    }
    static bool screen_set;
    if (!screen_set) {
        screen_set = true;
        if (settings.fullscreen && plat_fullscreen() == 0)
            plat_set_fullscreen(true);
        set_resolution();
        /* Sound needs the platform up too. */
        music_init((music_device)settings.music_device, settings.music_volume);
        sound_set_device(settings.sound_device);
        sound_init(settings.sound_on, settings.sound_rate, settings.sound_stereo,
                   settings.sound_channels, settings.sound_volume);
        devices_ready = true;
        applied_sound_on = settings.sound_on;
        applied_sound_device = settings.sound_device;
    }
    /* The mouse is the game's only while playing: menus and the map let
       the pointer go. */
    plat_mouse_capture(menu_capturing() || /* a mouse button may be bound */
                       (settings.mouse && scene == SCENE_PLAY && !menu_active() && !am_active()));
    plat_touch_layout(scene == SCENE_PLAY && !menu_active() && !am_active() && !CONPLAYER->dead &&
                              !menu_capturing() && !chat_typing
                          ? (net_role != NET_OFF ? TOUCH_PLAY_NET : TOUCH_PLAY)
                          : TOUCH_MENU);
    read_keys();
    if (keys_pressed[KEY_PRTSC])
        take_screenshot();
    scene_tick++;
    if (disk_tics > 0)
        disk_tics--;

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

    if (title_note && scene_tick > 3 * GAME_TICK_HZ)
        title_note = NULL;
    if (menu_active()) {
        /* The game waits while the menu is up (with others it goes on: they cannot wait). */
        if (net_role == NET_GUEST && scene == SCENE_PLAY)
            update_guest(true);
        else if (net_role == NET_HOST)
            sv_idle();
        menu_update(keys_pressed, keys_down);
        return true;
    }
    if (net_role == NET_HOST && scene != SCENE_PLAY)
        sv_idle();
    if (scene == SCENE_PLAY && !am_active())
        messages_tick();
    switch (scene) {
    case SCENE_TITLE:
        if (keys_pressed[KEY_ESCAPE] || confirm_pressed())
            menu_open();
        break;
    case SCENE_PLAY:
        if (am_active()) {
            /* The map: the game waits. */
            if (action_pressed(ACT_MAP))
                am_close();
            else
                am_update(keys_pressed, keys_down);
        } else if (keys_pressed[KEY_ESCAPE]) {
            menu_open();
        } else if (action_pressed(ACT_MAP) && !CONPLAYER->dead && !exit_timer) {
            am_open();
        } else {
            update_play();
        }
        break;
    case SCENE_INTERMISSION:
        if (keys_pressed[KEY_ESCAPE]) {
            menu_open();
        } else if (confirm_pressed()) {
            /* `level` stays as it is while this screen fades out. */
            next_level = level_after();
            leave_to(level % COMIC_EVERY == 0 ? SCENE_COMIC : SCENE_PLAY);
        }
        break;
    case SCENE_COMIC:
        if (keys_pressed[KEY_ESCAPE])
            menu_open();
        else if (confirm_pressed())
            leave_to(SCENE_PLAY);
        break;
    case SCENE_WIN:
        if (keys_pressed[KEY_ESCAPE])
            menu_open();
        else if (confirm_pressed())
            leave_to(SCENE_TITLE);
        break;
    }
    return true;
}

/* Logs the memory still free, in KB (DOS only): the benchmark's way to see
   whether a level fits in the machine. */
static void bench_memory(const char *path, const char *when)
{
#ifdef __DJGPP__
    FILE *f = fopen(path, "a");
    if (f) {
        fprintf(f, "  memory %s: heap top %lu KB, %lu KB physical free\n", when,
                (unsigned long)((unsigned long)sbrk(0) / 1024),
                (unsigned long)(_go32_dpmi_remaining_physical_memory() / 1024));
        size_t size, spilled;
        zone_stats(&size, &spilled);
        fprintf(f, "  level zone: %lu KB, %lu KB asked for outside it\n", (unsigned long)(size / 1024),
                (unsigned long)(spilled / 1024));
        fclose(f);
    }
#else
    (void)path;
    (void)when;
#endif
}

static int count_things(void)
{
    int n = 0;
    for (const mobj_t *mo = mobjs; mo; mo = mo->next)
        n++;
    return n;
}

void game_bench(int res, int detail, int skill, int frames, const char *path)
{
    if (res >= 0 && res < NUM_RES)
        settings.resolution = res; /* for this run only: not saved */
    if (detail >= 0 && detail < DETAIL_COUNT)
        settings.detail = detail;
    r_set_detail(settings.detail);
    settings.show_fps = false;
    game_update(); /* sets up the screen */
    game_new_game(skill);
    /* Keys typed meanwhile (the DOSBox window may have the focus) must not
       open the menu. */
    for (int i = 0; i < 300 && !(scene == SCENE_PLAY && !leaving && fade == FADE_TICKS); i++) {
        menu_close();
        game_update();
    }
    menu_close();
    CONPLAYER->stats.health = 1000000;

    bench_memory(path, "in the level");
    uint32_t draw_ms = 0, present_ms = 0;
    angle_t step = (angle_t)(0x100000000ULL / (unsigned)frames);
    for (int i = 0; i < frames; i++) {
        CONPLAYER->mo->angle += step;
        uint32_t t0 = plat_ticks_ms();
        game_draw();
        uint32_t t1 = plat_ticks_ms();
        plat_present(gfx_framebuffer, gfx_width, gfx_height);
        draw_ms += t1 - t0;
        present_ms += plat_ticks_ms() - t1;
    }
    /* The cost of the simulation: 350 tics (ten seconds) of the level as it
       stands, the monsters still asleep or waking. */
    uint32_t sim_ms = 0;
    bench_memory(path, "after drawing");
    if (scene == SCENE_PLAY) {
        ticcmd_t idle;
        memset(&idle, 0, sizeof idle);
        uint32_t t0 = plat_ticks_ms();
        for (int i = 0; i < 350; i++) {
            CONPLAYER->stats.health = 1000000;
            p_tick_one(&idle);
        }
        sim_ms = plat_ticks_ms() - t0;
    }
    bench_memory(path, "after the simulation");
    /* And the worst case: every monster awake and after the CONPLAYER-> */
    uint32_t awake_ms = 0;
    if (scene == SCENE_PLAY) {
        ticcmd_t idle2;
        memset(&idle2, 0, sizeof idle2);
        p_wake_all();
        uint32_t t0 = plat_ticks_ms();
        for (int i = 0; i < 350; i++) {
            CONPLAYER->stats.health = 1000000;
            p_tick_one(&idle2);
            if (i % 35 == 34) {
                FILE *pf = fopen(path, "a");
                if (pf) {
                    fprintf(pf, "  awake: %d tics, %lu ms so far, %d things\n", i + 1,
                            (unsigned long)(plat_ticks_ms() - t0), count_things());
                    fclose(pf);
                }
            }
        }
        awake_ms = plat_ticks_ms() - t0;
    }
    bench_memory(path, "after the awake simulation");
    /* A fight: every monster after the player, who sweeps the room firing the
       submachine gun, the shotgun and the grenade launcher in turn. Each tic
       is simulated, drawn and shown, and its whole cost kept: what the machine
       has to keep up with at the settings of this run. */
    if (scene == SCENE_PLAY) {
        enum { FIGHT_TICS = 350 };
        static uint16_t cost[FIGHT_TICS];
        uint32_t sim = 0, draw = 0, show = 0;
        int peak = 0, kills0, kills1, total, items, totalitems;
        p_level_counts(&kills0, &total, &items, &totalitems);
        for (int w = 0; w < NUMWEAPONS; w++)
            CONPLAYER->stats.weaponowned[w] = true;
        for (int a = 0; a < NUMAMMO; a++)
            CONPLAYER->stats.ammo[a] = maxammo[a];
        ticcmd_t cmd;
        memset(&cmd, 0, sizeof cmd);
        for (int i = 0; i < FIGHT_TICS; i++) {
            cmd.weapon = i == 0 ? WP_SMG : i == 120 ? WP_SHOTGUN : i == 240 ? WP_LAUNCHER : WP_NONE;
            cmd.attack = true;
            cmd.turn = (i / 35) % 2 ? 300 : -300;
            CONPLAYER->stats.health = 1000000;
            for (int a = 0; a < NUMAMMO; a++)
                CONPLAYER->stats.ammo[a] = maxammo[a];
            if (i % 70 == 0)
                p_wake_all();
            uint32_t t0 = plat_ticks_ms();
            p_tick_one(&cmd);
            uint32_t t1 = plat_ticks_ms();
            game_draw();
            uint32_t t2 = plat_ticks_ms();
            plat_present(gfx_framebuffer, gfx_width, gfx_height);
            uint32_t t3 = plat_ticks_ms();
            sim += t1 - t0;
            draw += t2 - t1;
            show += t3 - t2;
            cost[i] = (uint16_t)(t3 - t0);
            int live = 0;
            for (int k = 0; k < MAX_PARTICLES; k++)
                live += particles[k].tics != 0;
            if (live > peak)
                peak = live;
        }
        p_level_counts(&kills1, &total, &items, &totalitems);
        int over = 0;
        for (int i = 0; i < FIGHT_TICS; i++)
            over += cost[i] > 1000 / GAME_TICK_HZ;
        for (int i = 1; i < FIGHT_TICS; i++) { /* sorted, for the 90th percentile */
            uint16_t v = cost[i];
            int k = i - 1;
            for (; k >= 0 && cost[k] > v; k--)
                cost[k + 1] = cost[k];
            cost[k + 1] = v;
        }
        FILE *ff = fopen(path, "a");
        if (ff) {
            fprintf(ff, "  fight at %dx%d, detail %d, detail amount %d: %lu.%lu ms a tic (simulate %lu.%lu, draw %lu.%lu,"
                        " show %lu.%lu), 90%% under %d ms, worst %d ms, %d of %d tics over %d ms, %d kills, %d particles at most\n",
                    gfx_width, gfx_height, settings.detail, p_detail_amount,
                    (unsigned long)((sim + draw + show) / FIGHT_TICS), (unsigned long)((sim + draw + show) * 10 / FIGHT_TICS % 10),
                    (unsigned long)(sim / FIGHT_TICS), (unsigned long)(sim * 10 / FIGHT_TICS % 10),
                    (unsigned long)(draw / FIGHT_TICS), (unsigned long)(draw * 10 / FIGHT_TICS % 10),
                    (unsigned long)(show / FIGHT_TICS), (unsigned long)(show * 10 / FIGHT_TICS % 10),
                    cost[FIGHT_TICS * 9 / 10], cost[FIGHT_TICS - 1], over, FIGHT_TICS, 1000 / GAME_TICK_HZ, kills1 - kills0, peak);
            fclose(ff);
        }
    }
    /* The sound mixer: milliseconds to mix a second of sound, by rate,
       stereo and number of sounds playing at once. */
    if (scene == SCENE_PLAY) {
        static const int rates[] = { 11025, 22050, 44100 }, counts[] = { 4, 8, 16 };
        FILE *mf = fopen(path, "a");
        for (int r = 0; mf && r < 3; r++)
            for (int s = 0; s < 2; s++)
                for (int c = 0; c < 3; c++)
                    fprintf(mf, "  mixer: %d Hz %s, %d sounds: %lu ms a second\n", rates[r], s ? "stereo" : "mono",
                            counts[c], (unsigned long)sound_bench_mix(rates[r], s != 0, false, counts[c]));
        if (mf) {
            fprintf(mf, "  mixer: 22050 Hz stereo 16-bit, 8 sounds: %lu ms a second\n",
                    (unsigned long)sound_bench_mix(22050, true, true, 8));
            fclose(mf);
        }
    }
    FILE *f = fopen(path, "a");
    if (f && scene != SCENE_PLAY) {
        fprintf(f, "(did not get into the level)\n");
        fclose(f);
    } else if (f) {
        uint32_t total = draw_ms + present_ms;
        fprintf(f, "%dx%d detail %d: draw %lu.%lu ms, show %lu.%lu ms, %lu fps"
                   " (%d frames)\n",
                gfx_width, gfx_height, settings.detail,
                (unsigned long)(draw_ms / frames), (unsigned long)(draw_ms * 10 / frames % 10),
                (unsigned long)(present_ms / frames), (unsigned long)(present_ms * 10 / frames % 10),
                (unsigned long)(total ? frames * 1000UL / total : 0), frames);
#ifdef FJ_PLATFORM_DOS
        fprintf(f, "  cpu family %d\n", plat_cpu_family());
#endif
        fprintf(f, "  overflows (planes/segs/sprites): %d/%d/%d\n", r_overflow_planes,
                r_overflow_segs, r_overflow_sprites);
        fprintf(f, "  simulation: %lu.%lu ms per tic, with every monster awake %lu.%lu\n",
                (unsigned long)(sim_ms / 350), (unsigned long)(sim_ms * 10 / 350 % 10),
                (unsigned long)(awake_ms / 350), (unsigned long)(awake_ms * 10 / 350 % 10));
        fclose(f);
    }
}

/* One line of the tests' log, written at once so a crash leaves what came before. */
#ifdef __DJGPP__
unsigned long plat_stack_used(unsigned long *total);
#endif
static void test_log(const char *path, const char *format, ...);
/* Waits until a tic has passed since `start`, by the clock: plat_sleep_ms does nothing on DOS (the game paces itself),
   and a test loop that did not wait went on as fast as the machine could, sending as it went. */
static void test_pace(uint32_t start)
{
    while (plat_ticks_ms() - start < 1000 / GAME_TICK_HZ)
        plat_sleep_ms(1);
}
static void test_log_stack(const char *path, const char *who)
{
#ifdef __DJGPP__
    unsigned long total, used = plat_stack_used(&total);
    test_log(path, "%s: stack used %lu bytes of %lu\n", who, used, total);
    unsigned long heap, spare;
    plat_memory(&heap, &spare);
    test_log(path, "%s: memory heap top %lu KB, %lu KB free\n", who, heap, spare);
#else
    (void)path;
    (void)who;
#endif
}

static void test_log(const char *path, const char *format, ...)
{
    FILE *f = fopen(path, "a");
    if (!f)
        return;
    va_list args;
    va_start(args, format);
    vfprintf(f, format, args);
    va_end(args);
    fclose(f);
}

/* Moves the player to the middle of subsector i, looking at `angle`. */
static void test_place(int i, angle_t angle)
{
    const subsector_t *ss = &subsectors[i];
    long long x = 0, y = 0;
    for (int k = 0; k < ss->numlines; k++) {
        x += segs[ss->firstline + k].v1->x;
        y += segs[ss->firstline + k].v1->y;
    }
    if (ss->numlines > 0) {
        x /= ss->numlines;
        y /= ss->numlines;
    }
    p_unset_thing_position(CONPLAYER->mo);
    CONPLAYER->mo->x = (fixed_t)x;
    CONPLAYER->mo->y = (fixed_t)y;
    CONPLAYER->mo->angle = angle;
    p_set_thing_position(CONPLAYER->mo);
    CONPLAYER->mo->z = ss->sector->floorheight;
    CONPLAYER->viewz = CONPLAYER->mo->z + 41 * FRACUNIT;
}

/* Could the player stand where test_place puts it for subsector i? Views from
   inside a wall mean nothing, and each renderer fills them its own way. */
static bool test_place_clear(int i)
{
    test_place(i, 0);
    const sector_t *sec = subsectors[i].sector;
    if (point_in_subsector(CONPLAYER->mo->x, CONPLAYER->mo->y) != &subsectors[i] ||
        sec->ceilingheight - sec->floorheight < 48 * FRACUNIT)
        return false;
    const double x = CONPLAYER->mo->x / 65536.0, y = CONPLAYER->mo->y / 65536.0;
    for (int k = 0; k < numlines; k++) {
        const double x1 = lines[k].v1->x / 65536.0, y1 = lines[k].v1->y / 65536.0;
        const double dx = lines[k].v2->x / 65536.0 - x1, dy = lines[k].v2->y / 65536.0 - y1;
        const double len2 = dx * dx + dy * dy;
        double t = len2 > 0 ? ((x - x1) * dx + (y - y1) * dy) / len2 : 0;
        t = t < 0 ? 0 : t > 1 ? 1 : t;
        const double ex = x1 + dx * t - x, ey = y1 + dy * t - y;
        if (ex * ex + ey * ey < 20.0 * 20.0)
            return false;
    }
    return true;
}

int game_test_levels(int res, int detail, int skill, int positions, int tics, const char *path)
{
    if (res >= 0 && res < NUM_RES)
        settings.resolution = res;
    if (detail >= 0 && detail < DETAIL_COUNT)
        settings.detail = detail;
    r_set_detail(settings.detail);
    settings.show_fps = false;
    settings.music_volume = 0; /* a test makes no sound */
    settings.sound_on = false;
    game_update(); /* sets up the screen */
    p_skill = skill >= 0 && skill < NUM_SKILLS ? skill : SKILL_NORMAL;

    int failures = 0, first_used = 0;
    unsigned long used, spare, last_used = 0, min_spare = 0;
    char save[512];
    game_save_path(SAVE_SLOTS - 1, save, sizeof save); /* the last slot: in the test's own folder */
    plat_memory(&used, &spare);
    test_log(path, "testlevels: start, %dx%d detail %d, %d positions, %d tics, memory %lu KB (%lu KB free)\n",
             gfx_width, gfx_height, (int)settings.detail, positions, tics, used, spare);
    min_spare = spare;

    for (int n = 1; n <= NUM_LEVELS; n++) {
        const char *problem = NULL;
        scene = SCENE_PLAY;
        leaving = false;
        fade = FADE_TICKS;
        next_level = n;
        new_game = true;
#ifdef __DJGPP__
        {
            extern unsigned long plat_stack_used(unsigned long *total);
            unsigned long stack_total, stack_used = plat_stack_used(&stack_total);
            test_log(path, "level %02d:   stack used so far %lu bytes of %lu\n", n, stack_used, stack_total);
        }
#endif
        zone_detail_reset();
        uint32_t load_began = plat_ticks_ms();
        if ((problem = start_level()) != NULL) {
            test_log(path, "level %02d: FAIL loading: %s\n", n, problem);
            failures++;
            continue;
        }
        CONPLAYER->stats.health = 1000000;
        plat_memory(&used, &spare);
        size_t zone_size, zone_spilled;
        zone_stats(&zone_size, &zone_spilled);
        {
            size_t in_use, biggest;
            unsigned over128, over256;
            zone_detail(&in_use, &biggest, &over128, &over256);
            test_log(path, "level %02d:   loaded in %u ms\n", n, (unsigned)(plat_ticks_ms() - load_began));
            test_log(path, "level %02d:   zone in use %lu KB of %lu KB; biggest request %lu KB; %u over 128 KB, %u over 256 KB\n", n,
                     (unsigned long)(in_use / 1024), (unsigned long)(zone_size / 1024), (unsigned long)(biggest / 1024),
                     over128, over256);
        }
        test_log(path, "level %02d: %d sectors, %d lines, %d subsectors, %d things; loaded, memory %lu KB (%lu KB free), "
                       "zone %lu KB, %lu KB outside it\n",
                 n, numsectors, numlines, numsubsectors, count_things(), used, spare,
                 (unsigned long)(zone_size / 1024), (unsigned long)(zone_spilled / 1024));
        if (spare && (!min_spare || spare < min_spare))
            min_spare = spare;

        /* Drawn from places all over the level, two ways round each. */
        int planes = r_overflow_planes, segs_over = r_overflow_segs, sprites = r_overflow_sprites;
        int frames = 0, bad_views = 0;
        for (int p = 0; p < positions && numsubsectors > 0; p++) {
            int i = (int)((long long)p * numsubsectors / positions);
            if (getenv("FJ_SHOTS")) /* comparing pictures: the next place to stand in */
                for (int k = 0; k < numsubsectors && !test_place_clear(i); k++)
                    i = (i + 1) % numsubsectors;
            for (int turn = 0; turn < 2; turn++) {
                test_place(i, (angle_t)((unsigned)p * 0x13579BDFu + (unsigned)turn * 0x80000000u));
                int before = r_overflow_planes + r_overflow_segs + r_overflow_sprites;
                const char *shots = getenv("FJ_SHOTS"); /* a folder: every view is saved in it */
                if (shots)
                    snprintf(view_shot, sizeof view_shot, "%s/%02d%03d%d", shots, n, p, turn);
                game_draw();
                plat_present(gfx_framebuffer, gfx_width, gfx_height);
                frames++;
                if (r_overflow_planes + r_overflow_segs + r_overflow_sprites != before && bad_views++ < 5)
                    test_log(path, "level %02d:   overflow seen from subsector %d at %d,%d facing %u (sector %d)\n", n, i,
                             (int)(CONPLAYER->mo->x >> FRACBITS), (int)(CONPLAYER->mo->y >> FRACBITS),
                             (unsigned)(CONPLAYER->mo->angle >> 24), (int)(subsectors[i].sector - sectors));
            }
        }
        if (getenv("FJ_SHOTS")) { /* and the map with every line known (to compare its drawing) */
            for (int k = 0; k < numlines; k++)
                lines[k].flags |= ML_MAPPED;
            am_open();
            am_draw(game_palette, n, "test");
            char shot[320];
            snprintf(shot, sizeof shot, "%s/%02dmap.ppm", getenv("FJ_SHOTS"), n);
            FILE *f = fopen(shot, "wb");
            if (f) {
                fprintf(f, "P6 %d %d 255\n", gfx_width, gfx_height);
                for (int k = 0; k < gfx_width * gfx_height; k++)
                    fwrite(&game_palette[gfx_framebuffer[k]], 1, 3, f);
                fclose(f);
            }
            am_close();
        }
        test_log(path, "level %02d:   drew %d frames, overflows (planes/segs/sprites) %d/%d/%d, at most %d planes and %d segs in a frame\n", n,
                 frames, r_overflow_planes - planes, r_overflow_segs - segs_over,
                 r_overflow_sprites - sprites, r_peak_planes, r_peak_segs);
        r_peak_planes = r_peak_segs = 0;
        plat_memory(&used, &spare);
        test_log(path, "level %02d:   after drawing, memory %lu KB (%lu KB free)\n", n, used, spare);
        if (spare && (!min_spare || spare < min_spare))
            min_spare = spare;

        /* The world running: first as it starts, then with every monster after the CONPLAYER-> */
        ticcmd_t idle;
        memset(&idle, 0, sizeof idle);
        for (int t = 0; t < tics; t++) {
            CONPLAYER->stats.health = 1000000;
            p_tick_one(&idle);
        }
        p_wake_all();
        for (int t = 0; t < tics; t++) {
            CONPLAYER->stats.health = 1000000;
            p_tick_one(&idle);
        }
        if (!CONPLAYER->mo) {
            test_log(path, "level %02d: FAIL the player is gone after %d tics\n", n, 2 * tics);
            failures++;
            continue;
        }
        int things = count_things();
        fixed_t px = CONPLAYER->mo->x, py = CONPLAYER->mo->y;
        int health = CONPLAYER->stats.health;
        test_log(path, "level %02d:   ran %d tics, %d things, state %08x\n", n, 2 * tics, things,
                 (unsigned)p_state_hash());

        /* Saved and loaded again: the same level, the same things, the same CONPLAYER-> */
        int saved_level;
        player_stats_t entered;
        if (!p_save_game(save, "test", n, &carried)) {
            test_log(path, "level %02d: FAIL the game could not be saved\n", n);
            failures++;
        } else if ((problem = p_load_game(save, &saved_level, &entered)) != NULL) {
            test_log(path, "level %02d: FAIL loading the save: %s\n", n, problem);
            failures++;
        } else if (saved_level != n || count_things() != things || CONPLAYER->mo->x != px ||
                   CONPLAYER->mo->y != py || CONPLAYER->stats.health != health) {
            test_log(path, "level %02d: FAIL the loaded game differs (level %d, %d things instead of %d)\n",
                     n, saved_level, count_things(), things);
            failures++;
        } else {
            test_log(path, "level %02d:   saved and loaded, the same\n", n);
        }

        /* The player at work: walking, turning, using and firing every weapon in turn. */
        for (int w = 1; w < NUMWEAPONS; w++)
            CONPLAYER->stats.weaponowned[w] = true;
        for (int a = 0; a < NUMAMMO; a++)
            CONPLAYER->stats.ammo[a] = maxammo[a];
        for (int t = 0; t < tics; t++) {
            ticcmd_t work;
            memset(&work, 0, sizeof work);
            work.weapon = WP_NONE;
            work.forward = 50;
            work.side = t / 50 % 2 ? 30 : -30;
            work.turn = t / 40 % 2 ? 300 : -200;
            work.attack = t % 12 < 6;
            work.use = t % 35 == 0;
            if (t % 60 == 0)
                work.weapon = (weapontype_t)(t / 60 % NUMWEAPONS);
            CONPLAYER->stats.health = 1000000;
            p_tick_one(&work);
        }
        test_log(path, "level %02d:   worked %d tics, state %08x\n", n, tics, (unsigned)p_state_hash());

        /* Everything the level held, given back. */
        p_free_level();
        r_purge_level();
        plat_memory(&used, &spare);
        if (spare && (!min_spare || spare < min_spare))
            min_spare = spare;
        if (!first_used)
            first_used = (int)used;
        last_used = used;
        test_log(path, "level %02d: freed, memory %lu KB (%lu KB free)\n", n, used, spare);
    }
    test_log(path, "testlevels: memory after freeing: %d KB after the first level, %lu KB after the last, "
                   "least free %lu KB\n", first_used, last_used, min_spare);
    test_log(path, failures ? "testlevels: FAIL (%d)\n" : "testlevels: PASS\n", failures);
    return failures ? 1 : 0;
}

/* What the players do in the multiplayer test: each its own way, so that they meet things. */
static void multi_cmds(ticcmd_t cmds[MAXPLAYERS], int t)
{
    for (int i = 0; i < MAXPLAYERS; i++) {
        ticcmd_t *c = &cmds[i];
        memset(c, 0, sizeof *c);
        c->weapon = WP_NONE;
        if (!playeringame[i])
            continue;
        c->forward = i % 2 ? 50 : -30;
        c->side = (t / (30 + 7 * i)) % 2 ? 24 : -24;
        c->turn = (t / (25 + 5 * i)) % 2 ? 250 + 40 * i : -150 - 30 * i;
        c->attack = (t + 3 * i) % 14 < 5;
        c->use = (t + i) % 35 == 0;
        if ((t + 9 * i) % 70 == 0)
            c->weapon = (weapontype_t)((t / 70 + i) % NUMWEAPONS);
    }
}

/* Plays `tics` tics of the loaded level with everyone in the game; the state hash after it. */
static uint32_t multi_run(int tics)
{
    ticcmd_t cmds[MAXPLAYERS];
    for (int i = 0; i < MAXPLAYERS; i++) {
        if (!playeringame[i])
            continue;
        for (int w = 1; w < NUMWEAPONS; w++)
            players[i].stats.weaponowned[w] = true;
        for (int a = 0; a < NUMAMMO; a++)
            players[i].stats.ammo[a] = maxammo[a];
    }
    for (int t = 0; t < tics; t++) {
        for (int i = 0; i < MAXPLAYERS; i++)
            if (playeringame[i])
                players[i].stats.health = 1000000;
        multi_cmds(cmds, t);
        p_ticker(cmds);
    }
    return p_state_hash();
}

#ifndef FJ_NO_NET_TESTS
int game_test_multi(int res, int detail, int skill, int count, int tics, const char *path)
{
    if (res >= 0 && res < NUM_RES)
        settings.resolution = res;
    if (detail >= 0 && detail < DETAIL_COUNT)
        settings.detail = detail;
    r_set_detail(settings.detail);
    settings.show_fps = false;
    settings.music_volume = 0;
    settings.sound_on = false;
    game_update();
    p_skill = skill >= 0 && skill < NUM_SKILLS ? skill : SKILL_NORMAL;

    int failures = 0;
    unsigned long used, spare;
    plat_memory(&used, &spare);
    test_log(path, "testmulti: start, %d players, %d tics, memory %lu KB (%lu KB free)\n", count, tics, used, spare);
    for (int n = 1; n <= NUM_LEVELS; n++) {
        memset(playeringame, 0, sizeof playeringame);
        for (int i = 0; i < count; i++)
            playeringame[i] = true;
        consoleplayer = displayplayer = 0;
        scene = SCENE_PLAY;
        leaving = false;
        fade = FADE_TICKS;
        next_level = n;
        new_game = true;
        const char *problem = start_level();
        if (problem) {
            test_log(path, "level %02d: FAIL loading: %s\n", n, problem);
            failures++;
            continue;
        }
        /* Everyone is there, each at a place of its own. */
        bool bad = false;
        for (int i = 0; i < count && !bad; i++) {
            if (!players[i].mo || players[i].mo->player != &players[i]) {
                test_log(path, "level %02d: FAIL player %d has no thing\n", n, i + 1);
                bad = true;
            }
            for (int j = 0; j < i && !bad; j++) {
                fixed_t d = approx_distance(players[i].mo->x - players[j].mo->x, players[i].mo->y - players[j].mo->y);
                (void)d; /* (a start too tight for them all: they stand together and walk apart: -testcoop) */
            }
        }
        if (bad) {
            failures++;
            p_free_level();
            r_purge_level();
            continue;
        }
        /* The same tics on the level loaded twice must end the same way. */
        uint32_t first = multi_run(tics);
        p_free_level();
        r_purge_level();
        for (int i = 0; i < count; i++)
            playeringame[i] = true;
        if ((problem = start_level()) != NULL) {
            test_log(path, "level %02d: FAIL loading again: %s\n", n, problem);
            failures++;
            continue;
        }
        uint32_t again = multi_run(tics);
        p_free_level();
        r_purge_level();
        for (int i = 0; i < count; i++)
            playeringame[i] = true;
        if (again != first) {
            test_log(path, "level %02d: FAIL the same tics gave %08x, then %08x after loading it again\n", n,
                     (unsigned)first, (unsigned)again);
            failures++;
            continue;
        }
        if ((problem = start_level()) != NULL) {
            test_log(path, "level %02d: FAIL loading again: %s\n", n, problem);
            failures++;
            continue;
        }
        /* Seen through each player's eyes, before and after some playing: the others drawn. */
        int overflow = r_overflow_planes + r_overflow_segs + r_overflow_sprites;
        for (int round = 0; round < 2; round++) {
            for (int i = 0; i < count; i++) {
                p_set_display_player(i);
                game_draw();
                plat_present(gfx_framebuffer, gfx_width, gfx_height);
                if (getenv("FJ_SHOTS") && round == 1 && n <= 3) { /* a picture of each view, to look at */
                    char shot[320];
                    snprintf(shot, sizeof shot, "%s/multi%02d-%d.ppm", getenv("FJ_SHOTS"), n, i);
                    FILE *f = fopen(shot, "wb");
                    if (f) {
                        fprintf(f, "P6 %d %d 255\n", gfx_width, gfx_height);
                        for (int k = 0; k < gfx_width * gfx_height; k++)
                            fwrite(&game_palette[gfx_framebuffer[k]], 1, 3, f);
                        fclose(f);
                    }
                }
            }
            if (round == 0) {
                ticcmd_t cmds[MAXPLAYERS];
                for (int t = 0; t < 70; t++) {
                    multi_cmds(cmds, t);
                    for (int i = 0; i < count; i++)
                        players[i].stats.health = 1000000;
                    p_ticker(cmds);
                }
            }
        }
        p_set_display_player(0);
        uint32_t hash = multi_run(tics);
        int dead = 0;
        for (int i = 0; i < count; i++)
            dead += players[i].dead;
        if (dead) {
            test_log(path, "level %02d: FAIL %d players died with health held up\n", n, dead);
            failures++;
        } else {
            test_log(path, "level %02d:   %d players, %d tics, %d overflows, state %08x\n", n, count, tics,
                     r_overflow_planes + r_overflow_segs + r_overflow_sprites - overflow, (unsigned)hash);
        }
        plat_memory(&used, &spare);
        test_log(path, "level %02d:   memory heap top %lu KB, %lu KB free\n", n, used, spare);
        p_free_level();
        r_purge_level();
    }
    memset(playeringame, 0, sizeof playeringame);
    test_log(path, failures ? "testmulti: FAIL (%d)\n" : "testmulti: PASS\n", failures);
    return failures ? 1 : 0;
}
#endif

/* For the network test: loads the level after (or before) the one loaded; its map. */
static int test_change_level(char *map, int size)
{
    next_level = level < NUM_LEVELS ? level + 1 : level - 1;
    new_game = true;
    if (start_level())
        return 0;
    map_path(level, map, (size_t)size);
    return 1;
}

/* The levels with guests joining over a simulated network (net_test.c). */
#ifndef FJ_NO_NET_TESTS
int game_test_net(int res, int detail, int skill, int guests, int tics, int loss, int latency,
                  const char *path)
{
    if (res >= 0 && res < NUM_RES)
        settings.resolution = res;
    if (detail >= 0 && detail < DETAIL_COUNT)
        settings.detail = detail;
    r_set_detail(settings.detail);
    settings.show_fps = false;
    settings.music_volume = 0;
    settings.sound_on = false;
    game_update();
    p_skill = skill >= 0 && skill < NUM_SKILLS ? skill : SKILL_NORMAL;
    int failures = 0;
    test_log(path, "testnet: %d guests, %d tics, %d%% loss, %d ms\n", guests, tics, loss, latency);
    for (int n = 1; n <= NUM_LEVELS; n++) {
        memset(playeringame, 0, sizeof playeringame);
        playeringame[0] = true;
        consoleplayer = displayplayer = 0;
        scene = SCENE_PLAY;
        leaving = false;
        fade = FADE_TICKS;
        next_level = n;
        new_game = true;
        const char *problem = start_level();
        if (problem) {
            test_log(path, "level %02d: FAIL loading: %s\n", n, problem);
            failures++;
            continue;
        }
        char map[32];
        map_path(n, map, sizeof map);
        failures += net_test_level(path, n, map, guests, tics, loss, latency, n % 4 == 0 ? test_change_level : NULL);
        p_free_level();
        r_purge_level();
    }
    memset(playeringame, 0, sizeof playeringame);
    test_log(path, failures ? "testnet: FAIL (%d)\n" : "testnet: PASS\n", failures);
    return failures ? 1 : 0;
}
#endif

/* --- two programs playing together (-testhost, -testguest) ------------------------------------------------ */

static void net_script(ticcmd_t *c, int who, int t)
{
    memset(c, 0, sizeof *c);
    c->weapon = WP_NONE;
    c->forward = who % 2 ? 50 : -30;
    c->side = (t / (30 + 7 * who)) % 2 ? 24 : -24;
    c->turn = (t / (25 + 5 * who)) % 2 ? 250 + 40 * who : -150 - 30 * who;
    c->attack = (t + 3 * who) % 14 < 5;
    c->use = (t + who) % 35 == 0;
    if ((t + 9 * who) % 70 == 0)
        c->weapon = (weapontype_t)((t / 70 + who) % NUMWEAPONS);
}

static void net_test_settings(int res, int detail, int skill)
{
    if (res >= 0 && res < NUM_RES)
        settings.resolution = res;
    if (detail >= 0 && detail < DETAIL_COUNT)
        settings.detail = detail;
    r_set_detail(settings.detail);
    settings.show_fps = false;
    settings.music_volume = 0;
    settings.sound_on = false;
    game_update();
    p_skill = skill >= 0 && skill < NUM_SKILLS ? skill : SKILL_NORMAL;
}

#ifndef FJ_NO_NET_TESTS
int game_test_host(int res, int detail, int skill, unsigned port, int guests, int tics, int lvl, const char *path)
{
    net_test_settings(res, detail, skill);
    memset(playeringame, 0, sizeof playeringame);
    playeringame[0] = true;
    consoleplayer = displayplayer = 0;
    scene = SCENE_PLAY;
    leaving = false;
    fade = FADE_TICKS;
    const bool arena = lvl > 100; /* (101 to 108: a deathmatch on that arena, by tools/test_net.py --arena) */
    if (arena) {
        if (lvl - 100 > NUM_DM_MAPS) {
            test_log(path, "host: FAIL there is no arena %d\n", lvl - 100);
            return 1;
        }
        dm_map = lvl - 100;
        p_rules.net = p_rules.deathmatch = p_rules.friendly_fire = true;
        p_rules.antilag = false;
        p_rules.respawn = RESPAWN_DELAY; /* (nobody presses a key here) */
        p_rules.respawn_tics = 2 * GAME_TICK_HZ;
        lvl = 1;
    }
    next_level = lvl;
    new_game = true;
    const char *problem = start_level();
    if (problem) {
        test_log(path, "host: FAIL loading: %s\n", problem);
        return 1;
    }
    net_transport_t *tr = net_link_open(port, getenv("FJ_NET_ANY") == NULL); /* (the loopback, unless a test between machines says FJ_NET_ANY) */
    if (!tr) {
        test_log(path, "host: FAIL no socket on port %u\n", port);
        return 1;
    }
#ifndef FJ_PLATFORM_DOS
    if (getenv("FJ_NET_WS")) { /* tools/test_ws.py: a browser's door as well */
        net_transport_t *both = net_ws_wrap(tr, NET_WS_PORT, true);
        if (both)
            tr = both;
    }
#endif
    sv_info_t info;
    memset(&info, 0, sizeof info);
    info.mode = arena ? GAME_DEATHMATCH : GAME_COOP;
    info.friendly_fire = arena;
    info.max_players = guests + 1;
    info.update_tics = NET_UPDATE_TICS;
    info.skill = p_skill;
    sv_start(tr, &info);
    sv_set_password(getenv("FJ_NET_PASSWORD")); /* (tests) */
    char map[32];
    if (arena)
        snprintf(map, sizeof map, "maps/dm%02d.map", dm_map);
    else
        map_path(level, map, sizeof map);
    sv_level_changed(map);
    if (arena)
        test_log(path, "host: arena %d (%s) on port %u, waiting for %d guests\n", dm_map, level_name, port, guests);
    else
        test_log(path, "host: level %d on port %u, waiting for %d guests\n", level, port, guests);
    uint32_t seen[MAXPLAYERS] = { 0 };
    int played = -1;
    int kick_at = getenv("FJ_NET_KICK_AT") ? atoi(getenv("FJ_NET_KICK_AT")) : 0; /* the tic to put the guests out and ban them */
    uint32_t began = plat_ticks_ms(); /* (the guests may take a while to start: waiting is by the clock) */
    for (int t = 0; played < tics && (played >= 0 || plat_ticks_ms() - began < 120000u); t++) {
        uint32_t start = plat_ticks_ms();
        ticcmd_t cmd;
        net_script(&cmd, 0, t);
        sv_tick(&cmd);
        int ready = 0;
        for (int i = 1; i < MAXPLAYERS; i++)
            ready += sv_guest_active(i);
        if (played >= 0 || ready >= guests)
            played++;
        if (getenv("FJ_SHOTS") && getenv("FJ_SHOT_MENU") && played == 60) { /* the password and kick pages, drawn on their own */
            char saved[sizeof settings.net_password];
            snprintf(saved, sizeof saved, "%s", settings.net_password);
            snprintf(settings.net_password, sizeof settings.net_password, "%s", "OPEN");
            for (int pg = 0; pg < 3; pg++) {
                menu_test_page(pg);
                game_draw();
                menu_draw(game_palette);
                char shot[320];
                snprintf(shot, sizeof shot, "%s/menu%d.ppm", getenv("FJ_SHOTS"), pg);
                FILE *fp = fopen(shot, "wb");
                if (fp) {
                    fprintf(fp, "P6 %d %d 255\n", gfx_width, gfx_height);
                    for (int k = 0; k < gfx_width * gfx_height; k++)
                        fwrite(&game_palette[gfx_framebuffer[k]], 1, 3, fp);
                    fclose(fp);
                }
                menu_close();
            }
            snprintf(settings.net_password, sizeof settings.net_password, "%s", saved);
        }
        if (kick_at && played == kick_at) /* (tools/test_kick.py) */
            for (int i = 1; i < MAXPLAYERS; i++)
                if (sv_guest_name(i)) {
                    test_log(path, "host: kicks %d (%s)\n", i, sv_guest_name(i));
                    sv_kick(i, true);
                }
        for (int i = 0; i < MAXPLAYERS; i++)
            if (playeringame[i] && players[i].mo)
                test_log(path, "H %u %d %d %d %d\n", leveltime, i, players[i].mo->x, players[i].mo->y, players[i].mo->z);
        for (int i = 1; i < MAXPLAYERS; i++) {
            uint32_t n = sv_guest_latest(i);
            const frame_t *f = n != seen[i] ? sv_guest_frame(i, n) : NULL;
            if (f) {
                seen[i] = n;
                test_log(path, "S %d %u %u %08x\n", i, n, f->tic, (unsigned)frame_hash(f));
            }
        }
        test_pace(start);
    }
    for (int i = 1; i < MAXPLAYERS; i++)
        if (sv_guest_active(i))
            test_log(path, "host: guest %d: round trip %d ms, its shots are judged %d tics back\n", i, sv_guest_ping(i), players[i].lag_tics);
    const sv_stats_t *st = sv_stats();
    test_log_stack(path, "host");
    test_log(path, "host: %u frames, %u bytes, %d tics played%s\n", st->frames_sent, st->bytes_frames, played,
             played < tics ? " (FAIL: the guests did not come)" : "");
    test_log(path, "host: of the bytes: header %u, player %u, world %u, events %u, things %u\n", st->bytes_header,
             st->bytes_player, st->bytes_world, st->bytes_events, st->bytes_ents);
    test_log(path, "host: %u of %u frames left changes out for want of room, %u were whole pictures, the biggest frame %d bytes\n",
             st->truncated, st->frames_sent, st->frames_full, st->max_frame_bytes);
    for (int k = 1; k < EV_COUNT; k++)
        if (net_ev_written[k])
            test_log(path, "host: events %-11s %5u made, %5u sent, %5u left out, %6u bytes\n", net_ev_name(k), net_ev_recorded[k],
                     net_ev_written[k], net_ev_skipped[k], net_ev_bytes[k]);
    sv_stop();
    net_link_close(tr);
    return played < tics;
}
#endif

static const char *test_guest_load(const char *map)
{
    scene = SCENE_PLAY;
    leaving = false;
    fade = FADE_TICKS;
    drop_pictures(SCENE_PLAY);
    const char *err = p_setup_level(map, NULL);
    int n;
    if (!err && sscanf(map, "maps/dm%d.map", &n) == 1 && n >= 1 && n <= NUM_DM_MAPS) {
        dm_map = n;
        level = dm_theme_level();
        p_set_weather(level_weather(level));
        play_scene_music();
    } else if (!err && sscanf(map, "maps/level%d.map", &n) == 1) {
        dm_map = 0;
        level = n;
        p_set_weather(level_weather(n));
        play_scene_music();
    }
    return err;
}

#ifndef FJ_NO_NET_TESTS
int game_test_guest(int res, int detail, int skill, const char *host, int tics, const char *path)
{
    net_test_settings(res, detail, skill);
    test_log(path, "guest: joining %s\n", host);
    char found[48];
    if (strcmp(host, "AUTO") == 0) { /* the first game that answers a broadcast (IPX has no address to type in a script) */
        found[0] = '\0';
        if (browse_start()) {
            uint32_t end = plat_ticks_ms() + 60000;
            while (plat_ticks_ms() < end && browse_count() == 0) {
                browse_poll();
                plat_sleep_ms(20);
            }
            if (browse_count() > 0)
                browse_address(browse_game(0), found, sizeof found);
            browse_stop();
        }
        host = found;
        test_log(path, "guest: found %s\n", found);
    }
    net_transport_t *tr = net_link_open(0, getenv("FJ_NET_ANY") == NULL);
    net_addr_t addr;
    if (!tr || !net_link_resolve(host, NET_DEFAULT_PORT, &addr)) {
        test_log(path, "guest: FAIL no socket or address\n");
        return 1;
    }
    char name[16];
    snprintf(name, sizeof name, "Tester %d", (int)(plat_ticks_ms() & 255));
    test_log(path, "guest: socket open, joining\n");
    guest_set_password(getenv("FJ_NET_PASSWORD")); /* (tests) */
    guest_start(tr, &addr, name, 2, test_guest_load);
    test_log(path, "guest: asked to join\n");
    uint32_t seen = 0;
    int played = 0, waited = 0, bad = 0;
    uint32_t began = plat_ticks_ms();
    for (int t = 0; played < tics && (played > 0 || plat_ticks_ms() - began < 120000u); t++) {
        uint32_t start = plat_ticks_ms();
        const net_client_t *cl = guest_client();
        ticcmd_t cmd;
        if (t < 4 || t % 500 == 0)
            test_log(path, "guest: loop %d, state %d, %u ms\n", t, (int)cl->state, (unsigned)start);
        net_script(&cmd, cl->slot, t);
        if (getenv("FJ_IDLE")) { /* standing still: to look at what moves on its own */
            memset(&cmd, 0, sizeof cmd);
            cmd.weapon = WP_NONE;
        }
        if (!guest_tick(&cmd)) {
            if (played < tics - 5 && !getenv("FJ_GUEST_UNTIL_END")) { /* (set when the host decides how long the game lasts) */
                test_log(path, "guest: FAIL the host went (%s)\n", cl->reject);
                bad = 1;
            }
            break;
        }
        if (guest_playing() && cl->current) {
            played++;
            const player_t *me = CONPLAYER;
            if (me->mo)
                test_log(path, "G %u %d %d %d %d\n", leveltime, consoleplayer, me->mo->x, me->mo->y, me->mo->z);
            if (getenv("FJ_PSPDBG"))
                test_log(path, "P %u phase %d sy %d step %d pending %d ready %d flash %d bob %d vh %d dvh %d viewz %d z %d fz %d\n", leveltime,
                         me->psp.phase, me->psp.sy >> 16, me->psp.step, me->pendingweapon, me->stats.readyweapon, me->psp.flashtics,
                         me->bob, me->viewheight, me->deltaviewheight, me->viewz, me->mo ? me->mo->z : 0, me->mo ? me->mo->floorz : 0);
            if (cl->frame_no != seen) {
                seen = cl->frame_no;
                const frame_t *f = cl->current;
                int known = 0;
                for (const mobj_t *mo = mobjs; mo; mo = mo->next)
                    known += mo->netid != 0;
                test_log(path, "R %d %u %u %08x\n", consoleplayer, f->number, f->tic, (unsigned)frame_hash(f));
                if (f->has_player)
                    test_log(path, "A %u %d %d %d %d\n", f->tic, consoleplayer, f->player.x, f->player.y, f->player.z);
                test_log(path, "K %u %d %d\n", f->number, known, f->count);
            }
            if (played % 6 == 0) {
                p_set_display_player(consoleplayer);
                game_draw();
                plat_present(gfx_framebuffer, gfx_width, gfx_height);
            }
        } else {
            waited++;
        }
        test_pace(start);
    }
    fixed_t worst;
    unsigned corrections, frames;
    guest_prediction_stats(&worst, &corrections, &frames);
    const net_client_t *cl = guest_client();
    test_log_stack(path, "guest");
    test_log(path, "guest: slot %d, %d tics played, %u frames in (%u bad), prediction off by up to %d.%02d units, %u of %u frames corrected%s\n",
             cl->slot, played, cl->frames_in, cl->frames_bad, worst >> 16, (worst & 0xFFFF) * 100 >> 16, corrections, frames,
             (getenv("FJ_GUEST_UNTIL_END") ? played < 100 : played < tics - 5) ? " (FAIL: never got going)" : "");
    if (getenv("FJ_SHOTS") && getenv("FJ_SHOT_UI")) { /* the chat line and the scoreboard, drawn on their own */
        net_role = NET_GUEST; /* (the test guest runs without it; the game draws these only in a network game) */
        for (int pass = 0; pass < 2; pass++) {
            chat_typing = pass == 0;
            test_show_scores = pass == 1;
            snprintf(chat_buf, sizeof chat_buf, "%s", "hello from the test guest");
            chat_add(0, "welcome to the arena");
            p_set_display_player(consoleplayer);
            game_draw();
            char shot[320];
            snprintf(shot, sizeof shot, "%s/guest%d-%s.ppm", getenv("FJ_SHOTS"), cl->slot, pass ? "scores" : "chat");
            FILE *fp = fopen(shot, "wb");
            if (fp) {
                fprintf(fp, "P6 %d %d 255\n", gfx_width, gfx_height);
                for (int k = 0; k < gfx_width * gfx_height; k++)
                    fwrite(&game_palette[gfx_framebuffer[k]], 1, 3, fp);
                fclose(fp);
            }
        }
        chat_typing = false;
        test_show_scores = false;
        net_role = NET_OFF;
    }
    if (getenv("FJ_SHOTS")) {
        char shot[320];
        snprintf(shot, sizeof shot, "%s/guest%d.ppm", getenv("FJ_SHOTS"), cl->slot);
        FILE *fp = fopen(shot, "wb");
        if (fp) {
            fprintf(fp, "P6 %d %d 255\n", gfx_width, gfx_height);
            for (int k = 0; k < gfx_width * gfx_height; k++)
                fwrite(&game_palette[gfx_framebuffer[k]], 1, 3, fp);
            fclose(fp);
        }
    }
    if (getenv("FJ_TEST_LEAVE")) { /* leaving a game as a guest, then a single game: it must start as any other */
        net_role = NET_GUEST;
        net_lost(NULL);
        enter_scene(SCENE_TITLE);
        int ingame = 0;
        for (int i = 0; i < MAXPLAYERS; i++)
            ingame += playeringame[i];
        bool clean = ingame == 0 && consoleplayer == 0 && displayplayer == 0 && !p_rules.net && !p_rules.deathmatch &&
                     !p_guest_level && net_role == NET_OFF;
        new_game = true;
        next_level = 1;
        const char *problem = clean ? start_level() : "not clean";
        ingame = 0;
        for (int i = 0; i < MAXPLAYERS; i++)
            ingame += playeringame[i];
        bool ok = clean && !problem && ingame == 1 && playeringame[0] && players[0].mo && consoleplayer == 0;
        test_log(path, "leave: %s (%d players after, console %d, rules.net %d)\n", ok ? "PASS" : "FAIL", ingame, consoleplayer,
                 p_rules.net);
        bad |= !ok;
    }
    guest_stop();
    net_link_close(tr);
    p_free_level();
    return bad || (getenv("FJ_GUEST_UNTIL_END") ? played < 100 : played < tics - 5);
}
#endif

/* --- co-op rules (-testcoop) -------------------------------------------------------------------------- */

static int count_named(const char *name, bool without_player)
{
    int n = 0;
    for (const mobj_t *mo = mobjs; mo; mo = mo->next)
        if (strcmp(mo->info->name, name) == 0 && (!without_player || !mo->player))
            n++;
    return n;
}

static void coop_tics(int n, const ticcmd_t *cmds)
{
    for (int t = 0; t < n; t++)
        p_ticker(cmds);
}

#ifndef FJ_NO_NET_TESTS
int game_test_coop(int res, int detail, int skill, const char *path)
{
    net_test_settings(res, detail, skill);
    int failures = 0, lag_tested = 0;
    test_log(path, "testcoop: start\n");
    for (int n = 1; n <= NUM_LEVELS; n++) {
        memset(playeringame, 0, sizeof playeringame);
        for (int i = 0; i < 4; i++)
            playeringame[i] = true;
        consoleplayer = displayplayer = 0;
        scene = SCENE_PLAY;
        leaving = false;
        fade = FADE_TICKS;
        next_level = n;
        new_game = true;
        const char *problem = start_level();
        if (problem) {
            test_log(path, "level %02d: FAIL loading: %s\n", n, problem);
            failures++;
            continue;
        }
        /* The map's own starts for players 2 to 4: near the first, in sight of it. */
        bool starts_bad = false;
        for (int i = 1; i < 4 && !starts_bad; i++) {
            fixed_t d = approx_distance(players[i].mo->x - players[0].mo->x, players[i].mo->y - players[0].mo->y);
            if (d < 24 * FRACUNIT || d > 450 * FRACUNIT || !p_check_sight(players[0].mo, players[i].mo)) {
                test_log(path, "level %02d: FAIL player %d starts %d units from the first, %s\n", n, i + 1, d >> 16,
                         d < 24 * FRACUNIT ? "on top of it" : "out of reach or sight");
                starts_bad = true;
            }
        }
        failures += starts_bad;
        p_rules.net = true;
        p_rules.respawn = RESPAWN_KEY;
        ticcmd_t idle[MAXPLAYERS], press[MAXPLAYERS];
        for (int i = 0; i < MAXPLAYERS; i++)
            idle[i] = press[i] = (ticcmd_t){ .weapon = WP_NONE };
        for (int i = 0; i < MAXPLAYERS; i++)
            press[i].use = true;
        char why[160] = "";
        player_t *p1 = &players[1];
        coop_tics(5, idle);
        p1->stats.score = 123;
        p1->stats.weaponowned[WP_SHOTGUN] = true;
        p1->stats.ammo[AM_SHELLS] = 12;
        p1->invulntics = 0;
        if (!p_give_pickup(&players[0], p_find_mobjinfo("redcard")) || !p1->cards[CARD_RED]) { /* the first one finds a card: all have it */
            test_log(path, "level %02d: FAIL a card found by one is not given to the other\n", n);
            failures++;
        }
        p_damage_mobj(p1->mo, NULL, 1000);
        mobj_t *corpse = p1->mo;
        fixed_t px = corpse->x, py = corpse->y;
        for (mobj_t *mo = mobjs; mo; mo = mo->next) /* (the pack is moved off where the player starts again: it would take it) */
            if (strcmp(mo->info->name, "backpack") == 0)
                for (mobj_t *far = mobjs; far; far = far->next)
                    if (far->info->monster && approx_distance(far->x - px, far->y - py) > 200 * FRACUNIT) {
                        p_unset_thing_position(mo);
                        mo->x = far->x;
                        mo->y = far->y;
                        p_set_thing_position(mo);
                        mo->z = far->z;
                        px = far->x;
                        py = far->y;
                        break;
                    }
        if (!p1->dead)
            snprintf(why, sizeof why, "player 2 did not die");
        else if (count_named("backpack", false) != 1)
            snprintf(why, sizeof why, "%d backpacks after a death", count_named("backpack", false));
        else if (p1->stats.ammo[AM_SHELLS] != 0 || p1->stats.weaponowned[WP_SHOTGUN])
            snprintf(why, sizeof why, "the dead one kept its weapons");
        if (!why[0]) { /* not yet, whatever is pressed (it has to lie there a second) */
            coop_tics(10, press);
            if (!p1->dead)
                snprintf(why, sizeof why, "started again after %d tics", 10);
        }
        if (!why[0]) {
            coop_tics(40, idle);
            if (!p1->dead)
                snprintf(why, sizeof why, "started again without a key");
        }
        if (!why[0]) {
            coop_tics(1, press);
            if (p1->dead || p1->mo == corpse || p1->stats.health != 100)
                snprintf(why, sizeof why, "did not start again on the key");
            else if (!p1->cards[CARD_RED])
                snprintf(why, sizeof why, "the team's card was lost with a life");
            else if (p1->stats.score != 123 || p1->stats.ammo[AM_BULLETS] != 50 || p1->stats.weaponowned[WP_SHOTGUN])
                snprintf(why, sizeof why, "the new kit or score is wrong (score %ld)", p1->stats.score);
            else if (count_named("player", true) != 1)
                snprintf(why, sizeof why, "%d corpses", count_named("player", true));
        }
        if (!why[0]) { /* another player picks the backpack up */
            mobj_t *pack = NULL;
            for (mobj_t *mo = mobjs; mo; mo = mo->next)
                if (strcmp(mo->info->name, "backpack") == 0)
                    pack = mo;
            mobj_t *m0 = players[0].mo;
            for (int i = 1; i < 4; i++) /* (the others stand where it lies: they let it through) */
                players[i].mo->flags &= ~MF_SOLID;
            p_unset_thing_position(m0);
            m0->x = pack ? pack->x : px;
            m0->y = pack ? pack->y : py;
            p_set_thing_position(m0);
            p_stand(m0);
            ticcmd_t walk[MAXPLAYERS];
            memcpy(walk, idle, sizeof walk);
            walk[0].forward = 25; /* (things are picked up by walking into them) */
            walk[0].side = 24;
            coop_tics(3, idle); /* (standing on it is enough) */
            (void)walk;
            if (!players[0].stats.weaponowned[WP_SHOTGUN] || players[0].stats.ammo[AM_SHELLS] < 12)
                snprintf(why, sizeof why, "the backpack gave nothing (shells %d, pack %s at %d,%d; player at %d,%d, dead %d hp %d mom %d,%d %p)", players[0].stats.ammo[AM_SHELLS], pack ? "found" : "NOT found", pack ? pack->x >> 16 : 0, pack ? pack->y >> 16 : 0, players[0].mo->x >> 16, players[0].mo->y >> 16, players[0].dead, players[0].stats.health, players[0].mo->momx, players[0].mo->momy, (void *)pack);
            else if (count_named("backpack", false) != 0)
                snprintf(why, sizeof why, "the backpack stayed");
        }
        if (!why[0]) { /* after a time, with no key */
            p_rules.respawn = RESPAWN_DELAY;
            p_rules.respawn_tics = 70;
            players[2].invulntics = 0;
            p_damage_mobj(players[2].mo, NULL, 1000);
            coop_tics(60, idle);
            if (!players[2].dead)
                snprintf(why, sizeof why, "delay: back too soon");
            coop_tics(20, idle);
            if (!why[0] && players[2].dead)
                snprintf(why, sizeof why, "delay: not back after the time");
        }
        if (!why[0]) { /* with the next level only: when all are dead, all start again */
            p_rules.respawn = RESPAWN_LEVEL;
            for (int i = 0; i < 4; i++) {
                players[i].invulntics = 0;
                p_damage_mobj(players[i].mo, NULL, 1000);
            }
            coop_tics(1, idle);
            bool alive = false;
            for (int i = 0; i < 4; i++)
                alive |= !players[i].dead;
            if (!alive)
                snprintf(why, sizeof why, "level: nobody back when all were dead");
            else if (players[1].stats.score != 123)
                snprintf(why, sizeof why, "level: score lost");
        }
        if (!why[0]) { /* four on one spot walk apart, and are solid to each other again once they have */
            p_rules.respawn = RESPAWN_KEY;
            for (int i = 0; i < 4; i++) {
                players[i].dead = false;
                players[i].stats.health = 100;
                mobj_t *m = players[i].mo;
                if (!m || m->player != &players[i]) {
                    p_respawn_player(i);
                    m = players[i].mo;
                }
                m->flags |= MF_SOLID;
                p_unset_thing_position(m);
                m->x = players[0].mo->x;
                m->y = players[0].mo->y;
                m->momx = m->momy = 0;
                p_set_thing_position(m);
                m->angle = (angle_t)i * ANG90;
            }
            ticcmd_t apart[MAXPLAYERS];
            memcpy(apart, idle, sizeof apart);
            for (int i = 0; i < 4; i++) {
                apart[i].forward = 50;
                apart[i].turn = (i % 2 ? -1 : 1) * 90 * (i + 1); /* each wanders its own way (a wall in front of one) */
            }
            coop_tics(150, apart);
            int worst = 1 << 30;
            for (int i = 0; i < 4; i++)
                for (int j = 0; j < i; j++) {
                    /* (the game's own measure: a box, as far as the larger of the two ways) */
                    int dx = abs(players[i].mo->x - players[j].mo->x) >> 16, dy = abs(players[i].mo->y - players[j].mo->y) >> 16;
                    int d = dx > dy ? dx : dy;
                    if (d < worst)
                        worst = d;
                }
            if (worst < 24) /* (a pair pushed into the same corner may still touch: that is not standing on one another) */
                snprintf(why, sizeof why, "stacked players did not get apart (the nearest pair %d units)", worst);
        }
        if (!why[0]) { /* deathmatch: no protection when starting again; arriving on somebody kills them */
            p_rules.deathmatch = true;
            p_rules.respawn = RESPAWN_KEY;
            player_t *a = &players[2], *b = &players[3];
            a->invulntics = 0;
            p_damage_mobj(a->mo, NULL, 1000);
            coop_tics(40, idle);
            coop_tics(1, press);
            fixed_t sx = a->mo->x, sy = a->mo->y; /* where it starts again */
            if (a->dead)
                snprintf(why, sizeof why, "deathmatch: did not start again");
            else if (a->invulntics != 0)
                snprintf(why, sizeof why, "deathmatch: protected after starting again (%d)", a->invulntics);
            if (!why[0]) { /* arriving on somebody kills them (the start is picked by distance, so this goes by the call) */
                b->dead = false;
                b->stats.health = 100;
                b->invulntics = 0;
                b->mo->flags |= MF_SOLID | MF_SHOOTABLE;
                p_unset_thing_position(b->mo);
                b->mo->x = sx;
                b->mo->y = sy;
                p_set_thing_position(b->mo);
                p_stand(b->mo);
                p_telefrag(a->mo, sx, sy);
                if (b->dead == false)
                    snprintf(why, sizeof why, "deathmatch: the one standing where another arrived lived");
            }
            p_rules.deathmatch = false;
        }
        if (!why[0]) { /* scores, friendly fire, pickups that come back, the end of a match */
            player_t *a = &players[0], *b = &players[1];
            for (int i = 0; i < 4; i++) {
                if (!players[i].mo || players[i].mo->player != &players[i])
                    p_respawn_player(i);
                players[i].dead = false;
                players[i].stats.health = 100;
                players[i].invulntics = 0;
                players[i].frags = players[i].deaths = 0;
                players[i].mo->flags |= MF_SOLID | MF_SHOOTABLE;
            }
            p_rules.friendly_fire = false;
            p_damage_mobj(b->mo, a->mo, 30);
            if (b->stats.health != 100)
                snprintf(why, sizeof why, "co-op: a friend's shot hurt (%d)", b->stats.health);
            p_rules.friendly_fire = true;
            p_damage_mobj(b->mo, a->mo, 30);
            if (!why[0] && b->stats.health != 70)
                snprintf(why, sizeof why, "friendly fire on: no damage (%d)", b->stats.health);
            p_rules.deathmatch = true;
            p_damage_mobj(b->mo, a->mo, 1000);
            if (!why[0] && (a->frags != 1 || b->deaths != 1))
                snprintf(why, sizeof why, "a frag was not counted (%d, %d)", a->frags, b->deaths);
            p_damage_mobj(a->mo, a->mo, 1000);
            if (!why[0] && a->frags != 0)
                snprintf(why, sizeof why, "dying by one's own hand did not cost a frag (%d)", a->frags);
            if (!why[0]) { /* the match */
                int leader = -1;
                p_rules.frag_limit = 3;
                p_rules.time_limit = 0;
                a->frags = 2;
                b->frags = 1;
                if (p_match_status(&leader) != 0)
                    snprintf(why, sizeof why, "the match ended early");
                a->frags = 3;
                if (!why[0] && (p_match_status(&leader) != 1 || leader != 0))
                    snprintf(why, sizeof why, "the frag limit did not end the match (leader %d)", leader);
                p_rules.frag_limit = 0;
                p_rules.time_limit = (int)leveltime + 10;
                if (!why[0] && p_match_status(&leader) != 0)
                    snprintf(why, sizeof why, "time ended the match early");
                p_rules.time_limit = (int)leveltime - 1;
                if (!why[0] && p_match_status(&leader) != 2)
                    snprintf(why, sizeof why, "the time limit did not end the match");
                p_rules.time_limit = 0;
            }
            if (!why[0]) { /* a pickup taken comes back */
                mobj_t *item = NULL;
                for (mobj_t *mo = mobjs; mo && !item; mo = mo->next)
                    if (mo->info->pickup == PICKUP_BULLETS || mo->info->pickup == PICKUP_SHELLS || mo->info->pickup == PICKUP_HEALTH)
                        item = mo;
                if (item) {
                    const mobjinfo_t *kind = item->info;
                    fixed_t ix = item->x, iy = item->y;
                    p_queue_pickup(item);
                    p_remove_mobj(item);
                    for (int i = 0; i < 4; i++)
                        players[i].stats.health = 100; /* (monsters may be about) */
                    coop_tics(29 * GAME_TICK_HZ, idle);
                    int early = 0, late = 0;
                    for (mobj_t *mo = mobjs; mo; mo = mo->next)
                        early += mo->info == kind && mo->x == ix && mo->y == iy;
                    coop_tics(2 * GAME_TICK_HZ, idle);
                    for (mobj_t *mo = mobjs; mo; mo = mo->next)
                        late += mo->info == kind && mo->x == ix && mo->y == iy;
                    if (early != 0 || late != 1)
                        snprintf(why, sizeof why, "the pickup came back %s (%d, %d)", early ? "too soon" : "never", early, late);
                }
            }
            p_rules.deathmatch = false;
            p_rules.friendly_fire = false;
        }
        if (!why[0]) { /* lag compensation: a shot judged where things were, then they are put back */
            p_rules.net = true;
            p_rules.antilag = true;
            mobj_t *me = players[0].mo, *m = NULL;
            for (mobj_t *mo = mobjs; mo && !m; mo = mo->next)
                if (mo->info->monster && !mo->info->monster->turret)
                    m = mo;
            bool tested = false;
            for (int k = 0; m && k < 8 && !tested && !why[0]; k++) {
                unsigned fine = ((angle_t)k * ANG45) >> ANGLETOFINESHIFT;
                fixed_t ax = me->x + 96 * finecosine[fine], ay = me->y + 96 * finesine[fine];
                fixed_t bx = ax - 80 * finesine[fine], by = ay + 80 * finecosine[fine]; /* a step to the side */
                p_unset_thing_position(m);
                m->x = ax;
                m->y = ay;
                p_set_thing_position(m);
                p_stand(m);
                bool ok = p_check_position(m, ax, ay) && p_check_position(m, bx, by) && p_check_sight(me, m);
                p_stand(m); /* (the last check moved the globals) */
                if (!ok)
                    continue;
                {   /* (a shot at it where it stands must find it: nothing else in the way) */
                    angle_t ang0 = vector_to_angle(ax - me->x, ay - me->y);
                    fixed_t d0 = approx_distance(ax - me->x, ay - me->y);
                    fixed_t s0 = fixed_div(m->z + m->height / 2 - (me->z + 32 * FRACUNIT), d0);
                    fixed_t qx, qy, qz;
                    mobj_t *qh = NULL;
                    if (p_trace_shot(me, ang0, s0, 2048 * FRACUNIT, &qx, &qy, &qz, &qh) != HIT_THING || qh != m)
                        continue;
                }
                tested = true;
                al_reset();
                m->hist = 0;
                unsigned t0 = leveltime;
                for (int t = 0; t < 5; t++) { /* five tics at A ... */
                    leveltime++;
                    al_record();
                }
                p_unset_thing_position(m);
                m->x = bx;
                m->y = by;
                p_set_thing_position(m);
                for (int t = 0; t < 3; t++) { /* ... three at B */
                    leveltime++;
                    al_record();
                }
                leveltime++; /* the tic of the shot */
                angle_t ang = vector_to_angle(ax - me->x, ay - me->y);
                fixed_t dist = approx_distance(ax - me->x, ay - me->y);
                fixed_t slope = fixed_div(m->z + m->height / 2 - (me->z + 32 * FRACUNIT), dist);
                fixed_t hx, hy, hz;
                mobj_t *hit = NULL;
                hit_t h0 = p_trace_shot(me, ang, slope, 2048 * FRACUNIT, &hx, &hy, &hz, &hit);
                if (h0 == HIT_THING && hit == m)
                    snprintf(why, sizeof why, "lag: hit what had moved away");
                al_rewind(me, 4);
                hit = NULL;
                hit_t h1 = p_trace_shot(me, ang, slope, 2048 * FRACUNIT, &hx, &hy, &hz, &hit);
                if (!why[0] && !(h1 == HIT_THING && hit == m))
                    snprintf(why, sizeof why, "lag: a shot at where it was missed");
                al_restore();
                if (!why[0] && (m->x != bx || m->y != by))
                    snprintf(why, sizeof why, "lag: not put back");
                hit = NULL;
                hit_t h2 = p_trace_shot(me, ang, slope, 2048 * FRACUNIT, &hx, &hy, &hz, &hit);
                if (!why[0] && h2 == HIT_THING && hit == m)
                    snprintf(why, sizeof why, "lag: hit it after the restore");
                (void)t0;
            }
            if (tested)
                lag_tested++;
            p_rules.antilag = false;
        }
        if (!why[0]) { /* into the next level with what each has */
            players[1].stats.ammo[AM_SHELLS] = 7;
            players[1].stats.weaponowned[WP_SHOTGUN] = true;
            players[1].stats.score = 123;
            players[1].dead = false; /* (a dead player carries the new kit: tested above) */
            players[1].stats.health = 100;
            p_remember_players();
            player_stats_t c0 = players[0].stats;
            if (n < NUM_LEVELS) {
                char path2[32];
                map_path(n + 1, path2, sizeof path2);
                if (p_setup_level(path2, &c0) != NULL)
                    snprintf(why, sizeof why, "the next level did not load");
                else if (players[1].stats.ammo[AM_SHELLS] != 7 || players[1].stats.score != 123)
                    snprintf(why, sizeof why, "player 2 did not carry its things over (shells %d, score %ld)",
                             players[1].stats.ammo[AM_SHELLS], players[1].stats.score);
            }
        }
        if (why[0]) {
            test_log(path, "level %02d: FAIL %s\n", n, why);
            failures++;
        }
        p_rules.net = false;
        p_free_level();
        r_purge_level();
    }
    if (lag_tested < 20) {
        test_log(path, "testcoop: FAIL lag compensation was tried on only %d levels\n", lag_tested);
        failures++;
    }
    test_log(path, "testcoop: %s (lag compensation tried on %d levels)\n", failures ? "FAIL" : "PASS", lag_tested);
    return failures != 0;
}
#endif

/* --- the deathmatch maps (-testdm) --------------------------------------------------------------------- */

static uint32_t dm_run(int tics, int *deaths)
{
    ticcmd_t cmds[MAXPLAYERS];
    for (int i = 0; i < MAXPLAYERS; i++) {
        if (!playeringame[i])
            continue;
        for (int w = 1; w < NUMWEAPONS; w++)
            players[i].stats.weaponowned[w] = true;
        for (int a = 0; a < NUMAMMO; a++)
            players[i].stats.ammo[a] = maxammo[a];
    }
    for (int t = 0; t < tics; t++) {
        multi_cmds(cmds, t);
        for (int i = 0; i < MAXPLAYERS; i++)
            if (playeringame[i] && players[i].dead)
                cmds[i].use = cmds[i].attack = true; /* (starts again on a key) */
        p_ticker(cmds);
    }
    *deaths = 0;
    for (int i = 0; i < MAXPLAYERS; i++)
        if (playeringame[i])
            *deaths += players[i].deaths;
    return p_state_hash();
}

#ifndef FJ_NO_NET_TESTS
/* -testdm with FJ_TEST_BOTS set (its value: their skill, 0 to 2): the players are bots, left to
   themselves in every arena. Logs what they did: a test of the bots, not of the arenas. */
static int test_dm_bots(int count, int tics, int level, const char *path)
{
    int failures = 0;
    test_log(path, "testdm: %d bots of skill %d, %d tics an arena\n", count, level, tics);
    for (int n = 1; n <= NUM_DM_MAPS; n++) {
        p_free_level();
        bots_remove_all();
        memset(playeringame, 0, sizeof playeringame);
        for (int i = 0; i < MAXPLAYERS; i++)
            players[i].frags = players[i].deaths = 0;
        consoleplayer = displayplayer = 0;
        scene = SCENE_PLAY;
        leaving = false;
        fade = FADE_TICKS;
        dm_map = n;
        new_game = true;
        p_rules.net = true;
        p_rules.deathmatch = true;
        p_rules.friendly_fire = true;
        p_rules.antilag = false;
        p_rules.respawn = RESPAWN_KEY;
        bots_configure(count - 1, (bot_skill_t)level);
        playeringame[0] = true;
        bots_add(count);
        players[0].bot = true;
        const char *problem = start_level();
        if (problem) {
            test_log(path, "dm%02d: FAIL loading: %s\n", n, problem);
            failures++;
            continue;
        }
        ticcmd_t idle[MAXPLAYERS];
        for (int i = 0; i < MAXPLAYERS; i++)
            idle[i] = (ticcmd_t){ .weapon = WP_NONE };
        int still = 0, alive = 0, guns = 0;
        fixed_t x[MAXPLAYERS] = { 0 }, y[MAXPLAYERS] = { 0 };
        for (int t = 0; t < tics; t++) {
            p_ticker(idle);
            if (t % 70 == 0)
                for (int i = 0; i < count; i++) {
                    if (!players[i].mo || players[i].dead)
                        continue;
                    alive++;
                    still += approx_distance(players[i].mo->x - x[i], players[i].mo->y - y[i]) < 32 * FRACUNIT;
                    x[i] = players[i].mo->x;
                    y[i] = players[i].mo->y;
                    for (int w = WP_SHOTGUN; w < NUMWEAPONS; w++)
                        guns += players[i].stats.weaponowned[w];
                }
        }
        int frags = 0, deaths = 0;
        for (int i = 0; i < count; i++) {
            frags += players[i].frags;
            deaths += players[i].deaths;
        }
        test_log(path, "dm%02d: %d route points, frags %d, deaths %d, standing still %d%%, guns carried %d.%d\n", n,
                 numroutepoints, frags, deaths, alive ? 100 * still / alive : 0, alive ? guns / alive : 0,
                 alive ? 10 * guns / alive % 10 : 0);
    }
    bots_remove_all();
    test_log(path, "testdm: %s\n", failures ? "FAIL" : "PASS");
    return failures != 0;
}

int game_test_dm(int res, int detail, int skill, int count, int tics, const char *path)
{
    net_test_settings(res, detail, skill);
    if (getenv("FJ_TEST_BOTS"))
        return test_dm_bots(count, tics, atoi(getenv("FJ_TEST_BOTS")), path);
    int failures = 0;
    test_log(path, "testdm: start, %d players, %d tics\n", count, tics);
    for (int n = 1; n <= NUM_DM_MAPS; n++) {
        memset(playeringame, 0, sizeof playeringame);
        for (int i = 0; i < count; i++)
            playeringame[i] = true;
        for (int i = 0; i < MAXPLAYERS; i++)
            players[i].frags = players[i].deaths = 0;
        consoleplayer = displayplayer = 0;
        scene = SCENE_PLAY;
        leaving = false;
        fade = FADE_TICKS;
        dm_map = n;
        new_game = true;
        p_rules.net = true;
        p_rules.deathmatch = true;
        p_rules.friendly_fire = true;
        p_rules.antilag = false;
        p_rules.respawn = RESPAWN_KEY;
        const char *problem = start_level();
        char why[160] = "";
        if (problem)
            snprintf(why, sizeof why, "loading: %s", problem);
        int weapons[NUMWEAPONS] = { 0 }, armor = 0, health = 0, monsters = 0, ammo = 0;
        if (!why[0]) {
            for (const mobj_t *mo = mobjs; mo; mo = mo->next) {
                monsters += mo->info->monster != NULL;
                switch (mo->info->pickup) {
                case PICKUP_SHOTGUN: weapons[WP_SHOTGUN]++; break;
                case PICKUP_SMG: weapons[WP_SMG]++; break;
                case PICKUP_PLASMAGUN: weapons[WP_PLASMA]++; break;
                case PICKUP_LAUNCHER: weapons[WP_LAUNCHER]++; break;
                case PICKUP_ARMOR: armor++; break;
                case PICKUP_HEALTH: health++; break;
                case PICKUP_BULLETS: case PICKUP_SHELLS: case PICKUP_GRENADES: case PICKUP_PLASMA: ammo++; break;
                default: break;
                }
            }
            if (monsters)
                snprintf(why, sizeof why, "%d monsters in an arena", monsters);
            else if (!weapons[WP_SHOTGUN] || !weapons[WP_SMG] || !weapons[WP_PLASMA] || !weapons[WP_LAUNCHER])
                snprintf(why, sizeof why, "a weapon is missing");
            else if (armor < 1 || health < 4 || ammo < 8)
                snprintf(why, sizeof why, "too little to pick up (armour %d, health %d, ammunition %d)", armor, health, ammo);
        }
        for (int i = 0; i < count && !why[0]; i++) {
            if (!players[i].mo || players[i].mo->player != &players[i]) {
                snprintf(why, sizeof why, "player %d has no thing", i + 1);
                break;
            }
            for (int j = 0; j < i; j++) {
                fixed_t dx = abs(players[i].mo->x - players[j].mo->x), dy = abs(players[i].mo->y - players[j].mo->y);
                if (dx < 32 * FRACUNIT && dy < 32 * FRACUNIT) {
                    snprintf(why, sizeof why, "players %d and %d start on top of each other", j + 1, i + 1);
                    break;
                }
            }
        }
        uint32_t first = 0, again = 0;
        int deaths = 0, deaths2 = 0;
        if (!why[0]) {
            first = dm_run(tics, &deaths);
            p_free_level();
            r_purge_level();
            for (int i = 0; i < count; i++) {
                playeringame[i] = true;
                players[i].frags = players[i].deaths = 0;
            }
            new_game = true;
            if ((problem = start_level()) != NULL)
                snprintf(why, sizeof why, "loading again: %s", problem);
            else
                again = dm_run(tics, &deaths2);
            if (!why[0] && again != first)
                snprintf(why, sizeof why, "the same tics gave %08x, then %08x", (unsigned)first, (unsigned)again);
        }
        if (why[0]) {
            test_log(path, "dm%02d: FAIL %s\n", n, why);
            failures++;
        } else {
            test_log(path, "dm%02d: %s: %d players, %d tics, %d deaths, state %08x; to pick up: %d weapons, %d ammunition, %d health, %d armour\n", n,
                     level_name, count, tics, deaths, (unsigned)first, weapons[WP_SHOTGUN] + weapons[WP_SMG] + weapons[WP_PLASMA] + weapons[WP_LAUNCHER],
                     ammo, health, armor);
        }
        unsigned long used, spare;
        plat_memory(&used, &spare);
        test_log(path, "dm%02d:   memory heap top %lu KB, %lu KB free\n", n, used, spare);
        p_free_level();
        r_purge_level();
    }
    p_rules.net = p_rules.deathmatch = p_rules.friendly_fire = false;
    dm_map = 0;
    test_log(path, "testdm: %s\n", failures ? "FAIL" : "PASS");
    return failures != 0;
}
#endif

/* -testbrowse: asks for games for a few seconds and says what answered (the game under test is
   started by hand, with FJ_NET_LOCAL=1 on both). */
#ifndef FJ_NO_NET_TESTS
int game_test_browse(const char *path)
{
    test_log(path, "testbrowse: start\n");
    if (!browse_start()) {
        test_log(path, "testbrowse: FAIL (cannot start)\n");
        return 1;
    }
    uint32_t end = plat_ticks_ms() + 4000;
    while (plat_ticks_ms() < end && browse_count() == 0) {
        browse_poll();
        plat_sleep_ms(20);
    }
    for (int i = 0; i < browse_count(); i++) {
        const net_game_t *g = browse_game(i);
        char a[32];
        browse_address(g, a, sizeof a);
        test_log(path, "game: %s at %s, %d of %d players, mode %d\n", g->name, a, g->players, g->max, g->mode);
    }
    int n = browse_count();
    browse_stop();
    test_log(path, n ? "testbrowse: PASS\n" : "testbrowse: FAIL (nobody answered)\n");
    return n == 0;
}
#endif

/* -testlink listen|send: two programs on a link, for finding out why they do not hear each other: "listen" answers
   whatever reaches its socket; "send" broadcasts a line a few times a second and counts the answers (FJLINK.TXT). */
#ifndef FJ_NO_NET_TESTS
int game_test_link(const char *mode, const char *path)
{
    bool send = strcmp(mode, "send") == 0;
    net_transport_t *tr = net_link_open(send ? 0 : NET_DEFAULT_PORT, true);
    if (!tr) {
        test_log(path, "link: FAIL cannot open\n");
        return 1;
    }
    uint32_t end = plat_ticks_ms() + (send ? 25000 : 40000), next = 0;
    int heard = 0, sent = 0;
    while (plat_ticks_ms() < end) {
        uint32_t now = plat_ticks_ms();
        if (send && now >= next) {
            const char *ping = "PING";
            tr->broadcast(tr, ping, 4);
            sent++;
            next = now + 250;
        }
        uint8_t buf[64];
        net_addr_t from;
        int n;
        while ((n = tr->recv(tr, &from, buf, sizeof buf)) > 0) {
            char a[48];
            net_link_format(&from, a, sizeof a);
            test_log(path, "link: %d bytes from %s: %.*s\n", n, a, n, buf);
            heard++;
            if (!send)
                tr->send(tr, &from, "PONG", 4);
            if (!send && heard >= 3)
                end = now + 2000;
        }
        plat_sleep_ms(10);
    }
    test_log(path, "link: %s sent %d, heard %d\n", mode, sent, heard);
    net_link_close(tr);
    return heard == 0;
}
#endif

int game_test_languages(int res, int detail, int skill, const char *path)
{
    static const char *const codes[] = { "en", "es", "pt", "fr", "de", "it", "nl", "pl", "ca" };
    static const int levels[] = { NUM_LEVELS - 1, NUM_LEVELS };
    if (res >= 0 && res < NUM_RES)
        settings.resolution = res;
    if (detail >= 0 && detail < DETAIL_COUNT)
        settings.detail = detail;
    r_set_detail(settings.detail);
    settings.show_fps = false;
    settings.music_volume = 0;
    settings.sound_on = false;
    game_update();
    p_skill = skill >= 0 && skill < NUM_SKILLS ? skill : SKILL_NORMAL;

    int failures = 0;
    unsigned long used, spare, peak_used = 0, min_spare = 0;
    ticcmd_t idle;
    memset(&idle, 0, sizeof idle);
    char save[512];
    game_save_path(SAVE_SLOTS - 1, save, sizeof save);
    plat_memory(&used, &spare);
    test_log(path, "testlang: start, memory %lu KB (%lu KB free)\n", used, spare);
    min_spare = spare;

    for (size_t li = 0; li < sizeof levels / sizeof levels[0]; li++) {
        int n = levels[li];
        const char *problem;
        scene = SCENE_PLAY;
        leaving = false;
        fade = FADE_TICKS;
        next_level = n;
        new_game = true;
        if ((problem = start_level()) != NULL) {
            test_log(path, "level %02d: FAIL loading: %s\n", n, problem);
            failures++;
            continue;
        }
        CONPLAYER->stats.health = 1000000;
        plat_memory(&used, &spare);
        test_log(path, "level %02d: loaded, %d sectors, %d things, memory %lu KB (%lu KB free)\n",
                 n, numsectors, count_things(), used, spare);
        for (int round = 0; round < 2; round++) {
            for (size_t c = 0; c < sizeof codes / sizeof codes[0]; c++) {
                game_set_language(codes[c]);
                if (strcmp(lang_code(), codes[c]) != 0) {
                    test_log(path, "level %02d: FAIL language %s did not load\n", n, codes[c]);
                    failures++;
                }
                for (int p = 0; p < 6 && numsubsectors > 0; p++) {
                    test_place((int)((long long)p * numsubsectors / 6), (angle_t)((unsigned)p * 0x2AAAAAABu));
                    game_draw();
                    plat_present(gfx_framebuffer, gfx_width, gfx_height);
                }
                menu_open(); /* the menu's texts and pictures in this language */
                game_draw();
                plat_present(gfx_framebuffer, gfx_width, gfx_height);
                menu_close();
                for (int t = 0; t < 70; t++) {
                    CONPLAYER->stats.health = 1000000;
                    p_tick_one(&idle);
                }
                if (round == 0 && c == 3)
                    p_wake_all();
                plat_memory(&used, &spare);
                if (used > peak_used)
                    peak_used = used;
                if (spare && (!min_spare || spare < min_spare))
                    min_spare = spare;
                test_log(path, "level %02d: round %d, language %s: memory %lu KB (%lu KB free)\n",
                         n, round + 1, codes[c], used, spare);
            }
        }
        int saved_level;
        player_stats_t entered;
        int things = count_things();
        if (!p_save_game(save, "test", n, &carried) || (problem = p_load_game(save, &saved_level, &entered)) != NULL ||
            saved_level != n || count_things() != things) {
            test_log(path, "level %02d: FAIL save and load\n", n);
            failures++;
        } else {
            test_log(path, "level %02d: saved and loaded, the same\n", n);
        }
        p_free_level();
        r_purge_level();
        plat_memory(&used, &spare);
        test_log(path, "level %02d: freed, memory %lu KB (%lu KB free)\n", n, used, spare);
    }
    game_set_language("en");
    test_log(path, "testlang: peak memory %lu KB, least free %lu KB\n", peak_used, min_spare);
    test_log(path, failures ? "testlang: FAIL (%d)\n" : "testlang: PASS\n", failures);
    return failures ? 1 : 0;
}

const char *game_error(void)
{
    return fatal_error;
}

/* Draws a centered heading in the medium font, or the small one if it
   does not fit on the screen. */
static void draw_heading(int y, const char *text, tint_id tint)
{
    font_id f = font_width(FONT_MEDIUM, text) <= SCREEN_W - 8 ? FONT_MEDIUM : FONT_SMALL;
    font_draw_centered(f, y, text, tint);
}

static void draw_prompt(int y)
{
    /* The icons' colours, picked from the palette on screen. */
    static gfx_color seen[256];
    if (memcmp(seen, gfx_palette, sizeof seen) != 0) {
        memcpy(seen, gfx_palette, sizeof seen);
        padicons_palette(gfx_palette);
    }
    if (!leaving && !menu_active() && (scene_tick / BLINK_TICKS) % 2 == 0)
        padhint_draw_centered(FONT_SMALL, y, T(TXT_PRESS_ENTER), TINT_CHROME);
}

static void draw_image(const image *img)
{
    gfx_clear(COL_BLACK);
    gfx_blit((SCREEN_W - img->width) / 2, (SCREEN_H - img->height) / 2,
             img->width, img->height, img->pixels);
}

static void draw_title(void)
{
    if (!title.data || !logo.data) { /* (quitting: they couldn't be loaded) */
        gfx_clear(COL_BLACK);
        return;
    }
    draw_image(&title);
    /* The game's name, a separate picture so each language can have its
       own (lang/<code>/gfx/logo.png). It uses the title's palette, with
       color 0 transparent. */
    if (!menu_active()) {
        gfx_blit_masked((SCREEN_W - logo.width) / 2, LOGO_Y, logo.width, logo.height, logo.pixels);
    } else {
        /* Half size, leaving room for the menu under it. */
        int w = logo.width / 2, h = logo.height / 2;
        if (!half_logo && (half_logo = z_malloc((size_t)w * h)) != NULL)
            for (int y = 0; y < h; y++)
                for (int x = 0; x < w; x++)
                    half_logo[y * w + x] = logo.pixels[(y * 2) * logo.width + x * 2];
        if (half_logo)
            gfx_blit_masked((SCREEN_W - w) / 2, LOGO_Y + 2, w, h, half_logo);
    }
    if (title_note && !menu_active())
        font_draw_centered(FONT_SMALL, 170, title_note, TINT_RED);
#ifdef FJ_BEST_EFFORT
    else if (!menu_active())
        font_draw_centered(FONT_SMALL, 170, T(TXT_TITLE_386), TINT_RED);
#endif
    draw_prompt(182);
    if (!menu_active()) {
        char buf[64];
        snprintf(buf, sizeof buf, T(TXT_TITLE_VERSION), FJ_VERSION);
        font_draw_centered(FONT_SMALL, SCREEN_H - font_line_height(FONT_SMALL), buf, TINT_GRAY);
    }
}

static void draw_intermission(void)
{
    char buf[48];
    gfx_clear(COL_PANEL);
    snprintf(buf, sizeof buf, T(TXT_INTER_COMPLETE), level);
    draw_heading(32, buf, TINT_CHROME);
    draw_heading(60, level_names[level - 1], TINT_GOLD);
    snprintf(buf, sizeof buf, T(TXT_INTER_STATS), carried.health, carried.score);
    font_draw_centered(FONT_SMALL, 82, buf, TINT_CHROME);
    snprintf(buf, sizeof buf, T(TXT_INTER_KILLS), inter_kills);
    font_draw_centered(FONT_SMALL, 92, buf, TINT_CHROME);
    snprintf(buf, sizeof buf, T(TXT_INTER_TREASURE), inter_treasure);
    font_draw_centered(FONT_SMALL, 102, buf, TINT_CHROME);
    snprintf(buf, sizeof buf, T(TXT_INTER_SECRETS), inter_secrets);
    font_draw_centered(FONT_SMALL, 112, buf, TINT_CHROME);
    snprintf(buf, sizeof buf, T(TXT_INTER_NEXT), level_after());
    font_draw_centered(FONT_SMALL, 128, buf, TINT_DEFAULT);
    draw_heading(140, level_names[level], TINT_CHROME);
    if (inter_record && scene_tick / 12 % 2 == 0)
        font_draw_centered(FONT_SMALL, 163, T(TXT_INTER_RECORD), TINT_GOLD);
    draw_prompt(174);
    const char *said = menu_active() ? NULL : frankie_subtitle();
    if (said)
        hud_subtitle(said, SCREEN_H - 1);
}

/* The ending: the picture (the hero shaking hands with the President) and
   in the dark band under it the ending text scrolling up, 7 pixels a second, from below the
   window to where it all shows at once; then the result and the prompt. */
#define WIN_TOP    142
#define WIN_BOTTOM 184
#define WIN_SPEED  7

/* A picture with a dark band under it, and in the band the text scrolling
   up, from below the window to where it all shows at once. */
static void draw_story_page(const image *picture, const char *text)
{
    draw_image(picture);
    const int x = 16, width = SCREEN_W - 32;
    int line = font_line_height(FONT_SMALL);
    /* (Nothing is drawn for the first measurement: the window is empty.) */
    int total = font_draw_wrapped_clipped(FONT_SMALL, x, WIN_BOTTOM, width, text, TINT_CHROME,
                                          WIN_BOTTOM, WIN_BOTTOM) * line;
    int scrolled = (int)(scene_tick * WIN_SPEED / GAME_TICK_HZ);
    if (scrolled > total)
        scrolled = total;
    font_draw_wrapped_clipped(FONT_SMALL, x, WIN_BOTTOM - scrolled, width, text, TINT_CHROME,
                              WIN_TOP, WIN_BOTTOM);
    draw_prompt(190);
}

static int level_after(void)
{
    return level_exit_to > 0 && level_exit_to <= NUM_LEVELS ? level_exit_to : level + 1;
}

static void draw_win(void)
{
    char text[4096], buf[64];
    snprintf(buf, sizeof buf, T(TXT_WIN_CLEARED), NUM_LEVELS);
    size_t n = (size_t)snprintf(text, sizeof text, "%s\n%s\n", ending_text ? ending_text : "", buf);
    snprintf(buf, sizeof buf, T(TXT_WIN_SCORE), carried.score);
    if (n < sizeof text)
        snprintf(text + n, sizeof text - n, "%s", buf);

    draw_story_page(&win, text);
}

/* Where a throbbing light is in its two-second cycle, as a fine angle;
   `phase` puts lights out of step. */
static int pulse_angle(unsigned phase)
{
    return (int)(((leveltime % 70) * FINEANGLES / 70 + phase) & FINEMASK);
}

/* Lights a sector by `light` and the ones next to it by half, for this
   frame (a sector keeps the brightest light that reaches it). */
static void add_glow(int *added, const sector_t *sec, int light)
{
    int s = (int)(sec - sectors);
    if (added[s] < light)
        added[s] = light;
    for (int i = 0; i < sec->linecount; i++) {
        const line_t *ld = sec->lines[i];
        const sector_t *other = ld->frontsector == sec ? ld->backsector : ld->frontsector;
        if (other) {
            int o = (int)(other - sectors);
            if (added[o] < light / 2) /* the next room gets half */
                added[o] = light / 2;
        }
    }
}

/* Explosions, flying plasma and lights (lamps, fire, candles) light up
   their sector and the ones next to it, for the frame being drawn: `on` adds the light (remembering how
   much), off takes it away again. */
static void light_glows(bool on)
{
    static int *added, size;
    if (!on) {
        if (added)
            for (int i = 0; i < numsectors && i < size; i++)
                sectors[i].lightlevel -= added[i];
        return;
    }
    if (size < numsectors) {
        int *a = realloc(added, (size_t)numsectors * sizeof *a);
        if (!a)
            return;
        added = a;
        size = numsectors;
    }
    memset(added, 0, (size_t)numsectors * sizeof *added);
    for (const mobj_t *t = mobjs; t; t = t->next) {
        const mobjinfo_t *info = t->info;
        if (!info->glow || !t->subsector)
            continue;
        int glow = info->glow;
        if (!(t->flags & (MF_MISSILE | MF_GRENADE)) && info->numanim > 1) /* an effect: fades */
            glow = (glow * (info->numanim - t->frame) + info->numanim - 1) / info->numanim;
        int light = glow * 16; /* light levels are 16 apart */
        if (info->pulse) /* throbs between a third and the whole, out of step with its neighbours */
            light = light * (176 + (int)(80 * (int64_t)finesine[pulse_angle((unsigned)(t->x >> 14))] >> 16)) / 256;
        add_glow(added, t->subsector->sector, light);
    }
    /* Floors that hurt (lava, sludge) glow: more the worse they are, up to
       the light of a fire. */
    for (int i = 0; i < numsectors; i++)
        if (sectors[i].damage > 0) {
            int levels = 2 + sectors[i].damage / 5;
            add_glow(added, &sectors[i], (levels > 4 ? 4 : levels) * 16);
        }
    /* Lights that blink, strobe or flicker: down to the dimmest room around, and back. */
    for (int i = 0; i < numsectors; i++) {
        const sector_t *s = &sectors[i];
        if (!s->effect)
            continue;
        unsigned t = leveltime, own = (unsigned)i * 2654435761u >> 16;
        bool dark = false;
        switch (s->effect) {
        case FX_BLINK: /* mostly lit, now and then out for a moment */
            dark = (((t / 8 + own) * 2654435761u) >> 29) == 0;
            break;
        case FX_STROBE_FAST:
        case FX_STROBE_SLOW: /* a short flash in the dark, out of step with the others */
        case FX_SYNC_FAST:
        case FX_SYNC_SLOW: {
            unsigned period = s->effect == FX_STROBE_FAST || s->effect == FX_SYNC_FAST ? 20 : 40;
            unsigned phase = s->effect == FX_STROBE_FAST || s->effect == FX_STROBE_SLOW ? own : 0;
            dark = (t + phase) % period >= 5;
            break;
        }
        case FX_FIRE: {
            int drop = (int)((((t / 4 + own) * 2654435761u) >> 30) * 16);
            int most = s->lightlevel - s->darklight - 16;
            added[i] -= drop < most ? drop : most > 0 ? most : 0;
            break;
        }
        }
        if (dark && s->lightlevel > s->darklight)
            added[i] -= s->lightlevel - s->darklight;
    }
    /* Sectors whose light swings: lit by a number of levels either way. */
    for (int i = 0; i < numsectors; i++) {
        if (sectors[i].pulse)
            added[i] += (int)(sectors[i].pulse * (int64_t)finesine[pulse_angle((unsigned)i * 37)] >> 16);
        sectors[i].lightlevel += added[i];
    }
}

/* The crosshair, in squares the size of a pixel at 320 wide, round the
   middle of the view and edged in black to show against anything. */
static void draw_crosshair(void)
{
    /* White, green, red, yellow, cyan. */
    static const gfx_color colors[NUM_CROSSHAIR_COLORS] = {
        { 255, 255, 255 }, { 60, 255, 60 }, { 255, 50, 40 }, { 255, 230, 40 }, { 40, 230, 255 },
    };
    static const signed char cross[][2] = {
        { -5, 0 }, { -4, 0 }, { -3, 0 }, { 3, 0 }, { 4, 0 }, { 5, 0 },
        { 0, -5 }, { 0, -4 }, { 0, -3 }, { 0, 3 }, { 0, 4 }, { 0, 5 },
    };
    static const signed char dot[][2] = { { 0, 0 }, { 1, 0 }, { 0, 1 }, { 1, 1 } };
    static const signed char ring[][2] = {
        { -1, -4 }, { 0, -4 }, { 1, -4 }, { -1, 4 }, { 0, 4 }, { 1, 4 },
        { -4, -1 }, { -4, 0 }, { -4, 1 }, { 4, -1 }, { 4, 0 }, { 4, 1 },
        { -3, -3 }, { 3, -3 }, { -3, 3 }, { 3, 3 }, { 0, 0 },
    };
    static const signed char diagonal[][2] = {
        { -4, -4 }, { -3, -3 }, { -2, -2 }, { 4, -4 }, { 3, -3 }, { 2, -2 },
        { -4, 4 }, { -3, 3 }, { -2, 2 }, { 4, 4 }, { 3, 3 }, { 2, 2 },
    };
    static const struct { const signed char (*at)[2]; int n; } shapes[NUM_CROSSHAIRS] = {
        { NULL, 0 }, { cross, 12 }, { dot, 4 }, { ring, 17 }, { diagonal, 12 },
    };
    uint8_t color = (uint8_t)nearest_color(game_palette, colors[settings.crosshair_color]);
    int s = (gfx_width + 160) / 320; /* a square's side, 1 at 320 */
    int cx = (gfx_width - s) / 2, cy = (r_view_h - s) / 2;
    const signed char (*at)[2] = shapes[settings.crosshair].at;
    int n = shapes[settings.crosshair].n;
    for (int i = 0; i < n; i++)
        gfx_fill_screen(cx + at[i][0] * s - 1, cy + at[i][1] * s - 1, s + 2, s + 2, black);
    for (int i = 0; i < n; i++)
        gfx_fill_screen(cx + at[i][0] * s, cy + at[i][1] * s, s, s, color);
}

/* Red splashes along the edge of the view on the side the player is being
   hit from: top for ahead, bottom for behind. Each is a ragged blot, solid
   at the edge and thinning out into a dither as it goes in, and it fades
   (less dense, shallower) over its last half second. The 386 build has none. */
static void draw_hurt_sides(void)
{
#ifdef FJ_BEST_EFFORT
    return; /* the 386 build (software maths, slow) does without them */
#endif
    /* How far the splash reaches at each point along its side, in sixteenths. */
    static const uint8_t reach[32] = {
        0, 3, 6, 9, 8, 12, 15, 11, 16, 14, 10, 15, 16, 13, 9, 12,
        16, 15, 11, 14, 16, 10, 13, 9, 12, 8, 10, 6, 7, 3, 2, 0
    };
    /* Ordered dither: a pixel is drawn where the density beats its entry. */
    static const uint8_t bayer[4][4] = {
        { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 }
    };
    int thick = gfx_width / 14;
    uint8_t red = 0;
    bool found = false;
    for (int side = 0; side < 4; side++) {
        if (!p_hurt_tics[side])
            continue;
        if (!found) {
            red = (uint8_t)nearest_color(game_palette, (gfx_color){ 255, 24, 8 });
            found = true;
        }
        int fade = p_hurt_tics[side] > 12 ? 16 : 1 + 15 * p_hurt_tics[side] / 12; /* 1..16 */
        bool upright = side & 1; /* left and right */
        int length = upright ? r_view_h * 2 / 3 : gfx_width / 2;
        int start = ((upright ? r_view_h : gfx_width) - length) / 2;
        for (int u = 0; u < length; u++) {
            /* The profile, stretched to the length and a little different on each side. */
            int k = u * 31 / (length - 1 > 0 ? length - 1 : 1);
            int depth = reach[side & 2 ? 31 - k : k] * thick / 16 * (8 + fade / 2) / 16;
            if (depth <= 0)
                continue;
            /* The density falls from fade (16 at the edge) to 0 at the depth: a
               single division per column, then only additions (8 fraction bits). */
            int dens = fade << 8, step = (fade << 8) / depth;
            for (int d = 0; d < depth; d++, dens -= step) {
                int x, y;
                if (side == 0) { x = start + u; y = d; }
                else if (side == 2) { x = start + u; y = r_view_h - 1 - d; }
                else { x = side == 1 ? d : gfx_width - 1 - d; y = start + u; }
                if ((dens >> 8) > bayer[y & 3][x & 3] && x >= 0 && x < gfx_width && y >= 0 && y < r_view_h)
                    gfx_framebuffer[y * gfx_width + x] = red;
            }
        }
    }
}

static void save_view_shot(void)
{
    char path[320];
    if (plat_gpu_active()) {
        snprintf(path, sizeof path, "%s.img", view_shot);
        plat_gpu_shot(path);
    } else {
        snprintf(path, sizeof path, "%s.ppm", view_shot);
        FILE *f = fopen(path, "wb");
        if (f) {
            fprintf(f, "P6 %d %d 255\n", gfx_width, r_view_h);
            for (int i = 0; i < gfx_width * r_view_h; i++)
                fwrite(&game_palette[gfx_framebuffer[i]], 1, 3, f);
            fclose(f);
        }
    }
    view_shot[0] = '\0';
}

/* The scoreboard, held on a key (and up when a match has ended): one row a player, the best first. */
static uint8_t score_dim[256];
static bool score_dim_ready;

/* Is this a deathmatch (on a guest, what the host said)? */
static bool net_is_dm(void)
{
    if (net_role == NET_GUEST)
        return guest_client() && guest_client()->info.mode == GAME_DEATHMATCH;
    return p_rules.deathmatch;
}

/* Tics left of a timed deathmatch, or -1. */
static int net_time_left(void)
{
    int limit = net_role == NET_GUEST ? (guest_client() ? guest_client()->info.time_limit * 60 * GAME_TICK_HZ : 0)
                                      : p_rules.time_limit;
    if (!net_is_dm() || limit <= 0)
        return -1;
    int left = limit - (int)leveltime;
    return left < 0 ? 0 : left;
}

static int score_order(const void *a, const void *b)
{
    const player_t *p = &players[*(const int *)a], *q = &players[*(const int *)b];
    long x = net_is_dm() ? p->frags : p->stats.score, y = net_is_dm() ? q->frags : q->stats.score;
    if (x != y)
        return x < y ? 1 : -1;
    return *(const int *)a - *(const int *)b;
}

static void draw_scoreboard(void)
{
    if (!score_dim_ready) {
        for (int i = 0; i < 256; i++) {
            gfx_color c = game_palette[i];
            c.r = (uint8_t)(c.r * 3 / 10);
            c.g = (uint8_t)(c.g * 3 / 10);
            c.b = (uint8_t)(c.b * 3 / 10);
            score_dim[i] = (uint8_t)nearest_color(game_palette, c);
        }
        score_dim_ready = true;
    }
    int order[MAXPLAYERS], n = 0;
    for (int i = 0; i < MAXPLAYERS; i++)
        if (playeringame[i])
            order[n++] = i;
    qsort(order, (size_t)n, sizeof order[0], score_order);
    const font_id f = FONT_SMALL;
    int line = font_line_height(f) + 1;
    int w = R_VIEW_W < 300 ? R_VIEW_W - 8 : 300, h = (n + 2) * line + 8;
    int x = (R_VIEW_W - w) / 2, y = (R_VIEW_H - h) / 2;
    if (y < 2)
        y = 2;
    gfx_remap_rect(x, y, w, h, score_dim);
    font_draw_centered(f, y + 4, T(TXT_ACT_SCORES), TINT_GOLD);
    /* The columns, right-aligned at their edges. */
    const char *heads[4];
    int cols = 2;
    heads[0] = T(net_is_dm() ? TXT_SCORE_FRAGS : TXT_SCORE_KILLS);
    heads[1] = T(TXT_SCORE_DEATHS);
    if (!net_is_dm())
        heads[cols++] = T(TXT_SCORE_SCORE);
    heads[cols++] = "MS";
    int right = x + w - 6, colw = 34; /* (wide enough for the longest heading in the language) */
    for (int c = 0; c < cols; c++)
        if (font_width(f, heads[c]) + 6 > colw)
            colw = font_width(f, heads[c]) + 6;
    for (int c = 0; c < cols; c++)
        font_draw(f, right - (cols - 1 - c) * colw - font_width(f, heads[c]), y + 4 + line, heads[c], TINT_GRAY);
    for (int r = 0; r < n; r++) {
        const player_t *p = &players[order[r]];
        int ry = y + 4 + (r + 2) * line;
        tint_id tint = order[r] == consoleplayer ? TINT_GOLD : p->dead ? TINT_RED : TINT_CHROME;
        font_draw(f, x + 6, ry, p->name[0] ? p->name : "?", tint);
        char v[4][16];
        snprintf(v[0], sizeof v[0], "%d", net_is_dm() ? p->frags : p->kills);
        snprintf(v[1], sizeof v[1], "%d", p->deaths);
        snprintf(v[2], sizeof v[2], "%ld", (long)p->stats.score);
        snprintf(v[cols - 1], sizeof v[0], "%d", p->ping);
        if (order[r] == 0 && net_role != NET_OFF && !p->ping) /* (the host has no round trip) */
            snprintf(v[cols - 1], sizeof v[0], "-");
        for (int c = 0; c < cols; c++)
            font_draw(f, right - (cols - 1 - c) * colw - font_width(f, v[c]), ry, v[c], tint);
    }
}

static void draw_play(void)
{
    const mobj_t *mo = VIEWPLAYER->mo;
    /* A muzzle flash lights the room up a little: more for the big guns. */
    static const int flash_light[NUMWEAPONS] = { 0, 1, 2, 1, 2, 2 };
    r_extralight = VIEWPLAYER->psp.flashtics > 0 ? flash_light[VIEWPLAYER->stats.readyweapon] : 0;
    light_glows(true);
    fixed_t shake_z, shake_look;
    p_fx_shake(&shake_z, &shake_look);
    r_look = VIEWPLAYER->pitch + shake_look;
    r_hide_clutter = settings.marks <= MARKS_LOW;
    r_hide_blood = !settings.blood;
    r_render_view(mo->x, mo->y, VIEWPLAYER->viewz + shake_z, mo->angle);
    if (view_shot[0])
        save_view_shot();
    draw_hurt_sides();

    fps_frames++;
    uint32_t now = plat_ticks_ms();
    if (now - fps_start >= 1000) {
        fps = (int)(fps_frames * 1000 / (now - fps_start));
        fps_frames = 0;
        fps_start = now;
    }
    hud_draw(VIEWPLAYER, settings.show_fps ? fps : -1); /* the weapon too, lit the same */
    light_glows(false);
    draw_messages();
    if (net_role != NET_OFF && net_time_left() >= 0) {
        char t[16];
        int secs = net_time_left() / GAME_TICK_HZ;
        snprintf(t, sizeof t, "%d:%02d", secs / 60, secs % 60);
        font_draw(FONT_SMALL, R_VIEW_W - font_width(FONT_SMALL, t) - 4, 2, t, secs < 30 ? TINT_RED : TINT_CHROME);
    }
    if (net_role != NET_OFF && !menu_active() &&
        (action_down(ACT_SCORES) || test_show_scores || (net_role == NET_GUEST ? guest_match_over() : exit_timer && p_rules.deathmatch)))
        draw_scoreboard();
    if (VIEWPLAYER->dead && VIEWPLAYER->deadtics > DEATH_WAIT) {
        /* Time to start again: said in the middle of the view (the way
           the player died stays at the top). */
        const char *again = T(TXT_DEATH);
        font_id f = padhint_width(FONT_MEDIUM, again) <= R_VIEW_W - 8 ? FONT_MEDIUM : FONT_SMALL;
        padicons_palette(gfx_palette);
        padhint_draw_centered(f, R_VIEW_H / 2 + font_cap_height(f) / 2, again, TINT_DEFAULT);
    }
    if (settings.crosshair != CROSSHAIR_OFF && !VIEWPLAYER->dead)
        draw_crosshair();
    const char *said = menu_active() ? NULL : frankie_subtitle();
    if (said) {
        gfx_ui_anchor(1, 2); /* just over the status bar */
        hud_subtitle(said, R_VIEW_H - 3);
        gfx_ui_anchor(1, 1);
    }
}

/* Back to 320x200, which needs no extra memory. */
static void fall_back(void)
{
    /* A card that has no 320x200 (Voodoo) is given up first. */
    if (!plat_res_available(RES_320X200)) {
        settings.hardware = plat_set_gpu(false, settings.textures, settings.mipmaps, settings.effects,
                                         settings.antialias);
        screen_gpu = false;
        software_res = -1;
    }
    settings.resolution = screen_res = RES_320X200;
    plat_set_res(RES_320X200);
    gfx_set_size(SCREEN_W, SCREEN_H);
}

/* Follows the screen size (the resolution, or the window in adaptive
   mode) and the HUD scaling: the 3D view fills what the status bar
   leaves. */
static void layout(void)
{
    int w, h;
    plat_screen_size(&w, &h);
    const uint8_t *fb = gfx_framebuffer;
    if ((w != gfx_width || h != gfx_height) && !gfx_set_size(w, h))
        fall_back();
    int vh = hud_view_height();
    /* A new framebuffer, even of the view's size, needs the view set up
       again: it draws through pointers into it. */
    if ((r_view_w != gfx_width || r_view_h != vh || gfx_framebuffer != fb) &&
        !r_set_view(gfx_width, vh)) {
        fall_back();
        r_set_view(SCREEN_W, hud_view_height());
    }
    gfx_ui_anchor(1, 1);
}

/* What each level of a colour becomes with the gamma correction chosen,
   which lifts the dark and middle tones and leaves black and white. */
static const uint8_t *gamma_table(void)
{
    return tables_gamma(settings.gamma);
}

/* A second screen (the 3DS's lower one) shows the status bar and a small map
   while playing, and the upper one the whole view. It is drawn twice a second:
   the map hardly changes, and the 3DS has little to spare. */
#define SECOND_REFRESH_MS 500
#define SECOND_MAX (SCREEN_W * 240)
static uint8_t *second_fb; /* only where there is a second screen: DOS can't spare 75 KB */
static int second_w, second_h;
static bool second_blank;
static uint32_t second_drawn;

static bool has_second(void)
{
    static int known = -1;
    if (known < 0) {
        int w = 0, h = 0;
        known = plat_second_screen(&w, &h) && w > 0 && w <= SCREEN_W && h > 0 && w * h <= SECOND_MAX;
        if (known) {
            second_fb = calloc(1, SECOND_MAX);
            known = second_fb != NULL;
        }
        if (known) {
            second_w = w;
            second_h = h;
        }
    }
    return known > 0;
}

static void update_second(void)
{
    if (!has_second())
        return;
    if (scene != SCENE_PLAY || !VIEWPLAYER->mo) {
        if (!second_blank) {
            memset(second_fb, 0, SECOND_MAX);
            plat_present_second(second_fb, second_w, second_h, game_palette);
            second_blank = true;
        }
        return;
    }
    uint32_t now = plat_ticks_ms();
    if (!second_blank && now - second_drawn < SECOND_REFRESH_MS)
        return;
    second_blank = false;
    second_drawn = now;
    gfx_target_begin(second_fb, second_w, second_h);
    font_set_palette(game_palette);
    am_draw_mini(game_palette);
    hud_draw_bar(VIEWPLAYER);
    gfx_target_end();
    plat_present_second(second_fb, second_w, second_h, game_palette);
}

void game_draw(void)
{
    say_shot_note();
    hud_set_split(has_second() && scene == SCENE_PLAY);
    layout();
    const gfx_color *palette = menu_fullscreen()    ? menu_palette(game_palette)
                             : scene == SCENE_TITLE ? title.palette
                             : scene == SCENE_WIN   ? win.palette
                             : scene == SCENE_COMIC ? comic.palette
                                                    : game_palette;
    font_set_palette(palette);
    if (menu_fullscreen()) {
        menu_draw(palette);
        goto set_palette;
    }
    switch (scene) {
    case SCENE_TITLE:
        draw_title();
        break;
    case SCENE_PLAY:
        if (net_role == NET_GUEST && !guest_playing())
            gfx_clear(black); /* (waiting for the host) */
        else if (am_active())
            am_draw(game_palette, level, dm_map ? level_name : level_names[level - 1]);
        else
            draw_play();
        break;
    case SCENE_INTERMISSION:
        draw_intermission();
        break;
    case SCENE_COMIC:
        draw_story_page(&comic, comic_text);
        break;
    case SCENE_WIN:
        draw_win();
        break;
    }
    menu_draw(palette);
    if (disk_tics > 0)
        draw_disk(disk_over);

    /* Hurt: the picture flashes red, more for more damage (out of 256). */
set_palette:;
    if (fade < FADE_TICKS)
        gfx_star_curtain(fade, FADE_TICKS, (uint8_t)nearest_color(palette, (gfx_color){ 0, 0, 0 }),
                         (uint8_t)nearest_color(palette, (gfx_color){ 255, 200, 40 }));

    int red = 0;
    if (scene == SCENE_PLAY && !menu_fullscreen() && !am_active() && VIEWPLAYER->damagecount > 0)
        red = VIEWPLAYER->damagecount * 8 > 200 ? 200 : VIEWPLAYER->damagecount * 8;
    /* Berserk: the whole picture a little red, fading in the last seconds. */
    if (scene == SCENE_PLAY && !menu_fullscreen() && !am_active() && !VIEWPLAYER->dead &&
        VIEWPLAYER->berserktics > 0) {
        int tint = 44 * (VIEWPLAYER->berserktics < 70 ? VIEWPLAYER->berserktics : 70) / 70;
        if (tint > red)
            red = tint;
    }
    const uint8_t *bright = gamma_table();
    for (int i = 0; i < 256; i++) {
        int r = palette[i].r + (255 - palette[i].r) * red / 256;
        int g = palette[i].g * (256 - red) / 256;
        int b = palette[i].b * (256 - red) / 256;
        gfx_palette[i].r = bright[r];
        gfx_palette[i].g = bright[g];
        gfx_palette[i].b = bright[b];
        gfx_base_palette[i].r = bright[game_palette[i].r];
        gfx_base_palette[i].g = bright[game_palette[i].g];
        gfx_base_palette[i].b = bright[game_palette[i].b];
    }
    gfx_tint_red = red;
    plat_set_palette(gfx_palette);
    update_second();
}

#ifdef FJ_NO_NET_TESTS
/* The DOS release is short of memory (8 MB), so the network tests are left out of it: they are in the
   other builds, and in a DOS one made with -DFJ_DOS_NET_TESTS=ON (tools/test_net_dos.py). */
int net_test(const char *path)
{
    (void)path;
    return 1;
}
int game_test_net(int res, int detail, int skill, int guests, int tics, int loss, int latency, const char *path)
{
    (void)res, (void)detail, (void)skill, (void)guests, (void)tics, (void)loss, (void)latency, (void)path;
    return 1;
}
int game_test_host(int res, int detail, int skill, unsigned port, int guests, int tics, int lvl, const char *path)
{
    (void)res, (void)detail, (void)skill, (void)port, (void)guests, (void)tics, (void)lvl, (void)path;
    return 1;
}
int game_test_guest(int res, int detail, int skill, const char *host, int tics, const char *path)
{
    (void)res, (void)detail, (void)skill, (void)host, (void)tics, (void)path;
    return 1;
}
int game_test_link(const char *mode, const char *path)
{
    (void)mode, (void)path;
    return 1;
}
int game_test_browse(const char *path)
{
    (void)path;
    return 1;
}
int game_test_dm(int res, int detail, int skill, int count, int tics, const char *path)
{
    (void)res, (void)detail, (void)skill, (void)count, (void)tics, (void)path;
    return 1;
}
int game_test_coop(int res, int detail, int skill, const char *path)
{
    (void)res, (void)detail, (void)skill, (void)path;
    return 1;
}
int game_test_multi(int res, int detail, int skill, int count, int tics, const char *path)
{
    (void)res, (void)detail, (void)skill, (void)count, (void)tics, (void)path;
    return 1;
}
#endif
