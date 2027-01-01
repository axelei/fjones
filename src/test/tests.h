#ifndef FJ_TESTS_H
#define FJ_TESTS_H

/* What game_tests.c offers. */

#include "game.h"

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
int game_test_host(int res, int detail, int skill, unsigned port, int guests, int tics, int level, const char *path);
int game_test_guest(int res, int detail, int skill, const char *host, int tics, const char *path);
int game_test_link(const char *mode, const char *path);
int game_test_browse(const char *path);
int game_test_dm(int res, int detail, int skill, int count, int tics, const char *path);
int game_test_coop(int res, int detail, int skill, const char *path);
int game_test_multi(int res, int detail, int skill, int players, int tics, const char *path);
/* -testsplit: split screen, the second player on a scripted pad. */
int game_test_split(int res, int detail, int skill, const char *path);
/* -testlang: the biggest levels with every language switched to, twice over, while playing. */
int game_test_languages(int res, int detail, int skill, const char *path);

#endif
