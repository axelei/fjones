#ifndef FJ_BOTS_H
#define FJ_BOTS_H

/*
 * Computer companions of a hosted co-op game. A bot fills a player's slot and each tic makes
 * the ticcmd_t a person would: the rest of the game treats it as any other player, except that
 * it presses no switch or exit, sets off no one-time trigger, finds no secret and leaves the
 * pickups to the people (p_spec.c, p_map.c, p_user.c ask players[i].bot).
 *
 * It does not find its way about a level: it walks where a person has walked, and when that
 * fails it reappears out of their sight.
 */

#include "play.h"

typedef enum { BOT_EASY, BOT_NORMAL, BOT_HARD, NUM_BOT_SKILLS } bot_skill_t;

/* What the next game hosted has: how many, and how well they play. */
void bots_configure(int count, bot_skill_t skill);
int bots_configured(void);
/* Puts them in free slots (from 1 up, below `max_players`); they appear when a level starts. */
void bots_add(int max_players);
/* A level has started: they are taken out if memory is too short for them. */
void bots_level_start(void);
/* One bot gives up its slot to a person joining: the slot, or -1 if there is no bot. */
int bots_give_way(int max_players);
void bots_remove_all(void);
int bots_count(void);
/* Before a tic: what each bot does in it. */
void bots_think(ticcmd_t *cmds);
/* What a bot walking over something takes: false leaves it for the people. */
bool bots_may_take(const player_t *pl, const mobjinfo_t *info);

#endif
