/*
 * Inner loops. Columns step down the screen through a texture column;
 * spans step across a row through a 64x64 flat. Low and potato detail write
 * each computed pixel 2 or 4 times horizontally.
 */

#include "r_local.h"

#include "gfx.h"

int dc_x, dc_yl, dc_yh;
fixed_t dc_iscale, dc_texturemid;
const uint8_t *dc_source, *dc_colormap;
int dc_mask = 127;

int ds_y, ds_x1, ds_x2;
fixed_t ds_xfrac, ds_yfrac, ds_xstep, ds_ystep;
const uint8_t *ds_source, *ds_colormap;

uint8_t *ylookup[R_VIEW_H];
int columnofs[R_VIEW_W];
void (*colfunc)(void);
void (*spanfunc)(void);

#define COLUMN_SETUP                                                   \
    int count = dc_yh - dc_yl;                                         \
    if (count < 0)                                                     \
        return;                                                        \
    uint8_t *dest = ylookup[dc_yl] + columnofs[dc_x];                  \
    fixed_t fracstep = dc_iscale;                                      \
    fixed_t frac = dc_texturemid + (dc_yl - centery) * fracstep;       \
    const uint8_t *src = dc_source, *cmap = dc_colormap;               \
    int mask = dc_mask

static void draw_column_high(void)
{
    COLUMN_SETUP;
    do {
        *dest = cmap[src[(frac >> FRACBITS) & mask]];
        dest += SCREENWIDTH;
        frac += fracstep;
    } while (count--);
}

static void draw_column_low(void)
{
    COLUMN_SETUP;
    do {
        uint8_t c = cmap[src[(frac >> FRACBITS) & mask]];
        dest[0] = dest[1] = c;
        dest += SCREENWIDTH;
        frac += fracstep;
    } while (count--);
}

static void draw_column_potato(void)
{
    COLUMN_SETUP;
    do {
        uint8_t c = cmap[src[(frac >> FRACBITS) & mask]];
        dest[0] = dest[1] = dest[2] = dest[3] = c;
        dest += SCREENWIDTH;
        frac += fracstep;
    } while (count--);
}

/* Packs the 64x64 flat coordinates into one register: x in the top 6 bits
   (with 10 bits of fraction), y in the low 16 (6.10). */
#define SPAN_SETUP                                                         \
    uint32_t position = (((uint32_t)ds_xfrac << 10) & 0xffff0000u)         \
                      | ((uint32_t)(ds_yfrac >> 6) & 0x0000ffffu);         \
    uint32_t step = (((uint32_t)ds_xstep << 10) & 0xffff0000u)             \
                  | ((uint32_t)(ds_ystep >> 6) & 0x0000ffffu);             \
    uint8_t *dest = ylookup[ds_y] + columnofs[ds_x1];                      \
    int count = ds_x2 - ds_x1;                                             \
    const uint8_t *src = ds_source, *cmap = ds_colormap

#define SPAN_SPOT (((position >> 4) & 0x0fc0) | (position >> 26))

static void draw_span_high(void)
{
    SPAN_SETUP;
    do {
        *dest++ = cmap[src[SPAN_SPOT]];
        position += step;
    } while (count--);
}

static void draw_span_low(void)
{
    SPAN_SETUP;
    do {
        uint8_t c = cmap[src[SPAN_SPOT]];
        dest[0] = dest[1] = c;
        dest += 2;
        position += step;
    } while (count--);
}

static void draw_span_potato(void)
{
    SPAN_SETUP;
    do {
        uint8_t c = cmap[src[SPAN_SPOT]];
        dest[0] = dest[1] = dest[2] = dest[3] = c;
        dest += 4;
        position += step;
    } while (count--);
}

void r_init_draw(void)
{
    for (int y = 0; y < R_VIEW_H; y++)
        ylookup[y] = gfx_framebuffer + y * SCREENWIDTH;
    for (int x = 0; x < R_VIEW_W; x++)
        columnofs[x] = x << detailshift;

    static void (*const columns[DETAIL_COUNT])(void) = {
        draw_column_high, draw_column_low, draw_column_potato
    };
    static void (*const spans[DETAIL_COUNT])(void) = {
        draw_span_high, draw_span_low, draw_span_potato
    };
    colfunc = columns[detailshift];
    spanfunc = spans[detailshift];
}
