#ifndef FJ_GAME_H
#define FJ_GAME_H

#include <stdbool.h>
#include <stddef.h>

/* Game ticks run at a fixed rate: 35 Hz, half the VGA mode 13h refresh. */
#define GAME_TICK_HZ 35

/* Levels are maps/level01.map .. levelNN.map, played in order. */
#define NUM_LEVELS 32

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

/* Developer benchmark (-bench): starts level 1 in resolution `res` and
   detail `detail` (-1: as set), turns once on the spot over `frames`
   frames, and appends the time per frame to the file at `path`. Call
   instead of the game loop, after plat_init. */
void game_bench(int res, int detail, int skill, int frames, const char *path);
/* Plays through every level for the tests (tools/test_game.py): loads each, draws it from
   `positions` places, runs `tics` tics asleep and awake, saves and loads it, and logs
   one line each to `path` (and "testlevels: PASS" or "FAIL ..." last). 0 if all passed. */
int game_test_levels(int res, int detail, int skill, int positions, int tics, const char *path);
/* -testmulti [players]: every level with that many players (default 4): where they start, every
   one's view drawn, and the same tics played twice for the same result. 0 if all passed. */
int game_test_net(int res, int detail, int skill, int guests, int tics, int loss, int latency, const char *path);
/* Playing with others (see net_server.h, net_guest.h): host a game for up to `max_players` on `port`
   and start it, or join the one at "host[:port]". */
/* deathmatch: a match to `frag_limit` frags and/or `time_limit_minutes` (0: none), then the level starts again. */
/* The name and colour made up for this player (profile.c) go in the settings file when first used, so that they stay. */
void game_keep_net_player(void);
bool game_net_host(unsigned port, int max_players, int skill, int respawn, int respawn_secs, int deathmatch,
                   int time_limit_minutes, int frag_limit, bool friendly_fire, int dm_start_map);
bool game_net_join(const char *host);
bool game_networked(void); /* hosting or a guest */
bool game_net_hosting(void);
void game_net_leave(void); /* leaves the network game (a host ends it for the guests) for the title screen */
#define NUM_DM_MAPS 8 /* maps/dm01.map ... */
int game_test_host(int res, int detail, int skill, unsigned port, int guests, int tics, int level, const char *path);
int game_test_guest(int res, int detail, int skill, const char *host, int tics, const char *path);
int game_test_link(const char *mode, const char *path);
int game_test_browse(const char *path);
int game_test_dm(int res, int detail, int skill, int count, int tics, const char *path);
int game_test_coop(int res, int detail, int skill, const char *path);
int game_test_multi(int res, int detail, int skill, int players, int tics, const char *path);
/* -testlang: the biggest levels with every language switched to, twice over, while playing. */
int game_test_languages(int res, int detail, int skill, const char *path);
/* A line about what the game is doing, for a crash report. */
void game_describe(char *buf, size_t size);
/* Loads every level, to see that they are all sound: NULL, or what is wrong. */
const char *game_check_maps(void);

#endif
