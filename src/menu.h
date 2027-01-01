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
 *            show FPS, field of view, gamma, v-sync, frame cap), sound
 *            setup (music device and volume, sound effects on or off, their
 *            volume, how many at once, mixing rate, stereo, Frankie's
 *            voice and subtitles), controls (key bindings, always run,
 *            mouse, gamepad), game (auto-aim, auto-switch, crosshair,
 *            blood) and language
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
#if FJ_SPLITSCREEN
void menu_test_split(bool join); /* (for the tests) */
/* The pad of a player of a split screen is gone: says so until another is theirs. */
void menu_open_pad_lost(int player);
#endif
/* Tests (pictures of the pages): puts the menu on the multiplayer page with the password row picked
   (0), the password being typed (1), or the list of guests to kick (2). */
void menu_test_page(int which);
void menu_close(void);
/* F6 and F9, like Doom: the quick save slot is the one last saved to or
   loaded from; saving or loading it asks first. With no slot yet, F6 shows
   the slots to pick one and F9 returns false. */
void menu_quick_save(void);
bool menu_quick_load(void);
bool menu_active(void);
/* The level cheat: pauses the game and shows a list of the levels to go to. */
void menu_open_level_select(void);
/* The key bindings are waiting for a key or button to be pressed. */
bool menu_capturing(void);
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
int game_level_number(void); /* 0 when not playing */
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
/* The level cheat's choice: goes to level n (1..NUM_LEVELS), keeping what the player has,
   and marks the game as cheated. */
void game_cheat_jump(int n);

#define MOUSE_SENSITIVITY_MAX 10
#define GAMMA_MAX 4
#define FOV_MIN   60
#define FOV_MAX   110
#define FOV_STEP  5
enum { CROSSHAIR_OFF, CROSSHAIR_CROSS, CROSSHAIR_DOT, CROSSHAIR_RING, CROSSHAIR_X, NUM_CROSSHAIRS };
#define NUM_CROSSHAIR_COLORS 5

#define PAD_DEADZONE_MAX 8

/* Settings, kept in a file by the game. */
typedef struct {
    int detail;        /* DETAIL_HIGH .. DETAIL_POTATO */
    bool always_run;
    bool show_fps;
    bool map_hints;    /* marks on the map for switches, cards, teleporters... */
    bool fullscreen;
    int music_device;  /* music_device (music.h) */
    int music_volume;  /* 0..MUSIC_VOLUME_MAX */
    bool sound_on;     /* sound effects */
    int sound_device;  /* the platform's number for it, 0 = the best found */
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
    int crosshair;     /* CROSSHAIR_*: its shape, or off */
    int crosshair_color; /* an index into the colours the options offer */
    bool auto_aim;     /* shots find their height by themselves */
    bool auto_switch;  /* to a weapon just picked up */
    bool blood;
    bool net_upnp;     /* a host asks the router to let the internet in (UPnP) */
    int net_com;       /* DOS: 0 plays over IPX, 1..4 over a cable on that COM port */
    int net_baud;      /* DOS cable: the speed (0: the best the port has; both PCs must use the same: -baud N) */
    int net_color;     /* of the 16 uniform colours */
    char net_name[16]; /* the name in a network game (capitals: the small font has no others) */
    char net_host[48]; /* the address last joined */
    char net_password[13]; /* the game's password: asked of guests when hosting, sent when joining (empty: none) */
    int marks;         /* MARKS_* (marks.h): bullet holes and the like */
    int gamma;         /* 0 (none) .. GAMMA_MAX: brighter */
    int fov;           /* field of view, degrees: FOV_MIN..FOV_MAX */
    bool wall_textures;  /* off: walls in one colour each, but doors, lifts and switches */
    bool floor_textures; /* off: floors and ceilings in one colour each, faster */
    bool vsync;
    int tv_mode;       /* consoles: 0 as the console starts, 1 50 Hz, 2 60 Hz (plat_set_tv_mode) */
    bool hardware;     /* the 3D view drawn by the graphics card (gpu.h) */
    char gpu_api[24];  /* ... through this graphics API ("vulkan", "direct3d12", "metal"); empty: the best */
    bool kbd_mouse;    /* the consoles: use a USB keyboard and mouse */
    bool touch_controls; /* 3DS, Vita: aim and tap on the touch screen */
    bool pad_light;      /* PS4: the pad's light shows the health */
    bool motion_aim;   /* aim with the gyroscope, or the Wii Remote's pointer */
    bool smooth_textures; /* the consoles' renderers: textures smoothed */
    int textures;      /* ... textures sampled crisp (0), balanced (1) or smooth (2) */
    bool mipmaps;      /* ... mipmaps */
    bool effects;      /* ... ambient occlusion, glow, vignette */
    bool antialias;    /* ... smoothed polygon edges */
    bool motion_blur;  /* ... a smear along quick turns */
    bool stereo3d;     /* ... the 3DS's depth slider followed: two pictures, one for each eye */
    int fps_cap;       /* frames a second at most; 0: no limit */
    int voice_volume;  /* Frankie's, 0..SOUND_VOLUME_MAX */
    bool subtitles;    /* what he says, written too */
    bool gamepad;      /* read a gamepad or joystick */
    int pad_sensitivity; /* how fast its stick turns, 1..MOUSE_SENSITIVITY_MAX */
    bool rumble;       /* it shakes, if it can */
    int pad_look;      /* how fast its stick looks up and down, 1..MOUSE_SENSITIVITY_MAX */
    bool pad_invert;   /* pushing the stick up looks down */
    bool split_side;   /* split screen for two: side by side, not one above the other */
    bool pad_swap;     /* the right stick moves, the left one looks */
    int pad_deadzone;  /* how far a stick moves before it counts, 1..PAD_DEADZONE_MAX
                          twentieths of its travel */
    char language[8];  /* chosen in the options; "" = the system's */
} settings_t;
extern settings_t settings;
/* Applies the settings and writes them to the file. */
void game_apply_settings(void);
/* Puts the diskette on the screen, before something that stops the game for a moment. */
void game_show_busy(void);
/* Switches to a language (lang_code_at): texts, pictures, everything. */
void game_set_language(const char *code);
/* While a new resolution waits to be confirmed, the file keeps `res`
   instead (-1: no longer). */
void game_resolution_on_trial(int res);
/* The same for a new TV mode. */
void game_tv_mode_on_trial(int mode);

#endif
