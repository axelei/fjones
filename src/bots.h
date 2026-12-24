#ifndef FJ_BOTS_H
#define FJ_BOTS_H

/*
 * Computer players of a hosted game: co-op companions and deathmatch opponents. A bot fills a player's slot and each tic makes
 * the ticcmd_t a person would: the rest of the game treats it as any other player, except that
 * it presses no switch or exit, sets off no one-time trigger, finds no secret, is shoved out of
 * people's way and takes only what they do not miss (p_spec.c, p_map.c, p_user.c ask players[i].bot).
 *
 * It does not work out ways about a level. In co-op it walks where a person has walked, and
 * when that fails it reappears out of their sight. In deathmatch it goes by the map's waypoints
 * (tools/botroutes.py); on a map without them it only wanders and fights what it sees.
 */

#include "play.h"

typedef enum { BOT_EASY, BOT_NORMAL, BOT_HARD, NUM_BOT_SKILLS } bot_skill_t;

/* What the next game hosted has: how many, and how well they play. */
void bots_configure(int count, bot_skill_t skill);
int bots_configured(void);
bot_skill_t bots_configured_skill(void);
/* Whether they pass remarks in the chat (on unless turned off). */
void bots_set_chatter(bool on);
void bots_forget_trouble(int i); /* (tests) */
/* A player was hurt by another (`source`: what did it, NULL the world): a bot concerned may say something. */
void bots_hurt(const player_t *victim, const mobj_t *source, bool died);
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
