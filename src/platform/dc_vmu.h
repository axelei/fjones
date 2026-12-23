#ifndef FJ_DC_VMU_H
#define FJ_DC_VMU_H
#include <stdbool.h>

/* Makes "/card/" of the first memory unit (VMU) found, with what it has of the game's files; false if
   there is none. */
bool dc_vmu_mount(void);

#endif
