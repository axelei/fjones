#ifndef FJ_AMBIENT_H
#define FJ_AMBIENT_H

/*
 * The world getting on with itself: weather under the open sky, critters
 * underfoot, and the sound of the player's own steps. Set by the DETAIL
 * AMOUNT option (see fx.h for the table), and like the other effects only
 * looks and sounds: nothing here changes how the game plays, and none of it
 * is saved.
 */

#include "play.h"

#define MAX_DROPS    128
#define MAX_CRITTERS 16

enum { WEATHER_CLEAR, WEATHER_RAIN, WEATHER_SNOW };

/* A raindrop or snowflake. */
typedef struct {
    fixed_t x, y, z;
    fixed_t floor;   /* where it ends */
    bool falling;
} drop_t;

typedef struct {
    fixed_t x, y;
    fixed_t vx, vy;
    const sector_t *sector; /* the one it is in: its floor and its light */
    int16_t timer;          /* tics before it thinks again */
    uint8_t kind;           /* CRITTER_* */
    bool alive;
} critter_t;

enum { CRITTER_CHICKEN, CRITTER_RAT };

extern drop_t drops[MAX_DROPS];
extern int numdrops;      /* 0: no weather now */
extern int weather;       /* WEATHER_* */
extern critter_t critters[MAX_CRITTERS];

/* Loads the pictures; NULL, or an error message. */
const char *p_init_ambient(void);
/* The weather of the level being played. */
void p_set_weather(int kind);
void p_clear_ambient(void);
/* A tic. */
void p_run_ambient(void);

/* The picture of a critter now; mirrored (SPR_FLIP) if it heads to the
   left as seen along `view`. */
int p_critter_sprite(const critter_t *c, angle_t view);
/* The palette colour rain or snow is drawn in. */
uint8_t p_drop_colour(void);

/* The player's shot, from (x, y, z) to (x2, y2, z2): kills what it passes. */
void p_shoot_critters(fixed_t x, fixed_t y, fixed_t z, fixed_t x2, fixed_t y2, fixed_t z2);
/* A blast kills the critters near it. */
void p_blast_critters(fixed_t x, fixed_t y);

#endif
