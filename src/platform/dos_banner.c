#include "dos_banner.h"

#include <string.h>

/* 3 wide, 5 high: one string of 15 bits per letter, row by row. */
static const struct { char ch; const char *bits; } glyphs[] = {
    { 'A', "010101111101101" }, { 'D', "110101101101110" }, { 'E', "111100110100111" },
    { 'F', "111100110100100" }, { 'I', "111010010010111" }, { 'J', "001001001101010" },
    { 'K', "101101110101101" }, { 'N', "101111111101101" }, { 'O', "010101101101010" },
    { 'R', "110101110101101" }, { 'S', "011100010001110" }, { '3', "110001010001110" },
};

static const char *glyph_for(char c)
{
    for (size_t i = 0; i < sizeof glyphs / sizeof glyphs[0]; i++)
        if (glyphs[i].ch == c)
            return glyphs[i].bits;
    return NULL;
}

int dos_banner(const char *text, int scale, char out[BANNER_ROWS][BANNER_MAX + 1])
{
    int width = 0;
    for (const char *p = text; *p; p++)
        width += (glyph_for(*p) ? 3 * scale : 2 * scale) + (p[1] ? 1 : 0);
    if (width > BANNER_MAX)
        return 0;
    for (int r = 0; r < BANNER_ROWS; r++) {
        int n = 0;
        for (const char *p = text; *p; p++) {
            const char *g = glyph_for(*p);
            int cols = g ? 3 : 2;
            for (int c = 0; c < cols * scale; c++) {
                int px = c / scale;
                int top = g && g[(2 * r) * 3 + px] == '1';
                int low = g && 2 * r + 1 < 5 && g[(2 * r + 1) * 3 + px] == '1';
                out[r][n++] = top && low ? (char)0xDB : top ? (char)0xDF : low ? (char)0xDC : ' ';
            }
            if (p[1])
                out[r][n++] = ' ';
        }
        out[r][n] = '\0';
    }
    return width;
}
