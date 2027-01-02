#include "mods.h"
#include "achievements.h"
#include "scores.h"
#include "bots.h"
#include "frankie.h"
#include "game.h"
#include "game_local.h"
#include "net_guest.h"
#include "net_browse.h"
#include "textpad.h"
#include "net_server.h"
#include "net_upnp.h"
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
#include "split.h"
#include "modrules.h"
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



/* After every so many levels, a page of comic tells how it is going. */
#define COMIC_EVERY 8

scene_id scene, next_scene;
static unsigned scene_tick;
int fade;        /* the star curtain: 0 = shut .. FADE_TICKS = open */
bool leaving;    /* fading out towards next_scene */
static bool quitting;   /* ...or towards exiting */

static image title, logo, win;
static char *ending_text; /* text/ending.txt: scrolls over the ending picture */
static uint8_t *half_logo; /* the logo at half size, made when first needed */
gfx_color game_palette[256];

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

int level;                         /* 1..NUM_LEVELS, the one played */
int next_level;                    /* started on entering SCENE_PLAY */

/* The level that follows the one just finished: the next, unless its exit led elsewhere. */
static int level_after(void);
static char map_names[MAX_LEVELS][32];
static const char *level_names[MAX_LEVELS]; /* translated, or the map's */
player_stats_t carried;            /* kept from the previous level */
bool new_game;
/* The level just finished, for the intermission: percentages. */
static int inter_kills, inter_treasure, inter_secrets;
static bool inter_record; /* the level just finished beat a high score */
/* A cheat was used in this game: kept apart from the player's stats so
   that dying (which goes back to the save made on entering the level)
   doesn't undo it. */
static bool game_cheated;
static bool died; /* the level is starting again because the player died */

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
#define MAX_ARENAS 64
static char arenas[MAX_ARENAS][20];
static int num_arenas;

static void list_arenas(void)
{
    num_arenas = 0;
    for (int n = 1; n <= NUM_DM_MAPS; n++)
        snprintf(arenas[num_arenas++], sizeof arenas[0], "dm%02d", n);
    for (int i = 0; i < pak_count() && num_arenas < MAX_ARENAS; i++) {
        const char *name = pak_name(i);
        const size_t len = strlen(name);
        if (!pak_is_loose(i) || len < 10 || len - 9 >= sizeof arenas[0] || strncmp(name, "maps/", 5) != 0 ||
            strcmp(name + len - 4, ".map") != 0)
            continue;
        char arena[20];
        snprintf(arena, sizeof arena, "%.*s", (int)(len - 9), name + 5);
        int n = 0;
        while (n < num_arenas && strcmp(arenas[n], arena) != 0)
            n++;
        if (n == num_arenas) /* (not one of ours replaced) */
            strcpy(arenas[num_arenas++], arena);
    }
}

int dm_map_count(void)
{
    return num_arenas;
}

const char *dm_map_name(int i)
{
    return i >= 1 && i <= num_arenas ? arenas[i - 1] : "";
}

static bool net_is_dm(void);
static void end_host_files(void);
static bool take_host_files(const uint8_t *data, uint32_t size, uint32_t hash);

/* The arena of this map's path, or 0. */
static int arena_of(const char *path)
{
    for (int i = 1; i <= num_arenas; i++) {
        char at[40];
        snprintf(at, sizeof at, "maps/%s.map", arenas[i - 1]);
        if (strcmp(at, path) == 0)
            return i;
    }
    return 0;
}

int dm_theme_level(void)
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
int dm_map;
net_role_t net_role;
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
static const char *title_note;      /* shown on the title for a while */
static const char *shot_note;       /* what to say about a screenshot */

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
    .wall_textures = true,
    .vsync = true,
    .textures = 2,
    .smooth_textures = false,
    .mipmaps = true,
    .effects = true,
    .antialias = true,
    .motion_blur = false,
    .stereo3d = true,
    .mouse = true,
    .mouse_look = true,
    .mouse_sensitivity = 5,
#if FJ_PAD_FULL
    /* On DOS the game port is only read if asked to. */
    .gamepad = true,
#endif
    .pad_sensitivity = 5,
    .rumble = true,
    .motion_aim = false,
    .touch_controls = false,
    .pad_light = false,
    .kbd_mouse = false,
    .pad_look = 5,
    .pad_deadzone = 4,
    .auto_aim = true,
    .auto_switch = true,
    .map_hints = true,
    .blood = true,
    .net_name = "PLAYER",
    .marks = MARKS_NORMAL,
};
static image comic; /* the page showing, only while it does */
static char *comic_text;
/* For tools/test_hardware.py: where the next 3D view drawn is to be saved,
   without what is laid over it. Empty for none. */
char view_shot[300];
static int screen_res = -1; /* the resolution set, once the screen is up */
static bool screen_gpu;     /* ... and whether the card was drawing then */
static int software_res = -1; /* to go back to, when the card needed another */
static int saved_res = -1;  /* written instead of settings.resolution, if set */
static int saved_tv = -1;   /* ... and instead of settings.tv_mode */

void game_resolution_on_trial(int res)
{
    saved_res = res;
}

void game_tv_mode_on_trial(int mode)
{
    saved_tv = mode;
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
#if FJ_LOADING_SCREEN
    show_loading();
#endif
    return NULL;
}

void map_path(int n, char *buf, size_t size)
{
    snprintf(buf, size, "maps/level%02d.map", n);
}

/* The weather of a level, seen where it is open to the sky. */
int level_weather(int n)
{
    const int theirs = modrules_weather(n);
    if (theirs >= 0)
        return theirs;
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
void drop_pictures(scene_id id);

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
    /* Achievements wait for a line of their own (a level's end can bring more than there are), and
       are announced with the sound of a secret found. */
    bool told = false;
    for (int a; msgs[0].tics == 0 && (a = ach_pop()) >= 0; told = true) {
        char line[MSG_LEN];
        snprintf(line, sizeof line, T(TXT_ACH_UNLOCKED), T((text_id)(TXT_ACH_LEVEL1_NAME + 2 * a)));
        message_add(line, TINT_GOLD, 5 * GAME_TICK_HZ);
    }
    if (told)
        sound_start(NULL, SFX_SECRET);
    bool shared = false; /* (split: a player's messages stay in their view) */
#if FJ_SPLITSCREEN
    shared = p_locals > 1;
#endif
    if (!shared && CONPLAYER->message && CONPLAYER->message_tics > 0) {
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

void chat_add(int slot, const char *text)
{
    char line[MSG_LEN];
    if (slot == NET_SAY_SYSTEM) /* the game's own: who killed whom */
        snprintf(line, sizeof line, "%s", text);
    else
        snprintf(line, sizeof line, "%s: %s",
                 slot >= 0 && slot < MAXPLAYERS && players[slot].name[0] ? players[slot].name : "?", text);
    message_add(line, slot == NET_SAY_SYSTEM ? TINT_CHROME : TINT_GOLD, MSG_SHOWN); /* (what people say: yellow) */
    if (slot != NET_SAY_SYSTEM && slot != consoleplayer) /* someone else spoke: a blip */
        sound_start(NULL, SFX_MENU_SELECT);
}

const char *start_level(void)
{
    drop_pictures(SCENE_PLAY);
    static char msg[80];
    char path[32];
    if (dm_map) {
        level = dm_theme_level();
        snprintf(path, sizeof path, "maps/%s.map", dm_map_name(dm_map));
    } else {
        level = next_level;
        map_path(level, path, sizeof path);
    }
    const char *err = p_setup_level(path, new_game ? NULL : &carried);
    if (err)
        return err;
    p_set_weather(level_weather(level));
    new_game = false;
    /* (before the hidden save, which keeps it) */
    ach_level_start(died ? ACHF_RETRY : 0);
    died = false;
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

static void resume_with_bots(void); /* (with the other network code) */
static upnp_state_t upnp_said; /* what of UPnP the host has been told */

/* The router is asked a step at a time, and what came of it is said once. */
static void upnp_tick(void)
{
    upnp_poll();
    const upnp_state_t now = upnp_state();
    if (now == upnp_said || now == UPNP_WORKING || now == UPNP_OFF)
        return;
    upnp_said = now;
    char line[MSG_LEN];
    if (now == UPNP_OPEN)
        snprintf(line, sizeof line, T(TXT_UPNP_OPEN), upnp_address());
    else if (now == UPNP_REFUSED)
        snprintf(line, sizeof line, T(TXT_UPNP_REFUSED), upnp_address());
    else
        snprintf(line, sizeof line, "%s", T(now == UPNP_SHARED ? TXT_UPNP_SHARED : TXT_UPNP_FAILED));
    message_add(line, TINT_CHROME, 3 * MSG_SHOWN);
    if (now == UPNP_OPEN && !settings.net_password[0])
        message_add(T(TXT_UPNP_NO_PASSWORD), TINT_GOLD, 3 * MSG_SHOWN);
}
static void follow_host(void);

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
    if (p_load_game(path, &lvl, &entered) != NULL || lvl > num_levels) {
        p_free_level();
        title_note = T(TXT_GAME_LOAD_FAILED);
        return false;
    }
    level = lvl;
    p_set_weather(level_weather(level));
    bool together = p_saved_bots.count > 0;
#if FJ_SPLITSCREEN
    together = together || p_saved_bots.locals > 1;
#endif
    if (together)
        resume_with_bots();
    if (slot == AUTO_SLOT) {
        /* Back after dying: a cheat used since entering the level still counts. */
        entered.cheated |= game_cheated;
        CONPLAYER->stats.cheated |= game_cheated;
    } else {
        game_cheated = entered.cheated;
        p_cheats = 0;
    }
    ach_level_note(ACHF_RETRY);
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

void play_scene_music(void)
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
void drop_pictures(scene_id id)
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

void enter_scene(scene_id id)
{
    am_close();
#if FJ_SPLITSCREEN
    split_maps_close();
#endif
    if (id == SCENE_TITLE)
        messages_clear(true);
    if (id == SCENE_COMIC && !load_comic(level))
        id = SCENE_PLAY; /* no page to show: on with the game */
    else if (id != SCENE_COMIC)
        free_comic();
    disk_tics = 0;
    if (id == SCENE_PLAY)
        show_loading();
    chat_typing = false; /* (a line half typed is not carried into the next screen) */
    if (net_role == NET_HOST && id != SCENE_PLAY) {
        sv_level_changed(NULL);
        if (id != SCENE_TITLE)
            sv_screen((int)id, level, inter_kills, inter_treasure, inter_secrets);
    }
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
    if (id == SCENE_INTERMISSION) {
        frankie_level_done();
        if (ach_peek(0) >= 0) /* finishing the level unlocked something */
            sound_start(NULL, SFX_SECRET);
    }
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
    for (int n = 1; n <= num_levels; n++) {
        char key[24], path[32];
        snprintf(key, sizeof key, "level.%02d.name", n);
        map_path(n, path, sizeof path);
        /* A player's map brings its name: ours is not it. */
        const char *name = modrules_level_name(n);
        if (!name && !pak_is_loose(pak_find(path)))
            name = lang_get(key);
        level_names[n - 1] = name ? name : map_names[n - 1];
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
    for (int n = 1; n <= num_levels; n++) {
        char path[32];
        map_path(n, path, sizeof path);
        /* More levels promised than there are maps: the game ends where they do. */
        if (n > NUM_LEVELS && pak_find(path) < 0) {
            pak_warn(path, "missing");
            num_levels = n - 1;
            break;
        }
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
    for (int n = 1; n <= num_levels; n++) {
        char path[32];
        map_path(n, path, sizeof path);
        const char *err = p_setup_level(path, NULL);
        if (err) {
            snprintf(error, sizeof error, "level %02d: %s", n, err);
            return error;
        }
    }
    for (int n = 1; n <= dm_map_count(); n++) {
        char path[32];
        snprintf(path, sizeof path, "maps/%s.map", dm_map_name(n));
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
            else if (sscanf(line, "map_hints = %d", &v) == 1)
                settings.map_hints = v != 0;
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
            else if (strncmp(line, "net_upnp = ", 11) == 0)
                settings.net_upnp = atoi(line + 11) != 0;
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
            else if (sscanf(line, "wall_textures = %d", &v) == 1)
                settings.wall_textures = v != 0;
            else if (sscanf(line, "smooth_textures = %d", &v) == 1)
                settings.smooth_textures = v != 0;
            else if (sscanf(line, "floor_textures = %d", &v) == 1)
                settings.floor_textures = v != 0;
            else if (sscanf(line, "vsync = %d", &v) == 1)
                settings.vsync = v != 0;
            else if (sscanf(line, "tv_mode = %d", &v) == 1 && v >= 0 && v <= 2)
                settings.tv_mode = v;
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
            else if (sscanf(line, "touch_controls = %d", &v) == 1)
                settings.touch_controls = v != 0;
            else if (sscanf(line, "pad_light = %d", &v) == 1)
                settings.pad_light = v != 0;
            else if (sscanf(line, "kbd_mouse = %d", &v) == 1)
                settings.kbd_mouse = v != 0;
            else if (sscanf(line, "motion_aim = %d", &v) == 1)
                settings.motion_aim = v != 0;
            else if (sscanf(line, "rumble = %d", &v) == 1)
                settings.rumble = v != 0;
            else if (sscanf(line, "pad_look = %d", &v) == 1 && v >= 1 && v <= MOUSE_SENSITIVITY_MAX)
                settings.pad_look = v;
            else if (sscanf(line, "split_side = %d", &v) == 1)
                settings.split_side = v != 0;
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
#if FJ_GPU_SMOOTH_ONLY
    plat_gpu_smooth(settings.smooth_textures);
#endif
    r_set_flat_floors(!settings.floor_textures);
    r_set_flat_walls(!settings.wall_textures);
    plat_set_tv_mode(settings.tv_mode);
    plat_set_vsync(settings.vsync);
#if FJ_KBD_OPTION
    plat_set_kbd_mouse(settings.kbd_mouse);
#endif
    plat_set_touch(settings.touch_controls);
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
void game_show_busy(void)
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
#if FJ_GPU_SMOOTH_ONLY
    plat_gpu_smooth(settings.smooth_textures);
#endif
    r_set_flat_floors(!settings.floor_textures);
    r_set_flat_walls(!settings.wall_textures);
    plat_set_tv_mode(settings.tv_mode);
    plat_set_vsync(settings.vsync);
#if FJ_KBD_OPTION
    plat_set_kbd_mouse(settings.kbd_mouse);
#endif
    plat_set_touch(settings.touch_controls);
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
        game_show_busy();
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
                   "gamma = %d\nfov = %d\nvsync = %d\nfps_cap = %d\nfloor_textures = %d\nwall_textures = %d\n",
                settings.crosshair_color, settings.auto_aim, settings.auto_switch, settings.blood,
                settings.gamma, settings.fov, settings.vsync, settings.fps_cap, settings.floor_textures, settings.wall_textures);
        fprintf(f, "map_hints = %d\n", settings.map_hints);
        fprintf(f, "tv_mode = %d\n", saved_tv >= 0 ? saved_tv : settings.tv_mode);
        fprintf(f, "marks = %d\nhardware = %d\nsmooth_textures = %d\ntextures = %d\nmipmaps = %d\neffects = %d\nantialias = %d\nmotionblur = %d\n",
                settings.marks, settings.hardware, settings.smooth_textures, settings.textures, settings.mipmaps, settings.effects,
                settings.antialias, settings.motion_blur);
        fprintf(f, "stereo3d = %d\n", settings.stereo3d);
        if (settings.gpu_api[0])
            fprintf(f, "gpu_api = %s\n", settings.gpu_api);
        fprintf(f, "voice_volume = %d\nsubtitles = %d\ngamepad = %d\npad_sensitivity = %d\n",
                settings.voice_volume, settings.subtitles, settings.gamepad,
                settings.pad_sensitivity);
        fprintf(f, "rumble = %d\n", settings.rumble);
        fprintf(f, "motion_aim = %d\nkbd_mouse = %d\ntouch_controls = %d\npad_light = %d\n",
                settings.motion_aim, settings.kbd_mouse, settings.touch_controls, settings.pad_light);
        fprintf(f, "net_com = %d\nnet_baud = %d\nplayer_color = %d\nnet_name = %s\nnet_host = %s\nnet_password = %s\n", settings.net_com, settings.net_baud, settings.net_color, settings.net_name, settings.net_host, settings.net_password);
        fprintf(f, "net_upnp = %d\n", (int)settings.net_upnp);
        fprintf(f, "split_side = %d\n", settings.split_side);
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
    return !game_has_others() && !(net_role == NET_HOST && p_rules.deathmatch) && scene == SCENE_PLAY &&
           !CONPLAYER->dead && !exit_timer;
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
    return n >= 1 && n <= num_levels ? level_names[n - 1] : "";
}

void game_new_game(int skill)
{
    menu_close();
    if (net_role != NET_HOST)
        dm_map = 0;
    p_skill = skill >= 0 && skill < NUM_SKILLS ? skill : SKILL_NORMAL;
    new_game = true;
    died = false;
    game_cheated = false;
    p_cheats = 0;
    next_level = 1;
    pending_load = NO_LOAD;
    leave_to(SCENE_PLAY);
}

void game_start_at(int skill, int n)
{
    if (n < 1 || n > num_levels) {
        fprintf(stderr, "There is no level %d\n", n);
        return;
    }
    game_new_game(skill);
    next_level = n;
}

void chat_add(int slot, const char *text);
bool test_show_scores; /* FJ_SHOT_UI: the test guest's pictures of the scoreboard and the chat line */
bool chat_typing;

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
    dm_map = deathmatch ? (dm_start_map >= 1 && dm_start_map <= dm_map_count() ? dm_start_map : 1) : 0;
    /* (a browser's link only joins: where nobody can be hosted, a game is this player and bots) */
    net_tr = FJ_CAN_HOST ? net_link_open(port, getenv("FJ_NET_LOCAL") != NULL) : NULL;
    const bool bots = bots_configured() > 0;
    bool two = false;
#if FJ_SPLITSCREEN
    two = split_people() > 1;
    if (two) { /* (a split screen is a game of this machine alone) */
        close_link();
        net_tr = &nobody;
    }
#endif
    if (!net_tr && !bots && !two)
        return false;
    if (!net_tr)
        net_tr = &nobody;
    unsigned ws_port = 0; /* (for UPnP to open too) */
#if FJ_WEBSOCKET_HOST
    if (net_tr != &nobody) { /* browsers join through a WebSocket (net_ws.h); if its port is taken, the game goes on without */
        net_transport_t *both = net_ws_wrap(net_tr, NET_WS_PORT, getenv("FJ_NET_LOCAL") != NULL);
        if (both) {
            net_tr = both;
            ws_port = NET_WS_PORT;
        }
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
    info.respawn = respawn;
    if (!sv_start(net_tr, &info)) { /* (out of memory) */
        close_link();
        net_tr = NULL;
        dm_map = 0;
        return false;
    }
    sv_set_password(settings.net_password);
    /* (the tests' games stay on this machine, unless they bring a router of their own) */
    if (settings.net_upnp && FJ_CAN_HOST && net_tr != &nobody && !settings.net_com &&
        (!getenv("FJ_NET_LOCAL") || getenv("FJ_UPNP_GATEWAY"))) {
        upnp_start(port, ws_port);
        upnp_said = UPNP_WORKING;
    }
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
#if FJ_SPLITSCREEN
    if (two) {
        split_add(split_people());
    }
#endif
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

bool game_has_others(void)
{
    return net_role == NET_GUEST || (net_role == NET_HOST && sv_num_guests() > 0);
}

/* Everything that was read from the maps and rules, again. */
static const char *reread_rules(void)
{
    modrules_reload();
    list_arenas();
    return check_levels();
}

/* A host's maps and rules, taken for this game only (mods_session_begin). */
static bool take_host_files(const uint8_t *data, uint32_t size, uint32_t hash)
{
    if (mods_session_begin(data, size) && !reread_rules() && mods_hash() == hash)
        return true;
    end_host_files();
    return false;
}

static void end_host_files(void)
{
    if (pak_session_active()) {
        mods_session_end();
        reread_rules();
    }
}

/* The network game is over, or not wanted: without leaving the level. */
static void end_net(void)
{
#if FJ_SPLITSCREEN
    split_remove();
#endif
    upnp_stop();
    guest_stop();
    end_host_files();
    sv_stop();
    close_link();
    net_tr = NULL;
    net_role = NET_OFF;
    dm_map = 0;
}

/* A loaded game that was played with bots: a game of this player's own with them again (nobody can join it),
   each with what they had, standing beside the player. */
static void resume_with_bots(void)
{
    const saved_bots_t *b = &p_saved_bots;
    sv_info_t info;
    memset(&info, 0, sizeof info);
    info.mode = GAME_COOP;
    info.friendly_fire = b->friendly_fire;
    info.max_players = b->count + 1 > 4 ? b->count + 1 : 4;
#if FJ_SPLITSCREEN
    if (b->locals > 1 && b->count + b->locals > info.max_players)
        info.max_players = b->count + b->locals;
#endif
    info.update_tics = NET_UPDATE_TICS;
    info.skill = p_skill;
    info.respawn = b->respawn;
    net_tr = &nobody;
    if (!sv_start(net_tr, &info)) { /* (out of memory: the game goes on without them) */
        net_tr = NULL;
        return;
    }
    sv_say_hook = chat_add;
    chat_typing = false;
    net_role = NET_HOST;
    p_rules.friendly_fire = b->friendly_fire;
    p_rules.frag_limit = 0;
    p_rules.time_limit = 0;
    p_rules.respawn = (respawn_t)b->respawn;
    p_rules.respawn_tics = b->respawn_tics;
    snprintf(players[consoleplayer].name, sizeof players[consoleplayer].name, "%s", settings.net_name);
    players[consoleplayer].color = settings.net_color;
    players[consoleplayer].mo->translation = TR_PLAYER0 + settings.net_color % NUM_PLAYER_COLORS;
    playeringame[consoleplayer] = true;
    memcpy(p_team_cards, CONPLAYER->cards, sizeof p_team_cards);
#if FJ_SPLITSCREEN
    if (b->locals > 1) {
        split_add(b->locals);
        for (int i = 1; i < p_locals; i++)
            if (p_join_beside(i, CONPLAYER->mo))
                players[i].stats = b->local_stats[i];
    }
#endif
    bots_configure(b->count, (bot_skill_t)b->skill);
    bots_add(info.max_players);
    bots_level_start(); /* (which leaves them out if memory is short) */
    int n = 0;
    for (int i = 1; i < MAXPLAYERS; i++)
        if (playeringame[i] && players[i].bot && n < b->count) {
            if (p_join_beside(i, CONPLAYER->mo))
                players[i].stats = b->stats[n];
            n++;
        }
    char map[32];
    map_path(level, map, sizeof map);
    sv_level_changed(map);
}

/* In a game with a cheat in it, everybody in it is marked, not only who typed it. */
static void spread_cheat_mark(void)
{
    if (net_role != NET_HOST || !game_cheated)
        return;
    for (int i = 0; i < MAXPLAYERS; i++)
        if (playeringame[i]) {
            players[i].stats.cheated = true;
            players[i].stats.score = 0;
        }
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
    cl_set_files_hook(take_host_files);
    if (!guest_start(net_tr, &addr, settings.net_name, settings.net_color, guest_load_level)) {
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
    if (game_has_others())
        return; /* (not while others are playing) */
    end_net(); /* (a game with bots: the saved one brings its own, if it had any) */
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
    mods_note_memory(have);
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
        (modrules_load(), 0) || /* (before the levels: it says how many) */
        (list_arenas(), 0) ||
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
    /* The old language's strings are gone: forget what points at them. */
    for (int i = 0; i < MAXPLAYERS; i++)
        players[i].message = NULL;
    title_note = shot_note = NULL;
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
    ach_flush();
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
    if (input_down(IN_PAD + PAD_X) || /* clears a binding */
        (input_pad_style() == PAD_STYLE_GAMECUBE && input_down(IN_PAD + PAD_LB)))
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
int game_stick(int v)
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
    forward -= game_stick(move_y) * forwardmove[1] / PAD_AXIS_MAX;
    if (pad->two_sticks)
        cmd->side += game_stick(move_x) * sidemove[1] / PAD_AXIS_MAX;
    cmd->turn -= game_stick(look_x) * (settings.pad_sensitivity * 256) / PAD_AXIS_MAX;
    if (pad->two_sticks) {
        int look = game_stick(look_y) * (LOOK_KEY_STEP * settings.pad_look / 5) / PAD_AXIS_MAX;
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
    if (settings.motion_aim) { /* as the mouse, at the pad's sensitivity */
        int dx, dy;
        plat_motion(&dx, &dy);
        cmd->turn -= dx * settings.pad_sensitivity * 4;
        cmd->look += (settings.pad_invert ? dy : -dy) * settings.pad_sensitivity * 25;
    }
    if (settings.touch_controls) {
        int dx, dy;
        input_touch(&dx, &dy);
        cmd->turn -= dx * settings.pad_sensitivity * 4;
        cmd->look += (settings.pad_invert ? dy : -dy) * settings.pad_sensitivity * 25;
    }
    plat_pad_light(settings.pad_light && CONPLAYER->mo ? (CONPLAYER->mo->health > 0 ? CONPLAYER->mo->health : 0) : -1);
    cmd->weapon = WP_NONE;
    if (action_pressed(ACT_NEXT_WEAPON))
        cmd->weapon = p_cycle_weapon(CONPLAYER, 1);
    if (action_pressed(ACT_PREV_WEAPON))
        cmd->weapon = p_cycle_weapon(CONPLAYER, -1);
    for (int w = 0; w < NUMWEAPONS && ACT_WEAPON1 + w <= ACT_WEAPON6; w++)
        if (action_pressed((action_t)(ACT_WEAPON1 + w)))
            cmd->weapon = (weapontype_t)w;
}

/* A level was finished: what that unlocks. The counts are p_level_counts' and the like. */
static void level_achievements(int k, int tk, int f, int tf, int s, int ts, int seconds)
{
    static const struct { int level; ach_t a; } reached[] = {
        { 1, ACH_LEVEL1 }, { 8, ACH_LEVEL8 }, { 16, ACH_LEVEL16 }, { 24, ACH_LEVEL24 }, { NUM_LEVELS, ACH_LEVEL32 },
    };
    for (size_t i = 0; i < sizeof reached / sizeof reached[0]; i++)
        if (level == reached[i].level)
            ach_unlock(reached[i].a);
    if (level == NUM_LEVELS && p_skill == SKILL_HARD)
        ach_unlock(ACH_HARD_GAME);
    if (s == ts)
        ach_level_secrets(level);
    if (ts && s == ts)
        ach_unlock(ACH_SECRETS);
    if (tf && f == tf)
        ach_unlock(ACH_TREASURE);
    if (tk && k == tk && f == tf && s == ts)
        ach_unlock(ACH_PERFECT);
    if (seconds < 60)
        ach_unlock(ACH_QUICK);
    bool ours = net_role == NET_OFF; /* nobody else played: what was watched is this machine's */
#if FJ_SPLITSCREEN
    ours = ours || (p_locals > 1 && p_num_players() == p_locals);
#endif
    if (ours) {
        const unsigned seen = ach_level_flags();
        if (k >= 10 && !(seen & ACHF_SHOT))
            ach_unlock(ACH_KNIFE);
        if (k >= 10 && !(seen & ACHF_HURT))
            ach_unlock(ACH_UNHURT);
        if (p_skill == SKILL_HARD && !(seen & ACHF_RETRY))
            ach_unlock(ACH_HARD_FIRST);
    }
    if (net_role != NET_OFF && p_num_players() > 1)
        ach_unlock(ACH_COOP);
    ach_flush();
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
    spread_cheat_mark();
}

void game_cheat_jump(int to)
{
    if (to < 1 || to > num_levels || CONPLAYER->dead || exit_timer || !cheats_allowed())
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
   nothing does while playing on most pads (with one stick it walks back), then
   8 presses: ordinary play all but never types one by accident. The level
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
        int button = buttons[b].button;
        bool gc = input_pad_style() == PAD_STYLE_GAMECUBE; /* (its X and Y are LB and BACK in play) */
        if (!input_pressed(IN_PAD + button) &&
            !(gc && button == PAD_X && input_pressed(IN_PAD + PAD_LB)) &&
            !(gc && button == PAD_Y && input_pressed(IN_PAD + PAD_BACK)))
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
            if (to >= 1 && to <= num_levels && !CONPLAYER->dead && !exit_timer) {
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

void net_lost(const char *why)
{
    static char note[96]; /* (why may point into the client, which guest_stop frees) */
    if (why) {
        snprintf(note, sizeof note, "%s", why);
        why = note;
    }
    net_left = true;
    if (getenv("FJ_NET_QUIT"))
        fprintf(stderr, "NETRESULT lost: %s\n", why ? why : "-");
    end_net(); /* (the level goes when the screen has faded out) */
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

/* Why the host's side ended the game, in the player's language (it comes in English). */
static const char *say_why(const char *why)
{
    static const struct { const char *english; text_id id; } known[] = {
        { "No answer from the host", TXT_JOIN_NO_ANSWER }, { "Lost contact with the host", TXT_JOIN_LOST },
        { "other version of the game", TXT_JOIN_VERSION }, { "kicked by the host", TXT_JOIN_KICKED },
        { "wrong password", TXT_JOIN_PASSWORD }, { "game is full", TXT_JOIN_FULL },
        { "bad challenge", TXT_JOIN_DISCONNECTED },
    };
    if (!why[0])
        return T(TXT_JOIN_DISCONNECTED);
    for (size_t i = 0; i < sizeof known / sizeof known[0]; i++)
        if (strcmp(why, known[i].english) == 0)
            return T(known[i].id);
    return why; /* (a level that would not load: as it says) */
}

/* A guest goes where the host is between levels: the level's figures, a page of the story, the ending. */
static void follow_host(void)
{
    const net_client_t *cl = guest_client();
    if (!cl || !cl->screen || scene == (scene_id)cl->screen || menu_active() || leaving)
        return;
    level = cl->screen_level;
    inter_kills = cl->screen_kills;
    inter_treasure = cl->screen_treasure;
    inter_secrets = cl->screen_secrets;
    inter_record = false;
    carried = CONPLAYER->stats;
    guest_level_gone();
    enter_scene((scene_id)cl->screen);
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
        const char *raw = cl ? cl->reject : "";
        const char *why = say_why(raw);
        static char hint[96];
        if (net_tr && net_tr->name[0] == 's' && strncmp(raw, "No answer", 9) == 0) { /* a cable: the speeds may differ */
            snprintf(hint, sizeof hint, T(TXT_JOIN_CABLE), why);
            why = hint;
        }
        net_lost(why);
        return;
    }
    if (guest_playing())
        hud_tick(CONPLAYER);
    follow_host();
}

/* --- chat: T, a line, Enter --- */

#define KEY_CHAT   0x14
char chat_buf[NET_SAY_LEN + 1];
static textpad_t chat_pad; /* without a keyboard */

/* Runs each tic of a network game; true while a line is being typed (the player stands still). */
/* What the host has passed on of what was said. */
static void take_says(void)
{
    int slot;
    char said[NET_SAY_LEN + 1];
    while (net_role == NET_GUEST && guest_take_say(&slot, said, sizeof said))
        chat_add(slot, said);
}

static bool update_chat(void)
{
    take_says();
    if (!chat_typing) {
        /* T; with no keyboard, the d-pad's down (a button on a touch screen) */
        /* (with one stick the d-pad walks: the chat is on the map, the left button) */
        bool pad_chat = plat_pad_one_stick() ? am_active() && input_pressed(IN_PAD + (FJ_PAD_A_ON_RIGHT ? PAD_Y : PAD_X))
                                             : input_pressed(IN_PAD + PAD_DOWN);
        if ((keys_pressed[KEY_CHAT] && plat_has_keyboard()) || (!plat_has_keyboard() && pad_chat)) {
            if (plat_pad_one_stick() && am_active())
                am_close();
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

static void draw_messages(int y)
{
    int line = font_line_height(FONT_SMALL);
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

/* One tic of a level being played. `in_menu`: the menu is up over a game with others, which goes on without
   this player's hand on it; so it does while the map is up or a line is being typed. */
static void update_play(bool in_menu)
{
    spread_cheat_mark();
    if (in_menu)
        take_says();
    if (am_active() && CONPLAYER->dead) /* (only with others is there a death with the map up) */
        am_close();
    bool typing = net_role != NET_OFF && !in_menu && update_chat();
    bool away = in_menu || typing || am_active(); /* the player stands still, and no key is the game's */
    if (net_role == NET_GUEST) {
        update_guest(away);
        return;
    }
    if (!away) {
        if (keys_pressed[KEY_F1 + 5]) { /* F6: quick save */
            if (game_can_save()) {
                menu_quick_save();
                return;
            }
            CONPLAYER->message = T(TXT_QUICK_NO_SAVE);
            CONPLAYER->message_tics = 2 * GAME_TICK_HZ;
        }
        if (keys_pressed[KEY_F1 + 8] && !game_has_others()) { /* F9: quick load */
            if (menu_quick_load())
                return;
            CONPLAYER->message = T(TXT_QUICK_NO_SLOT);
            CONPLAYER->message_tics = 2 * GAME_TICK_HZ;
        }
        if (!CONPLAYER->dead && !exit_timer)
            check_cheats();
        if (keys_pressed[KEY_F1 + 4] && !settings.hardware) { /* F5 */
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
    }

    ticcmd_t cmd;
    if (away) {
        memset(&cmd, 0, sizeof cmd);
        cmd.weapon = WP_NONE;
    } else {
        build_ticcmd(&cmd);
    }
#if FJ_SPLITSCREEN
    if (net_role == NET_HOST)
        split_tick(away || exit_timer != 0);
#endif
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
                dm_map = dm_map % dm_map_count() + 1; /* and the next arena */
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
            level_achievements(k, tk, f, tf, s, ts, run.seconds);
            if (net_role == NET_HOST)
                p_remember_players();
            carried = CONPLAYER->stats;
            /* A weapon being switched to counts as the one in hand. */
            if (CONPLAYER->pendingweapon != WP_NONE)
                carried.readyweapon = CONPLAYER->pendingweapon;
            leave_to(level >= num_levels ? SCENE_WIN : SCENE_INTERMISSION);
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
            else {
                next_level = level;
                died = true;
            }
            leave_to(SCENE_PLAY);
        }
        return;
    }
    if (net_role == NET_HOST && p_rules.deathmatch) {
        int leader;
        if (p_match_status(&leader) != 0) {
            static char won[96];
            snprintf(won, sizeof won, T(TXT_MATCH_WINNER), leader >= 0 ? players[leader].name : "-");
            if (leader >= 0 && split_is_local(&players[leader]) && p_num_players() > 1) {
                ach_unlock(ACH_DEATHMATCH);
                if (bots_configured() > 0 && bots_configured_skill() == BOT_HARD)
                    ach_unlock(ACH_DM_BOTS);
            }
            CONPLAYER->message = won;
            CONPLAYER->message_tics = MATCH_END_TICS;
            exit_timer = 1;
            match_leader = leader;
        }
        return; /* (a deathmatch is not left by the map's exit) */
    }
    if (level_exited) {
        for (int i = 0; i < MAXPLAYERS; i++) /* (a host's guests are told too) */
            if (playeringame[i]) {
                players[i].message = T(TXT_LEVEL_DONE);
                players[i].message_tics = 2 * GAME_TICK_HZ;
            }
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
                    guest_client()->slot, guest_playing(), fr, corr, (unsigned)leveltime, CONPLAYER->mo ? (int)(CONPLAYER->mo->x >> 16) : -1,
                    CONPLAYER->mo ? (int)(CONPLAYER->mo->y >> 16) : -1);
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
    /* The mouse is the game's only while playing, the map included (its wheel zooms; a released mouse's
       wheel isn't heard): menus let the pointer go. */
    plat_mouse_capture(menu_capturing() || /* a mouse button may be bound */
                       (settings.mouse && scene == SCENE_PLAY && !menu_active()));
    plat_touch_layout(scene == SCENE_PLAY && !menu_active() && !am_active() && !CONPLAYER->dead &&
                              !menu_capturing() && !chat_typing
                          ? (net_role != NET_OFF ? TOUCH_PLAY_NET : TOUCH_PLAY)
                          : TOUCH_MENU);
    read_keys();
    if (net_role == NET_HOST)
        upnp_tick();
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
#if FJ_SPLITSCREEN
    /* The others of a split screen: their START pauses and goes on, and one without a pad is asked for. */
    split_poll();
    if (scene == SCENE_PLAY && p_locals > 1) {
        static int asked_for;
        const int lost = split_lost();
        if (split_pause_hit()) {
            if (menu_active())
                menu_close();
            else
                menu_open();
        } else if (!lost) {
            asked_for = 0;
        } else if (lost != asked_for && !menu_active() && !leaving) {
            menu_open_pad_lost(lost);
            asked_for = lost;
        }
    }
#endif
    /* Looked away (another window, the controller pulled out): alone, the game waits in the menu. */
    if (plat_take_attention_lost() && scene == SCENE_PLAY && !menu_active() && !am_active() && !game_has_others() &&
        !CONPLAYER->dead && !exit_timer)
        menu_open();

    if (menu_active()) {
        /* The game waits while the menu is up (with other people it goes on: they cannot wait). */
        if (game_has_others() && scene == SCENE_PLAY) {
            messages_tick();
            update_play(true);
        } else if (net_role == NET_HOST) {
            sv_idle();
        } else if (net_role == NET_GUEST && scene != SCENE_TITLE) {
            update_guest(true);
        }
        menu_update(keys_pressed, keys_down);
        return true;
    }
    if (net_role == NET_HOST && scene != SCENE_PLAY)
        sv_idle();
    if (net_role == NET_GUEST && scene != SCENE_PLAY && scene != SCENE_TITLE) {
        /* The host moves on, not the guest. */
        if (keys_pressed[KEY_ESCAPE])
            menu_open();
        else
            update_guest(true);
        return true;
    }
    if (scene == SCENE_PLAY && (!am_active() || game_has_others()))
        messages_tick();
    switch (scene) {
    case SCENE_TITLE:
        if (keys_pressed[KEY_ESCAPE] || confirm_pressed())
            menu_open();
        break;
    case SCENE_PLAY:
#if FJ_SPLITSCREEN
        am_tick(am_active() || split_map_any());
#else
        am_tick(am_active());
#endif
        if (am_active()) {
            /* The map: alone (bots or not) the game waits; with other people it goes on. */
            if (!chat_typing) { /* (its letters are the chat's) */
                if (action_pressed(ACT_MAP))
                    am_close();
                else
                    am_update(keys_pressed, keys_down);
            }
            if (game_has_others())
                update_play(false);
            else if (net_role == NET_HOST)
                sv_idle(); /* (someone may join meanwhile) */
        } else if (keys_pressed[KEY_ESCAPE]) {
            menu_open();
#if FJ_SPLITSCREEN
        } else if (p_locals > 1 && action_pressed(ACT_MAP) && !chat_typing) {
            split_map_toggle(consoleplayer);
            update_play(false);
#endif
        } else if (action_pressed(ACT_MAP) && !CONPLAYER->dead && !exit_timer) {
            am_open();
        } else {
            update_play(false);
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

/* What a guest does to load the level the host names. */
const char *guest_load_level(const char *map)
{
    scene = SCENE_PLAY;
    leaving = false;
    fade = FADE_TICKS;
    drop_pictures(SCENE_PLAY);
    const char *err = p_setup_level(map, NULL);
    int n;
    if (!err && net_is_dm() && arena_of(map)) {
        dm_map = arena_of(map);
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
    if (net_role == NET_GUEST) { /* (nothing to press: the host moves on) */
        font_draw_centered(FONT_SMALL, y, T(TXT_NET_WAIT_HOST), TINT_GRAY);
        return;
    }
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
    int bad_mods;
    const char *bad_mod = pak_warning(&bad_mods);
    if (bad_mod && !menu_active()) {
        char line[160];
        if (bad_mods > 1)
            snprintf(line, sizeof line, "%s +%d", bad_mod, bad_mods - 1);
        else
            snprintf(line, sizeof line, "%s", bad_mod);
        font_draw_centered(FONT_SMALL, 148, T(TXT_MOD_NOT_USED), TINT_RED);
        font_draw_centered(FONT_SMALL, 158, line, TINT_RED);
    } else if (mods_short_of_memory() && !menu_active()) {
        font_draw_centered(FONT_SMALL, 158, T(TXT_MODS_MEMORY), TINT_RED);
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
    for (int i = 0, a; i < 2 && (a = ach_peek(i)) >= 0; i++) { /* what finishing it unlocked */
        snprintf(buf, sizeof buf, T(TXT_ACH_UNLOCKED), T((text_id)(TXT_ACH_LEVEL1_NAME + 2 * a)));
        font_draw_centered(FONT_SMALL, 4 + 10 * i, buf, TINT_GOLD);
    }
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
    return level_exit_to > 0 && level_exit_to <= num_levels ? level_exit_to : level + 1;
}

static void draw_win(void)
{
    char text[4096], buf[64];
    snprintf(buf, sizeof buf, T(TXT_WIN_CLEARED), num_levels);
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
    /* Floors that hurt (lava) glow: more the worse they are, up to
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
static void draw_hurt_sides(int hurt_view)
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
        if (!p_hurt_tics[hurt_view][side])
            continue;
        if (!found) {
            red = (uint8_t)nearest_color(game_palette, (gfx_color){ 255, 24, 8 });
            found = true;
        }
        const int tics = p_hurt_tics[hurt_view][side];
        int fade = tics > 12 ? 16 : 1 + 15 * tics / 12; /* 1..16 */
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

#if FJ_SPLITSCREEN
/* Whether the screen is shared now (the map takes the whole of it). */
static bool split_shown(void)
{
    return p_locals > 1 && scene == SCENE_PLAY && !am_active() && CONPLAYER->mo;
}

/* The views are drawn one at a time into this, and copied to their places. */
static uint8_t *view_buffer;
static size_t view_buffer_size;

static bool need_view_buffer(void)
{
    const size_t need = (size_t)gfx_width * (size_t)gfx_height;
    if (need > view_buffer_size) {
        uint8_t *b = realloc(view_buffer, need);
        if (!b)
            return false;
        view_buffer = b;
        view_buffer_size = need;
    }
    return true;
}

/* How red a player's view is: hurt, or berserk. 0 to 255. */
static int red_of(const player_t *pl)
{
    int red = pl->damagecount > 0 ? (pl->damagecount * 8 > 200 ? 200 : pl->damagecount * 8) : 0;
    if (!pl->dead && pl->berserktics > 0) {
        int tint = 44 * (pl->berserktics < 70 ? pl->berserktics : 70) / 70;
        if (tint > red)
            red = tint;
    }
    return red;
}

/* Reddens one view of a split screen: its own pixels, not the palette, which the others share.
   Eight strengths, worked out from the level's palette when it changes. */
static void redden_view(int red)
{
    static uint8_t table[8][256];
    static gfx_color made_for[256];
    static bool made;
    const int k = (red + 12) / 25 - 1;
    if (k < 0)
        return;
    if (!made || memcmp(made_for, game_palette, sizeof made_for) != 0) {
        for (int t = 0; t < 8; t++)
            for (int i = 0; i < 256; i++) {
                const int r = (t + 1) * 25;
                gfx_color c = game_palette[i];
                c.r = (uint8_t)(c.r + (255 - c.r) * r / 256);
                c.g = (uint8_t)(c.g * (256 - r) / 256);
                c.b = (uint8_t)(c.b * (256 - r) / 256);
                table[t][i] = (uint8_t)nearest_color(game_palette, c);
            }
        memcpy(made_for, game_palette, sizeof made_for);
        made = true;
    }
    const uint8_t *map = table[k > 7 ? 7 : k];
    uint8_t *p = gfx_framebuffer;
    for (int i = 0; i < gfx_width * r_view_h; i++)
        p[i] = map[p[i]];
}
#endif

/* The 3D view as the displayed player sees it, with the weapon and HUD over it. */
static void draw_world(bool split)
{
    const mobj_t *mo = VIEWPLAYER->mo;
    /* A muzzle flash lights the room up a little: more for the big guns. */
    static const int flash_light[NUMWEAPONS] = { 0, 1, 2, 1, 2, 2 };
    r_extralight = VIEWPLAYER->psp.flashtics > 0 ? flash_light[VIEWPLAYER->stats.readyweapon] : 0;
    light_glows(true);
    fixed_t shake_z, shake_look;
    p_fx_shake(split ? displayplayer : 0, &shake_z, &shake_look);
    r_look = VIEWPLAYER->pitch + shake_look;
    r_hide_clutter = settings.marks <= MARKS_LOW;
    r_hide_blood = !settings.blood;
    r_render_view(mo->x, mo->y, VIEWPLAYER->viewz + shake_z, mo->angle);
    if (view_shot[0])
        save_view_shot();
    draw_hurt_sides(split ? displayplayer : 0);
#if FJ_SPLITSCREEN
    if (split) {
        const bool map = split_map(displayplayer);
        if (map)
            am_draw_mini(game_palette); /* (over the view) */
        else
            hud_draw_view_weapon(VIEWPLAYER);
        if (!r_gpu_view || map) /* (the card tints its own view) */
            redden_view(red_of(VIEWPLAYER));
    }
#endif

    const int shown = settings.show_fps ? fps : -1;
#if FJ_SPLITSCREEN
    if (split)
        hud_draw_view(VIEWPLAYER, displayplayer == consoleplayer ? shown : -1);
    else
#endif
        hud_draw(VIEWPLAYER, shown); /* the weapon too, lit the same */
    light_glows(false);
}

/* What the whole game says, over the view or views. */
static void draw_notes(bool split)
{
    /* (split: each view has its own player's; these are the game's, under the top view's) */
    draw_messages(split ? 14 : 4);
    if (net_role != NET_OFF && net_time_left() >= 0) {
        char t[16];
        int secs = net_time_left() / GAME_TICK_HZ;
        snprintf(t, sizeof t, "%d:%02d", secs / 60, secs % 60);
        font_draw(FONT_SMALL, R_VIEW_W - font_width(FONT_SMALL, t) - 4, 2, t, secs < 30 ? TINT_RED : TINT_CHROME);
    }
    if (net_role != NET_OFF && !menu_active() &&
        (action_down(ACT_SCORES) || test_show_scores || (net_role == NET_GUEST ? guest_match_over() : exit_timer && p_rules.deathmatch)))
        draw_scoreboard();
}

/* What belongs in the middle of one player's view. */
static void draw_view_middle(void)
{
    if (VIEWPLAYER->dead && VIEWPLAYER->deadtics > DEATH_WAIT) {
        /* Time to start again: said in the middle of the view (the way
           the player died stays at the top). */
        /* With others, what brings one back is the host's rule. */
        int how = net_role == NET_HOST ? (int)p_rules.respawn
                : net_role == NET_GUEST && guest_client() ? guest_client()->info.respawn : -1;
        const char *again = T(how == RESPAWN_KEY ? TXT_DEATH_RESPAWN : how == RESPAWN_DELAY ? TXT_DEATH_SOON
                              : how == RESPAWN_LEVEL ? TXT_DEATH_OTHERS : TXT_DEATH);
        font_id f = padhint_width(FONT_MEDIUM, again) <= R_VIEW_W - 8 ? FONT_MEDIUM : FONT_SMALL;
        padicons_palette(gfx_palette);
        padhint_draw_centered(f, R_VIEW_H / 2 + font_cap_height(f) / 2, again, TINT_DEFAULT);
    }
    bool map = false;
#if FJ_SPLITSCREEN
    map = split_map(displayplayer);
#endif
    if (settings.crosshair != CROSSHAIR_OFF && !VIEWPLAYER->dead && !map)
        draw_crosshair();
}

static void draw_subtitle(void)
{
    const char *said = menu_active() ? NULL : frankie_subtitle();
    if (said) {
        gfx_ui_anchor(1, 2); /* just over the status bar */
        hud_subtitle(said, R_VIEW_H - 3);
        gfx_ui_anchor(1, 1);
    }
}

#if FJ_SPLITSCREEN
/* The quarter three players leave: how the level is going, and how each of them is doing. */
static void draw_split_stats(uint8_t black)
{
    const font_id f = FONT_SMALL;
    const int line = font_line_height(f) + 1;
    int k, tk, i, ti, tr, ttr, s, ts, y = 6;
    char buf[96];
    p_level_counts(&k, &tk, &i, &ti);
    p_treasure_counts(&tr, &ttr);
    p_secret_counts(&s, &ts);
    gfx_clear(black);
    gfx_ui_anchor(1, 1);
    snprintf(buf, sizeof buf, T(TXT_LEVEL_START), level, dm_map ? level_name : level_names[level - 1]);
    font_draw_centered(f, y, buf, TINT_GOLD);
    y += line + 4;
    const unsigned secs = leveltime / GAME_TICK_HZ;
    snprintf(buf, sizeof buf, T(TXT_MAP_TIME), (int)(secs / 60), (int)(secs % 60));
    font_draw(f, 40, y, buf, TINT_CHROME);
    y += line;
    if (!net_is_dm()) {
        snprintf(buf, sizeof buf, T(TXT_MAP_KILLS), k, tk);
        font_draw(f, 40, y, buf, TINT_CHROME);
        y += line;
        snprintf(buf, sizeof buf, "%s %d/%d", T(TXT_SCORES_SECRETS), s, ts);
        font_draw(f, 40, y, buf, TINT_CHROME);
        y += line;
        snprintf(buf, sizeof buf, "%s %d/%d", T(TXT_SCORES_TREASURE), tr, ttr);
        font_draw(f, 40, y, buf, TINT_CHROME);
        y += line;
    }
    y += 8;
    const char *first = T(net_is_dm() ? TXT_SCORE_FRAGS : TXT_SCORE_KILLS), *second = T(TXT_SCORE_DEATHS);
    font_draw(f, 220 - font_width(f, first), y, first, TINT_GRAY);
    font_draw(f, 300 - font_width(f, second), y, second, TINT_GRAY);
    y += line;
    int order[MAXPLAYERS], n = 0;
    for (int p = 0; p < MAXPLAYERS; p++)
        if (playeringame[p])
            order[n++] = p;
    qsort(order, (size_t)n, sizeof order[0], score_order);
    for (int r = 0; r < n; r++, y += line) {
        const player_t *p = &players[order[r]];
        const tint_id tint = p->dead ? TINT_RED : TINT_CHROME;
        font_draw(f, 20, y, p->name[0] ? p->name : "?", tint);
        snprintf(buf, sizeof buf, "%d", net_is_dm() ? p->frags : p->kills);
        font_draw(f, 220 - font_width(f, buf), y, buf, tint);
        snprintf(buf, sizeof buf, "%d", p->deaths);
        font_draw(f, 300 - font_width(f, buf), y, buf, tint);
    }
}
#endif

static void draw_play(void)
{
    fps_frames++;
    uint32_t now = plat_ticks_ms();
    if (now - fps_start >= 1000) {
        fps = (int)(fps_frames * 1000 / (now - fps_start));
        fps_frames = 0;
        fps_start = now;
    }
#if FJ_SPLITSCREEN
    if (split_shown() && need_view_buffer()) {
        const int was = displayplayer, sw = gfx_width, sh = gfx_height;
        uint8_t *screen = gfx_framebuffer;
        const uint8_t black = (uint8_t)nearest_color(game_palette, (gfx_color){ 0, 0, 0 });
        memset(screen, black, (size_t)sw * sh); /* (a quarter nobody has) */
        for (int i = 0; i < p_locals; i++) {
            if (!players[i].mo)
                continue;
            int x, y, w, h;
            split_view(i, p_locals, settings.split_side, sw, sh, &x, &y, &w, &h);
            p_set_display_player(i); /* (everybody else is drawn) */
            r_split = (r_split_t){ true, i, x, y, sw, sh };
            gfx_tint_red = red_of(&players[i]); /* (what a hardware renderer tints this view by) */
            gfx_view_begin(view_buffer, w, h);
            r_init_draw(); /* (the renderer draws into it) */
            draw_world(true);
            input_hint_style(i ? split_pad_style(i) : 0); /* (players 2 to 4 hold pads) */
            draw_view_middle();
            input_hint_style(0);
            if (players[i].message && players[i].message_tics > 0) {
                gfx_ui_anchor(1, 0); /* top of their view */
                font_draw_centered(FONT_SMALL, 2, players[i].message, TINT_DEFAULT);
                gfx_ui_anchor(1, 1);
            }
            gfx_view_end();
            for (int row = 0; row < h; row++)
                memcpy(screen + (size_t)(y + row) * sw + x, view_buffer + (size_t)row * w, (size_t)w);
        }
        if (p_locals == 3) {
            const int w = sw / 2, h = sh / 2;
            gfx_view_begin(view_buffer, w, h);
            draw_split_stats(black);
            gfx_view_end();
            for (int row = 0; row < h; row++)
                memcpy(screen + (size_t)(h + row) * sw + w, view_buffer + (size_t)row * w, (size_t)w);
        }
        r_init_draw();
        p_set_display_player(was);
        gfx_tint_red = 0;
        if (r_gpu_view) /* the page is put together: the key colour shows the views */
            gfx_key_over(sh, GPU_KEY_COLOR);
        /* the lines between them */
        if (p_locals > 2 || !settings.split_side)
            gfx_fill_screen(0, sh / 2 - 1, sw, 2, black);
        if (p_locals > 2 || settings.split_side)
            gfx_fill_screen(sw / 2 - 1, 0, 2, sh, black);
        draw_notes(true);
        draw_subtitle();
        return;
    }
#endif
    draw_world(false);
    draw_notes(false);
    draw_view_middle();
    draw_subtitle();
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
    int vw = gfx_width;
#if FJ_SPLITSCREEN
    if (split_shown()) {
        int x, y;
        split_view(0, p_locals, settings.split_side, gfx_width, gfx_height, &x, &y, &vw, &vh);
    }
#endif
    /* A new framebuffer, even of the view's size, needs the view set up
       again: it draws through pointers into it. */
    if ((r_view_w != vw || r_view_h != vh || gfx_framebuffer != fb) &&
        !r_set_view(vw, vh)) {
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
    r_split.on = false;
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
        /* (no thing of the player's: a join that has just failed, fading out with no level loaded) */
        if ((net_role == NET_GUEST && !guest_playing()) || !CONPLAYER->mo)
        {
            gfx_clear(black); /* between levels, or not in yet */
            const net_client_t *cl = net_role == NET_GUEST ? guest_client() : NULL;
            if (cl && cl->state == CL_FETCHING) {
                char line[96];
                snprintf(line, sizeof line, "%s %d%%", T(TXT_NET_DOWNLOAD),
                         cl->files_size ? (int)((uint64_t)cl->files_got * 100 / cl->files_size) : 0);
                font_draw_centered(FONT_MEDIUM, 96, line, TINT_GRAY);
            } else {
                font_draw_centered(FONT_MEDIUM, 96, T(TXT_NET_WAIT_HOST), TINT_GRAY);
            }
        }
        else if (am_active()) {
            am_draw(game_palette, level, dm_map ? level_name : level_names[level - 1]);
            if (net_role != NET_OFF)
                draw_messages(24); /* under the map's heading */
            if (plat_pad_one_stick() && net_role != NET_OFF && input_down(IN_PAD + PAD_A))
                draw_scoreboard();
        } else {
            draw_play();
            if (net_role == NET_GUEST && guest_waiting())
                font_draw_centered(FONT_MEDIUM, 60, T(TXT_NET_WAIT_HOST), TINT_GOLD);
        }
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
    bool whole = true;
#if FJ_SPLITSCREEN
    whole = !split_shown(); /* (split: each view is reddened on its own) */
#endif
    if (whole && scene == SCENE_PLAY && !menu_fullscreen() && (!am_active() || net_role != NET_OFF) && VIEWPLAYER->damagecount > 0)
        red = VIEWPLAYER->damagecount * 8 > 200 ? 200 : VIEWPLAYER->damagecount * 8;
    /* Berserk: the whole picture a little red, fading in the last seconds. */
    if (whole && scene == SCENE_PLAY && !menu_fullscreen() && !am_active() && !VIEWPLAYER->dead &&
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

