#ifndef FJ_DOS_BANNER_H
#define FJ_DOS_BANNER_H

/*
 * The title in big letters for the DOS text screen: "FRANKIE" (which = 0) and
 * "JONES 3D" (1) in figlet's Colossal font, plain ASCII, under 80 columns.
 * Returns the rows and sets *rows to how many. Made by tools/gen_dos_banner.py.
 * Pure data, no DOS calls: tools can use it on any machine.
 */

const char *const *dos_banner(int which, int *rows);

#endif
