#ifndef FJ_PLAY_H
#define FJ_PLAY_H

/*
 * Game simulation ("playsim"): things, the player, weapons, movement and
 * collision, doors and lifts. Runs at a fixed GAME_TICK_HZ.
 */

#include <stdbool.h>
#include "platform/caps.h"

#include "lang.h"
#include "fixed.h"
#include "level.h"
#include "sound.h"
#include "tables.h"

/* mobj flags */
#define MF_SOLID      0x01 /* blocks movement */
#define MF_SPECIAL    0x02 /* picked up when touched */
#define MF_FULLBRIGHT 0x04 /* drawn unaffected by light */
#define MF_NODRAW     0x08 /* not rendered (the player) */
#define MF_EXIT       0x10 /* using it ends the level */
#define MF_SHOOTABLE  0x20 /* takes damage (monsters, the player, barrels) */
#define MF_EXPLODES   0x40 /* blows up when its health runs out (barrels) */
#define MF_MISSILE    0x80 /* flies on until it hits something (energy balls) */
#define MF_GRENADE    0x100 /* falls, bounces, and blows up on a fuse or on contact */
#define MF_COUNTITEM  0x200 /* a pickup placed in the map: counts for the items total */
#define MF_BREAKABLE  0x800 /* scenery that can be smashed (with MF_SHOOTABLE) */
#define MF_AMBUSH     0x1000 /* a deaf monster: hearing a gun, it still waits until it sees the player */
#define MF_HEARD      0x2000 /* a deaf monster that has heard: it will notice the player from any side */
#define MF_SUMMONED   0x4000 /* a monster the boss called up, or that died with it: in no count, and worth no points */
#define MF_LOBBED     0x400 /* a missile that falls as it flies, like a grenade (acid) */

typedef enum {
    WP_MELEE, WP_PISTOL, WP_SHOTGUN, WP_SMG, WP_LAUNCHER, WP_PLASMA,
    NUMWEAPONS,
    WP_NONE = -1
} weapontype_t;

typedef enum { AM_BULLETS, AM_SHELLS, AM_GRENADES, AM_PLASMA, NUMAMMO, AM_NONE = -1 } ammotype_t;

/* Keycards; card = lock - 1 (see LOCK_* in level.h). */
typedef enum { CARD_RED, CARD_YELLOW, CARD_BLUE, NUMCARDS } card_t;

typedef enum {
    PICKUP_NONE, PICKUP_HEALTH, PICKUP_BULLETS, PICKUP_SHELLS, PICKUP_SHOTGUN,
    PICKUP_REDCARD, PICKUP_YELLOWCARD, PICKUP_BLUECARD, PICKUP_GRENADES, PICKUP_LAUNCHER,
    PICKUP_TREASURE, /* only adds its score */
    PICKUP_SMG, PICKUP_PLASMA, PICKUP_PLASMAGUN,
    PICKUP_BERSERK, /* a timed power-up: see BERSERK_TICS */
    PICKUP_LIFEFORCE, /* health to 200 (above the usual 100 cap) */
    PICKUP_BOOTS, /* asbestos boots: a timed power-up, see BOOTS_TICS */
    PICKUP_ARMOR, /* body armour, `amount` points of it: see ARMOR_LIGHT */
    PICKUP_BACKPACK /* what a dead player dropped (a network game): see p_drop_backpack */
} pickup_t;

/* A monster animation: sprites/<prefix><frame>_<rotation>.spr, frames from
   1 and rotations 0-7 (0 = facing the viewer, then clockwise as seen from
   above: 1 = facing front-left of the screen ... 6 = facing right), or
   <prefix><frame>.spr when it doesn't rotate. Only rotations 0-4 are
   drawn: 5-7 are 3-1 shown mirrored (SPR_FLIP), as in Doom, unless
   all_sides is set (a monster that doesn't look right mirrored). */
#define MAXANIMFRAMES 8
typedef struct {
    const char *prefix;
    int frames, tics;
    bool rotates;
    bool all_sides;
    bool still;     /* every frame shows the first frame's picture (the frames only time things) */
    int sprites[MAXANIMFRAMES][8]; /* resolved by p_init_monsters */
} anim_t;

typedef struct monsterinfo_s {
    int health;
    int speed;          /* map units per step (one step per walk frame) */
    int attack_frame;   /* frame of the attack on which the blow lands or it fires */
    int damage_min, damage_max;
    bool ranged;        /* shoots (from any distance) instead of hitting */
    int pellets;        /* bullets: this many at once, each its own damage (0 = 1) */
    bool metal;         /* half machine: hit, it sheds blood or sparks */
    const char *missile; /* ranged: thing type it fires, or NULL for bullets */
    const char *drop;   /* thing type left when it dies, or NULL */
    /* A second attack from mid range: when the target is lob_min to
       lob_max units away, it lobs a `lob` (a missile that falls, aimed to
       come down on the target) with the `spit` animation, on its frame
       spit_frame, doing lob_damage_min-max where it hits. */
    const char *lob;
    int lob_min, lob_max, spit_frame;
    int lob_damage_min, lob_damage_max;
    int spit_sound;
    /* The final boss: its ranged attack is a volley of missiles in one of
       several patterns, blasts don't push it, it groans only now and then
       when hurt, and the level ends a few seconds after it dies. */
    bool boss;
    /* A turret: bolted down, it never walks or wanders. It wakes on seeing
       the player from any side, turns to follow them and keeps shooting
       while it can see them; blasts don't push it. `rapid`: it fires on
       every frame of its attack (a burst), not just on attack_frame. */
    bool floats; /* hovers: floors that hurt can't reach it */
    bool turret;
    bool rapid;
    /* A charger: it crawls after you and claws what is in reach, but seen
       from a way off it rears up for a moment, then bursts forward in a
       straight line, the way it was facing when it started. It can't turn
       or stop: it runs over you (a heavy hit, twice the claw), and a wall,
       a barrel or another monster in the way stops it dead, hurting both,
       and leaves it dazed. Breakable walls come down under it. The `charge`
       animation is its run. */
    bool charger;
    /* A grenadier: its ranged attack is a grenade thrown to land at the
       target, out by up to aim_error degrees either way and up to twice
       that in percent short or long. It throws from THROW_MIN to THROW_MAX
       away, and keeps to a middle distance: it comes closer only from
       beyond KEEP_FAR, backs off when nearer than KEEP_NEAR, and in
       between sidesteps. */
    int aim_error;
    bool careless;      /* a grenadier that now and then throws at another
                           active monster instead */
    anim_t idle, walk, attack, death, spit, charge;
    /* Sounds (sfx_id, sound.h): on seeing the player, now and then while
       chasing, on attacking, when hurt, on dying. */
    int sight_sound, active_sound, attack_sound, pain_sound, death_sound;
} monsterinfo_t;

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
       the thing is removed. It rises by `rise` per tic. Missiles show
       theirs over and over. */
    const char *const *anim;
    int numanim, anim_tics;
    fixed_t rise;
    monsterinfo_t *monster; /* monsters only */
    int health;             /* shootable things other than monsters */
    /* Missiles: map units flown per tic, the effect left where one bursts
       and the sound it makes (sfx_id). */
    int speed;
    const char *burst;
    int burst_sound;
    int splash; /* a blast this strong where it bursts (0: none) */
    int glow;   /* lights up its sector and the next ones by this many light
                   levels (an effect fading over its frames) */
    int alpha;       /* hardware renderer: 1..255 draws it see-through (plasma, acid, light, smoke); 0: solid */
    int translation; /* drawn with its colours swapped (TR_*, render.h); 0: as drawn */
    bool pulse;      /* its glow throbs (2 s a cycle) instead of staying steady */
    bool hover;      /* shows its anim over and over, bobbing above the floor (teleporters) */
    int breaks;      /* scenery that can be smashed: the sound it makes
                        (sfx_id); it turns into the thing "w_<name>" */
} mobjinfo_t;

/* MS_WINDUP, MS_CHARGE and MS_STUN are the charger's (see monsterinfo_t.charger). */
typedef enum { MS_IDLE, MS_WANDER, MS_CHASE, MS_ATTACK, MS_DEAD, MS_WINDUP, MS_CHARGE, MS_STUN } monstate_t;

typedef struct mobj_s {
    fixed_t x, y, z;
    angle_t angle;
    fixed_t momx, momy, momz;
    fixed_t radius, height;
    fixed_t floorz, ceilingz;
    const mobjinfo_t *info;
    int flags;
    int sprite;
    int translation;    /* drawn with its colours swapped (TR_*, render.h); 0: as drawn */
    int tics, frame;    /* effects and monsters: tics left in the animation frame */
    const int *rotations; /* sprites for the 8 rotations, or NULL */
    /* Monsters */
    int health;                 /* monsters and barrels; missiles: their damage */
    monstate_t mstate;
    const anim_t *anim;
    struct mobj_s *target;      /* missiles: who fired it */
    int movedir, movecount;
    int waittics;               /* idle: until it wanders off again */
    fixed_t spawnx, spawny;     /* wanders around here */
    fixed_t goalx, goaly;       /* where it is wandering to */
    subsector_t *subsector;
    struct mobj_s *snext, **sprev; /* sector thing list */
    struct mobj_s *bnext, **bprev; /* blockmap thing list */
    struct mobj_s *next, *prev;    /* all things */
    struct player_s *player;       /* the player this thing is, or NULL */
    bool mapstatic;                /* placed by the map and never changes: guests have it from their own map */
    uint16_t netid;                /* network games: the number guests know it by (0: none yet) */
    uint16_t hist;                 /* the host's lag compensation: its place in the record of positions + 1 (0: none) */
} mobj_t;

/* The things near a box (those in the blockmap squares it touches, grown by
   the widest thing's radius), each once: the caller tests the exact fit. */
typedef struct {
    int x0, x1, y1, cx, cy;
    mobj_t *t;
} thingiter_t;
void thingiter_box(thingiter_t *it, fixed_t left, fixed_t bottom, fixed_t right, fixed_t top);
mobj_t *thingiter_next(thingiter_t *it);

/* What the player carries from one level to the next. */
typedef struct {
    int health, armor;
    bool armorheavy; /* the armour is the blue, heavy kind */
    int ammo[NUMAMMO];
    bool weaponowned[NUMWEAPONS];
    weapontype_t readyweapon;
    long score;
    bool cheated; /* a cheat was used: the score stays 0 for the rest of the game */
} player_stats_t;

/* Difficulty, chosen when starting a new game and kept in saved games. It
   changes how many monsters a level has (easy: a third fewer; hard: a third
   more, standing beside others), their speed (-10%, +15%), the damage they
   do (-40%, +35%) and the items: easy gives double ammo, hard leaves out
   a third of the health and ammo pickups. */
typedef enum { SKILL_EASY, SKILL_NORMAL, SKILL_HARD, NUM_SKILLS } skill_t;
extern int p_skill;
/* `value` scaled by the difficulty's percentages: monster speed and the
   damage monsters do. */
int p_skill_speed(int speed);
int p_skill_damage(int damage);

/* Cheats on now (they last until switched off, a new game or a load). */
/* How far Use reaches. */
#define USERANGE   64
/* The highest step that is walked up. */
#define MAXSTEP     (24 * FRACUNIT)

enum { CHEAT_GOD = 1, CHEAT_NOCLIP = 2 };
extern int p_cheats;

/* The timed power-ups work from the moment they are taken, but their time
   only starts to run with their first use: a counter still full is waiting. */

/* The berserker lasts this long from the first hit on a monster or another
   player (to the end of the level at most); the player then runs at 3/2 the speed, the knife swings take a third of
   the time and all damage taken is halved. */
#define BERSERK_TICS (40 * 35)
/* The asbestos boots last this long from the first hurting floor stood on
   (to the end of the level at most). */
#define BOOTS_TICS (60 * 35)

/* Armour, as in Doom: the green vest gives ARMOR_LIGHT points and takes a
   third of each hit, the blue one ARMOR_HEAVY and takes half; what it takes
   comes off its points. One is only picked up if it has more than you have. */
#define ARMOR_LIGHT 100
#define ARMOR_HEAVY 200

/* Nothing can hurt the player for this long after a level starts. */
#define INVULN_TICS (3 * 35)

/* The life force sets health to this, twice the usual top. */
#define LIFEFORCE_HEALTH 200

/* The first-person weapon sprite ("player sprite"). */
typedef enum { PSP_READY, PSP_LOWER, PSP_RAISE, PSP_FIRE } psp_phase_t;
typedef struct {
    psp_phase_t phase;
    int step, tics;  /* position in the weapon's fire sequence */
    fixed_t sy;      /* lowered by this much (weapon switching) */
    int flashtics;   /* muzzle flash shown while > 0 */
} psprite_t;

/* Most players a game can have on this platform: 16 where there is room and speed to spare, 8 on
   DOS and the handhelds. (Co-op is always up to 4; a host can set a lower number for its game.
   The network protocol numbers players with 5 bits, so 32 would still fit.) */
#define MAXPLAYERS FJ_MAXPLAYERS
#define PLAYER_NAME_LEN 16

typedef struct player_s {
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
    int damagecount;  /* > 0 after being hurt: the screen flashes red */
    int bootstics;    /* > 0 in asbestos boots: damaging floors do no harm */
    int invulntics;   /* > 0 just after a level starts: nothing hurts */
    int berserktics;  /* > 0 under the berserker: runs faster, swings the knife faster, red tint */
    bool dead;
    int deadtics;     /* how long the player has been dead */
    fixed_t pitch;    /* looking up (positive) or down: rise per unit ahead */
    /* Network games */
    char name[PLAYER_NAME_LEN];
    int color;        /* which of the player colours (translations) it is drawn in */
    int frags, deaths, kills; /* the scoreboard's */
    bool bot;         /* a computer companion plays it (bots.h) */
    int ping;         /* the round trip to the host, ms (what the scoreboard says; 0 for the host itself) */
    int lag_tics;     /* (the host) how far back its shots are judged: what it was seeing (see p_antilag.c) */
} player_t;

/* As far as the view tilts, about 29 degrees: further and the picture,
   which only slides its horizon, looks stretched. */
#define MAXPITCH      (18 * LOOK_KEY_STEP)
#define LOOK_KEY_STEP (FRACUNIT / 32)

typedef struct {
    int forward;  /* -50..50 */
    int side;     /* -40..40, positive = right */
    int turn;     /* angle delta >> 16, positive = left */
    fixed_t look; /* added to the pitch */
    bool center_view; /* look straight ahead again */
    bool use;
    bool attack;
    weapontype_t weapon; /* weapon to switch to, or WP_NONE */
    bool skip;    /* (a network host) the player's move has not come yet: it waits this tic, and does it
                     when it does, so that it ends where the guest, playing ahead, thinks */
} ticcmd_t;

/* The players: those with playeringame set are in the game (a single game has only
   number 0). consoleplayer is the one at this machine's controls, displayplayer
   the one whose eyes the screen shows (the same, but for spectating). */
extern player_t players[MAXPLAYERS];
extern bool playeringame[MAXPLAYERS];
extern int consoleplayer, displayplayer;
#define SPLIT_MAX 4 /* players at one machine, on one screen (split.h) */
#if FJ_SPLITSCREEN
extern int p_locals; /* people at this machine: 1, or 2 to SPLIT_MAX in a split screen, players 0 up */
#endif
#define CONPLAYER (&players[consoleplayer])
#define VIEWPLAYER (&players[displayplayer])
/* How many are in the game; the one nearest to a thing that is alive (NULL if none is). */
int p_num_players(void);
player_t *p_nearest_player(const mobj_t *mo);
/* Is any player alive? (A bot does not count: a level does not go on for it.) */
bool p_any_player_alive(void);
extern mobj_t *mobjs;     /* list of all things */
extern unsigned leveltime;
extern bool level_exited; /* set when the player uses the exit */

/* Loads a map and spawns its things. The player gets `carry` (health,
   weapons, ammo, score from the previous level), or a new game's kit if
   NULL. Returns NULL on success, or an error message. */
const char *p_setup_level(const char *map, const player_stats_t *carry);
void p_free_level(void);
/* Monsters killed and pickups taken (of those placed in the map), and how
   many the level has. */
void p_level_counts(int *kills, int *total_kills, int *items, int *total_items);
/* Treasure picked up in this level, of how much it started with. */
void p_treasure_counts(int *found, int *total);
/* Secret areas (SF_SECRET sectors) stepped into, of how many the level has. */
void p_secret_counts(int *found, int *total);
/* The player stepped into a secret sector for the first time: announces it. */
void p_check_secret(player_t *pl);
/* One tic: cmds[i] is what player i does (only those in the game are read). */
void p_ticker(const ticcmd_t *cmds);
/* One tic with only this machine's player doing anything (single games, tests); the
   others, if there are any, stand still. */
void p_tick_one(const ticcmd_t *cmd);
/* A guest runs its own player's movement alone, ahead of the host (nothing is picked up, set
   off or heard: that is the host's). */
void p_predict_move(player_t *pl, const ticcmd_t *cmd);
extern bool p_predicting;
extern bool p_replaying; /* (with p_predicting) going over moves already played once: no sounds */
/* A sound the guest played ahead of the host (its own weapon): told, so the host's copy is not played again. */
extern void (*p_predicted_sound_hook)(int sfx);
/* A guest: the level is set up without what the host tells of (monsters, pickups, players: they
   come in frames), and what is told makes things here. */
extern bool p_guest_level;
/* Steps the animation of a thing the host moves (the guest only shows it). */
void p_animate_remote(mobj_t *mo);
/* Moves a thing by its momentum, sliding along walls, then applies
   friction (unless `pushing`, the player walking). */
void p_xy_movement(mobj_t *mo, bool pushing);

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
uint32_t p_get_random_seed(void);
/* A hash of the whole simulation, for tests. */
uint32_t p_state_hash(void);
void p_set_random_seed(uint32_t seed);
void p_remove_mobj(mobj_t *mo);
void p_set_thing_position(mobj_t *mo);
void p_unset_thing_position(mobj_t *mo);
const mobjinfo_t *p_find_mobjinfo(const char *name);
/* The same, to be changed by a mod's rules.ini. */
/* The table as it was before any rules.ini, and back to that. */
bool p_rules_save(void); /* false: no memory */
void p_rules_restore(void);
mobjinfo_t *p_rules_thing(const char *name);
/* The kinds of thing are numbered 0, 1, ... in a fixed order, the same in every build: what a
   network game sends. -1 / NULL if there is no such one. */
int p_mobjinfo_index(const mobjinfo_t *info);
const mobjinfo_t *p_mobjinfo_at(int index);
int p_num_mobjinfo(void);

/* p_map.c */
bool p_check_position(mobj_t *mo, fixed_t x, fixed_t y);
bool p_try_move(mobj_t *mo, fixed_t x, fixed_t y);
/* A monster stopped on its way to (x, y) opens a plain door that is there. */
bool p_monster_open(mobj_t *mo, fixed_t x, fixed_t y);
/* Walk-over lines a monster sets off: doors and lifts only. */
void p_monster_triggers(const mobj_t *mo, fixed_t oldx, fixed_t oldy);
/* The level the exit used leads to, when not the next one (a secret exit). */
extern int level_exit_to;
/* Puts a thing just placed somewhere new on the floor there. */
void p_stand(mobj_t *mo);
/* Moves a missile to (x, y) at its z. False if it hits a wall, the floor,
   the ceiling or a solid or shootable thing (not the one that fired it)
   there, with *thing set to that thing or NULL. */
bool p_missile_move(mobj_t *mo, fixed_t x, fixed_t y, mobj_t **thing);
/* Moves a grenade to (x, y, z). Returns what stops it there, with the wall
   line or the thing it hit; GM_OK if it moved. Its owner (target) is
   ignored while `ignore_owner`. */
typedef enum { GM_OK, GM_WALL, GM_FLOOR, GM_CEILING, GM_THING } gmove_t;
gmove_t p_grenade_move(mobj_t *mo, fixed_t x, fixed_t y, fixed_t z, bool ignore_owner,
                       mobj_t **thing, const line_t **wall);
/* Recomputes floorz/ceilingz of every thing after a sector moved; returns
   false if something no longer fits. */
bool p_change_sector(sector_t *sec);
/* Hurts by `damage` the living things the last floor or ceiling that
   could not move was squeezing, then forgets them (0: just forgets). */
void p_crush(int damage);
extern fixed_t tmfloorz, tmceilingz;

/* p_shoot.c */
#define MELEERANGE   (64 * FRACUNIT)
/* A blow lands only on what stands about as high: two steps of ordinary stairs, not up or down a ledge. */
#define MELEEHEIGHT  (32 * FRACUNIT)
static inline bool p_melee_level(const mobj_t *a, const mobj_t *b)
{
    return abs(a->z - b->z) <= MELEEHEIGHT;
}
#define MISSILERANGE (2048 * FRACUNIT)
/* What a shot does at the end of its trace. */
typedef enum { HIT_NONE, HIT_WALL, HIT_THING, HIT_FLOOR, HIT_CEILING, HIT_SKY } hit_t;
/* Traces a shot from `shooter` (at gun height) along angle, rising by
   `slope` per unit of distance, up to range. Returns what it hit first,
   with the point to put an effect at (pulled back towards the shooter so it
   is in front of the surface) and, for HIT_THING, the thing. */
hit_t p_trace_shot(const mobj_t *shooter, angle_t angle, fixed_t slope, fixed_t range,
                   fixed_t *x, fixed_t *y, fixed_t *z, mobj_t **thing);
/* Fires the player's ready weapon: traces its bullets, pellets or swing
   and leaves puffs or sparks where they hit. */
void p_fire_weapon(player_t *pl);
/* A monster's bullet at its target, aimed with some spread. */
void p_monster_shot(mobj_t *mo, const mobj_t *target, int damage);

/* p_enemy.c */
extern monsterinfo_t zombie_info, cop_info, dog_info, gazer_info, cyborg_info, cyborgred_info,
    beast_info, beastgrey_info, demon_info, goblin_info, goblinred_info, turret_info, turretsmg_info,
    turretgren_info, charger_info;
/* A network game shows its players: loads their sprites (a single game never does) and
   animates them. p_set_display_player says whose eyes the screen has: that player is not drawn. */
void p_enable_player_looks(void);
void p_disable_player_looks(void);
bool p_player_looks(void);
void p_player_look(player_t *pl);
/* A player, or what one left (the corpse of a player who started again): drawn with the player frames (pl_*). */
bool p_player_shaped(const mobj_t *mo);
/* A player, or what one left (the corpse of a player who started again): drawn with the player frames (pl_*). */
bool p_player_shaped(const mobj_t *mo);
int p_player_anim(const mobj_t *mo);
bool p_set_player_anim(mobj_t *mo, int which, int frame, int tics);
void p_set_display_player(int n);
/* A player joins a level that is running (at its start, or beside the first, with the new-game
   kit), or leaves it. */
bool p_join_player(int i);
/* The same, standing beside `leader` instead of on a start. */
bool p_join_beside(int i, const mobj_t *leader);
/* The bots a saved game was played with (count 0: none), as p_load_game read them. */
typedef struct {
    int count, skill, respawn, respawn_tics;
    bool friendly_fire;
    player_stats_t stats[MAXPLAYERS];
#if FJ_SPLITSCREEN
    int locals;                            /* people at the machine, if more than one, */
    player_stats_t local_stats[SPLIT_MAX]; /* and what the others had */
#endif
} saved_bots_t;
extern saved_bots_t p_saved_bots;
void p_leave_player(int i);
/* Resolves the monster sprites; returns NULL or an error message. */
const char *p_init_monsters(void);
/* Sets up a monster just spawned from the map. */
void p_spawn_monster(mobj_t *mo);
/* Runs the monsters' minds and animations for a tic. */
void p_run_monsters(void);
/* Hurts a thing (monster or player); `source` is who did it. */
void p_damage_mobj(mobj_t *target, mobj_t *source, int damage);
/* Barrels about to blow up: counts their fuses down and explodes them.
   Also moves monsters and barrels a blast has thrown. */
void p_run_explosives(void);
/* Fires a missile of type `info` from `source` at the target's middle. */
void p_spawn_missile(mobj_t *source, const mobj_t *target, const mobjinfo_t *info, int damage);
/* A hand grenade thrown to land at the target, off by up to `error`
   degrees (and twice that in percent of the distance). */
void p_throw_grenade(mobj_t *source, const mobj_t *target, int error);
/* The same, turned `turn` from straight at the target. */
void p_spawn_missile_turned(mobj_t *source, const mobj_t *target, const mobjinfo_t *info,
                            int damage, angle_t turn);
/* Lobs a missile that falls as it flies (MF_LOBBED) so that it comes down
   on the target. */
void p_spawn_lob(mobj_t *source, const mobj_t *target, const mobjinfo_t *info, int damage);
/* Flies the missiles, bursting those that hit something. */
void p_run_missiles(void);
/* Fires a grenade from `source` along angle, its throw tilted by `slope`
   (rise per unit, from auto-aim; 0 for the usual arc). */
mobj_t *p_spawn_grenade(mobj_t *source, angle_t angle, fixed_t slope);
/* Fires a missile straight ahead from the gun, tilted up or down by `slope`. */
void p_spawn_player_missile(mobj_t *source, angle_t angle, fixed_t slope, const mobjinfo_t *info,
                            int damage);
/* Moves, bounces and blows up grenades. */
void p_run_grenades(void);
/* A gunshot by `source`: wakes up monsters within earshot that the sound can reach. */
void p_noise_alert(mobj_t *source);
/* Wakes every monster in the level, all after the player (the benchmark's worst case). */
void p_wake_all(void);
/* True if nothing solid blocks the line between the eyes of a and b. */
bool p_check_sight(const mobj_t *a, const mobj_t *b);
/* The boss, if `mo` is it and on the screen, for Frankie to remark on (a guest looks itself). */
void p_notice_boss(const mobj_t *mo);
/* Saved games: which animation a monster shows (0 idle, 1 walk, 2 attack,
   3 death), and setting it back; false if out of range. */
int p_monster_anim(const mobj_t *mo);
bool p_set_monster_anim(mobj_t *mo, int which, int frame, int tics);

/* p_spec.c */
void p_use_lines(player_t *pl);
/* Whether `sec`, in the way (its floor too high, if `high`), is opened from somewhere else and may be said so. */
bool p_opens_elsewhere(const sector_t *sec, bool high);
extern int p_level_serial; /* counts the levels set up */
void p_open_door(player_t *pl); /* (a bot: doors and lifts, and switches only to get out of a pit) */
/* The pit mo stands in, if every way out is too high a step and its walls still have a
   switch to flip; else NULL. */
sector_t *p_switch_pit(const mobj_t *mo);
void p_run_movers(void);
/* Teleporter lines (SPECIAL_TELEPORT): if the move from (oldx, oldy) crossed
   one, sends mo to the teleportdest in the sector with the line's tag. */
/* Walk-over lines crossed by the player's move from (oldx, oldy), and
   shootable lines between two points of a shot. */
void p_cross_triggers(const mobj_t *mo, fixed_t oldx, fixed_t oldy);
void p_shoot_triggers(fixed_t x1, fixed_t y1, fixed_t x2, fixed_t y2);
/* If it was the last monster with its death tag, moves that tag's sectors. */
void p_monster_died(const mobj_t *mo);
bool p_cross_teleporter(mobj_t *mo, fixed_t oldx, fixed_t oldy);
/* A blast of this much damage at the centre goes off at (x, y): breakable
   walls (SF_BREAKABLE) it reaches come down. */
void p_blast_walls(fixed_t x, fixed_t y, int damage);
/* A shot, swing or missile of the player's ended at (x, y) on a wall: a
   breakable wall within `reach` units of it takes `damage`, whatever the weapon. */
void p_hit_wall(fixed_t x, fixed_t y, int reach, int damage);
void p_free_movers(void);
/* Sets a switch or button as saved (line_t.switchtics). */
void p_set_switch(line_t *ld, int tics);
/* Saved games: the doors and lifts on the move. */
int p_num_movers(void);
typedef struct {
    int sector, kind, state, wait;
    fixed_t top, bottom, speed;
} movestate_t;
void p_get_mover(int i, movestate_t *out);
bool p_add_mover(const movestate_t *in); /* false if it makes no sense */

/* p_saveg.c */
#define SAVE_DESC_LEN 24 /* description, with its terminating zero */
/* Saves the level being played; `entered` is what the player had on
   entering it. False if the file can't be written. */
bool p_save_game(const char *path, const char *description, int level,
                 const player_stats_t *entered);
/* Reads a save's description and level without loading it. */
bool p_save_info(const char *path, char desc[SAVE_DESC_LEN], int *level);
/* Replaces the level with a saved one. NULL on success, or an error (the
   level is then gone: p_free_level was called). */
const char *p_load_game(const char *path, int *level, player_stats_t *entered);

/* p_weapon.c */
typedef struct {
    const char *sprite;
    int tics;
    bool fire;          /* the shot/swing happens on this frame */
    int sound;          /* sfx_id played on entering the frame, or 0 */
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
    int damage, dice;   /* a hit does damage x (1..dice); the launcher's is its grenade's splash */
    int pellets;        /* hits a shot (the shotgun) */
} weaponinfo_t;

/* Not const: a mod's rules.ini may change the numbers (modrules.c). */
extern weaponinfo_t weaponinfo[NUMWEAPONS];
extern int maxammo[NUMAMMO];

/* Resolves the weapon sprites; returns NULL or an error message. */
const char *p_init_weapons(void);
player_stats_t p_new_game_stats(void);
void p_bring_up_weapon(player_t *pl);
void p_tick_weapon(player_t *pl, const ticcmd_t *cmd);
/* The next (dir 1) or previous (-1) weapon carried that has ammo, from the
   one in hand or being switched to; WP_NONE if there is no other. */
weapontype_t p_cycle_weapon(const player_t *pl, int dir);
/* Sprite numbers to draw for the weapon and its flash (-1 = none). */
int p_weapon_sprite(const player_t *pl);
int p_flash_sprite(const player_t *pl);
/* Gives a pickup's contents; false if the player can't use it (yet). */
bool p_give_pickup(player_t *pl, const mobjinfo_t *info);

/* Playing together. `p_rules.net` is set while this program hosts (the sim then follows these rules; alone
   it does not). */
typedef enum { RESPAWN_KEY, RESPAWN_DELAY, RESPAWN_LEVEL } respawn_t;
typedef struct {
    bool net;
    bool deathmatch;    /* no spawn protection; arriving (a spawn or a teleporter) on another player kills it */
    bool friendly_fire; /* players hurt each other (always in deathmatch; co-op: if the host says so) */
    int frag_limit;     /* deathmatch: the match ends when a player has this many frags (0: none) */
    int time_limit;     /* ... or this many tics have passed (0: none) */
    bool antilag;       /* a guest's shots are judged against where it saw things (the host records positions) */
    respawn_t respawn;  /* a dead player starts again: on a key (fire or use), after respawn_tics, or with the next level */
    int respawn_tics;
} p_rules_t;
extern p_rules_t p_rules;
/* Co-op: the keycards the team has found on this level (whoever picks one up gives it to all, and a player who
   starts again or joins has them all). Not used in a deathmatch or alone. */
extern bool p_team_cards[NUMCARDS];
bool p_team_has_cards(void); /* are the cards shared (co-op)? */
/* True while a player arriving by teleporter kills what stands there (a telefrag), for the message of the kill. */
extern bool p_telefragging;
/* A dead player leaves a backpack with all the weapons and ammunition; a living one picks it up. */
void p_drop_backpack(player_t *pl);
bool p_take_backpack(player_t *pl, mobj_t *pack);
void p_pick_up_backpack(player_t *pl, mobj_t *pack);
/* A sound only that player hears (what it picks up): here, or sent to the guest it is. */
void p_player_sound(const player_t *pl, sfx_id id);
void p_check_backpacks(void); /* those under a player who stands still */
void p_clear_backpacks(void);
/* A dead player starts again at the level's start with the new-game kit, keeping the score. */
bool p_respawn_player(int i);
/* What each player has, to carry into the next level (called as the level ends). */
void p_remember_players(void);
void p_run_corpses(void);
/* Lag compensation (p_antilag.c): the host records where the things that can be shot at are, and fires a guest's
   weapon with them put back to where the guest saw them. */
void al_record(void);
void al_rewind(const mobj_t *shooter, int tics);
void al_restore(void);
void al_forget(mobj_t *mo);
void al_reset(void);
int al_max_tics(void);
/* A pickup taken in deathmatch comes back after a while; those the map placed only. */
void p_queue_pickup(const mobj_t *pickup);
void p_run_pickups(void);
/* How the deathmatch stands: 0 going on, 1 somebody reached the frag limit, 2 time is up. `*leader` is the player
   in front (the most frags, the fewest deaths), -1 if nobody is. */
int p_match_status(int *leader);
/* In deathmatch, whoever arrives at (x, y) kills the players standing there. */
void p_telefrag(mobj_t *mover, fixed_t x, fixed_t y);

#endif
