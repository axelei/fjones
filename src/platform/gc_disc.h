#ifndef FJ_GC_DISC_H
#define FJ_GC_DISC_H

#include <stdbool.h>

/* Makes the disc's files readable as "dvd:/NAME". False with no disc, or one that isn't ours to read. */
bool gc_disc_mount(void);

#endif
