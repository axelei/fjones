/*
 * Inner loops. Columns step down the screen through a texture column;
 * spans step across a row through a 64x64 flat. Low and potato detail write
 * each computed pixel 2 or 4 times horizontally.
 *
 * Where it can (FJ_ASM: DOS and x86-64) the game runs the assembly versions
 * in r_draw_x86.S instead. These are the reference for them, and what every
 * other processor runs: change one, change both, and run -drawtest.
 */

#include "r_local.h"

#include "gfx.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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
void (*flatfunc)(void);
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

/* A wall with its texture off: one colour down the column. */
#define FLAT_COLUMN(name, ...)                                     \
    static void name(void)                                         \
    {                                                              \
        int count = dc_yh - dc_yl;                                 \
        if (count < 0)                                             \
            return;                                                \
        uint8_t *dest = ylookup[dc_yl] + columnofs[dc_x];          \
        const uint8_t c = dc_colormap[*dc_source];                 \
        const int pitch = r_pitch;                                 \
        do {                                                       \
            __VA_ARGS__;                                           \
            dest += pitch;                                         \
        } while (count--);                                         \
    }

FLAT_COLUMN(draw_flat_column_high, *dest = c)
FLAT_COLUMN(draw_flat_column_low, dest[0] = dest[1] = c)
FLAT_COLUMN(draw_flat_column_potato, dest[0] = dest[1] = dest[2] = dest[3] = c)

/* One column of a group on its own, rows yl to yh. */
static void flat_piece(int x, int yl, int yh, uint8_t c)
{
    if (yl > yh)
        return;
    uint8_t *dest = ylookup[yl] + columnofs[x];
    const int pitch = r_pitch;
    for (int count = yh - yl; count >= 0; count--, dest += pitch) {
        dest[0] = c;
        if (detailshift > 0)
            dest[1] = c;
        if (detailshift > 1)
            dest[2] = dest[3] = c;
    }
}

void r_flat_flush(flat_group_t *g)
{
    int columns = 4 >> detailshift; /* that make four pixels */
    if (!g->have)
        return;
    int top = 0, bottom = -1;
    if (g->have == (1u << columns) - 1) {
        top = g->yl[0];
        bottom = g->yh[0];
        for (int i = 1; i < columns; i++) {
            if (g->yl[i] > top)
                top = g->yl[i];
            if (g->yh[i] < bottom)
                bottom = g->yh[i];
        }
    }
    if (top > bottom) { /* not all there, or no row they share */
        for (int i = 0; i < columns; i++)
            if (g->have & 1u << i)
                flat_piece(g->x + i, g->yl[i], g->yh[i], g->c[i]);
        g->have = 0;
        return;
    }
    uint8_t bytes[4];
    for (int i = 0; i < 4; i++)
        bytes[i] = g->c[i >> detailshift];
    uint32_t word;
    memcpy(&word, bytes, 4);
    uint8_t *dest = ylookup[top] + columnofs[g->x];
    const int pitch = r_pitch;
    for (int count = bottom - top; count >= 0; count--, dest += pitch)
        memcpy(dest, &word, 4);
    for (int i = 0; i < columns; i++) { /* what sticks out above and below */
        flat_piece(g->x + i, g->yl[i], top - 1, g->c[i]);
        flat_piece(g->x + i, bottom + 1, g->yh[i], g->c[i]);
    }
    g->have = 0;
}

void r_flat_add(flat_group_t *g)
{
    int columns = 4 >> detailshift;
    int i = dc_x & (columns - 1);
    if (g->have && g->x != dc_x - i)
        r_flat_flush(g);
    g->x = dc_x - i;
    g->have |= 1u << i;
    g->yl[i] = dc_yl;
    g->yh[i] = dc_yh;
    g->c[i] = dc_colormap[*dc_source];
    if (i == columns - 1)
        r_flat_flush(g);
}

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

#ifdef FJ_ASM
void asm_column_high(void);
void asm_column_low(void);
void asm_column_potato(void);
void asm_column_high_any(void);
void asm_column_low_any(void);
void asm_column_potato_any(void);
void asm_span_high(void);
void asm_span_low(void);
void asm_span_potato(void);

static bool use_asm = true;

void r_set_asm(bool on)
{
    use_asm = on;
}
#endif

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
    static void (*const flatcolumns[DETAIL_COUNT])(void) = {
        draw_flat_column_high, draw_flat_column_low, draw_flat_column_potato
    };
    flatfunc = flatcolumns[detailshift];
    spanfunc = spans[detailshift];

#ifdef FJ_ASM
    static void (*const asm_columns[2][DETAIL_COUNT])(void) = {
        { asm_column_high, asm_column_low, asm_column_potato },
        { asm_column_high_any, asm_column_low_any, asm_column_potato_any }
    };
    static void (*const asm_spans[DETAIL_COUNT])(void) = {
        asm_span_high, asm_span_low, asm_span_potato
    };
    if (use_asm) {
        colfunc = asm_columns[r_pitch != SCREEN_W][detailshift];
        spanfunc = asm_spans[detailshift];
    }
#endif
}

#ifdef FJ_ASM
/* --- -drawtest: the assembly must draw exactly what the C draws -------------------- */

#define TEST_H 200
#define TEST_MAX_PITCH 800
#define TEST_BYTES (TEST_MAX_PITCH * (TEST_H + 2)) /* a spare row each side */
#define TEST_ROUNDS 3000

static uint32_t test_seed;

static int test_random(int n)
{
    test_seed = test_seed * 1664525u + 1013904223u;
    return (int)((test_seed >> 8) % (uint32_t)n);
}

static uint32_t test_random32(void)
{
    uint32_t high = (uint32_t)test_random(0x10000);
    return high << 16 | (uint32_t)test_random(0x10000);
}

/* Draws TEST_ROUNDS random columns or spans into `screen` with `draw`. */
static void test_draw(void (*draw)(void), bool span, int width, int pitch, uint8_t *screen,
                      const uint8_t *pixels, const uint8_t *maps)
{
    int columns = SCREEN_W / width;
    r_pitch = pitch;
    for (int y = 0; y < TEST_H; y++)
        ylookup[y] = screen + (y + 1) * pitch;
    for (int x = 0; x < columns; x++)
        columnofs[x] = x * width;
    test_seed = 12345; /* the same ones each time */
    for (int i = 0; i < TEST_ROUNDS; i++) {
        if (span) {
            ds_y = test_random(TEST_H);
            ds_x1 = test_random(columns);
            /* every other one short: odd and even lengths, and single pixels */
            int room = columns - ds_x1;
            ds_x2 = ds_x1 + test_random(i & 1 || room < 8 ? room : 8);
            ds_xfrac = (fixed_t)test_random32();
            ds_yfrac = (fixed_t)test_random32();
            ds_xstep = (fixed_t)test_random32() >> test_random(16);
            ds_ystep = (fixed_t)test_random32() >> test_random(16);
            ds_source = pixels + test_random(256);
            ds_colormap = maps + 256 * test_random(4);
        } else {
            dc_x = test_random(columns);
            dc_yl = test_random(TEST_H);
            int room = TEST_H - dc_yl;
            /* -1: an empty column, which must draw nothing */
            dc_yh = dc_yl + test_random((i & 1 || room < 8 ? room : 8) + 1) - 1;
            centery = test_random(TEST_H);
            dc_iscale = test_random(8 * FRACUNIT) - 4 * FRACUNIT; /* the sky's is negative */
            dc_texturemid = test_random(1024 * FRACUNIT) - 512 * FRACUNIT;
            dc_mask = (16 << test_random(5)) - 1;
            dc_source = pixels + test_random(256);
            dc_colormap = maps + 256 * test_random(4);
        }
        draw();
    }
}

const char *r_draw_selftest(void)
{
    static const struct {
        const char *name;
        void (*c)(void), (*assembly)(void);
        bool span;
        int width, pitch;
    } tests[] = {
        { "column_high", draw_column_high, asm_column_high, false, 1, SCREEN_W },
        { "column_low", draw_column_low, asm_column_low, false, 2, SCREEN_W },
        { "column_potato", draw_column_potato, asm_column_potato, false, 4, SCREEN_W },
        { "column_high_any", draw_column_high_any, asm_column_high_any, false, 1, TEST_MAX_PITCH },
        { "column_low_any", draw_column_low_any, asm_column_low_any, false, 2, 640 },
        { "column_potato_any", draw_column_potato_any, asm_column_potato_any, false, 4, 640 },
        { "span_high", draw_span_high, asm_span_high, true, 1, SCREEN_W },
        { "span_low", draw_span_low, asm_span_low, true, 2, SCREEN_W },
        { "span_potato", draw_span_potato, asm_span_potato, true, 4, 640 },
    };
    static char message[64];
    uint8_t *with_c = malloc(TEST_BYTES), *with_asm = malloc(TEST_BYTES);
    uint8_t *pixels = malloc(4096 + 256), *maps = malloc(4 * 256);
    const char *result = NULL;
    if (!with_c || !with_asm || !pixels || !maps || !r_draw_resize(SCREEN_W, TEST_H)) {
        result = "not enough memory";
    } else {
        test_seed = 1;
        for (int i = 0; i < 4096 + 256; i++)
            pixels[i] = (uint8_t)test_random(256);
        for (int i = 0; i < 4 * 256; i++)
            maps[i] = (uint8_t)test_random(256);
        for (size_t i = 0; i < sizeof tests / sizeof *tests && !result; i++) {
            memset(with_c, 0, TEST_BYTES);
            memset(with_asm, 0, TEST_BYTES);
            test_draw(tests[i].c, tests[i].span, tests[i].width, tests[i].pitch, with_c,
                      pixels, maps);
            test_draw(tests[i].assembly, tests[i].span, tests[i].width, tests[i].pitch,
                      with_asm, pixels, maps);
            if (memcmp(with_c, with_asm, TEST_BYTES) != 0) {
                snprintf(message, sizeof message, "asm_%s draws differently", tests[i].name);
                result = message;
            }
        }
    }
    free(with_c);
    free(with_asm);
    free(pixels);
    free(maps);
    return result;
}
#endif
