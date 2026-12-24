#ifndef FJ_ACHIEVEMENTS_H
#define FJ_ACHIEVEMENTS_H

/*
 * The achievements: what has been unlocked, kept in FJACH.DAT beside the high
 * scores (so loading a saved game takes nothing away), and what is watched
 * during a level for the ones that need it. A game in which a cheat was used
 * is marked, in its saved games too, and counts for no achievement (nor high
 * score); test runs never unlock anything.
 */

#include <stdbool.h>

/* In the order of the list, and of the texts in lang.h (name, then
   description, of each). */
typedef enum {
    ACH_LEVEL1, ACH_LEVEL8, ACH_LEVEL16, ACH_LEVEL24, ACH_LEVEL32, ACH_HARD_GAME,
    ACH_SECRETS, ACH_TREASURE, ACH_PERFECT, ACH_ALL_SECRETS,
    ACH_KILLS100, ACH_KILLS1000, ACH_KILLS10000, ACH_GRENADE, ACH_KNIFE,
    ACH_UNHURT, ACH_QUICK, ACH_HARD_FIRST,
    ACH_COOP, ACH_DEATHMATCH, ACH_DM_BOTS,
    ACH_COUNT
} ach_t;

/* What has happened on the level being played (ach_level_flags). */
#define ACHF_HURT  1u /* the player was hurt */
#define ACHF_SHOT  2u /* something other than the knife was used */
#define ACHF_RETRY 4u /* the player died, or a saved game was loaded */

void ach_unlock(ach_t a);
bool ach_unlocked(ach_t a);
/* The next one just unlocked, to be told about, or -1. ach_peek looks at the
   i-th waiting without taking it. */
int ach_pop(void);
int ach_peek(int i);

/* A monster the player killed. */
void ach_kill(void);
/* Level n (1..NUM_LEVELS) was finished with all its secrets found. */
void ach_level_secrets(int n);

/* A level is started afresh: what was watched starts again. */
void ach_level_start(unsigned flags);
void ach_level_note(unsigned flag);
unsigned ach_level_flags(void);

/* Nothing is unlocked or written for the rest of the run (tests, the bot). */
void ach_disable(void);
/* Writes what is not on disk yet (the kills). */
void ach_flush(void);

#endif
