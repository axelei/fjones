#ifndef FJ_MARKS_H
#define FJ_MARKS_H

/*
 * Marks the fighting leaves behind: bullet holes, blood and scorching, on
 * walls and floors. There is a fixed number of them (the DETAIL AMOUNT
 * option): when all are used, the newest takes the oldest one's place.
 * With the option on HIGH, spent casings are left on the floor too, counted
 * apart so that they don't push the other marks out.
 * They are only looks: not saved with a game, and gone with the level.
 */

#include "play.h"

#define MAX_MARKS   128
#define MAX_CASINGS 48
#define NUM_MARK_SLOTS (MAX_MARKS + MAX_CASINGS) /* the casings come after */

/* settings.marks, the DETAIL AMOUNT option: how many, and where. It also
   sets which passing effects there are (fx.h). */
enum {
    MARKS_OFF,
    MARKS_LOW,    /* 32, on walls only */
    MARKS_NORMAL, /* 64, walls and floors */
    MARKS_HIGH,   /* 128, and spent casings */
    MARKS_COUNT
};

/* The pictures (data/sprites/mk_*.png, drawn by tools/build_art.py). */
enum {
    MARK_HOLE, MARK_BLOOD1, MARK_BLOOD2, MARK_BLOOD3, MARK_POOL, MARK_SCORCH, MARK_BURN,
    MARK_CASE1, MARK_CASE2, MARK_SHELL1, MARK_SHELL2, /* lying one way or another */
    MARK_PRINT1, MARK_PRINT2, MARK_PRINT3, MARK_PRINT4, /* a footprint: walking east,
                                                           north-east, north, north-west */
    NUM_MARK_PICS
};

typedef struct mark_s {
    struct mark_s *next;    /* the next on the same wall */
    side_t *side;           /* the wall it is on; NULL: on the floor */
    const sector_t *sector; /* the floor it is on, or the sector in front of the wall */
    const sector_t *other;  /* a two-sided wall: the sector behind */
    fixed_t x, y;           /* floor: its centre; wall: along the side, and above
                               the sector's floor */
    fixed_t heights[4];     /* wall: floor and ceiling of both sectors when made;
                               if one has moved, the wall under it has too: not drawn */
    int sprite;
    int16_t left, width;    /* wall: the columns along the side it covers */
    uint8_t pic;            /* MARK_* */
    bool used;
} mark_t;

extern mark_t marks[NUM_MARK_SLOTS];
extern int p_detail_amount; /* MARKS_*, as set by p_set_marks */

/* Loads the pictures; NULL, or an error message. */
const char *p_init_marks(void);
/* MARKS_*; a change wipes the marks there are. */
void p_set_marks(int amount);
/* The level has been freed: forgets them all. */
void p_forget_marks(void);

/* A bullet or pellet that hit side `side` (0 front, 1 back) of a line. */
void p_mark_wall_hit(const line_t *ld, int side, fixed_t x, fixed_t y, fixed_t z);
/* On the floor under (x, y). */
void p_mark_floor(fixed_t x, fixed_t y, int pic);
/* A blast: scorches the floor under it and the walls beside it. `big` for
   barrels and grenades, else an energy ball or the like. */
void p_mark_blast(fixed_t x, fixed_t y, fixed_t z, bool big);
/* Blood from something shot at (x, y, z) by a shot going along `angle`: now
   and then a spot on the floor, or on a wall behind. */
void p_mark_blood(fixed_t x, fixed_t y, fixed_t z, angle_t angle);
/* Is the MARK_* picture one of blood? */
#define MARK_IS_BLOOD(pic) \
    (((pic) >= MARK_BLOOD1 && (pic) <= MARK_POOL) || ((pic) >= MARK_PRINT1 && (pic) <= MARK_PRINT4))

/* Casings have some volume: they are drawn standing on the floor, as things
   are, not painted flat on it like the rest. */
#define MARK_STANDS(pic) ((pic) >= MARK_CASE1 && (pic) <= MARK_SHELL2)

/* A casing (MARK_CASE* or MARK_SHELL*) that has landed at (x, y). */
void p_mark_casing(fixed_t x, fixed_t y, int pic);
/* Is there a pool of blood underfoot at (x, y, z)? */
bool p_in_pool(fixed_t x, fixed_t y, fixed_t z);
/* Is there wall between the two points at height z? */
bool p_wall_between(fixed_t x, fixed_t y, fixed_t x2, fixed_t y2, fixed_t z);

#endif
