#ifndef FJ_ZONE_H
#define FJ_ZONE_H

/*
 * The level zone: memory that everything belonging to a level comes from
 * (the map, its textures, flats and sprites, the things in it) and goes
 * back to when the level ends.
 *
 * On DOS the C library's allocator keeps freed blocks for requests of the
 * same size, so loading one level after another, each with its own sizes,
 * grew the heap until 8 MB ran out. In the zone neighbouring free blocks
 * join up again, so each level starts with all of it free.
 */

#include <stddef.h>
#include <stdint.h>

void *z_malloc(size_t n);
void *z_calloc(size_t count, size_t size);
/* Frees what z_malloc, z_calloc, z_pak_load, malloc or calloc returned. */
void z_free(void *p);
/* pak_load() into the zone. */
void *z_pak_load(const char *name, uint32_t *size);

/* For -bench: how big the zone has grown, and the bytes asked for that it
   couldn't give. */
void zone_stats(size_t *size, size_t *spilled);

#endif
