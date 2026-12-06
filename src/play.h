#ifndef FJ_PLAY_H
#define FJ_PLAY_H

/*
 * Game simulation ("playsim"): things, the player, weapons, movement and
 * collision, doors and lifts. Runs at a fixed GAME_TICK_HZ.
 */

#include <stdbool.h>

#include "lang.h"
#include "fixed.h"
#include "level.h"
#include "tables.h"

/* mobj flags */
#define MF_SOLID      0x01 /* blocks movement */
#define MF_SPECIAL    0x02 /* picked up when touched */
#define MF_FULLBRIGHT 0x04 /* drawn unaffected by light */
#define MF_NODRAW     0x08 /* not rendered (the player) */
#define MF_EXIT       0x10 /* using it ends the level */

typedef enum {
    WP_MELEE, WP_PISTOL, WP_SHOTGUN, WP_SLOT4, WP_SLOT5, WP_SLOT6,
    NUMWEAPONS,
    WP_NONE = -1
} weapontype_t;

typedef enum { AM_BULLETS, AM_SHELLS, NUMAMMO, AM_NONE = -1 } ammotype_t;

/* Keycards; card = lock - 1 (see LOCK_* in level.h). */
typedef enum { CARD_RED, CARD_YELLOW, NUMCARDS } card_t;

typedef enum {
    PICKUP_NONE, PICKUP_HEALTH, PICKUP_BULLETS, PICKUP_SHELLS, PICKUP_SHOTGUN,
    PICKUP_REDCARD, PICKUP_YELLOWCARD
} pickup_t;

typedef struct {
    const char *name;   /* type name used in maps */
    const char *sprite; /* sprites/<name>.spr, or NULL */
    int radius, height; /* map units */
    int flags;
    pickup_t pickup;
    int amount;
    int score;
    text_id message;    /* shown when picked up, or TXT_NONE */
    /* Effects (puffs, sparks): sprites shown in turn, anim_tics each, then
       the thing is removed. It rises by `rise` per tic. */
    const char *const *anim;
    int numanim, anim_tics;
    fixed_t rise;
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
    int tics, frame;    /* effects: tics left in the current anim frame */
    subsector_t *subsector;
    struct mobj_s *snext, **sprev; /* sector thing list */
    struct mobj_s *next, *prev;    /* all things */
} mobj_t;

/* What the player carries from one level to the next. */
typedef struct {
    int health, armor;
    int ammo[NUMAMMO];
    bool weaponowned[NUMWEAPONS];
    weapontype_t readyweapon;
    long score;
} player_stats_t;

/* The first-person weapon sprite ("player sprite"). */
typedef enum { PSP_READY, PSP_LOWER, PSP_RAISE, PSP_FIRE } psp_phase_t;
typedef struct {
    psp_phase_t phase;
    int step, tics;  /* position in the weapon's fire sequence */
    fixed_t sy;      /* lowered by this much (weapon switching) */
    int flashtics;   /* muzzle flash shown while > 0 */
} psprite_t;

typedef struct {
    mobj_t *mo;
    fixed_t viewz, viewheight, deltaviewheight;
    fixed_t bob;
    player_stats_t stats;
    bool cards[NUMCARDS]; /* keycards: only for the current level */
    weapontype_t pendingweapon;
    psprite_t psp;
    int attacktics;  /* how long fire has been held */
    int bonustics;   /* > 0 after a weapon pickup (the face grins) */
    const char *message;
    int message_tics;
} player_t;

typedef struct {
    int forward;  /* -50..50 */
    int side;     /* -40..40, positive = right */
    int turn;     /* angle delta >> 16, positive = left */
    bool use;
    bool attack;
    weapontype_t weapon; /* weapon to switch to, or WP_NONE */
} ticcmd_t;

extern player_t player;
extern mobj_t *mobjs;     /* list of all things */
extern unsigned leveltime;
extern bool level_exited; /* set when the player uses the exit */

/* Loads a map and spawns its things. The player gets `carry` (health,
   weapons, ammo, score from the previous level), or a new game's kit if
   NULL. Returns NULL on success, or an error message. */
const char *p_setup_level(const char *map, const player_stats_t *carry);
void p_free_level(void);
void p_ticker(const ticcmd_t *cmd);

/* p_mobj.c */
mobj_t *p_spawn_mobj(fixed_t x, fixed_t y, const mobjinfo_t *info);
/* Spawns an effect (an info with anim) centred on height z. */
mobj_t *p_spawn_effect(fixed_t x, fixed_t y, fixed_t z, const mobjinfo_t *info);
/* Advances effect animations, removing finished effects. */
void p_run_effects(void);
/* Resolves the sprites of every effect; returns NULL or an error message. */
const char *p_init_effects(void);
/* 0..255, deterministic per level. */
int p_random(void);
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

/* p_shoot.c */
#define MELEERANGE   (64 * FRACUNIT)
#define MISSILERANGE (2048 * FRACUNIT)
/* What a shot does at the end of its trace. */
typedef enum { HIT_NONE, HIT_WALL, HIT_THING, HIT_FLOOR, HIT_CEILING, HIT_SKY } hit_t;
/* Traces a shot from `shooter` (at gun height) along angle, rising by
   `slope` per unit of distance, up to range. Returns what it hit first,
   with the point to put an effect at (pulled back towards the shooter so it
   is in front of the surface). */
hit_t p_trace_shot(const mobj_t *shooter, angle_t angle, fixed_t slope, fixed_t range,
                   fixed_t *x, fixed_t *y, fixed_t *z);
/* Fires the player's ready weapon: traces its bullets, pellets or swing
   and leaves puffs or sparks where they hit. */
void p_fire_weapon(player_t *pl);

/* p_spec.c */
void p_use_lines(player_t *pl);
void p_run_movers(void);
void p_free_movers(void);

/* p_weapon.c */
typedef struct {
    const char *sprite;
    int tics;
    bool fire;          /* the shot/swing happens on this frame */
} weaponframe_t;

typedef struct {
    const char *name;   /* NULL: slot not implemented yet */
    ammotype_t ammo;
    int per_shot;
    const char *ready;  /* sprite while idle */
    const weaponframe_t *frames;
    int numframes;
    const char *flash;  /* muzzle flash sprite, or NULL */
    int flashtics;
} weaponinfo_t;

extern const weaponinfo_t weaponinfo[NUMWEAPONS];
extern const int maxammo[NUMAMMO];

/* Resolves the weapon sprites; returns NULL or an error message. */
const char *p_init_weapons(void);
player_stats_t p_new_game_stats(void);
void p_bring_up_weapon(player_t *pl);
void p_tick_weapon(player_t *pl, const ticcmd_t *cmd);
/* Sprite numbers to draw for the weapon and its flash (-1 = none). */
int p_weapon_sprite(const player_t *pl);
int p_flash_sprite(const player_t *pl);
/* Gives a pickup's contents; false if the player can't use it (yet). */
bool p_give_pickup(player_t *pl, const mobjinfo_t *info);

#endif
