/*
 * Bitmap fonts. The .fnt format (little-endian, see tools/mkpak.py):
 *
 *   char magic[4] "FJFN", u8 height, u8 ascent, u8 cap, i8 spacing,
 *   u8 space, u8 tint, u16 count (256)
 *   u8 widths[256]          0 = no glyph
 *   u32 offsets[256]        from the start of the entry
 *   glyphs                  height rows of width bytes: shade 0-15, or
 *                           0xFF for transparent
 */

#include "font.h"

#include <stdint.h>
#include <stdlib.h>
#include <limits.h>
#include <string.h>

#include "pak.h"

#define HEADER_SIZE 12
#define TRANSPARENT 0xFF

typedef struct {
    uint8_t *data;
    uint32_t size;
    int height, ascent, cap, spacing, space;
    tint_id tint;
    const uint8_t *widths;
    const uint8_t *glyph[256];
} font_t;

static font_t fonts[NUM_FONTS];
static const char *const font_names[NUM_FONTS] = { "fonts/small.fnt", "fonts/medium.fnt" };

/* Tint colors: black at shade 0, `mid` at 70% and `top` at full shade. */
static const struct { uint8_t mid[3], top[3]; } tint_ramps[NUM_TINTS] = {
    [TINT_CHROME] = { { 179, 179, 179 }, { 255, 255, 255 } },
    [TINT_RED]    = { { 179, 0, 0 },     { 255, 0, 0 } },
    [TINT_GOLD]   = { { 200, 150, 30 },  { 255, 240, 140 } },
    [TINT_GREEN]  = { { 40, 170, 40 },   { 180, 255, 160 } },
    [TINT_BLUE]   = { { 60, 90, 220 },   { 170, 200, 255 } },
    [TINT_GRAY]   = { { 110, 110, 110 }, { 150, 150, 150 } },
};
static uint8_t tint_map[NUM_TINTS][256]; /* by glyph shade 0-15 (top bits unused) */
static const gfx_color *tint_palette;

static uint32_t read_u32(const uint8_t *p)
{
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static const char *load_font(font_t *f, const char *name)
{
    f->data = pak_load(name, &f->size);
    if (!f->data)
        return "font missing from DATA.PAK";
    const uint8_t *d = f->data;
    if (f->size < HEADER_SIZE + 256 + 4 * 256 || memcmp(d, "FJFN", 4) != 0)
        return "bad font file";
    f->height = d[4];
    f->ascent = d[5];
    f->cap = d[6];
    f->spacing = (int8_t)d[7];
    f->space = d[8];
    f->tint = d[9] < NUM_TINTS ? (tint_id)d[9] : TINT_CHROME;
    f->widths = d + HEADER_SIZE;
    for (int c = 0; c < 256; c++) {
        f->glyph[c] = NULL;
        if (!f->widths[c])
            continue;
        uint32_t off = read_u32(d + HEADER_SIZE + 256 + 4 * c);
        if (off < HEADER_SIZE + 256 + 4 * 256 || off + (uint32_t)f->widths[c] * f->height > f->size)
            return "bad glyph in font file";
        f->glyph[c] = d + off;
    }
    if (!f->glyph['?'])
        return "font has no '?' glyph";
    return NULL;
}

const char *font_init(const gfx_color *palette)
{
    for (int i = 0; i < NUM_FONTS; i++) {
        const char *err = load_font(&fonts[i], font_names[i]);
        if (err) {
            font_shutdown();
            return err;
        }
    }
    tint_palette = NULL;
    font_set_palette(palette);
    return NULL;
}

void font_shutdown(void)
{
    for (int i = 0; i < NUM_FONTS; i++) {
        free(fonts[i].data);
        memset(&fonts[i], 0, sizeof fonts[i]);
    }
}

static int nearest_color(const gfx_color *pal, int r, int g, int b)
{
    int best = 0;
    long best_d = -1;
    for (int i = 0; i < 256; i++) {
        long dr = pal[i].r - r, dg = pal[i].g - g, db = pal[i].b - b;
        long d = 2 * dr * dr + 4 * dg * dg + 3 * db * db;
        if (best_d < 0 || d < best_d) {
            best = i;
            best_d = d;
        }
    }
    return best;
}

void font_set_palette(const gfx_color *palette)
{
    if (palette == tint_palette)
        return;
    tint_palette = palette;
    for (int t = 0; t < NUM_TINTS; t++) {
        for (int s = 0; s < 16; s++) {
            int c[3];
            for (int k = 0; k < 3; k++) {
                int mid = tint_ramps[t].mid[k], top = tint_ramps[t].top[k];
                /* s/15 <= 0.7: black to mid; above: mid to top. */
                c[k] = s * 10 <= 15 * 7 ? mid * s * 10 / (15 * 7)
                                        : mid + (top - mid) * (s * 10 - 105) / 45;
            }
            tint_map[t][s] = (uint8_t)nearest_color(palette, c[0], c[1], c[2]);
        }
        for (int i = 16; i < 256; i++)
            tint_map[t][i] = tint_map[t][i & 15];
    }
}

/* The letters Polish needs beyond Latin-1 live in the font's unused slots
   0x80-0x8F: this table (the same as EXTRA_LETTERS in tools/mkpak.py) gives
   each one's Unicode value, in slot order. */
static const unsigned short extra_letters[16] = {
    0x0104, 0x0105, 0x0106, 0x0107, 0x0118, 0x0119, 0x0141, 0x0142,
    0x0143, 0x0144, 0x015A, 0x015B, 0x0179, 0x017A, 0x017B, 0x017C
};

/* Decodes the next character: UTF-8 up to U+00FF, the Polish letters above
   as their slots, '?' for any other, and any byte that does not start a
   valid sequence as Latin-1. */
static int next_char(const unsigned char **s)
{
    const unsigned char *p = *s;
    int c = *p++;
    int extra = (c & 0xE0) == 0xC0 ? 1 : (c & 0xF0) == 0xE0 ? 2 : (c & 0xF8) == 0xF0 ? 3 : 0;
    if (extra) {
        int cp = c & (0x3F >> extra);
        int i;
        for (i = 0; i < extra && (p[i] & 0xC0) == 0x80; i++)
            cp = cp << 6 | (p[i] & 0x3F);
        if (i == extra) {
            *s = p + extra;
            if (cp <= 0xFF)
                return cp;
            for (int k = 0; k < 16; k++)
                if (extra_letters[k] == cp)
                    return 0x80 + k;
            return '?';
        }
    }
    *s = p;
    return c;
}

static int glyph_of(const font_t *f, int c)
{
    return f->glyph[c] ? c : '?';
}

static int width_n(const font_t *f, const char *text, size_t len)
{
    const unsigned char *s = (const unsigned char *)text, *end = s + len;
    int w = 0, n = 0;
    while (s < end) {
        int c = next_char(&s);
        if (c == '\n')
            continue;
        w += f->widths[glyph_of(f, c)];
        n++;
    }
    return n ? w + (n - 1) * f->spacing : 0;
}

static void draw_glyph(const font_t *f, int x, int y, int c, const uint8_t *map)
{
    gfx_draw(x, y, f->widths[c], f->height, f->glyph[c], f->widths[c], map, TRANSPARENT);
}

static int draw_n(const font_t *f, int x, int y, const char *text, size_t len, tint_id tint)
{
    const uint8_t *map = tint_map[tint == TINT_DEFAULT ? f->tint : tint];
    const unsigned char *s = (const unsigned char *)text, *end = s + len;
    int first = 1;
    while (s < end) {
        int c = next_char(&s);
        if (c == '\n')
            continue;
        if (!first)
            x += f->spacing;
        first = 0;
        c = glyph_of(f, c);
        draw_glyph(f, x, y - f->ascent, c, map);
        x += f->widths[c];
    }
    return x;
}

int font_draw(font_id font, int x, int y, const char *text, tint_id tint)
{
    return draw_n(&fonts[font], x, y, text, strlen(text), tint);
}

int font_draw_centered(font_id font, int y, const char *text, tint_id tint)
{
    int x = (SCREEN_W - font_width(font, text)) / 2;
    font_draw(font, x, y, text, tint);
    return x;
}

static int wrapped(font_id font, int x, int y, int width, const char *text, tint_id tint,
                   int top, int bottom)
{
    const font_t *f = &fonts[font];
    int lines = 0;
    const char *line = text;
    while (*line) {
        /* Take words while they fit; a word wider than the line goes on a
           line of its own (and is clipped by the screen). */
        const char *end = line, *p = line;
        while (*p && *p != '\n') {
            const char *word_end = p;
            while (*word_end && *word_end != ' ' && *word_end != '\n')
                word_end++;
            if (end != line && width_n(f, line, (size_t)(word_end - line)) > width)
                break;
            end = word_end;
            p = word_end;
            while (*p == ' ')
                p++;
        }
        int ly = y + lines * font_line_height(font);
        if (ly - f->ascent >= top && ly - f->ascent + f->height <= bottom)
            draw_n(f, x, ly, line, (size_t)(end - line), tint);
        lines++;
        line = p;
        if (*line == '\n')
            line++;
        else
            while (*line == ' ')
                line++;
    }
    return lines;
}

int font_draw_wrapped(font_id font, int x, int y, int width, const char *text, tint_id tint)
{
    return wrapped(font, x, y, width, text, tint, INT_MIN, INT_MAX);
}

int font_draw_wrapped_clipped(font_id font, int x, int y, int width, const char *text,
                              tint_id tint, int top, int bottom)
{
    return wrapped(font, x, y, width, text, tint, top, bottom);
}

int font_width(font_id font, const char *text)
{
    return width_n(&fonts[font], text, strlen(text));
}

int font_cap_height(font_id font)
{
    return fonts[font].cap;
}

int font_line_height(font_id font)
{
    return fonts[font].cap + fonts[font].cap / 2 + 1;
}
