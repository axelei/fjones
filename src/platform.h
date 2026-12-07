#ifndef FJ_PLATFORM_H
#define FJ_PLATFORM_H

/*
 * Everything the game needs from the host. Implemented once per backend:
 * platform/plat_sdl3.c (Windows, Linux, macOS) and platform/plat_dos.c (DJGPP).
 */

#include <stdbool.h>
#include <stdint.h>

#include "gfx.h"

/* Key codes are PC keyboard scancodes (set 1), so the DOS backend can use
   them directly. Extended keys (arrows) share codes with the numeric keypad. */
enum {
    KEY_ESCAPE = 0x01,
    KEY_1      = 0x02, /* 1..9, 0 are consecutive */
    KEY_MINUS  = 0x0C,
    KEY_BACKSPACE = 0x0E,
    KEY_TAB    = 0x0F,
    KEY_W      = 0x11,
    KEY_E      = 0x12,
    KEY_ENTER  = 0x1C,
    KEY_CTRL   = 0x1D,
    KEY_A      = 0x1E,
    KEY_S      = 0x1F,
    KEY_D      = 0x20,
    KEY_LSHIFT = 0x2A,
    KEY_COMMA  = 0x33,
    KEY_PERIOD = 0x34,
    KEY_RSHIFT = 0x36,
    KEY_ALT    = 0x38,
    KEY_SPACE  = 0x39,
    KEY_F1     = 0x3B, /* F1..F10 are consecutive */
    KEY_HOME   = 0x47,
    KEY_UP     = 0x48,
    KEY_PGUP   = 0x49,
    KEY_LEFT   = 0x4B,
    KEY_RIGHT  = 0x4D,
    KEY_END    = 0x4F,
    KEY_DOWN   = 0x50,
    KEY_PGDN   = 0x51,
    KEY_F11    = 0x57,
    KEY_F12    = 0x58,
    KEY_COUNT  = 0x80
};

bool plat_init(const char *title);
void plat_shutdown(void);

/* Directory holding the executable, with a trailing separator. Usable
   before plat_init. */
const char *plat_base_dir(void);
/* Directory for saved games and settings, with a trailing separator:
   the user's application data folder, or the program's own folder on
   DOS. Usable after plat_init. */
const char *plat_save_dir(void);
/* The user's preferred language as an ISO 639 code ("es", "en", ...),
   or NULL if unknown. Usable before plat_init. */
const char *plat_language(void);
/* Reports a fatal error to the user. Call outside plat_init/plat_shutdown,
   while no game screen is up. */
void plat_error(const char *message);

/* 1 if the game fills the screen, 0 if in a window, -1 if it always
   fills it (DOS). */
int plat_fullscreen(void);
void plat_set_fullscreen(bool on);

/* Processes pending input and window events. Call once per frame. */
void plat_poll(void);
bool plat_quit_requested(void);
bool plat_key_down(int key);

void plat_set_palette(const gfx_color palette[256]);
/* Shows a SCREEN_W x SCREEN_H indexed framebuffer, waiting for vertical
   retrace where the backend supports it. */
void plat_present(const uint8_t *framebuffer);

uint32_t plat_ticks_ms(void);

#endif
