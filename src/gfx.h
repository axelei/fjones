#ifndef FJ_GFX_H
#define FJ_GFX_H

/*
 * Software framebuffer, one byte per pixel, each byte an index into a
 * 256-entry palette (as VGA mode 13h). It is gfx_width x gfx_height: 320x200
 * normally, larger in the other resolutions.
 *
 * Everything 2D (menus, status bar, text pages, the weapon) is laid out on
 * a SCREEN_W x SCREEN_H page, as on the original 320x200 screen. The drawing
 * functions below take page coordinates and scale them to the real screen
 * by the HUD scaling (gfx_set_ui_scaling), placing the page where
 * gfx_ui_anchor says: centred, or against an edge.
 */

#include <stdbool.h>
#include <stdint.h>

#include "fixed.h"

#define SCREEN_W 320
#define SCREEN_H 200

typedef struct {
    uint8_t r, g, b; /* 0-255; the DOS backend drops to the VGA DAC's 6 bits */
} gfx_color;

extern uint8_t *gfx_framebuffer; /* gfx_width x gfx_height, rows gfx_width apart */
extern int gfx_width, gfx_height;
extern gfx_color gfx_palette[256];
/* The game's own palette with the gamma, but not the red flash or the menus' colours:
   what the hardware renderer's textures are made with. gfx_tint_red is that flash, 0 to 255. */
extern gfx_color gfx_base_palette[256];
/* Hardware renderer: the top `rows` rows of the picture are left empty (colour `key`) for the 3D view
   to show through. A box dimmed over such pixels (gfx_remap_rect) keeps the key and is noted in a
   plane instead, which the platform draws as see-through black. NULL when not in use. */
void gfx_key_begin(int rows, uint8_t key);
/* The same for a page that already has the key colour where the view shows: split screen. */
void gfx_key_over(int rows, uint8_t key);
void gfx_key_end(void); /* the hardware renderer is off: back to plain remapping */
extern uint8_t *gfx_dim_plane;
extern uint8_t gfx_key;
extern bool gfx_dimmed; /* this frame has a dimmed box over the view */
extern int gfx_tint_red;

/* Sets the screen size (at least SCREEN_W x SCREEN_H). False if out of
   memory; the old size is kept then. */
bool gfx_set_size(int w, int h);

/* Draws into another w x h (at most SCREEN_W wide) buffer until
   gfx_target_end, with the page placed for that size: the 3DS's lower screen. */
void gfx_target_begin(uint8_t *buffer, int w, int h);
void gfx_target_end(void);

/* Split screen: until gfx_view_end the screen is the w x h buffer, where one player's view is
   drawn: the drawing, the page and the view (after r_init_draw) fit themselves to it. */
void gfx_view_begin(uint8_t *buffer, int w, int h);
void gfx_view_end(void);

/* How the 2D page is scaled up on screens larger than it. */
enum {
    UI_SCALE_NONE,    /* 1:1, small in the middle of a large screen */
    UI_SCALE_INTEGER, /* by the largest whole number that fits: crisp */
    UI_SCALE_EXACT,   /* by as much as fits: bigger, uneven pixels */
    UI_SCALE_COUNT
};
void gfx_set_ui_scaling(int mode);
/* Page pixel size in screen pixels, 16.16 (FRACUNIT at 320x200). */
extern fixed_t gfx_ui_scale;
/* Where the page goes, each 0 (left / top), 1 (centre) or 2 (right /
   bottom). Centred after gfx_set_size. */
void gfx_ui_anchor(int ax, int ay);
/* Screen coordinates of a page position. */
int gfx_ui_x(int x);
int gfx_ui_y(int y);

/* Fills the whole screen. */
void gfx_clear(uint8_t color);
/* Fills a rectangle given in screen pixels. */
void gfx_fill_screen(int x, int y, int w, int h, uint8_t color);
/* The curtain between scenes: paints everything outside a five-pointed
   star in the middle of the screen with `outside`, with a band of `rim`
   round the star. open goes from 0 (all covered) to full (all showing);
   the star turns as it grows. */
void gfx_star_curtain(int open, int full, uint8_t outside, uint8_t rim);

/* The rest take page coordinates. */
void gfx_pixel(int x, int y, uint8_t color);
void gfx_fill_rect(int x, int y, int w, int h, uint8_t color);
/* Copies a w x h block of pixels (row-major) to x, y, clipped to the screen. */
void gfx_blit(int x, int y, int w, int h, const uint8_t *pixels);
/* Like gfx_blit, but pixels of color 0 are left out (transparent). */
void gfx_blit_masked(int x, int y, int w, int h, const uint8_t *pixels);
/* The general case: rows `pitch` apart, each pixel through `map` (if not
   NULL); pixels equal to `transparent` (if 0-255) are left out. */
void gfx_draw(int x, int y, int w, int h, const uint8_t *pixels, int pitch,
              const uint8_t *map, int transparent);
/* Passes the pixels already in a rectangle through `map` (e.g. to darken). */
void gfx_remap_rect(int x, int y, int w, int h, const uint8_t *map);

/* Draws ASCII text with the 8x8 font, each pixel scaled by `scale`.
   Only set pixels are drawn; the background shows through. */
void gfx_text(int x, int y, const char *text, uint8_t color, int scale);
int gfx_text_width(const char *text, int scale);

#endif
