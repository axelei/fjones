#ifndef FJ_PLATFORM_H
#define FJ_PLATFORM_H

/*
 * Everything the game needs from the host. Implemented once per backend:
 * platform/plat_sdl3.c (Windows, Linux, macOS) and platform/plat_dos.c (DJGPP).
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "gfx.h"
#include "platform/caps.h"

/* Key codes are PC keyboard scancodes (set 1), so the DOS backend can use
   them directly. Extended keys (arrows) share codes with the numeric keypad. */
enum {
    KEY_ESCAPE = 0x01,
    KEY_1      = 0x02, /* 1..9, 0 are consecutive */
    KEY_MINUS  = 0x0C,
    KEY_EQUALS = 0x0D, /* = + on US keyboards */
    KEY_BACKSPACE = 0x0E,
    KEY_TAB    = 0x0F,
    KEY_W      = 0x11,
    KEY_E      = 0x12,
    KEY_RBRACKET = 0x1B, /* + on Spanish keyboards */
    KEY_ENTER  = 0x1C,
    KEY_CTRL   = 0x1D,
    KEY_A      = 0x1E,
    KEY_S      = 0x1F,
    KEY_D      = 0x20,
    KEY_F      = 0x21,
    KEY_C      = 0x2E,
    KEY_M      = 0x32,
    KEY_LSHIFT = 0x2A,
    KEY_COMMA  = 0x33,
    KEY_PERIOD = 0x34,
    KEY_SLASH  = 0x35, /* - on Spanish keyboards */
    KEY_RSHIFT = 0x36,
    KEY_ALT    = 0x38,
    KEY_SPACE  = 0x39,
    KEY_CAPSLOCK = 0x3A,
    KEY_F1     = 0x3B, /* F1..F10 are consecutive */
    KEY_HOME   = 0x47,
    KEY_UP     = 0x48,
    KEY_PGUP   = 0x49,
    KEY_KP_MINUS = 0x4A,
    KEY_LEFT   = 0x4B,
    KEY_RIGHT  = 0x4D,
    KEY_KP_PLUS = 0x4E,
    KEY_END    = 0x4F,
    KEY_DOWN   = 0x50,
    KEY_PGDN   = 0x51,
    KEY_DELETE = 0x53,
    KEY_PRTSC  = 0x54, /* Print Screen (Alt+Print Screen on an old keyboard) */
    KEY_F11    = 0x57,
    KEY_F12    = 0x58,
    KEY_COUNT  = 0x80
};

/* Asks for the hardware renderer (SDL3 desktop builds with it: gpu.h) the
   next time plat_init runs; it falls back to the ordinary one if the machine
   can't. 0: no, else 1 + the texture mode (0 crisp, 1 balanced, 2 smooth). */
void plat_request_gpu(int mode);
/* Is it drawing the 3D view? */
bool plat_gpu_active(void);
/* For tests: the 3D view the card has just drawn, as an image file. False if
   the card isn't drawing or this platform can't read it back. */
bool plat_gpu_shot(const char *path);
/* Print Screen with the hardware renderer on: the next picture shown is saved to
   path as a BMP, the 3D view and the picture over it as they are on the screen.
   False if the hardware renderer isn't drawing (the game saves its own picture). */
bool plat_shot_next(const char *path);
/* 1 + the texture mode asked for (0 crisp, 1 balanced, 2 smooth), while it is active. */
int plat_gpu_mode(void);
/* Can this build draw with the graphics card at all? */
bool plat_gpu_available(void);
/* Has it texture, mipmap, effect and anti-aliasing options (the desktop's)? */
bool plat_gpu_has_options(void);
/* Has it the texture (crisp, balanced, smooth) and mipmap options (the Voodoo's too)? */
bool plat_gpu_has_filtering(void);
/* The consoles' own renderers (FJ_GPU_SMOOTH_ONLY): textures smoothed, or as they are. */
void plat_gpu_smooth(bool on);
/* Switches to the hardware renderer or back, now; returns whether the hardware one is in use
   afterwards (it is not if the machine can't). The other two only matter to it. */
bool plat_set_gpu(bool on, int texmode, bool mipmaps, bool effects, bool antialias);
/* Hardware renderer: motion blur on quick turns. */
void plat_gpu_motion_blur(bool on);
/* Which graphics API the SDL_GPU renderer runs on ("vulkan", "direct3d12", "metal"; "" for the
   best the machine has). plat_request_gpu_api is the command line's, before plat_init: it wins
   over the setting, and plat_gpu_api_request gives it back ("" if there was none). */
void plat_request_gpu_api(const char *name);
const char *plat_gpu_api_request(void);
/* The ones this machine can use, if it has a choice of more than one: fills names (static strings)
   and returns how many; 0 where the renderer has no such choice. */
int plat_gpu_apis(const char **names, int max);
/* The one in use now; "" if the hardware renderer is not on. */
const char *plat_gpu_api(void);
/* Chooses it; if the hardware renderer is on and was made with another, it is made again on this
   one. Returns whether the hardware renderer is on afterwards. The rest are as plat_set_gpu's. */
bool plat_set_gpu_api(const char *name, int texmode, bool mipmaps, bool effects, bool antialias);
/* The startup report, on DOS's text screen, before the game's own screen is up: what the
   machine has (plat_boot_hardware: finds it all, once), and a line for each thing loaded
   (a heading if value is NULL). plat_boot_end holds the screen a moment, so that it can be
   read. Nothing elsewhere. */
#ifdef FJ_PLATFORM_DOS
void plat_boot_hardware(void);
void plat_boot_line(const char *label, const char *value);
void plat_boot_end(void);
#else
static inline void plat_boot_hardware(void) {}
static inline void plat_boot_line(const char *label, const char *value) { (void)label; (void)value; }
static inline void plat_boot_end(void) {}
#endif

/* Stereoscopic 3D, on the 3DS with its hardware renderer: is there any, and
   follow the depth slider or not. */
bool plat_stereo_available(void);
void plat_set_stereo(bool on);
bool plat_init(const char *title);
void plat_shutdown(void);

/* Directory holding the executable, with a trailing separator. Usable
   before plat_init. */
const char *plat_base_dir(void);
/* Directory for saved games and settings, with a trailing separator:
   the user's application data folder, or the program's own folder on
   DOS. Usable after plat_init. */
const char *plat_save_dir(void);
/* Where a platform has its own save data management (the PS Vita's Saved Data
   Management), the saves and settings are mirrored there as well as kept in
   plat_save_dir(), which stays what the game uses. plat_save_sync() is called
   once at the start and brings the system's copies in; plat_save_committed()
   after a file in the save dir has been written (`description` names a saved
   game, or is NULL). Anywhere else they do nothing, and where the system's save
   data can't be used they do nothing too. */
#ifdef __vita__
void plat_save_sync(void);
void plat_save_committed(const char *path, const char *description);
#else
static inline void plat_save_sync(void) {}
static inline void plat_save_committed(const char *path, const char *description)
{
    (void)path;
    (void)description;
}
#endif
/* The user's preferred languages as ISO 639 codes, most wanted first and
   separated by commas ("ca,es,en"; one code is a list too), or NULL if
   unknown. Usable before plat_init. */
const char *plat_language(void);
/* Reports a fatal error to the user. Call outside plat_init/plat_shutdown,
   while no game screen is up. */
void plat_error(const char *message);
/* The farewell, after a normal quit and plat_shutdown: on DOS, the title in
   ASCII art with these two lines (UTF-8) under it. Elsewhere, nothing. */
void plat_goodbye(const char *thanks, const char *credits);

/* 1 if the game fills the screen, 0 if in a window, -1 if it always
   fills it (DOS). */
int plat_fullscreen(void);
void plat_set_fullscreen(bool on);

/* Processes pending input and window events. Call once per frame. */
void plat_poll(void);
bool plat_quit_requested(void);
/* Whether, since this was last asked, the window lost the focus or the pad being played with was pulled out. */
bool plat_take_attention_lost(void);
bool plat_key_down(int key);

/* The mouse, for turning, looking and shooting. While captured the pointer
   is hidden and held in the window; otherwise it reports nothing. DOS needs
   a mouse driver loaded. */
enum { MOUSE_LEFT = 1, MOUSE_RIGHT = 2, MOUSE_MIDDLE = 4 };
typedef struct {
    int dx, dy;       /* moved since the last call: right and down positive */
    unsigned buttons; /* MOUSE_*: held, or clicked since the last call */
    int wheel;        /* notches turned since the last call, up positive */
} plat_mouse_t;
void plat_mouse_capture(bool on);
void plat_mouse(plat_mouse_t *m);

/* A gamepad (on DOS, a joystick on the game port, which has one stick and
   up to four buttons). */
enum {
    PAD_A, PAD_B, PAD_X, PAD_Y, PAD_BACK, PAD_START, PAD_LSTICK, PAD_RSTICK, PAD_LB, PAD_RB,
    PAD_UP, PAD_DOWN, PAD_LEFT, PAD_RIGHT, PAD_LT, PAD_RT,
    PAD_BUTTONS
};
#define PAD_AXIS_MAX 32767
typedef struct {
    bool two_sticks;  /* else the one stick moves and turns */
    bool real;        /* a gamepad in the hands, not the touch screen's buttons */
    int lx, ly;       /* -PAD_AXIS_MAX..PAD_AXIS_MAX, right and down positive */
    int rx, ry;
    unsigned buttons; /* bit PAD_*: held */
    int style;        /* plat_pad_read: this pad's PAD_STYLE_*, where pads differ; else 0 (plat_pad_style's) */
} plat_pad_t;
/* Reads it; false (and all zero) if there is none. */
bool plat_pad(plat_pad_t *p);
#if FJ_SPLITSCREEN
/* Split screen: the pads one by one. */
#define PLAT_PADS 8
/* Those connected, each by a number that is not 0 and stays its own while it is there. */
int plat_pads(int ids[PLAT_PADS]);
/* The system's own screen for who holds which controller, where there is one (the Switch's). */
void plat_pads_arrange(void);
bool plat_pad_read(int id, plat_pad_t *p); /* false if it is gone */
/* Pads that are other players' (0s are skipped): plat_pad gives none of them, until told again. */
void plat_pads_reserve(const int *ids, int n);
void plat_pad_rumble(int id, unsigned heavy, unsigned light, unsigned ms); /* as plat_rumble */
#endif
/* Shakes it for `ms` milliseconds: the slow heavy motor and the fast light
   one, 0..65535 each. Replaces any shaking going on. Does nothing without a
   pad that can (never on DOS). */
void plat_rumble(unsigned heavy, unsigned light, unsigned ms);
/* Has the pad one stick only (FJ_PAD_ONE_STICK)? Asked while running for the 3DS, as the New one has two. */
#ifdef __3DS__
bool plat_pad_one_stick(void);
#else
static inline bool plat_pad_one_stick(void) { return FJ_PAD_ONE_STICK; }
#endif
/* Whose shapes and letters its buttons carry, to show them as pictures;
   NONE where they are only named (DOS). Xbox's when there is no telling. */
enum { PAD_STYLE_NONE, PAD_STYLE_XBOX, PAD_STYLE_PLAYSTATION, PAD_STYLE_NINTENDO, PAD_STYLE_GAMECUBE,
       PAD_STYLE_DREAMCAST };
int plat_pad_style(void);

/* The consoles' USB keyboard and mouse (FJ_KBD_OPTION): used only while asked for. */
void plat_set_kbd_mouse(bool on);

/* Aiming by moving the pad or the handheld (a gyroscope), or by pointing the Wii Remote at the screen. */
bool plat_motion_available(void);
/* How far to turn right and look down since the last call, in mouse counts (about nine a degree). */
void plat_motion(int *dx, int *dy);
/* Touch controls beside the pad (FJ_TOUCH_OPTION), used only while asked for: a drag turns and looks, a tap
   along the bottom picks one of the six weapons, a tap in the top right corner is the map. */
void plat_set_touch(bool on);
/* Dragged since the last call, in mouse counts, and what was tapped: 0, a weapon (1..6) or PLAT_TAP_MAP. */
enum { PLAT_TAP_MAP = 7 };
int plat_touch_read(int *dx, int *dy);

#if FJ_TOUCH_MAP
/* How far a finger off the buttons has been dragged since the last call, in pixels of the picture (w by h). */
void plat_touch_drag(int w, int h, float *dx, float *dy);
#endif

/* The pad's light (the PS4's): green to red as the health goes from 100 to 0; negative: as the system has it. */
void plat_pad_light(int health);

/* Touch screens get an on-screen gamepad: a stick to move with, a drag to
   look, and buttons that press the pad's own (so the bindings apply). The
   game says which buttons are wanted: those for playing, or the ones that
   steer a menu. Nothing on DOS. */
enum { TOUCH_NONE, TOUCH_PLAY, TOUCH_MENU, TOUCH_PLAY_NET /* play, plus scoreboard and chat buttons */ };
void plat_touch_layout(int layout);

/* Screen resolutions, in the order the options show them. 320x200 is the
   one the game is made for; the others are best effort. */
typedef enum {
    RES_320X200, RES_320X240, RES_640X400, RES_640X480, RES_800X600,
    RES_ADAPTIVE, /* whatever the window or the screen is (not on DOS) */
    /* After the adaptive one so that the numbers in saved settings stay the
       same. Half the Vita's screen; the PSP's is 480x272 itself. */
    RES_480X272,
    /* The consoles' own screens (3DS top, Vita) and televisions' (720p, 1080p, 4K). Added at the end, for the
       same reason: menu.c has the order they are shown in. */
    RES_400X240, RES_960X544, RES_1280X720, RES_1920X1080, RES_3840X2160,
    NUM_RES
} resolution_t;
/* Size of a fixed resolution. */
static inline void plat_res_size(int res, int *w, int *h)
{
    static const short sizes[][2] = { { 320, 200 }, { 320, 240 }, { 640, 400 }, { 640, 480 },
                                      { 800, 600 }, { 320, 200 } /* adaptive: not a size */,
                                      { 480, 272 }, { 400, 240 }, { 960, 544 }, { 1280, 720 }, { 1920, 1080 },
                                      { 3840, 2160 } };
    int i = res >= 0 && res < NUM_RES && res != RES_ADAPTIVE ? res : 0;
    *w = sizes[i][0];
    *h = sizes[i][1];
}
/* For plat_res_available on a console: one of the screen sizes added after 480x272 is only offered where the
   screen is at least that large (the others it has always scaled to fit). */
static inline bool plat_res_fits(int res, int screen_w, int screen_h)
{
    int w, h;
    plat_res_size(res, &w, &h);
    return res >= 0 && res < NUM_RES && (res <= RES_480X272 || (w <= screen_w && h <= screen_h));
}
/* The resolution works on this system (as far as can be found out). */
bool plat_res_available(int res);
/* Switches to it. False if it can't; the old one stays. */
bool plat_set_res(int res);
/* True if a monitor might not show a new resolution even though the card
   has it (DOS): the game asks to keep it, and goes back if not answered. */
bool plat_res_needs_confirm(void);
#if FJ_LOW_MEMORY
/* Less than the 16 MB recommended for hosting a network game and for the
   resolutions above 320x240 (known once plat_boot_hardware() has run). */
bool plat_memory_is_short(void);
#endif
/* Size to draw at now: the resolution's, or the window's for
   RES_ADAPTIVE (width a multiple of 4, at least 320x200). */
void plat_screen_size(int *w, int *h);

void plat_set_palette(const gfx_color palette[256]);
/* Shows a w x h indexed framebuffer, waiting for vertical retrace where
   the backend supports it and plat_set_vsync hasn't said not to. */
void plat_present(const uint8_t *framebuffer, int w, int h);
void plat_set_vsync(bool on);
/* The television's standard, where the program may choose it (PlayStation 2,
   Dreamcast, GameCube, Wii): 0 as the console starts, 1 50 Hz (PAL), 2 60 Hz.
   plat_tv_modes says whether there is a choice (not on a VGA or 480p screen). */
bool plat_tv_modes(void);
void plat_set_tv_mode(int mode);
/* The memory the program holds (KB; for the tests) and, where it is known, the
   memory the machine has left (else 0). */
void plat_memory(unsigned long *used_kb, unsigned long *free_kb);
#ifdef FJ_PLATFORM_DOS
/* The processor: 3 (386), 4 (486), 5 (Pentium), 6 (Pentium Pro and later);
   looked up once. */
int plat_cpu_family(void);
/* Probing the hardware (sound cards, music chips, the Voodoo) can hang a
   machine that has something else at those ports. `mode`: 0 probe unless the
   last probe never finished (FJDETECT.LCK is left over), 1 never (-nodetect),
   2 probe anyway, and forget the last hang (-detect). */
void plat_detect_mode(int mode);
bool plat_probe_hardware(void);
/* Stops the sound and music hardware: at exit, and in a crash, so a card
   isn't left playing its buffer over and over. Safe to call twice. */
void plat_hardware_stop(void);
/* A line for FJDETECT.LOG (next to the saves), rewritten at each start. */
void plat_detect_log(const char *format, ...);
/* A warning to show after the game, on the text screen it leaves. */
void plat_detect_note(const char *text);
#endif
/* A second screen (the 3DS's lower one): its size, if there is one. */
bool plat_second_screen(int *w, int *h);
/* A keyboard to type with (not on the handhelds and phones): else a save gets
   its name without asking. */
bool plat_has_keyboard(void);
/* The system's on-screen keyboard (Switch, Android). Open it with the text to start from and the most bytes
   the answer may have, its ending zero included; then poll until it is no longer OPEN. Poll gives the text as
   it stands (UTF-8). False from open: there is none, or it did not come up. */
typedef enum { PLAT_OSK_OPEN, PLAT_OSK_DONE, PLAT_OSK_CANCELLED } plat_osk_t;
bool plat_osk_available(void);
bool plat_osk_open(const char *initial, size_t size);
plat_osk_t plat_osk_poll(char *buf, size_t size);
void plat_osk_close(void);
/* The name of whoever is logged in to the computer (as the system gives it: not cleaned up), or false if
   there is none to be had (the web, phones, handhelds). */
bool plat_user_name(char *buf, size_t size);
#if FJ_STATUS_SCREEN
/* The little screen's picture: the status bar's face by its number there (hud.c) and the health beside it
   (below 0: the face alone). Call as often as liked: it is sent when it changes. */
void plat_show_status(int face, int health);
#endif
/* Shows a w x h indexed picture on it, through a palette. */
void plat_present_second(const uint8_t *framebuffer, int w, int h, const gfx_color palette[256]);
/* Gives the time away for about this long. */
void plat_sleep_ms(uint32_t ms);

/* Memory still free for the game, in KB. Only DOS has so little that it
   matters: elsewhere, UINT32_MAX. */
uint32_t plat_free_kb(void);

uint32_t plat_ticks_ms(void);

/* Music output (src/platform/mus_*.c); `device` is a music_device from
   music.h. The platform calls music_advance() from its own clock. */
/* The device exists on this system (it may still fail to open). */
bool plat_music_available(int device);
bool plat_music_open(int device);
void plat_music_close(void);
/* Keeps music_advance() from running meanwhile. */
void plat_music_lock(void);
void plat_music_unlock(void);
/* A MIDI channel message (note, controller, program, pitch bend). Called
   only from music_advance() or under the lock. */
void plat_music_send(uint8_t status, uint8_t data1, uint8_t data2);
/* Memory music_advance() will read: kept in RAM (DOS: no paging in the
   timer interrupt). */
void plat_music_lock_memory(const void *p, size_t size);

/* Sound effects output (src/platform/snd_*.c): the platform plays what
   sound_mix() (sound.h) mixes, calling it from its audio callback or
   interrupt. */
typedef struct {
    int id;              /* the platform's number for the device, above 0 */
    char name[32];       /* shown in the options: "SB PRO", ...; "" for just ON */
    int max_rate_mono;   /* highest mixing rate it can play */
    int max_rate_stereo; /* in stereo; 0 if it can't */
    int voices;          /* 0: plays sound_mix()'s mix; else mixes this many itself */
    bool tones;          /* it can't play samples (the PC speaker): plat_sound_keep()
                            takes each sound's tune, as text, and only the sounds
                            it takes are played */
} plat_sound_caps_t;
/* Looks for the devices: writes up to max of them, the best first, and
   returns how many there are. */
int plat_sound_detect(plat_sound_caps_t *list, int max);
/* The SDL backend's own: false where no audio may be opened at all. */
bool sdl_audio_usable(void);
/* And what it does after each device or stream it opens. */
void sdl_audio_opened(void);
bool plat_sound_open(int id, int rate, bool stereo);
void plat_sound_close(void);
/* For a device that mixes by itself, while it is open. Samples are unsigned
   8-bit, numbered from 1; number 0 is a sound that is never the same twice
   (speech). */
/* Its memory holds all `count` sounds, `length` samples in total. */
bool plat_sound_room(uint32_t length, int count);
/* It takes a copy of the sound: the caller needn't keep it. */
bool plat_sound_keep(int sample, const uint8_t *data, uint32_t length, int rate);
/* data: NULL for a sound it keeps. */
void plat_sound_play(int voice, int sample, const uint8_t *data, uint32_t length, int rate,
                     int vol_l, int vol_r); /* volumes 0..256 */
void plat_sound_stop(int voice);
void plat_sound_volume(int voice, int vol_l, int vol_r);
bool plat_sound_playing(int voice);
/* Keeps sound_mix() from running meanwhile. */
void plat_sound_lock(void);
void plat_sound_unlock(void);
/* Memory sound_mix() reads (DOS: kept in RAM for the interrupt). */
void plat_sound_lock_memory(const void *p, size_t size);

#endif
