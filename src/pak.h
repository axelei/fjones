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

/* Loose files under `dir` (a mod's folder) stand for the entries of the same
   names, or are added to them; a folder added later goes over the ones before.
   `label` names the mod in messages and must last. `check` says why a file
   can't be used (NULL if it can, "" to pass over it in silence); `head` is
   the start of the PAK's own entry of that name, or NULL. After pak_open. */
typedef const char *(*pak_check_t)(const char *name, const uint8_t *data, uint32_t size,
                                   const uint8_t *head, uint32_t orig_size);
void pak_add_dir(const char *dir, const char *label, pak_check_t check);
/* Every name in a folder but the ones starting with a dot. */
typedef void (*pak_found_t)(void *ctx, const char *name, bool folder);
void pak_list(const char *dir, pak_found_t found, void *ctx);
/* The first thing of a mod's not used, "name (why)", and how many; NULL if none. */
const char *pak_warning(int *count);
/* Goes back to the PAK's own entry, when a loose file proves bad later.
   False if there was no loose file over one. */
bool pak_reject(int index, const char *why);
/* A text entry is made of layers: the PAK's own, then each mod's that has the
   file, in order (only .ini files keep the earlier mods'). Each is loaded on
   its own (free it); *label is its mod, NULL for the PAK's. */
int pak_layers(int index);
void *pak_load_layer(int index, int layer, uint32_t *size, const char **label);
bool pak_has_loose_maps(void);
bool pak_is_loose(int index);
/* Adds to what pak_warning tells: "name (why)". */
void pak_warn(const char *name, const char *why);

/* A session: a network game on a host's maps and rules. Ours are put away,
   and files held in memory are laid over the rest, until it ends. Entry
   numbers found before stay good. */
bool pak_session_begin(void);
/* `data` (malloc'd) is taken over; false if it was not used. */
bool pak_session_add(const char *name, void *data, uint32_t size, pak_check_t check);
bool pak_session_active(void);
/* Is this entry (also) one of the game's own, in DATA.PAK? */
bool pak_in_pak(int index);
/* Is a mod's file of this name part of what a host and its guests must share
   (and of what a session puts away): maps, rules.ini, and the textures, flats
   and decals that are not in DATA.PAK? */
bool pak_shared(int index);
void pak_session_end(void);

#endif
