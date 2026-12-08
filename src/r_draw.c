/*
 * Inner loops. Columns step down the screen through a texture column;
 * spans step across a row through a 64x64 flat. Low and potato detail write
 * each computed pixel 2 or 4 times horizontally.
 */

#include "r_local.h"

#include "gfx.h"

#include <stdlib.h>

int dc_x, dc_yl, dc_yh;
fixed_t dc_iscale, dc_texturemid;
const uint8_t *dc_source, *dc_colormap, *dc_translation;
int dc_mask = 127;

int ds_y, ds_x1, ds_x2;
fixed_t ds_xfrac, ds_yfrac, ds_xstep, ds_ystep;
const uint8_t *ds_source, *ds_colormap;

VIEW_TABLE(uint8_t *, ylookup, R_MAX_H);
VIEW_TABLE(int, columnofs, R_MAX_W);
int r_pitch = SCREEN_W;
void (*colfunc)(void);
void (*transcolfunc)(void);
void (*spanfunc)(void);

#define COLUMN_SETUP                                               \
    int count = dc_yh - dc_yl;                                     \
    if (count < 0)                                                 \
        return;                                                    \
    uint8_t *dest = ylookup[dc_yl] + columnofs[dc_x];              \
    fixed_t fracstep = dc_iscale;                                  \
    fixed_t frac = dc_texturemid + (dc_yl - centery) * fracstep;   \
    const uint8_t *src = dc_source, *cmap = dc_colormap;           \
    int mask = dc_mask;                                            \
    const int pitch = r_pitch;                                     \
    (void)pitch /* unused with a constant PITCH */

/* The column drawers, for rows PITCH bytes apart: one set with the 320x200
   screen's constant pitch (a register fewer in the inner loop, which the 486
   needs), one for any other width. */
#define COLUMN_DRAWERS(suffix, PITCH)                              \
    static void draw_column_high##suffix(void)                     \
    {                                                              \
        COLUMN_SETUP;                                              \
        do {                                                       \
            *dest = cmap[src[(frac >> FRACBITS) & mask]];          \
            dest += (PITCH);                                       \
            frac += fracstep;                                      \
        } while (count--);                                         \
    }                                                              \
    static void draw_column_low##suffix(void)                      \
    {                                                              \
        COLUMN_SETUP;                                              \
        do {                                                       \
            uint8_t c = cmap[src[(frac >> FRACBITS) & mask]];      \
            dest[0] = dest[1] = c;                                 \
            dest += (PITCH);                                       \
            frac += fracstep;                                      \
        } while (count--);                                         \
    }                                                              \
    static void draw_column_potato##suffix(void)                   \
    {                                                              \
        COLUMN_SETUP;                                              \
        do {                                                       \
            uint8_t c = cmap[src[(frac >> FRACBITS) & mask]];      \
            dest[0] = dest[1] = dest[2] = dest[3] = c;             \
            dest += (PITCH);                                       \
            frac += fracstep;                                      \
        } while (count--);                                         \
    }

COLUMN_DRAWERS(, SCREEN_W)
COLUMN_DRAWERS(_any, pitch)

/* The same with the colours swapped first (a thing drawn in other
   colours): one more lookup a pixel, only for those things. */
static void draw_trans_column_high(void)
{
    COLUMN_SETUP;
    const uint8_t *trans = dc_translation;
    do {
        *dest = cmap[trans[src[(frac >> FRACBITS) & mask]]];
        dest += pitch;
        frac += fracstep;
    } while (count--);
}

static void draw_trans_column_low(void)
{
    COLUMN_SETUP;
    const uint8_t *trans = dc_translation;
    do {
        uint8_t c = cmap[trans[src[(frac >> FRACBITS) & mask]]];
        dest[0] = dest[1] = c;
        dest += pitch;
        frac += fracstep;
    } while (count--);
}

static void draw_trans_column_potato(void)
{
    COLUMN_SETUP;
    const uint8_t *trans = dc_translation;
    do {
        uint8_t c = cmap[trans[src[(frac >> FRACBITS) & mask]]];
        dest[0] = dest[1] = dest[2] = dest[3] = c;
        dest += pitch;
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

bool r_draw_resize(int w, int h)
{
    return TABLE_SIZE(ylookup, h) && TABLE_SIZE(columnofs, w);
}

void r_init_draw(void)
{
    r_pitch = gfx_width;
    for (int y = 0; y < r_view_h; y++)
        ylookup[y] = gfx_framebuffer + y * r_pitch;
    for (int x = 0; x < viewwidth; x++)
        columnofs[x] = x << detailshift;

    static void (*const columns[2][DETAIL_COUNT])(void) = {
        { draw_column_high, draw_column_low, draw_column_potato },
        { draw_column_high_any, draw_column_low_any, draw_column_potato_any }
    };
    static void (*const spans[DETAIL_COUNT])(void) = {
        draw_span_high, draw_span_low, draw_span_potato
    };
    colfunc = columns[r_pitch != SCREEN_W][detailshift];
    static void (*const transcolumns[DETAIL_COUNT])(void) = {
        draw_trans_column_high, draw_trans_column_low, draw_trans_column_potato
    };
    transcolfunc = transcolumns[detailshift];
    spanfunc = spans[detailshift];
}
