#ifndef FJ_NET_WORLD_H
#define FJ_NET_WORLD_H

/*
 * How the level itself (doors, lifts, lights, switches) is told to a guest: each guest loads
 * the level, so it has the starting state; the host tells it the sectors and lines that have
 * changed since the last frame the guest said it has, each with its values (what differs from
 * the start). A sector or line told again is just told again: the guest takes the newest.
 */

#include "level.h"
#include "net_msg.h"

typedef struct {
    int32_t floor, ceil, water;
    int16_t light, floorpic, ceilingpic, newpic, damage, health;
} secstate_t;

/* The level as the game has it, as far as it changes. */
typedef struct {
    secstate_t *sec;
    int16_t *line;     /* switchtics */
    int nsec, nline;
} worldstate_t;

bool world_alloc(worldstate_t *w, int nsec, int nline);
void world_free(worldstate_t *w);
/* The game's level now (allocating if needed). */
bool world_capture(worldstate_t *w);
bool world_equal(const worldstate_t *a, const worldstate_t *b);
/* Puts a guest's picture of the level into the game (phase 3). */
void world_apply(const worldstate_t *w, uint32_t tic); /* tic: the host tic it shows */
/* A guest sees the doors and lifts glide between the pictures (they come every few tics): the heights told
   are walked to over the tics, a step each guest tic. A new level starts afresh. */
void world_smooth_reset(void);
void world_smooth_step(void);

/* The host's record of what changed when. */
typedef struct {
    worldstate_t init, cur;
    uint32_t *sec_stamp, *line_stamp;   /* when it last changed, as a count of changes (each has a number of its own); 0: never */
    uint32_t counter;                   /* the newest number given */
    int *order;                         /* (room for wt_write to put the changed ones in order of their numbers) */
} worldtrack_t;

bool wt_start(worldtrack_t *t);              /* the level has just been loaded */
void wt_free(worldtrack_t *t);
void wt_update(worldtrack_t *t, uint32_t tic);
/* Writes what changed after `base` (as far as `budget` bytes go), the oldest changes first: the guest then has
   everything up to the number returned (all the changes so far if *complete). A guest that says it has a frame
   has it up to that frame's number: so there is always progress, however much has changed. */
uint32_t wt_write(const worldtrack_t *t, netmsg_t *m, uint32_t base, int budget, bool *complete);
/* A guest takes it in: `w` starts as `init` and is changed. False if damaged. */
bool world_read(netmsg_t *m, worldstate_t *w, const worldstate_t *init);

#endif
