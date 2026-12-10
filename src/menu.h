#ifndef FJ_MENU_H
#define FJ_MENU_H

/*
 * The menus, Doom style: a list of big items with a skull for a cursor,
 * drawn over whatever is showing (the title, or the game, which waits).
 *
 *   main     resume (in a game), new game, load, save, options, help,
 *            story, quit
 *   load     six slots; save: the same, then the slot's name is typed
 *   options  video setup (resolution, HUD scaling, detail, full screen,
 *            show FPS), sound setup (music device and volume, sound effects
 *            on or off, their volume, how many at once, mixing rate,
 *            stereo), controls (always run, mouse, mouse look,
 *            sensitivity, invert, crosshair) and language
 *   help, story   a page of text that scrolls (text/help.txt and
 *            text/story.txt, translatable)
 *   high scores   the best of each level (scores.h), on an arcade monitor
 *
 * The menu calls back into the game (game.c) for what it can't do itself.
 */

#include <stdbool.h>
#include <stddef.h>

#include "gfx.h"

#define SAVE_SLOTS 6
#define AUTO_SLOT  (-1) /* the hidden save made on entering a level */

const char *menu_init(void);
void menu_shutdown(void);
/* Reloads the Help and Story texts, after a change of language. */
void menu_reload_texts(void);

void menu_open(void);
void menu_close(void);
/* F6 and F9, like Doom: the quick save slot is the one last saved to or
   loaded from; saving or loading it asks first. With no slot yet, F6 shows
   the slots to pick one and F9 returns false. */
void menu_quick_save(void);
bool menu_quick_load(void);
bool menu_active(void);
/* A page of text or the high scores are up: they cover the whole screen,
   in menu_palette(). */
bool menu_fullscreen(void);
/* The palette of that screen: the high scores have their picture's own,
   the rest use `game`. */
const gfx_color *menu_palette(const gfx_color *game);
/* One tic of input: keys pressed this tic and keys held. */
void menu_update(const bool *pressed, const bool *down);
/* Draws the menu over the screen, which shows `palette`. */
void menu_draw(const gfx_color *palette);
/* The character a key types (scan code set 1, US layout, capitals), or 0. */
char key_char(int key, bool shift);

/* --- implemented by the game ---------------------------------------------------- */

/* A level is being played (resume makes sense), and it can be saved now. */
bool game_in_level(void);
bool game_can_save(void);
/* The current level's name, the suggested name of a save. */
const char *game_level_name(void);
/* The name of level n (1..NUM_LEVELS). */
const char *game_level_title(int n);
/* File of a save slot (0..SAVE_SLOTS-1, or AUTO_SLOT). */
void game_save_path(int slot, char *buf, size_t size);
/* Starts a new game at this difficulty (skill_t, play.h). */
void game_new_game(int skill);
void game_load(int slot);
/* Saves to the slot; shows "game saved" or the failure. */
void game_save(int slot, const char *description);
void game_quit(void);

#define MOUSE_SENSITIVITY_MAX 10

/* Settings, kept in a file by the game. */
typedef struct {
    int detail;        /* DETAIL_HIGH .. DETAIL_POTATO */
    bool always_run;
    bool show_fps;
    bool fullscreen;
    int music_device;  /* music_device (music.h) */
    int music_volume;  /* 0..MUSIC_VOLUME_MAX */
    bool sound_on;     /* sound effects */
    int sound_volume;  /* 0..SOUND_VOLUME_MAX */
    int sound_channels; /* sounds at once, 1..SOUND_CHANNELS_MAX */
    int sound_rate;    /* mixing rate: one of sound_rates (sound.h) */
    bool sound_stereo;
    bool frankie;      /* Frankie's spoken remarks */
    int resolution;    /* resolution_t (platform.h) */
    int hud_scale;     /* UI_SCALE_* (gfx.h) */
    bool mouse;        /* turn and shoot with the mouse */
    bool mouse_look;   /* and look up and down with it */
    int mouse_sensitivity; /* 1..MOUSE_SENSITIVITY_MAX */
    bool mouse_invert; /* mouse forward looks down */
    bool crosshair;
    char language[8];  /* chosen in the options; "" = the system's */
} settings_t;
extern settings_t settings;
/* Applies the settings and writes them to the file. */
void game_apply_settings(void);
/* Switches to a language (lang_code_at): texts, pictures, everything. */
void game_set_language(const char *code);
/* While a new resolution waits to be confirmed, the file keeps `res`
   instead (-1: no longer). */
void game_resolution_on_trial(int res);

#endif
