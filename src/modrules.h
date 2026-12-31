#ifndef FJ_MODRULES_H
#define FJ_MODRULES_H

#include <stdbool.h>

/* A mod's rules.ini (docs/MODS.md): monsters, weapons, ammo, things and the
   levels. Read once, at startup, over the game's own tables; what it gets
   wrong is left out and named (pak_warning). */
void modrules_load(void);
/* Read again, over the game's own tables: the rules in the pack have changed. */
void modrules_reload(void);
/* Did it change anything? Achievements and level records are then off. */
bool modrules_active(void);
const char *modrules_level_name(int n); /* NULL: the map's */
int modrules_weather(int n);            /* a WEATHER_*, or -1: as ours */

#endif
