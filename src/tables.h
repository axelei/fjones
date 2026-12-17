#ifndef FJ_TABLES_H
#define FJ_TABLES_H

/*
 * Angles and trigonometry. Angles are binary angle measurement (BAM): the
 * full circle is 2^32, so they wrap for free. Lookup tables use the top 13
 * bits ("fine angles").
 */

#include <stdint.h>

#include "fixed.h"

typedef uint32_t angle_t;

#define ANG45  0x20000000u
#define ANG90  0x40000000u
#define ANG180 0x80000000u
#define ANG270 0xc0000000u

#define FINEANGLES       8192
#define FINEMASK         (FINEANGLES - 1)
#define ANGLETOFINESHIFT 19

#define SLOPERANGE 2048

extern fixed_t finesine[5 * FINEANGLES / 4];
extern fixed_t *const finecosine;
/* tan of fine angles -90..+90 degrees, index 0 = -90 */
extern fixed_t finetangent[FINEANGLES / 2];
/* atan(i / SLOPERANGE) as BAM, i = 0..SLOPERANGE */
extern angle_t tantoangle[SLOPERANGE + 1];

void tables_init(void);
/* What each level (0..255) of a colour becomes with gamma correction `level` (0..4). */
const uint8_t *tables_gamma(int level);

/* Angle of the vector (x, y), 0 = east, counter-clockwise. */
angle_t vector_to_angle(fixed_t x, fixed_t y);
/* Cheap distance approximation (within a few percent). */
fixed_t approx_distance(fixed_t dx, fixed_t dy);

#endif
