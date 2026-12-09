#ifndef FJ_PAK_H
#define FJ_PAK_H

/*
 * Read-only access to DATA.PAK. The header and directory are read at open
 * time; entry data is read from disk on demand. Built by tools/mkpak.py,
 * which documents the file format.
 */

#include <stdbool.h>
#include <stdint.h>

bool pak_open(const char *path);
void pak_close(void);
/* Describes why the last failing pak_* call failed. */
const char *pak_error(void);

/* Returns the index of the named entry (e.g. "gfx/title.pal"), or -1. */
int pak_find(const char *name);
/* While set (e.g. "lang/es/"), pak_find() and pak_load() look for
   prefix + name first, so resources can have per-language versions.
   NULL clears it. */
void pak_set_prefix(const char *prefix);
uint32_t pak_entry_size(int index);
/* Reads the whole entry into dst, which must hold pak_entry_size() bytes. */
bool pak_read(int index, void *dst);

/* Reads n bytes from `offset` into the entry into dst. */
bool pak_read_part(int index, uint32_t offset, uint32_t n, void *dst);

/* The entries, by index (0 .. pak_count() - 1), in name order. */
int pak_count(void);
const char *pak_name(int index);

/* Reads the named entry into a malloc'd buffer the caller must free().
   Stores the size in *size if size is not NULL. Returns NULL on failure. */
void *pak_load(const char *name, uint32_t *size);

#endif
