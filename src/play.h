#ifndef FJ_PLAY_H
#define FJ_PLAY_H

/*
 * Game simulation ("playsim"): things, the player, movement and collision,
 * doors and lifts. Runs at a fixed GAME_TICK_HZ.
 */

#include <stdbool.h>

#include "fixed.h"
#include "level.h"
#include "tables.h"

/* mobj flags */
#define MF_SOLID      0x01 /* blocks movement */
#define MF_SPECIAL    0x02 /* picked up when touched */
#define MF_FULLBRIGHT 0x04 /* drawn unaffected by light */
#define MF_NODRAW     0x08 /* not rendered (the player) */
#define MF_EXIT       0x10 /* using it ends the level */

typedef enum { PICKUP_NONE, PICKUP_HEALTH } pickup_t;

typedef struct {
    const char *name;   /* type name used in maps */
    const char *sprite; /* sprites/<name>.spr, or NULL */
    int radius, height; /* map units */
    int flags;
    pickup_t pickup;
    int amount;
    const char *message;
} mobjinfo_t;

typedef struct mobj_s {
    fixed_t x, y, z;
    angle_t angle;
    fixed_t momx, momy, momz;
    fixed_t radius, height;
    fixed_t floorz, ceilingz;
    const mobjinfo_t *info;
    int flags;
    int sprite;
    subsector_t *subsector;
    struct mobj_s *snext, **sprev; /* sector thing list */
    struct mobj_s *next, *prev;    /* all things */
} mobj_t;

typedef struct {
    mobj_t *mo;
    fixed_t viewz, viewheight, deltaviewheight;
    fixed_t bob;
    int health, armor;
    const char *message;
    int message_tics;
} player_t;

typedef struct {
    int forward;  /* -50..50 */
    int side;     /* -40..40, positive = right */
    int turn;     /* angle delta >> 16, positive = left */
    bool use;
} ticcmd_t;

extern player_t player;
extern mobj_t *mobjs;     /* list of all things */
extern unsigned leveltime;
extern bool level_exited; /* set when the player uses the exit */

/* Loads a map and spawns its things. Returns NULL on success, or an error
   message. */
const char *p_setup_level(const char *map);
void p_free_level(void);
void p_ticker(const ticcmd_t *cmd);

/* p_mobj.c */
mobj_t *p_spawn_mobj(fixed_t x, fixed_t y, const mobjinfo_t *info);
void p_remove_mobj(mobj_t *mo);
void p_set_thing_position(mobj_t *mo);
void p_unset_thing_position(mobj_t *mo);
const mobjinfo_t *p_find_mobjinfo(const char *name);

/* p_map.c */
bool p_check_position(mobj_t *mo, fixed_t x, fixed_t y);
bool p_try_move(mobj_t *mo, fixed_t x, fixed_t y);
/* Recomputes floorz/ceilingz of every thing after a sector moved; returns
   false if something no longer fits. */
bool p_change_sector(sector_t *sec);
extern fixed_t tmfloorz, tmceilingz;

/* p_spec.c */
void p_use_lines(player_t *pl);
void p_run_movers(void);
void p_free_movers(void);

#endif
