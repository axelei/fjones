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

#endif
