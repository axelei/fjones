#ifndef FJ_MODS_H
#define FJ_MODS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The players' mods: each a folder in mods/, turned on or off in the game
   (Options). See docs/MODS.md. */

typedef struct {
    char folder[32];
    char name[40], author[40], description[80]; /* from its mod.ini; name: else the folder */
    bool on;
    bool in_save; /* its folder is in the save directory's mods/, not the game's */
} mod_t;

/* Finds the mods and lays the ones turned on over DATA.PAK, in their order.
   After pak_open, and once the save folder can be read. */
void mods_load(void);
int mods_count(void);
const mod_t *mods_get(int i);
/* On or off, and one place up or down (-1 or 1) in the order: both are kept,
   and count from the next start. */
void mods_toggle(int i);
void mods_move(int i, int by);
/* Does the list differ from what was loaded at this start? */
bool mods_changed(void);
/* The path of the last loaded mod's file `name`, for what isn't read through
   pak.h; NULL if none has it. */
const char *mods_file(const char *name, char *path, size_t size);

/* A number for the maps and rules in play that are not the game's own (0:
   none): what a saved game was made with, and what a host and its guests must
   share. Pictures, sounds and texts don't count. */
uint32_t mods_hash(void);

/* A PC with less than the 16 MB that is recommended for playing with mods,
   and mods that change something (DOS only). Told at the start how much
   memory there was. */
void mods_note_memory(uint32_t free_kb);
bool mods_short_of_memory(void);

/* What a guest without them is given: the mods' maps and rules, and the
   textures, flats and decals they add, in one piece. The host's is made once
   and kept; NULL if it would be over MODS_BUNDLE_MAX. */
#ifdef FJ_PLATFORM_DOS
#define MODS_BUNDLE_MAX (2u << 20)
#else
#define MODS_BUNDLE_MAX (8u << 20)
#endif
const uint8_t *mods_bundle(uint32_t *size);
/* A guest takes a host's (untrusted) bundle: a pak session with our maps and
   rules put away and its files in their place. False, and no session, if
   anything in it is not as it should be. */
bool mods_session_begin(const uint8_t *data, uint32_t size);
void mods_session_end(void);

/* A host's bundle kept from an earlier game, by the host's mods_hash: the
   caller frees it, NULL if there is none. It is as untrusted as a download. */
uint8_t *mods_cache_load(uint32_t hash, uint32_t *size);
void mods_cache_save(uint32_t hash, const uint8_t *data, uint32_t size);

#endif
