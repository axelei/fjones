#ifndef FJ_GFX_H
#define FJ_GFX_H

/*
 * Software framebuffer modelled on VGA mode 13h: 320x200 pixels, one byte per
 * pixel, each byte an index into a 256-entry palette.
 */

#include <stdint.h>

#define SCREEN_W 320
#define SCREEN_H 200

typedef struct {
    uint8_t r, g, b; /* 0-255; the DOS backend drops to the VGA DAC's 6 bits */
} gfx_color;

extern uint8_t gfx_framebuffer[SCREEN_W * SCREEN_H];
extern gfx_color gfx_palette[256];

void gfx_clear(uint8_t color);
void gfx_pixel(int x, int y, uint8_t color);
void gfx_fill_rect(int x, int y, int w, int h, uint8_t color);
/* Copies a w x h block of pixels (row-major) to x, y, clipped to the screen. */
void gfx_blit(int x, int y, int w, int h, const uint8_t *pixels);
/* Like gfx_blit, but pixels of color 0 are left out (transparent). */
void gfx_blit_masked(int x, int y, int w, int h, const uint8_t *pixels);

/* Draws ASCII text with the 8x8 font, each pixel scaled by `scale`.
   Only set pixels are drawn; the background shows through. */
void gfx_text(int x, int y, const char *text, uint8_t color, int scale);
int gfx_text_width(const char *text, int scale);

#endif
