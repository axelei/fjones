#ifndef FJ_SCORES_H
#define FJ_SCORES_H

/*
 * The high scores: the best of each level, a table for each difficulty
 * (skill_t, play.h), kept in FJSCORES.DAT beside the saved games. Each
 * figure is a record of its own: the best score may come from one run and
 * the best time from another.
 */

#include <stdbool.h>

typedef struct {
    bool done;      /* the level has been finished: the rest means something */
    long score;     /* points made in the level */
    int kills;      /* % of the monsters */
    int treasure;   /* % */
    int secrets;    /* % */
    int seconds;    /* the shortest time */
} record_t;

/* The record of level n (1..NUM_LEVELS) at this difficulty. */
const record_t *scores_get(int skill, int n);
/* A level was finished with these figures: keeps whatever beats the record,
   and writes the file. True if it beat any of an earlier record. */
bool scores_submit(int skill, int n, const record_t *run);

#endif
