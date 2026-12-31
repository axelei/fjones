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

/* Our formats start with "FJ", their version and a 0 (tools/mkpak.py); what is
   read of an entry is what follows. */
#define PAK_FORMAT_VERSION 1
#define PAK_FORMAT_HEADER  4
bool pak_has_header(const char *name);

/* Loose files under `dir` (the mods/ folder) stand for the PAK's entries of
   the same names, or are added to them. `check` says why a file can't be
   used (NULL if it can, "" to pass over it in silence); `head` is the start
   of the entry it would replace, or NULL. Call once, after pak_open. */
typedef const char *(*pak_check_t)(const char *name, const uint8_t *data, uint32_t size,
                                   const uint8_t *head, uint32_t orig_size);
void pak_add_dir(const char *dir, pak_check_t check);
/* The first loose file not used, "name (why)", and how many; NULL if none. */
const char *pak_warning(int *count);
/* Goes back to the PAK's own entry, when a loose file proves bad later.
   False if there was no loose file over one. */
bool pak_reject(int index, const char *why);
/* The PAK's own file behind a loose one (free it); NULL if there is none. */
void *pak_load_base(const char *name, uint32_t *size);
bool pak_has_loose_maps(void);
bool pak_is_loose(int index);
/* Adds to what pak_warning tells: "name (why)". */
void pak_warn(const char *name, const char *why);

#endif
