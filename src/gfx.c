#include "gfx.h"

#include <string.h>

#include "font8x8.h"

uint8_t gfx_framebuffer[SCREEN_W * SCREEN_H];
gfx_color gfx_palette[256];

void gfx_clear(uint8_t color)
{
    memset(gfx_framebuffer, color, sizeof gfx_framebuffer);
}

void gfx_pixel(int x, int y, uint8_t color)
{
    if (x < 0 || y < 0 || x >= SCREEN_W || y >= SCREEN_H)
        return;
    gfx_framebuffer[y * SCREEN_W + x] = color;
}

void gfx_fill_rect(int x, int y, int w, int h, uint8_t color)
{
    int x1 = x + w, y1 = y + h;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x1 > SCREEN_W) x1 = SCREEN_W;
    if (y1 > SCREEN_H) y1 = SCREEN_H;
    if (x >= x1 || y >= y1)
        return;
    for (; y < y1; y++)
        memset(&gfx_framebuffer[y * SCREEN_W + x], color, (size_t)(x1 - x));
}

void gfx_blit(int x, int y, int w, int h, const uint8_t *pixels)
{
    int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
    int x1 = x + w > SCREEN_W ? SCREEN_W : x + w;
    int y1 = y + h > SCREEN_H ? SCREEN_H : y + h;
    if (x0 >= x1 || y0 >= y1)
        return;
    for (int row = y0; row < y1; row++)
        memcpy(&gfx_framebuffer[row * SCREEN_W + x0],
               &pixels[(row - y) * w + (x0 - x)], (size_t)(x1 - x0));
}

void gfx_blit_masked(int x, int y, int w, int h, const uint8_t *pixels)
{
    int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
    int x1 = x + w > SCREEN_W ? SCREEN_W : x + w;
    int y1 = y + h > SCREEN_H ? SCREEN_H : y + h;
    for (int row = y0; row < y1; row++) {
        const uint8_t *src = &pixels[(row - y) * w];
        uint8_t *dst = &gfx_framebuffer[row * SCREEN_W];
        for (int col = x0; col < x1; col++)
            if (src[col - x])
                dst[col] = src[col - x];
    }
}

void gfx_text(int x, int y, const char *text, uint8_t color, int scale)
{
    for (; *text; text++, x += FONT8X8_W * scale) {
        const uint8_t *glyph = font8x8[(unsigned char)*text & 0x7F];
        for (int row = 0; row < FONT8X8_H; row++) {
            for (int col = 0; col < FONT8X8_W; col++) {
                if (glyph[row] & (1 << col))
                    gfx_fill_rect(x + col * scale, y + row * scale, scale, scale, color);
            }
        }
    }
}

int gfx_text_width(const char *text, int scale)
{
    return (int)strlen(text) * FONT8X8_W * scale;
}
