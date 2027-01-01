#ifndef FJ_FX_H
#define FJ_FX_H

/*
 * The passing effects the DETAIL AMOUNT option adds, on top of the marks
 * that stay (marks.h): bits that fly (casings, sparks, debris, smoke),
 * explosions lighting the room and shaking the view, bloody footprints.
 * Like the marks they are only looks, with their own dice: nothing here
 * changes how the game plays, and none of it is saved.
 *
 *                         off  low  normal  high
 *   smoke puffs a blast    3    3     all    all
 *   far clutter drawn      no   no    yes    yes
 *   debris                 -    -     few    many
 *   smoke after blasts     -    -     short  long
 *   sparks off metal       -    -     yes    yes
 *   blasts light the room  -    -     yes    yes, and plasma bolts
 *   blasts shake the view  -    -     yes    yes
 *   casings from guns      -    -     -      yes
 *   sparkles at the life   -    12    24     40, and the room lights up
 *   force
 *   bloody footprints      -    -     -      yes
 *   blood flying off hits  -    few   more   lots, staining the floor
 *   where you're hit from  -    yes   yes    yes
 *   critters               -    -     some   twice as many
 *   rain and snow          -    -     light  heavy, with lightning
 *
 * Death messages are shown at every setting.
 */

#include "play.h"

#define MAX_PARTICLES 96

typedef struct {
    fixed_t x, y, z;
    fixed_t vx, vy, vz;
    const sector_t *sector; /* the one it is in: its floor and its light */
    int sprite;
    int16_t tics;           /* left; 0: a free slot */
    int16_t life;           /* it had */
    uint8_t kind;
    bool bright;            /* glows: the dark doesn't dim it */
    uint8_t pic;            /* a casing: the MARK_* it leaves where it lands */
} particle_t;

extern particle_t particles[MAX_PARTICLES];

/* Loads the pictures; NULL, or an error message. */
const char *p_init_fx(void);
/* Nothing flying, lit or shaking (a new level, or the option changed).
   `level_gone`: its sectors are freed and must not be touched. */
void p_clear_fx(bool level_gone);
/* A tic. */
void p_run_fx(void);

/* Shake and hurt marks are kept for each player at the machine (split.h), else for the one viewed. */
#if FJ_SPLITSCREEN
#define FX_VIEWS SPLIT_MAX
#else
#define FX_VIEWS 1
#endif

/* The gun of `shooter`, the player or a monster, throws out `count`
   casings, shotgun shells or bullet cases: they hop off to its right and
   stay where they land. */
void p_fx_casing(const mobj_t *shooter, bool shells, int count);
/* A bullet struck a wall of side `side` of the line at (x, y, z). */
void p_fx_sparks(fixed_t x, fixed_t y, fixed_t z); /* off something of metal */
void p_fx_wall_hit(const line_t *ld, int side, fixed_t x, fixed_t y, fixed_t z);
/* Something burst into pieces. `stone`: a wall, else scenery. */
void p_fx_debris(fixed_t x, fixed_t y, fixed_t z, bool stone);
/* An explosion: smoke, light, and the view shakes if it is near. */
void p_fx_explosion(fixed_t x, fixed_t y, fixed_t z);
/* An energy bolt: flying (every tic), or bursting. */
void p_fx_glow(fixed_t x, fixed_t y, bool burst);
/* Blood flies off whatever was hit at (x, y, z) by a shot going `angle`,
   and falls in an arc. `pellet`: one of many at once, so less of it. */
void p_fx_blood(fixed_t x, fixed_t y, fixed_t z, angle_t angle, bool pellet);
/* The player took the life force: a ring of sparkles rises around, and the
   room lights up. */
void p_fx_lifeforce(fixed_t x, fixed_t y, fixed_t z);
/* A critter bursts: feathers, or blood. */
void p_fx_critter(fixed_t x, fixed_t y, fixed_t z, bool feathers);
/* The player was hurt by `source`: remembers which side it is on. */
void p_fx_hurt(const player_t *victim, const mobj_t *source);
/* Tics left to show it, for each side: ahead, left, behind, right. */
extern int p_hurt_tics[FX_VIEWS][4];
/* How far the view is shaken now: add to its height and its pitch. */
void p_fx_shake(int view, fixed_t *height, fixed_t *pitch);

#endif
