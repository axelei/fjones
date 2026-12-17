#ifndef FJ_DOS_BANNER_H
#define FJ_DOS_BANNER_H

/*
 * The title in big letters for the DOS text screen: a 3x5 pixel font drawn
 * with the half-block characters of code page 437 (0xDB full, 0xDF upper
 * half, 0xDC lower half), so five pixel rows take three text rows. Pure
 * code, no DOS calls: tools can run it on any machine.
 */

#define BANNER_ROWS 3
#define BANNER_MAX  79

/* Draws `text` (A-Z, 3, space) into out[0..2], each row NUL-terminated and
   `scale` columns to a pixel; returns its width, or 0 if it is too wide. */
int dos_banner(const char *text, int scale, char out[BANNER_ROWS][BANNER_MAX + 1]);

#endif
