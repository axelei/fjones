#ifndef FJ_MODS_H
#define FJ_MODS_H

#include <stdint.h>

/* The check of a loose file in mods/, for pak_add_dir. */
const char *mods_check(const char *name, const uint8_t *data, uint32_t size, const uint8_t *head,
                       uint32_t orig_size);

#endif
