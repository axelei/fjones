#ifndef FJ_GAME_H
#define FJ_GAME_H

#include <stdbool.h>
#include <stddef.h>

/* Game ticks run at a fixed rate: 35 Hz, half the VGA mode 13h refresh. */
#define GAME_TICK_HZ 35

/* Levels are maps/level01.map .. levelNN.map, played in order. */
#define NUM_LEVELS 32 /* ours */
#define MAX_LEVELS 99 /* with a mod's (rules.ini) */
extern int num_levels;

/* Loads resources from the open DATA.PAK. Returns NULL on success, or an
   error message. */
/* lang: language code from the command line (-lang), or NULL for the
   system's. */
const char *game_init(const char *lang);
void game_shutdown(void);
/* Advances one fixed tick. Returns false when the game wants to quit. */
bool game_update(void);
void game_draw(void);
/* After game_update returned false: why, if it was an error (else NULL). */
const char *game_error(void);

/* Playing with others (see net_server.h, net_guest.h): host a game for up to `max_players` on `port`
   and start it, or join the one at "host[:port]". */
/* deathmatch: a match to `frag_limit` frags and/or `time_limit_minutes` (0: none), then the level starts again. */
/* The name and colour made up for this player (profile.c) go in the settings file when first used, so that they stay. */
void game_keep_net_player(void);
/* (-map N) A new game starting at level N. */
void game_start_at(int skill, int n);
bool game_net_host(unsigned port, int max_players, int skill, int respawn, int respawn_secs, int deathmatch,
                   int time_limit_minutes, int frag_limit, bool friendly_fire, int dm_start_map);
bool game_net_join(const char *host);
bool game_networked(void); /* hosting or a guest */
/* Whether there are other people in the game: a guest, or a host someone has joined. With bots only it is a
   single player's game, which pauses and can be saved. */
bool game_has_others(void);
bool game_net_hosting(void);
void game_net_leave(void); /* leaves the network game (a host ends it for the guests) for the title screen */
#define NUM_DM_MAPS 8 /* ours: maps/dm01.map ... */
/* The deathmatch arenas: ours, and every map of the mods, by file name
   without folder or extension. i from 1. */
int dm_map_count(void);
const char *dm_map_name(int i);
/* A line about what the game is doing, for a crash report. */
void game_describe(char *buf, size_t size);
/* Loads every level, to see that they are all sound: NULL, or what is wrong. */
const char *game_check_maps(void);

#endif
