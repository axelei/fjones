/*
 * Monsters. Each one is in one of a few moods:
 *
 *   idle    standing near where it started, looking around;
 *   wander  shuffling to a spot near where it started, still looking;
 *   chase   going for the player, the way Doom monsters do (one of eight
 *           directions, rethought every few steps or when blocked);
 *   attack  a melee blow, landing on one frame of the animation if the
 *           player is still in reach;
 *   dead    falling, then lying there.
 *
 * Idle and wandering monsters notice the player on seeing them (in front,
 * within VIEWRANGE, nothing in the way) or on hearing a gunshot within
 * HEARRANGE: the sound goes through openings and round corners, not through
 * walls or closed doors. A deaf one (the map says so) isn't moved by the
 * sound until it also sees the player, though then from any side. Those in
 * monster closets hear from any distance, the map's sound links included.
 * Being hurt by the player also wakes them. Walking moves a whole step per
 * walk frame, as in Doom.
 *
 * Infighting, only among those that have noticed the player: such a monster
 * hurt by another monster (a stray shot, a splash, a
 * barrel it set off) turns on that one and leaves the player alone until
 * the player hurts it again or its enemy is dead; then it goes back to the
 * player. Now and then, rarely, one of two monsters hunting the player
 * close together turns on the other unprovoked.
 */

#include "split.h"
#include "achievements.h"
#include "bots.h"
#include "frankie.h"
#include "fx.h"
#include "game.h"
#include "input.h"
#include "lang.h"
#include "marks.h"
#include "menu.h"
#include "net_proto.h"
#include "net_server.h"
#include "play.h"
#include "sound.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "render.h"

#ifdef FJ_PLAYBOT
#include "test/playbot.h"
#include "net_hooks.h"
#endif

#define VIEWRANGE    (1024 * FRACUNIT)
#define HEARRANGE    (768 * FRACUNIT)
#define WANDERRADIUS (160 * FRACUNIT)
#define LOOKPERIOD   8   /* tics between looks, staggered between monsters */
#define FUSE         3   /* tics from a barrel's last hit to its blast */
#define BLAST        128 /* blast damage at the centre, 0 at this distance */
#define BOSS_EXIT_TICS (5 * 35) /* from the boss's death to the end of the level */
#define THROW_MIN    160 /* grenadiers throw from this far away... */
#define THROW_MAX    768 /* ...to this far */
#define THROW_SPEED  14  /* map units a tic across the ground, up to... */
#define THROW_TICS   24  /* ...this long a flight at least (higher arcs up close) */
#define CARELESSCHANCE 64 /* in 256: a careless grenadier throws at another monster */
#define KEEP_NEAR    224 /* a grenadier backs off when nearer than this... */
#define KEEP_FAR     448 /* ...and comes closer only from further than this */
#define SIDESTEP_TICS (3 * 35) /* in between, it sidesteps one way this long */
#define CHARGE_MIN   192 /* a charger sets off from this far away... */
#define CHARGE_MAX   704 /* ...to this far */
#define CHARGE_SPEED 10  /* map units a tic */
#define CHARGE_TICS  60  /* it runs this long at most (600 units) before it tires */
#define WINDUP_TICS  20  /* rears up this long first, aiming until the last moment */
#define STUN_TICS    70  /* dazed after hitting something */
#define TIRED_TICS   35  /* ...or after running out of breath */
#define SLAM_DAMAGE  25  /* what it does to itself and to what it hits (a wall: breakable ones fall) */
/* The boss calls up a monster instead of firing, SUMMONCHANCE times in 256,
   somewhere from SUMMON_MIN to SUMMON_MAX units away from it, while fewer than
   its share are alive (by difficulty) and SUMMON_TOTAL have not come yet. */
#define SUMMONCHANCE 56
#define SUMMON_MIN   112
#define SUMMON_MAX   320
#define SUMMON_TOTAL 60
#define REACH        (MELEERANGE - 20 * FRACUNIT) /* plus the target's radius */
#define GRAVITY      ((800 << FRACBITS) / (35 * 35)) /* grenades and lobbed missiles */
#define LOB_ARC_SPEED 17 /* a lobbed missile's arc is a grenade's, thrown this fast */
#define RIVALRANGE   (160 * FRACUNIT) /* picks a fight only this close */
/* The chance of picking one, each walking step, is RIVALCHANCE in 65536:
   two monsters hunting side by side fall out about every 100 seconds. */
#define RIVALCHANCE  48
/* As in Doom, a monster just woken takes a moment before it attacks (its
   reaction time: 8 tics, none at the hardest skill there), and a hit may make
   it flinch: it breaks off what it was doing and stands a few tics. The
   chance grows with the damage, as a bigger hit staggers more. */
#define PAIN_TICS    8
/* A rapid-fire turret shoots in bursts: BURST_SHOTS shots, then it holds its
   fire for BURST_PAUSE tics (about 4 shots every 1.1 s, not a stream). */
#define BURST_SHOTS  4
#define BURST_PAUSE  20
/* A grenade turret holds its fire this long after each grenade (one every
   4 s or so). */
#define GRENADE_PAUSE 105
#define PAIN_MAX     150 /* out of 256 */

monsterinfo_t zombie_info = {
    .health = 20, .speed = 8, .attack_frame = 3, .damage_min = 3, .damage_max = 15,
    .idle   = { "zomi",   4, 10, true },
    .walk   = { "zomw",   4, 5,  true },
    .attack = { "zoma", 4, 5,  true },
    .death  = { "zomd",    7, 5,  false },
    .sight_sound = SFX_ZOMBIE_SIGHT, .active_sound = SFX_ZOMBIE_ACTIVE,
    .attack_sound = SFX_ZOMBIE_ATTACK, .pain_sound = SFX_ZOMBIE_PAIN,
    .death_sound = SFX_ZOMBIE_DEATH,
};

monsterinfo_t cop_info = {
    .health = 35, .speed = 8, .attack_frame = 3, .damage_min = 3, .damage_max = 15,
    .ranged = true, .drop = "clip",
    .idle   = { "copi",   4, 10, true },
    .walk   = { "copw",   4, 5,  true },
    .attack = { "copa", 4, 6,  true },
    .death  = { "copd",    7, 5,  false },
    .sight_sound = SFX_COP_SIGHT, .active_sound = SFX_COP_ACTIVE,
    .attack_sound = SFX_COP_SHOT, .pain_sound = SFX_COP_PAIN, .death_sound = SFX_COP_DEATH,
};

/* The zombie dog: a zombie on four legs, twice as fast (a longer step,
   taken more often) and quicker to bite. */
monsterinfo_t dog_info = {
    .health = 20, .speed = 10, .attack_frame = 3, .damage_min = 3, .damage_max = 15,
    .idle   = { "dogi",   8, 5,  true },
    .walk   = { "dogw",   4, 3,  true },
    .attack = { "doga", 4, 4,  true },
    .death  = { "dogd",    7, 5,  false },
    .sight_sound = SFX_DOG_SIGHT, .active_sound = SFX_DOG_ACTIVE,
    .attack_sound = SFX_DOG_ATTACK, .pain_sound = SFX_DOG_PAIN,
    .death_sound = SFX_DOG_DEATH,
};

/* The gazer: a floating head with tentacles. It fights like the cop, but
   spits energy balls that fly at their own speed and can be dodged. */
monsterinfo_t gazer_info = {
    .health = 200, .speed = 8, .attack_frame = 2, .damage_min = 5, .damage_max = 20,
    .ranged = true, .missile = "energyball", .drop = "plasmapack", .floats = true,
    .idle   = { "gazi",   4, 10, true },
    .walk   = { "gazw",   4, 5,  true },
    .attack = { "gaza", 4, 6,  true },
    .death  = { "gazd",    8, 5,  false },
    .sight_sound = SFX_GAZER_SIGHT, .active_sound = SFX_GAZER_ACTIVE,
    .attack_sound = SFX_GAZER_ATTACK, .pain_sound = SFX_GAZER_PAIN,
    .death_sound = SFX_GAZER_DEATH,
};

/* The cyborg: a tougher cop, half machine. The red one (cyborgred) shares
   its sprites and sounds, drawn with the blue swapped for red, and fires a
   shotgun: three pellets, as Doom's shotgun guy. */
monsterinfo_t cyborg_info = {
    .health = 90, .speed = 8, .attack_frame = 3, .damage_min = 3, .damage_max = 15,
    .ranged = true, .metal = true, .drop = "clip",
    .idle   = { "cybi",   4, 10, true },
    .walk   = { "cybw",   4, 5,  true },
    .attack = { "cyba", 4, 6,  true },
    .death  = { "cybd",    7, 5,  false },
    .sight_sound = SFX_CYB_SIGHT, .active_sound = SFX_CYB_ACTIVE,
    .attack_sound = SFX_COP_SHOT, .pain_sound = SFX_CYB_PAIN, .death_sound = SFX_CYB_DEATH,
};

monsterinfo_t cyborgred_info = {
    .health = 90, .speed = 8, .attack_frame = 3, .damage_min = 2, .damage_max = 10,
    .ranged = true, .metal = true, .pellets = 3, .drop = "shells",
    .idle   = { "cybi",   4, 10, true },
    .walk   = { "cybw",   4, 5,  true },
    .attack = { "cyba", 4, 6,  true },
    .death  = { "cybd",    7, 5,  false },
    .sight_sound = SFX_CYB_SIGHT, .active_sound = SFX_CYB_ACTIVE,
    .attack_sound = SFX_SHOTGUN, .pain_sound = SFX_CYB_PAIN, .death_sound = SFX_CYB_DEATH,
};

/* The beast: a bear on two legs, bloodthirsty and very hard to kill. Up
   close it claws; from mid range it spits a glob of acid that flies like
   a grenade (falling, aimed to come down on you) and bursts where it
   lands, splashing. Out of range, or when it doesn't feel like spitting,
   it comes for you. */
monsterinfo_t beast_info = {
    .health = 250, .speed = 9, .attack_frame = 3, .damage_min = 7, .damage_max = 20,
    .lob = "acid", .lob_min = 160, .lob_max = 448, .spit_frame = 2,
    .lob_damage_min = 4, .lob_damage_max = 9,
    .idle   = { "bsti",   4, 10, true },
    .walk   = { "bstw",   4, 5,  true },
    .attack = { "bsta", 6, 4,  true },
    .spit   = { "bsts",   4, 6,  true },
    .death  = { "bstd",    7, 5,  false },
    .sight_sound = SFX_BEAST_SIGHT, .active_sound = SFX_BEAST_ACTIVE,
    .attack_sound = SFX_BEAST_CLAW, .spit_sound = SFX_BEAST_SPIT,
    .pain_sound = SFX_BEAST_PAIN, .death_sound = SFX_BEAST_DEATH,
};

/* The grey beast: the beast drawn grey (beastgrey: its brown swapped, no
   sprites of its own), lean and quick. It runs like the zombie dog and
   claws twice as fast, but it can't spit: it only comes for you. */
monsterinfo_t beastgrey_info = {
    .health = 250, .speed = 10, .attack_frame = 3, .damage_min = 6, .damage_max = 18,
    .idle   = { "bsti",   4, 8,  true },
    .walk   = { "bstw",   4, 3,  true },
    .attack = { "bsta", 6, 3,  true },
    .death  = { "bstd",    7, 5,  false },
    .sight_sound = SFX_BEAST_SIGHT, .active_sound = SFX_BEAST_ACTIVE,
    .attack_sound = SFX_BEAST_CLAW, .pain_sound = SFX_BEAST_PAIN, .death_sound = SFX_BEAST_DEATH,
};

/* The demon: the final boss, a winged and horned red giant. It fires
   balls of plasma in volleys (a fan of five, three aimed one after the
   other, or a ring all around), lobs acid like the beast from mid range,
   calls up chargers, goblins and beasts near it, and takes a whole load of the plasma blaster to bring down. A few
   seconds after it dies the level is over. */
monsterinfo_t demon_info = {
    .health = 8000, .speed = 12, .attack_frame = 4, .damage_min = 5, .damage_max = 14,
    .ranged = true, .missile = "demonball", .boss = true,
    .lob = "acid", .lob_min = 160, .lob_max = 512, .spit_frame = 2,
    .lob_damage_min = 5, .lob_damage_max = 11, .spit_sound = SFX_BEAST_SPIT,
    /* It breathes in two frames (its sprites are big). */
    .idle   = { "dmni",   2, 20, true },
    .walk   = { "dmnw",   4, 6,  true },
    .attack = { "dmna", 6, 5,  true },
    .spit   = { "dmns",   4, 6,  true },
    .death  = { "dmnd",    8, 7,  false },
    .sight_sound = SFX_DEMON_SIGHT, .active_sound = SFX_DEMON_ACTIVE,
    .attack_sound = SFX_DEMON_ATTACK, .pain_sound = SFX_DEMON_PAIN, .death_sound = SFX_DEMON_DEATH,
};

/* The goblin: a grinning green rocker in sunglasses who throws hand
   grenades, not very well. They land around you rather than on you, and
   bounce and roll before they go off: keep moving. It keeps its distance,
   and leaves its spare grenades when it dies. It doesn't care much who it
   hits, either: one throw in four goes at some other monster that is up
   and about, if there is one in range. The red one (goblinred, its green
   swapped for red, no sprites of its own) is a worse shot still, but
   only throws at you. */
monsterinfo_t goblin_info = {
    .health = 60, .speed = 8, .attack_frame = 3, .ranged = true, .aim_error = 24,
    .careless = true, .drop = "grenades",
    .idle   = { "gobi",   4, 10, true },
    .walk   = { "gobw",   4, 4,  true },
    .attack = { "goba", 6, 4,  true },
    .death  = { "gobd",    7, 5,  false },
    .sight_sound = SFX_GOBLIN_SIGHT, .active_sound = SFX_GOBLIN_ACTIVE,
    .attack_sound = SFX_GOBLIN_THROW, .pain_sound = SFX_GOBLIN_PAIN,
    .death_sound = SFX_GOBLIN_DEATH,
};

monsterinfo_t goblinred_info = {
    .health = 60, .speed = 8, .attack_frame = 3, .ranged = true, .aim_error = 32,
    .drop = "grenades",
    .idle   = { "gobi",   4, 10, true },
    .walk   = { "gobw",   4, 4,  true },
    .attack = { "goba", 6, 4,  true },
    .death  = { "gobd",    7, 5,  false },
    .sight_sound = SFX_GOBLIN_SIGHT, .active_sound = SFX_GOBLIN_ACTIVE,
    .attack_sound = SFX_GOBLIN_THROW, .pain_sound = SFX_GOBLIN_PAIN,
    .death_sound = SFX_GOBLIN_DEATH,
};

/* The charger: a crawling zombie with long limbs. Slow to anger but fast
   once it runs; see monsterinfo_t.charger. Its claws do damage_min to
   damage_max, and a charge twice that. */
monsterinfo_t charger_info = {
    .health = 225, .speed = 9, .attack_frame = 2, .damage_min = 5, .damage_max = 14,
    .charger = true,
    .idle   = { "chgi",   4, 10, true },
    .walk   = { "chgw",   4, 5,  true },
    .attack = { "chga", 4, 5,  true },
    .death  = { "chgd",    6, 5,  false },
    .charge = { "chgw",   4, 2,  true },
    .sight_sound = SFX_ZOMBIE_SIGHT, .active_sound = SFX_ZOMBIE_ACTIVE,
    .attack_sound = SFX_ZOMBIE_ATTACK, .pain_sound = SFX_ZOMBIE_PAIN,
    .death_sound = SFX_ZOMBIE_DEATH,
    .spit_sound = SFX_DOG_ATTACK, /* the roar as it sets off */
};

/* The turrets (see monsterinfo_t.turret): the same gun on a tripod in three
   colours, with their own idea of firepower. They have no sprites for
   walking or attacking (every frame is the one picture, turned to face the
   target), so only the pauses between shots differ. Ranged; dying, they
   blow up, leaving the wreck. */
monsterinfo_t turret_info = {
    .health = 80, .speed = 0, .attack_frame = 2, .damage_min = 3, .damage_max = 15,
    .ranged = true, .turret = true,
    .idle   = { "turi", 1, 10, true, .still = true },
    .walk   = { "turi", 1, 14, true, .still = true },
    .attack = { "turi", 4, 7,  true, .still = true },
    .death  = { "turd",  1, 8,  false },
    .sight_sound = SFX_SWITCH, .active_sound = SFX_NONE,
    .attack_sound = SFX_PISTOL, .pain_sound = SFX_KNIFE_WALL, .death_sound = SFX_BARREL_EXPLODE,
};

monsterinfo_t turretsmg_info = {
    .health = 100, .speed = 0, .attack_frame = 1, .damage_min = 2, .damage_max = 6,
    .ranged = true, .turret = true, .rapid = true,
    .idle   = { "turi", 1, 10, true, .still = true },
    .walk   = { "turi", 1, 18, true, .still = true },
    .attack = { "turi", 6, 3,  true, .still = true },
    .death  = { "turd",  1, 8,  false },
    .sight_sound = SFX_SWITCH, .active_sound = SFX_NONE,
    .attack_sound = SFX_SMG, .pain_sound = SFX_KNIFE_WALL, .death_sound = SFX_BARREL_EXPLODE,
};

monsterinfo_t turretgren_info = {
    .health = 120, .speed = 0, .attack_frame = 2, .ranged = true, .turret = true,
    .aim_error = 10,
    .idle   = { "turi", 1, 10, true, .still = true },
    .walk   = { "turi", 1, 20, true, .still = true },
    .attack = { "turi", 4, 8,  true, .still = true },
    .death  = { "turd",  1, 8,  false },
    .sight_sound = SFX_SWITCH, .active_sound = SFX_NONE,
    .attack_sound = SFX_GLAUNCHER, .pain_sound = SFX_KNIFE_WALL, .death_sound = SFX_BARREL_EXPLODE,
};

/* How a player looks to the others (art in tools/build_player_art.py): only the animations are used. */
static monsterinfo_t player_look_info = {
    .idle   = { "pli",   4, 10, true },
    .walk   = { "plw",   4, 5,  true },
    .attack = { "pla", 4, 6,  true },
    .death  = { "pld",    7, 5,  false },
};

static monsterinfo_t *const monsters[] = { &zombie_info, &cop_info, &player_look_info, &dog_info, &gazer_info,
                                           &cyborg_info, &cyborgred_info, &beast_info,
                                           &beastgrey_info, &demon_info, &goblin_info,
                                           &goblinred_info, &turret_info, &turretsmg_info,
                                           &turretgren_info, &charger_info };

static bool resolve(anim_t *a, char *error, size_t size)
{
    for (int f = 0; f < a->frames && f < MAXANIMFRAMES; f++)
        for (int r = 0; r < (a->rotates ? 8 : 1); r++) {
            char name[32];
            if (!a->all_sides && r > 4) {
                a->sprites[f][r] = a->sprites[f][8 - r] | SPR_FLIP;
                continue;
            }
            if (f > 0 && a->still) { /* the same picture as the first frame */
                a->sprites[f][r] = a->sprites[0][r];
                continue;
            }
            if (a->rotates)
                snprintf(name, sizeof name, "%s%d%d", a->prefix, f + 1, r);
            else
                snprintf(name, sizeof name, "%s%d", a->prefix, f + 1);
            if ((a->sprites[f][r] = r_sprite_num(name)) < 0) {
                snprintf(error, size, "%s", r_error());
                return false;
            }
        }
    return true;
}

const char *p_init_monsters(void)
{
    static char error[96];
    for (size_t i = 0; i < sizeof monsters / sizeof monsters[0]; i++) {
        monsterinfo_t *m = monsters[i];
        if (!resolve(&m->idle, error, sizeof error) || !resolve(&m->walk, error, sizeof error) ||
            !resolve(&m->attack, error, sizeof error) || !resolve(&m->death, error, sizeof error) ||
            (m->lob && !resolve(&m->spit, error, sizeof error)) ||
            (m->charger && !resolve(&m->charge, error, sizeof error)))
            return error;
    }
    return NULL;
}

/* --- animation ----------------------------------------------------------------- */

static void show_frame(mobj_t *mo)
{
    const anim_t *a = mo->anim;
    mo->rotations = a->rotates ? a->sprites[mo->frame] : NULL;
    mo->sprite = a->sprites[mo->frame][0];
}

static void set_anim(mobj_t *mo, const anim_t *a)
{
    mo->anim = a;
    mo->frame = 0;
    mo->tics = a->tics;
    show_frame(mo);
}

int p_monster_anim(const mobj_t *mo)
{
    const monsterinfo_t *m = mo->info->monster;
    const anim_t *a = mo->anim;
    return a == &m->idle ? 0 : a == &m->walk ? 1 : a == &m->attack ? 2 : a == &m->death ? 3
         : a == &m->spit ? 4 : a == &m->charge ? 5 : -1;
}

bool p_set_monster_anim(mobj_t *mo, int which, int frame, int tics)
{
    monsterinfo_t *m = mo->info->monster;
    const anim_t *anims[6] = { &m->idle, &m->walk, &m->attack, &m->death, &m->spit, &m->charge };
    if (which < 0 || which > 5 || (which == 4 && !m->lob) || (which == 5 && !m->charger) ||
        frame < 0 || frame >= anims[which]->frames)
        return false;
    mo->anim = anims[which];
    mo->frame = frame;
    mo->tics = tics;
    show_frame(mo);
    return true;
}

/* --- movement -------------------------------------------------------------------- */

enum { DI_EAST, DI_NORTHEAST, DI_NORTH, DI_NORTHWEST, DI_WEST, DI_SOUTHWEST, DI_SOUTH,
       DI_SOUTHEAST, DI_NODIR };

static const fixed_t xspeed[8] = { FRACUNIT, 47000, 0, -47000, -FRACUNIT, -47000, 0, 47000 };
static const fixed_t yspeed[8] = { 0, 47000, FRACUNIT, 47000, 0, -47000, -FRACUNIT, -47000 };
static const int opposite[9] = { DI_WEST, DI_SOUTHWEST, DI_SOUTH, DI_SOUTHEAST, DI_EAST,
                                 DI_NORTHEAST, DI_NORTH, DI_NORTHWEST, DI_NODIR };

#define GLIDE (2 * FRACUNIT) /* how fast a hovering monster comes down, a tic */

/* After a move: up onto a step at once. Off a ledge it stays as high as it
   was, and fall() brings it down. */
static void step_up(mobj_t *mo)
{
    if (mo->z < mo->floorz)
        mo->z = mo->floorz;
}

/* A tic of coming down for something in the air: faster and faster, except
   that what hovers glides. */
static void fall(mobj_t *mo)
{
    if (mo->z <= mo->floorz)
        return;
    if (mo->info->monster && mo->info->monster->floats && mo->mstate != MS_DEAD) {
        mo->z -= GLIDE;
        mo->momz = 0;
    } else {
        mo->momz -= FRACUNIT; /* the player's gravity */
        mo->z += mo->momz;
    }
    if (mo->z <= mo->floorz) {
        mo->z = mo->floorz;
        mo->momz = 0;
    }
}

/* The monsters' names by sort: colour variants count as one. */
static const char *const kinds[] = { "zombie", "cop", "dog", "cyborg", "gazer", "beast",
                                     "goblin", "charger", "turret", "demon" };

static int kind_of(const mobj_t *mo)
{
    if (mo && !mo->player && mo->info->monster)
        for (unsigned i = 0; i < sizeof kinds / sizeof *kinds; i++)
            if (strncmp(mo->info->name, kinds[i], strlen(kinds[i])) == 0)
                return (int)i;
    return -1;
}

/* A monster's missile doesn't hurt its own kind, as in Doom (grenades and barrels do). */
static bool same_kind(const mobj_t *a, const mobj_t *b)
{
    int k = kind_of(a);
    return k >= 0 && k == kind_of(b);
}

/* The boss and those it called up, who don't fight one another. */
static bool in_league(const mobj_t *a, const mobj_t *b)
{
    if (!a || !b || !a->info->monster || !b->info->monster)
        return false;
    const bool sa = (a->flags & MF_SUMMONED) != 0, sb = (b->flags & MF_SUMMONED) != 0;
    return (sa || a->info->monster->boss) && (sb || b->info->monster->boss);
}

/* One step in movedir; false if blocked. */
static bool step(mobj_t *mo)
{
    if (mo->movedir == DI_NODIR)
        return false;
    fixed_t speed = p_skill_speed(mo->info->monster->speed) * FRACUNIT;
    fixed_t x = mo->x + fixed_mul(speed, xspeed[mo->movedir]);
    fixed_t y = mo->y + fixed_mul(speed, yspeed[mo->movedir]);
    fixed_t oldx = mo->x, oldy = mo->y;
    if (!p_try_move(mo, x, y))
        return p_monster_open(mo, x, y); /* a door in the way: it opens it and waits */
    p_monster_triggers(mo, oldx, oldy);
    step_up(mo);
    mo->angle = (angle_t)mo->movedir << 29; /* 8 directions, 45 degrees apart */
    return true;
}

static bool try_dir(mobj_t *mo, int dir)
{
    int old = mo->movedir;
    mo->movedir = dir;
    if (step(mo))
        return true;
    mo->movedir = old;
    return false;
}

/* Picks a direction towards (gx, gy) and takes a step, like Doom's
   P_NewChaseDir: straight there if possible, else around, never turning
   right back unless nothing else works. */
static void new_dir(mobj_t *mo, fixed_t gx, fixed_t gy)
{
    int olddir = mo->movedir, turnaround = opposite[olddir];
    fixed_t dx = gx - mo->x, dy = gy - mo->y;
    int d1 = dx > 10 * FRACUNIT ? DI_EAST : dx < -10 * FRACUNIT ? DI_WEST : DI_NODIR;
    int d2 = dy < -10 * FRACUNIT ? DI_SOUTH : dy > 10 * FRACUNIT ? DI_NORTH : DI_NODIR;

    mo->movecount = p_random() & 15;
    if (d1 != DI_NODIR && d2 != DI_NODIR) {
        int diag = d1 == DI_EAST ? (d2 == DI_NORTH ? DI_NORTHEAST : DI_SOUTHEAST)
                                 : (d2 == DI_NORTH ? DI_NORTHWEST : DI_SOUTHWEST);
        if (diag != turnaround && try_dir(mo, diag))
            return;
    }
    if (p_random() > 200 || abs(dy) > abs(dx)) {
        int t = d1;
        d1 = d2;
        d2 = t;
    }
    if (d1 == turnaround)
        d1 = DI_NODIR;
    if (d2 == turnaround)
        d2 = DI_NODIR;
    if ((d1 != DI_NODIR && try_dir(mo, d1)) || (d2 != DI_NODIR && try_dir(mo, d2)))
        return;
    if (olddir != DI_NODIR && try_dir(mo, olddir))
        return;
    /* Anything but turning around, from a random end of the list. */
    if (p_random() & 1) {
        for (int d = DI_EAST; d <= DI_SOUTHEAST; d++)
            if (d != turnaround && try_dir(mo, d))
                return;
    } else {
        for (int d = DI_SOUTHEAST; d >= DI_EAST; d--)
            if (d != turnaround && try_dir(mo, d))
                return;
    }
    if (turnaround != DI_NODIR && try_dir(mo, turnaround))
        return;
    mo->movedir = DI_NODIR; /* stuck */
}

/* A step on the way to (gx, gy), keeping a direction for a while. */
static void walk_towards(mobj_t *mo, fixed_t gx, fixed_t gy)
{
    if (--mo->movecount < 0 || !step(mo))
        new_dir(mo, gx, gy);
}

static void face(mobj_t *mo, const mobj_t *target)
{
    mo->angle = vector_to_angle(target->x - mo->x, target->y - mo->y);
}

/* --- moods ----------------------------------------------------------------------- */

static void go_idle(mobj_t *mo)
{
    mo->mstate = MS_IDLE;
    mo->waittics = 35 + (p_random() & 63) + (p_random() & 31); /* 1-3 s */
    set_anim(mo, &mo->info->monster->idle);
}

static void go_wander(mobj_t *mo)
{
    /* A spot within WANDERRADIUS of where it started. */
    mo->mstate = MS_WANDER;
    mo->goalx = mo->spawnx + (fixed_t)(p_random() - 128) * (WANDERRADIUS >> 7);
    mo->goaly = mo->spawny + (fixed_t)(p_random() - 128) * (WANDERRADIUS >> 7);
    mo->movecount = 0;
    mo->waittics = 35 * 6; /* gives up on a spot it can't reach */
    set_anim(mo, &mo->info->monster->walk);
}

/* Goes for `enemy`: wakes (with its sighting sound) if idle or
   wandering, or just turns on it if already fighting. */
static void go_for(mobj_t *mo, mobj_t *enemy)
{
    if (mo->mstate == MS_DEAD)
        return;
    if (mo->target != enemy) {
        /* Rethinks its way (and may shoot) at once, free to turn right
           round: the new enemy may be behind it. */
        mo->movecount = 0;
        mo->movedir = DI_NODIR;
    }
    mo->target = enemy;
    if (mo->mstate != MS_IDLE && mo->mstate != MS_WANDER)
        return;
    mo->mstate = MS_CHASE;
    mo->movecount = 0;
    mo->waittics = p_skill == SKILL_EASY ? 12 : p_skill == SKILL_HARD ? 4 : 8; /* reaction time */
    face(mo, enemy);
    set_anim(mo, &mo->info->monster->walk);
    sound_start(mo, (sfx_id)mo->info->monster->sight_sound);
}

/* Whom a monster that wakes goes for: the nearest player who is alive, or else
   the first one in the game. */
static mobj_t *prey(const mobj_t *mo)
{
    const player_t *pl = p_nearest_player(mo);
    if (pl)
        return pl->mo;
    for (int i = 0; i < MAXPLAYERS; i++)
        if (playeringame[i] && players[i].mo)
            return players[i].mo;
    return NULL;
}

/* An idle or wandering monster goes for `who`. */
static void wake_for(mobj_t *mo, mobj_t *who)
{
    if (mo->mstate == MS_IDLE || mo->mstate == MS_WANDER)
        go_for(mo, who);
}

static void wake(mobj_t *mo)
{
    wake_for(mo, prey(mo));
}

void p_wake_all(void)
{
    for (mobj_t *mo = mobjs; mo; mo = mo->next)
        if (mo->info->monster)
            wake(mo);
}

/* Whether a target is still worth going for. */
static bool alive(const mobj_t *t)
{
    if (!t)
        return false;
    if (t->player)
        return !t->player->dead;
    return t->mstate != MS_DEAD && (t->flags & MF_SHOOTABLE);
}

/* Another monster close by that is after the player too, in sight: one
   to pick a fight with. */
static mobj_t *rival(const mobj_t *mo)
{
    thingiter_t ti;
    thingiter_box(&ti, mo->x - RIVALRANGE, mo->y - RIVALRANGE, mo->x + RIVALRANGE,
                  mo->y + RIVALRANGE);
    for (mobj_t *t; (t = thingiter_next(&ti));)
        if (t != mo && t->info->monster && !in_league(mo, t) && (t->mstate == MS_CHASE || t->mstate == MS_ATTACK) &&
            t->target && t->target->player && approx_distance(t->x - mo->x, t->y - mo->y) < RIVALRANGE &&
            p_check_sight(mo, t))
            return t;
    return NULL;
}

/* Does the monster see this player: in front (or very close), in range, nothing between? */
static bool sees(const mobj_t *mo, const player_t *pl)
{
    const mobj_t *pmo = pl->mo;
    if (pl->dead)
        return false;
    fixed_t dist = approx_distance(pmo->x - mo->x, pmo->y - mo->y);
    if (dist > VIEWRANGE)
        return false;
    if (dist > MELEERANGE && !mo->info->monster->turret) { /* a turret turns to look */
        angle_t an = vector_to_angle(pmo->x - mo->x, pmo->y - mo->y) - mo->angle;
        if (an > ANG90 && an < ANG270)
            return false; /* behind it */
    }
    return p_check_sight(mo, pmo);
}

/* The nearest player it sees, or NULL. */
static mobj_t *sees_player(const mobj_t *mo)
{
    const player_t *best = NULL;
    fixed_t best_dist = 0;
    for (int i = 0; i < MAXPLAYERS; i++) {
        const player_t *pl = &players[i];
        if (!playeringame[i] || !pl->mo || !sees(mo, pl))
            continue;
        fixed_t d = approx_distance(pl->mo->x - mo->x, pl->mo->y - mo->y);
        if (!best || d < best_dist) {
            best = pl;
            best_dist = d;
        }
    }
    return best ? best->mo : NULL;
}

/* A deaf monster that has heard a shot: seeing a player is enough, whichever way it faces. */
static mobj_t *heard_and_sees(const mobj_t *mo)
{
    if (!(mo->flags & MF_HEARD))
        return NULL;
    const player_t *best = NULL;
    fixed_t best_dist = 0;
    for (int i = 0; i < MAXPLAYERS; i++) {
        const player_t *pl = &players[i];
        if (!playeringame[i] || !pl->mo || pl->dead)
            continue;
        fixed_t d = approx_distance(pl->mo->x - mo->x, pl->mo->y - mo->y);
        if (d <= VIEWRANGE && (!best || d < best_dist) && p_check_sight(mo, pl->mo)) {
            best = pl;
            best_dist = d;
        }
    }
    return best ? best->mo : NULL;
}

/* Is it on a player's screen: ahead of them, with nothing in between? */
static bool on_view(const player_t *pl, const mobj_t *mo)
{
    const mobj_t *pmo = pl->mo;
    if (!pmo)
        return false;
    angle_t an = vector_to_angle(mo->x - pmo->x, mo->y - pmo->y) - pmo->angle;
    if (pl->dead || (an > ANG90 / 2 && an < (angle_t)(0 - ANG90 / 2)))
        return false;
    return p_check_sight(pmo, mo);
}

void p_notice_boss(const mobj_t *mo)
{
    if (!mo->info->monster || !mo->info->monster->boss || mo->mstate == MS_DEAD || leveltime % LOOKPERIOD != 0)
        return;
    for (int i = 0; i < MAXPLAYERS; i++)
        if (playeringame[i] && split_is_local(&players[i]) && on_view(&players[i], mo))
            frankie_boss_in_view(&players[i]);
}

/* A shooter decides to fire, like Doom's P_CheckMissileRange: only when
   it sees the target, and more readily the closer it is. */
static bool wants_to_shoot(const mobj_t *mo)
{
    const mobj_t *t = mo->target;
    if (!p_check_sight(mo, t))
        return false;
    fixed_t dist = approx_distance(t->x - mo->x, t->y - mo->y);
    if (dist > MISSILERANGE)
        return false;
    if (mo->info->monster->boss)
        return p_random() < 192; /* volleys at any range, most of the time */
    if (mo->info->monster->turret && !mo->info->monster->aim_error)
        return true; /* bolted down: it shoots as long as it sees you */
    if (mo->info->monster->aim_error) /* a grenadier: in throwing range, half the time */
        return dist >= THROW_MIN * FRACUNIT && dist <= THROW_MAX * FRACUNIT && p_random() < 128;
    int d = (dist >> FRACBITS) - 192; /* no melee attack, so it fires more */
    if (d > 200)
        d = 200;
    return d < 0 || p_random() >= d;
}

static bool in_reach(const mobj_t *mo)
{
    const mobj_t *t = mo->target;
    return approx_distance(t->x - mo->x, t->y - mo->y) < REACH + t->radius &&
           p_melee_level(mo, t) && p_check_sight(mo, t);
}

/* Another monster up and about (chasing or attacking, not idle or
   wandering) in throwing range and in sight, picked at random; NULL if
   none. */
static const mobj_t *active_other(const mobj_t *mo)
{
    const mobj_t *pick = NULL;
    int seen = 0;
    thingiter_t ti;
    thingiter_box(&ti, mo->x - THROW_MAX * FRACUNIT, mo->y - THROW_MAX * FRACUNIT,
                  mo->x + THROW_MAX * FRACUNIT, mo->y + THROW_MAX * FRACUNIT);
    for (const mobj_t *t; (t = thingiter_next(&ti));) {
        if (t == mo || !t->info->monster || !alive(t) || in_league(mo, t) ||
            (t->mstate != MS_CHASE && t->mstate != MS_ATTACK))
            continue;
        fixed_t dist = approx_distance(t->x - mo->x, t->y - mo->y);
        if (dist < THROW_MIN * FRACUNIT || dist > THROW_MAX * FRACUNIT || !p_check_sight(mo, t))
            continue;
        if (p_random() % ++seen == 0) /* each of the ones seen equally likely */
            pick = t;
    }
    return pick;
}

/* A grenadier keeps to a middle distance from its target: it comes
   closer from far away, backs off when too near, and in between sidesteps
   one way or the other (each for a few seconds), so it is hard to pin
   down. */
static void keep_distance(mobj_t *mo)
{
    const mobj_t *t = mo->target;
    fixed_t dx = t->x - mo->x, dy = t->y - mo->y;
    fixed_t dist = approx_distance(dx, dy);
    if (dist > KEEP_FAR * FRACUNIT) {
        walk_towards(mo, t->x, t->y);
    } else if (dist < KEEP_NEAR * FRACUNIT) {
        walk_towards(mo, mo->x - dx, mo->y - dy); /* straight away */
    } else {
        bool left = (((unsigned)(mo->spawnx >> FRACBITS) + leveltime / SIDESTEP_TICS) & 1) != 0;
        walk_towards(mo, mo->x + (left ? -dy : dy), mo->y + (left ? dx : -dx));
    }
}

/* A lobber decides to spit: at mid range only, seeing the target, and on
   half its chances (each time it is about to choose a new way to walk, so
   every two seconds or so). */
static bool wants_to_lob(const mobj_t *mo)
{
    const monsterinfo_t *m = mo->info->monster;
    const mobj_t *t = mo->target;
    fixed_t dist = approx_distance(t->x - mo->x, t->y - mo->y);
    return dist >= m->lob_min * FRACUNIT && dist <= m->lob_max * FRACUNIT &&
           p_random() < (m->boss ? 96 : 128) && p_check_sight(mo, t);
}

/* --- the charger -------------------------------------------------------------------- */

/* A charger decides to rush at its target: in the right range band, seeing
   it, and in the mood (each time it thinks, which is every few tics). */
static bool wants_to_charge(const mobj_t *mo)
{
    const mobj_t *t = mo->target;
    fixed_t dist = approx_distance(t->x - mo->x, t->y - mo->y);
    return dist >= CHARGE_MIN * FRACUNIT && dist <= CHARGE_MAX * FRACUNIT &&
           p_random() < 90 && p_check_sight(mo, t);
}

static void start_windup(mobj_t *mo)
{
    mo->mstate = MS_WINDUP;
    mo->waittics = WINDUP_TICS;
    face(mo, mo->target);
    set_anim(mo, &mo->info->monster->attack); /* rears up and claws the air */
    sound_start(mo, (sfx_id)mo->info->monster->spit_sound);
}

static void start_stun(mobj_t *mo, int tics)
{
    mo->mstate = MS_STUN;
    mo->waittics = tics;
    set_anim(mo, &mo->info->monster->idle);
}

/* The solid thing standing where `mo` would be at (x, y), if any. */
static mobj_t *blocker_at(const mobj_t *mo, fixed_t x, fixed_t y)
{
    thingiter_t ti;
    thingiter_box(&ti, x - mo->radius, y - mo->radius, x + mo->radius, y + mo->radius);
    for (mobj_t *t; (t = thingiter_next(&ti));) {
        if (t == mo || !(t->flags & MF_SOLID))
            continue;
        fixed_t d = t->radius + mo->radius;
        if (abs(t->x - x) < d && abs(t->y - y) < d)
            return t;
    }
    return NULL;
}

/* One tic of running: straight on the way it faces. It hits the player
   (a heavy blow, thrown back) or, in the way, a barrel or monster (hurt,
   and it hurts itself too) or a wall (it hurts itself; a breakable wall
   comes down); then it is dazed. Running out of breath, it just stops. */
static void charge_tick(mobj_t *mo)
{
    const monsterinfo_t *m = mo->info->monster;
    unsigned fine = mo->angle >> ANGLETOFINESHIFT;
    fixed_t speed = p_skill_speed(CHARGE_SPEED) * FRACUNIT;
    fixed_t x = mo->x + fixed_mul(speed, finecosine[fine]);
    fixed_t y = mo->y + fixed_mul(speed, finesine[fine]);

    mobj_t *pmo = NULL;
    for (int i = 0; i < MAXPLAYERS && !pmo; i++) { /* the first player in its way */
        mobj_t *c = playeringame[i] ? players[i].mo : NULL;
        if (c && !players[i].dead && abs(c->x - x) < mo->radius + c->radius &&
            abs(c->y - y) < mo->radius + c->radius &&
            c->z < mo->z + mo->height && mo->z < c->z + c->height && p_melee_level(mo, c))
            pmo = c;
    }
    if (pmo) {
        int range = m->damage_max - m->damage_min + 1;
        p_damage_mobj(pmo, mo, 2 * (m->damage_min + p_random() % range));
        pmo->momx += fixed_mul(12 * FRACUNIT, finecosine[fine]); /* thrown clear */
        pmo->momy += fixed_mul(12 * FRACUNIT, finesine[fine]);
        sound_start(mo, (sfx_id)m->attack_sound);
        start_stun(mo, TIRED_TICS); /* it overshoots, and has to turn round */
        return;
    }
    if (p_try_move(mo, x, y)) {
        step_up(mo);
        if (--mo->movecount <= 0)
            start_stun(mo, TIRED_TICS);
        return;
    }
    /* Stopped dead. */
    mobj_t *hit = blocker_at(mo, x, y);
    if (hit && (hit->flags & MF_SHOOTABLE)) {
        if (!hit->player || p_melee_level(mo, hit)) /* (a player up or down a ledge is only in the way) */
            p_damage_mobj(hit, mo, SLAM_DAMAGE);
    } else if (!hit)
        p_hit_wall(x, y, 24, 2 * SLAM_DAMAGE); /* a breakable wall gives way */
    sound_start(mo, SFX_FLOOR_STOP);
    p_spawn_effect(mo->x + fixed_mul(mo->radius, finecosine[fine]),
                   mo->y + fixed_mul(mo->radius, finesine[fine]), mo->z + 12 * FRACUNIT,
                   p_find_mobjinfo("puff"));
    p_damage_mobj(mo, mo, SLAM_DAMAGE);
    if (mo->mstate != MS_DEAD) /* (it may have died of it) */
        start_stun(mo, STUN_TICS);
}

/* The charger's tics outside the animation: aiming, running, being dazed. */
static void charger_think(mobj_t *mo)
{
    const monsterinfo_t *m = mo->info->monster;
    switch (mo->mstate) {
    case MS_WINDUP:
        if (!alive(mo->target)) {
            mo->target = NULL;
            go_idle(mo);
        } else if (--mo->waittics <= 0) {
            face(mo, mo->target); /* the way it will run: it can't turn after this */
            mo->mstate = MS_CHARGE;
            mo->movecount = CHARGE_TICS;
            set_anim(mo, &m->charge);
        } else {
            face(mo, mo->target);
        }
        break;
    case MS_CHARGE:
        charge_tick(mo);
        break;
    case MS_STUN:
        if (--mo->waittics <= 0) {
            mo->mstate = MS_CHASE;
            mo->movecount = 0;
            set_anim(mo, &m->walk);
        }
        break;
    default:
        break;
    }
}

/* Reads a monster type's pictures into memory (they are freed when a level
   starts), so that none is read in the middle of a fight. */
static void load_anim(const anim_t *a)
{
    for (int f = 0; f < a->frames && f < MAXANIMFRAMES; f++)
        for (int r = 0; r < (a->rotates ? 8 : 1); r++)
            r_sprite(a->sprites[f][r] & ~SPR_FLIP);
}

/* How players look in a network game (Frankie, tools/build_player_art.py), their sprites
   loaded only when there is more than one player, as a single game never shows them. */
static bool player_looks;

void p_enable_player_looks(void)
{
    player_looks = true;
    load_anim(&player_look_info.idle);
    load_anim(&player_look_info.walk);
    load_anim(&player_look_info.attack);
    load_anim(&player_look_info.death);
}

void p_disable_player_looks(void)
{
    player_looks = false;
}

bool p_player_looks(void)
{
    return player_looks;
}

/* The frame after a player's `frame`. Of the attack's four (raise, shot, recoil, lower) only the shot and the
   recoil repeat: the gun stays up for as long as the firing lasts, and comes down with the next animation. */
static int player_next_frame(const anim_t *a, int frame)
{
    if (a == &player_look_info.attack)
        return frame == 1 ? 2 : 1;
    return frame + 1 < a->frames ? frame + 1 : 0;
}

void p_player_look(player_t *pl)
{
    mobj_t *mo = pl->mo;
    if (!player_looks || !mo)
        return;
    const monsterinfo_t *m = &player_look_info;
    const anim_t *want = pl->dead ? &m->death
                         : pl->psp.phase == PSP_FIRE ? &m->attack
                         : abs(mo->momx) + abs(mo->momy) > FRACUNIT ? &m->walk
                                                                   : &m->idle;
    if (mo->anim != want) {
        set_anim(mo, want);
    } else if (mo->tics > 0 && --mo->tics == 0) {
        if (want == &m->death && mo->frame + 1 >= want->frames)
            mo->tics = -1; /* lies there */
        else
            mo->frame = player_next_frame(want, mo->frame);
        if (mo->tics == 0)
            mo->tics = want->tics > 0 ? want->tics : 1;
        show_frame(mo);
    }
}

/* Which of a player's animations it shows (0 idle, 1 walk, 2 attack, 3 death), or -1; and
   showing one (a guest, from what the host says). */
bool p_player_shaped(const mobj_t *mo)
{
    static const mobjinfo_t *player_info;
    if (!player_info)
        player_info = p_find_mobjinfo("player");
    return mo->player || mo->info == player_info;
}

int p_player_anim(const mobj_t *mo)
{
    const monsterinfo_t *m = &player_look_info;
    const anim_t *a = mo->anim;
    return a == &m->idle ? 0 : a == &m->walk ? 1 : a == &m->attack ? 2 : a == &m->death ? 3 : -1;
}

bool p_set_player_anim(mobj_t *mo, int which, int frame, int tics)
{
    const monsterinfo_t *m = &player_look_info;
    const anim_t *anims[4] = { &m->idle, &m->walk, &m->attack, &m->death };
    if (which < 0 || which > 3 || frame < 0 || frame >= anims[which]->frames)
        return false;
    mo->anim = anims[which];
    mo->frame = frame;
    mo->tics = tics;
    show_frame(mo);
    return true;
}

static bool next_frame(mobj_t *mo);

void p_animate_remote(mobj_t *mo)
{
    if (mo->info->anim && (mo->flags & (MF_MISSILE | MF_GRENADE))) { /* a bolt or a grenade tumbles */
        if (--mo->tics <= 0) {
            mo->frame = (mo->frame + 1) % mo->info->numanim;
            mo->sprite = r_sprite_num(mo->info->anim[mo->frame]);
            mo->tics = mo->info->anim_tics;
        }
        return;
    }
    if (!mo->anim || mo->tics <= 0 || --mo->tics != 0)
        return;
    if (mo->info->monster) {
        next_frame(mo);
        return;
    }
    /* a player */
    if (mo->anim == &player_look_info.death && mo->frame + 1 >= mo->anim->frames)
        mo->tics = -1;
    else
        mo->frame = player_next_frame(mo->anim, mo->frame);
    if (mo->tics == 0)
        mo->tics = mo->anim->tics > 0 ? mo->anim->tics : 1;
    show_frame(mo);
}

void p_spawn_monster(mobj_t *mo)
{
    const monsterinfo_t *m = mo->info->monster;
    load_anim(&m->idle);
    load_anim(&m->walk);
    load_anim(&m->attack);
    load_anim(&m->death);
    if (m->lob)
        load_anim(&m->spit);
    if (m->charger)
        load_anim(&m->charge);
    mo->health = mo->info->monster->health;
    mo->spawnx = mo->x;
    mo->spawny = mo->y;
    mo->movedir = DI_NODIR;
    go_idle(mo);
    mo->waittics += p_random() & 63; /* not all in step */
}

/* The boss's volleys: what it fires on each frame of its attack. */
enum { VOLLEY_FAN, VOLLEY_BURST, VOLLEY_RING, NUM_VOLLEYS, SUMMON = NUM_VOLLEYS };
#define FAN_BALLS  5
#define FAN_STEP   (ANG45 / 4)     /* between balls of the fan: 11.25 degrees */
#define RING_BALLS 16

static void boss_ball(mobj_t *mo, angle_t turn)
{
    const monsterinfo_t *m = mo->info->monster;
    int damage = m->damage_min + p_random() % (m->damage_max - m->damage_min + 1);
    p_spawn_missile_turned(mo, mo->target, p_find_mobjinfo(m->missile), damage, turn);
}

static void volley(mobj_t *mo)
{
    const monsterinfo_t *m = mo->info->monster;
    int f = mo->frame;
    switch (mo->waittics) {
    case VOLLEY_FAN: /* five at once, spread across the way to the target */
        if (f != m->attack_frame)
            return;
        for (int i = 0; i < FAN_BALLS; i++)
            boss_ball(mo, (angle_t)((i - FAN_BALLS / 2) * (int)FAN_STEP));
        break;
    case VOLLEY_BURST: /* one a frame from the throw on, each aimed anew: keep moving */
        if (f < m->attack_frame - 1)
            return;
        boss_ball(mo, 0);
        break;
    default: /* a ring all around, one of them straight at the target */
        if (f != m->attack_frame)
            return;
        for (int i = 0; i < RING_BALLS; i++)
            boss_ball(mo, (angle_t)(i * (0x100000000ULL / RING_BALLS)));
        break;
    }
    sound_start(mo, (sfx_id)m->attack_sound);
    mo->movecount = 1 + (p_random() & 3); /* walks a few steps before the next volley */
}

/* Is there room for any of those the boss calls up at (x, y), on its own floor and in its sight? */
static bool summon_fits(const mobj_t *boss, fixed_t x, fixed_t y)
{
    mobj_t probe = { .x = x, .y = y, .radius = 26 * FRACUNIT, .height = 64 * FRACUNIT,
                     .info = p_find_mobjinfo("beast"), .flags = MF_SOLID };
    probe.subsector = point_in_subsector(x, y);
    const sector_t *sec = probe.subsector->sector;
    probe.z = probe.floorz = sec->floorheight;
    probe.ceilingz = sec->ceilingheight;
    return abs(sec->floorheight - boss->floorz) <= MAXSTEP && sec->damage <= 0 &&
           sec->ceilingheight - sec->floorheight >= probe.height &&
           p_check_position(&probe, x, y) && p_check_sight(boss, &probe);
}

/* The boss may call one up now: picks where (goalx, goaly). */
static bool wants_to_summon(mobj_t *mo)
{
    static const int most[NUM_SKILLS] = { 5, 10, 15 };
    if (p_random() >= SUMMONCHANCE)
        return false;
    int living = 0, all = 0;
    for (const mobj_t *t = mobjs; t; t = t->next)
        if (t->flags & MF_SUMMONED) {
            all++;
            living += t->mstate != MS_DEAD;
        }
    if (living >= most[p_skill] || all >= SUMMON_TOTAL)
        return false;
    for (int tries = 0; tries < 12; tries++) {
        unsigned an = ((unsigned)p_random() << 24) >> ANGLETOFINESHIFT;
        fixed_t dist = (SUMMON_MIN + p_random() * (SUMMON_MAX - SUMMON_MIN) / 255) * FRACUNIT;
        fixed_t x = mo->x + fixed_mul(dist, finecosine[an]), y = mo->y + fixed_mul(dist, finesine[an]);
        if (!summon_fits(mo, x, y))
            continue;
        mo->goalx = x;
        mo->goaly = y;
        return true;
    }
    return false;
}

/* It points at the place, which flares up, and on the blow a monster stands there. */
static void summon(mobj_t *mo)
{
    static const char *const kinds_called[] = { "charger", "goblin", "beast" };
    const monsterinfo_t *m = mo->info->monster;
    mo->angle = vector_to_angle(mo->goalx - mo->x, mo->goaly - mo->y);
    if (mo->frame != 1 && mo->frame != m->attack_frame)
        return;
    p_spawn_effect(mo->goalx, mo->goaly, mo->floorz + 32 * FRACUNIT, p_find_mobjinfo("demonboom"));
    if (mo->frame != m->attack_frame)
        return;
    sound_start(mo, (sfx_id)m->attack_sound);
    mo->movecount = 1 + (p_random() & 3);
    if (!summon_fits(mo, mo->goalx, mo->goaly))
        return; /* someone has stepped in there meanwhile */
    mobj_t *born = p_spawn_mobj(mo->goalx, mo->goaly, p_find_mobjinfo(kinds_called[p_random() % 3]));
    if (!born)
        return;
    born->flags |= MF_SUMMONED;
    p_spawn_monster(born);
    sound_start(born, SFX_TELEPORT);
    go_for(born, mo->target);
}

/* Called when an animation frame starts. */
static void frame_action(mobj_t *mo)
{
    const monsterinfo_t *m = mo->info->monster;
    switch (mo->mstate) {
    case MS_WANDER:
        walk_towards(mo, mo->goalx, mo->goaly);
        if (approx_distance(mo->goalx - mo->x, mo->goaly - mo->y) < m->speed * 2 * FRACUNIT)
            go_idle(mo);
        break;
    case MS_CHASE:
        if (m->turret) {
            /* Turns to follow its target; fires while it sees it, and goes
               back to watching a little while after losing sight. */
            if (!alive(mo->target) || (!p_check_sight(mo, mo->target) && ++mo->movecount > 3)) {
                mo->target = NULL;
                go_idle(mo);
                break;
            }
            face(mo, mo->target);
            if (p_check_sight(mo, mo->target)) {
                mo->movecount = 0;
                if (mo->waittics <= 0 && wants_to_shoot(mo)) {
                    mo->mstate = MS_ATTACK;
                    set_anim(mo, &m->attack);
                }
            }
            break;
        }
        if (!alive(mo->target)) {
            /* Its enemy is dead: back to the player, or nobody left. */
            mobj_t *next = mo->target && mo->target->player ? NULL : prey(mo);
            if (next && next->player && !next->player->dead) {
                go_for(mo, next);
            } else {
                mo->target = NULL;
                go_wander(mo);
                break;
            }
        }
        if (mo->target && mo->target->player && p_random() == 0 && p_random() < RIVALCHANCE) {
            mobj_t *other = rival(mo);
            if (other)
                go_for(mo, other);
        }
        if (mo->waittics > 0 && !m->boss)
            mo->waittics--; /* still reacting: it walks, but doesn't attack yet */
        if ((mo->waittics <= 0 || m->boss) &&
            (m->ranged ? mo->movecount <= 0 && wants_to_shoot(mo) : in_reach(mo))) {
            mo->mstate = MS_ATTACK;
            face(mo, mo->target);
            if (m->boss) { /* which pattern (idle's counter) */
                mo->waittics = wants_to_summon(mo) ? SUMMON : p_random() % NUM_VOLLEYS;
                if (mo->waittics == SUMMON)
                    mo->angle = vector_to_angle(mo->goalx - mo->x, mo->goaly - mo->y);
            }
            set_anim(mo, &m->attack);
            break;
        }
        if (m->charger && mo->target && mo->target->player && wants_to_charge(mo)) {
            start_windup(mo);
            break;
        }
        if (m->lob && mo->movecount <= 0 && wants_to_lob(mo)) {
            mo->mstate = MS_ATTACK;
            face(mo, mo->target);
            set_anim(mo, &m->spit);
            break;
        }
        if (m->aim_error)
            keep_distance(mo);
        else
            walk_towards(mo, mo->target->x, mo->target->y);
        /* Now and then a growl (its own dice: the game doesn't change). */
        if (sound_chance(3))
            sound_start(mo, (sfx_id)m->active_sound);
        break;
    case MS_ATTACK:
        face(mo, mo->target);
        if (mo->anim == &m->spit) {
            if (mo->frame == m->spit_frame && alive(mo->target)) {
                sound_start(mo, (sfx_id)m->spit_sound);
                int range = m->lob_damage_max - m->lob_damage_min + 1;
                p_spawn_lob(mo, mo->target, p_find_mobjinfo(m->lob),
                            m->lob_damage_min + p_random() % range);
                mo->movecount = 4 + (p_random() & 7); /* walks a bit before spitting again */
            }
            break;
        }
        if (m->boss) {
            if (alive(mo->target) && mo->waittics == SUMMON)
                summon(mo);
            else if (alive(mo->target))
                volley(mo);
            break;
        }
        if ((mo->frame == m->attack_frame ||
             (m->rapid && mo->frame >= m->attack_frame && mo->frame < m->attack_frame + BURST_SHOTS)) &&
            alive(mo->target)) {
            if (m->rapid && mo->frame == m->attack_frame + BURST_SHOTS - 1)
                mo->waittics = BURST_PAUSE; /* the last of the burst */
            sound_start(mo, (sfx_id)m->attack_sound);
            int range = m->damage_max - m->damage_min + 1;
            int damage = m->damage_min + p_random() % range;
            if (m->aim_error) {
                /* A careless one now and then throws at some other monster
                   that is up and about instead (it keeps its own target;
                   the other will come for it). */
                const mobj_t *at = mo->target;
                if (m->careless && p_random() < CARELESSCHANCE) {
                    const mobj_t *other = active_other(mo);
                    if (other) {
                        at = other;
                        face(mo, other);
                    }
                }
                p_throw_grenade(mo, at, m->aim_error);
                mo->movecount = 4 + (p_random() & 7);
                if (m->turret)
                    mo->waittics = GRENADE_PAUSE;
            } else if (m->missile) {
                p_spawn_missile(mo, mo->target, p_find_mobjinfo(m->missile), damage);
                mo->movecount = 2 + (p_random() & 7);
            } else if (m->ranged) {
                p_monster_shot(mo, mo->target, damage);
                for (int i = 1; i < m->pellets; i++) /* each pellet its own damage */
                    p_monster_shot(mo, mo->target, m->damage_min + p_random() % range);
                p_fx_casing(mo, m->pellets > 1, 1);
                mo->movecount = 2 + (p_random() & 7); /* walks a bit before firing again */
            } else if (in_reach(mo)) {
                p_damage_mobj(mo->target, mo, damage);
            }
        }
        break;
    default:
        break;
    }
}

/* Moves to the next frame; false when a one-shot animation has ended. */
static bool next_frame(mobj_t *mo)
{
    if (mo->frame + 1 < mo->anim->frames) {
        mo->frame++;
        mo->tics = mo->anim->tics;
        show_frame(mo);
        return true;
    }
    if (mo->mstate == MS_DEAD) {
        mo->tics = -1; /* lies there */
        return false;
    }
    if (mo->mstate == MS_ATTACK) {
        mo->mstate = MS_CHASE;
        set_anim(mo, &mo->info->monster->walk);
        return true;
    }
    mo->frame = 0; /* idle and walk loop */
    mo->tics = mo->anim->tics;
    show_frame(mo);
    return true;
}

void p_run_monsters(void)
{
    for (mobj_t *mo = mobjs; mo; mo = mo->next) {
        if (!mo->info->monster)
            continue;
        /* A damaging floor (lava) hurts what walks on it, as it
           does the player (p_user.c): a hit a second, each monster on its own
           beat. Boots are for the player only; hovering monsters are safe. */
        if (mo->mstate != MS_DEAD && !mo->info->monster->floats && mo->subsector &&
            mo->subsector->sector->damage > 0 && mo->z <= mo->floorz &&
            (leveltime + (unsigned)(mo->spawnx >> FRACBITS)) % 35 == 0)
            p_damage_mobj(mo, NULL, mo->subsector->sector->damage);
        p_notice_boss(mo);
        if (mo->mstate == MS_IDLE || mo->mstate == MS_WANDER) {
            /* Looking is the costly part: each monster every LOOKPERIOD tics. */
            if ((leveltime + (unsigned)(mo->spawnx >> FRACBITS)) % LOOKPERIOD == 0) {
                mobj_t *seen = sees_player(mo);
                if (!seen)
                    seen = heard_and_sees(mo);
                if (seen) {
                    go_for(mo, seen);
                    continue;
                }
            }
            if (--mo->waittics <= 0) {
                /* One waiting to be teleported in doesn't wander off early. */
                if (mo->info->monster->turret ||
                    (mo->subsector && (mo->subsector->sector->flags & SF_CLOSET))) {
                    mo->waittics = 70; /* it stays put */
                    continue;
                }
                if (mo->mstate == MS_IDLE)
                    go_wander(mo);
                else
                    go_idle(mo);
                continue;
            }
        }
        /* A turret's pause, between bursts or just woken, is counted here in tics:
           its frames are long, and counting those made it seconds long. */
        if (mo->info->monster->turret && (mo->mstate == MS_CHASE || mo->mstate == MS_ATTACK) && mo->waittics > 0)
            mo->waittics--;
        if (mo->mstate >= MS_WINDUP && mo->mstate <= MS_STUN)
            charger_think(mo);
        /* The boss dead: the level is over a few seconds later (unless
           the player died meanwhile). */
        if (mo->mstate == MS_DEAD && mo->info->monster->boss && mo->waittics > 0 &&
            --mo->waittics == 0 && p_any_player_alive())
            level_exited = true;
        if (mo->tics > 0 && --mo->tics == 0 && next_frame(mo))
            frame_action(mo);
    }
}

/* --- damage --------------------------------------------------------------------- */

/* It falls: no more in the way, its death shown and heard. */
static void drop_dead(mobj_t *mo)
{
    mo->flags &= ~(MF_SOLID | MF_SHOOTABLE);
    mo->mstate = MS_DEAD;
    mo->target = NULL;
    set_anim(mo, &mo->info->monster->death);
    if (mo->info->monster->turret) /* it blows up, leaving the wreck */
        p_spawn_effect(mo->x, mo->y, mo->z + 20 * FRACUNIT, p_find_mobjinfo("explosion"));
    sound_start(mo, (sfx_id)mo->info->monster->death_sound);
    if (settings.blood && !mo->info->monster->turret)
        p_mark_floor(mo->x, mo->y, MARK_POOL);
}

/* The boss takes all the other monsters of the level with it: nobody's kills, in no count. */
static void kill_the_rest(const mobj_t *boss)
{
    for (mobj_t *mo = mobjs; mo; mo = mo->next)
        if (mo != boss && mo->info->monster && !mo->info->monster->boss && mo->mstate != MS_DEAD) {
            mo->flags |= MF_SUMMONED;
            mo->health = 0;
            drop_dead(mo);
        }
}

static void kill(mobj_t *mo, mobj_t *source)
{
    if (mo->info->monster->boss) {
        for (int i = 0; i < MAXPLAYERS; i++)
            if (playeringame[i])
                frankie_player_say(&players[i], VOICE_BOSSDEAD);
    } else if (source && source->player) {
        frankie_player_kill(source->player);
    }
    if (mo->info->monster->boss) {
        mo->waittics = BOSS_EXIT_TICS; /* counts down to the end of the level */
        kill_the_rest(mo);
    }
    drop_dead(mo); /* (the boss last, so that its own sound is the one heard) */
    if (!(mo->flags & MF_SUMMONED))
        p_monster_died(mo);
    /* The kill is the shooter's; what no player did (monsters fighting, the floor) goes to the
       player there is, if only one. */
    player_t *credit = source && source->player ? source->player : NULL;
    if (!credit && p_num_players() == 1)
        for (int i = 0; i < MAXPLAYERS; i++)
            if (playeringame[i])
                credit = &players[i];
    if (credit) {
        if (!(mo->flags & MF_SUMMONED))
            credit->stats.score += mo->info->score;
        credit->kills++;
        if (split_is_local(credit) && !p_guest_level)
            ach_kill();
    }
    if (mo->info->monster->drop) {
        const mobjinfo_t *info = p_find_mobjinfo(mo->info->monster->drop);
        if (info)
            p_spawn_mobj(mo->x, mo->y, info);
    }
}

#define BADLY_HURT 25 /* health: Frankie complains */

/* Says what did for the player: death.<monster> in the language file, with
   the colour variants of a monster sharing its line. */
static void death_message(player_t *pl, const mobj_t *source)
{
    const char *key = source == pl->mo ? "death.self" : "death.world";
    char monster[24];
    int kind = kind_of(source);
    if (kind >= 0) {
        snprintf(monster, sizeof monster, "death.%s", kinds[kind]);
        key = monster;
    }
    const char *text = lang_get(key);
    if (text) {
        pl->message = text;
        pl->message_tics = 10 * GAME_TICK_HZ;
    }
}

/* Who killed whom, with what, said to everyone in a network game (a line of chat from the game itself): in a
   deathmatch every death, in a co-op game those by another player. Monsters' kills keep Frankie's own remark
   (death_message). Returns whether it was said. */
static bool kill_feed(const player_t *victim, const mobj_t *source)
{
    if (!p_rules.net || p_guest_level)
        return false;
    bool by_player = source && source->player;
    if (!by_player && (!p_rules.deathmatch || source))
        return false; /* a monster, or (in co-op) the world */
    const char *who = victim->name[0] ? victim->name : "?";
    char text[NET_SAY_LEN + 1 + 64];
    if (!by_player) {
        snprintf(text, sizeof text, T(TXT_KILL_WORLD), who);
    } else if (source->player == victim) {
        snprintf(text, sizeof text, T(TXT_KILL_SELF), who);
    } else {
        static const text_id weapon[NUMWEAPONS] = { TXT_KILL_MELEE, TXT_KILL_PISTOL, TXT_KILL_SHOTGUN,
                                                    TXT_KILL_SMG, TXT_KILL_LAUNCHER, TXT_KILL_PLASMA };
        int w = source->player->stats.readyweapon;
        text_id id = p_telefragging ? TXT_KILL_TELEFRAG : w >= 0 && w < NUMWEAPONS ? weapon[w] : TXT_KILL_PISTOL;
        snprintf(text, sizeof text, T(id), source->player->name[0] ? source->player->name : "?", who);
    }
    sv_say(NET_SAY_SYSTEM, text);
    return true;
}

/* Scenery shot to bits: the thing turns into its wreck, which can be walked
   over. */
static void smash(mobj_t *mo, const mobj_t *source)
{
    char name[24];
    snprintf(name, sizeof name, "w_%s", mo->info->name);
    const mobjinfo_t *wreck = p_find_mobjinfo(name);
    sound_start(mo, (sfx_id)mo->info->breaks);
    p_spawn_effect(mo->x, mo->y, mo->z + mo->height / 2, p_find_mobjinfo("puff"));
    p_fx_debris(mo->x, mo->y, mo->z + mo->height / 2, false);
    mo->flags = 0;
    mo->momx = mo->momy = 0;
    if (wreck) {
        mo->info = wreck;
        mo->height = wreck->height * FRACUNIT;
        mo->sprite = r_sprite_num(wreck->sprite);
    }
    if (source && source->player)
        frankie_player_say(source->player, VOICE_SMASH);
}

void p_damage_mobj(mobj_t *target, mobj_t *source, int damage)
{
    if (!(target->flags & MF_SHOOTABLE))
        return;
    /* The berserker's time starts with the first hit on a monster or another player. */
    if (source && source->player && source != target && source->player->berserktics == BERSERK_TICS &&
        (target->player || target->info->monster))
        source->player->berserktics--;
    if (target->player) {
        player_t *pl = target->player;
        if (pl->dead || pl->invulntics > 0 || (p_cheats & CHEAT_GOD))
            return;
        if (p_rules.net && !p_rules.friendly_fire && source && source->player && source->player != pl)
            return; /* (their own blast hurts them, a friend's does not) */
        if (source && !source->player) /* what monsters do (their blasts and shots too) */
            damage = p_skill_damage(damage);
        if (pl->berserktics > 0) /* the berserker feels half of it */
            damage = damage > 1 ? damage / 2 : damage;
        if (pl->stats.armor > 0) { /* it takes its share, and wears out */
            int saved = damage / (pl->stats.armorheavy ? 2 : 3);
            if (saved > pl->stats.armor)
                saved = pl->stats.armor;
            pl->stats.armor -= saved;
            damage -= saved;
        }
#ifdef FJ_PLAYBOT
        playbot_hurt(source, damage);
#endif
        if (split_is_local(pl) && damage > 0)
            ach_level_note(ACHF_HURT);
        if (split_is_local(pl) && pl->stats.health <= damage) /* (a death spoils a clean first go) */
            ach_level_note(ACHF_RETRY);
        bool fine = pl->stats.health > BADLY_HURT;
        pl->stats.health -= damage;
        pl->damagecount += damage;
        if (fine && pl->stats.health <= BADLY_HURT && pl->stats.health > 0)
            frankie_player_say(pl, VOICE_HURT);
        if (pl->damagecount > 100)
            pl->damagecount = 100;
        p_fx_hurt(pl, source);
        int jolt = damage > 25 ? 100 : 25 + 3 * damage; /* percent: harder the worse the hit */
        split_rumble(pl, jolt, jolt / 2, 120 + 4 * (damage > 50 ? 50 : damage));
        if (pl->stats.health <= 0) {
            pl->stats.health = 0;
            pl->dead = true;
            pl->deadtics = 0;
            if (p_rules.net) {
                pl->mo->flags &= ~(MF_SOLID | MF_SHOOTABLE); /* the body can be walked over and shot through */
                p_drop_backpack(pl);
                pl->deaths++;
                if (source && source->player && source->player != pl) /* a frag */
                    source->player->frags++;
                else if (p_rules.deathmatch) /* the world, or itself: one fewer */
                    pl->frags--;
            }
            if (!kill_feed(pl, source))
                death_message(pl, source);
            if (p_rules.net && !p_guest_level)
                bots_hurt(pl, source, true);
            split_rumble(pl, 100, 100, 700);
            sound_start(pl->mo, SFX_PLAYER_DEATH);
        } else {
            sound_start(pl->mo, SFX_PLAYER_PAIN);
            if (p_rules.net && !p_guest_level)
                bots_hurt(pl, source, false);
        }
        return;
    }
    target->health -= damage;
    if (target->flags & MF_BREAKABLE) {
        if (target->health <= 0)
            smash(target, source);
        return;
    }
    if (!target->info->monster) {
        if (target->health <= 0 && (target->flags & MF_EXPLODES)) {
            /* Lit: it blows up when the fuse has burnt. Whoever set it off
               gets the blame (a barrel passes on its own culprit, so
               no pointer to a barrel that is gone is kept). */
            target->flags &= ~MF_SHOOTABLE;
            target->tics = FUSE;
            target->target = source && (source->flags & MF_EXPLODES) ? source->target : source;
        }
        return;
    }
    if (target->health <= 0) {
        kill(target, source);
        return;
    }
    /* A boss is hit all the time: it groans only now and then (its own
       dice: the game doesn't change). */
    if (!target->info->monster->boss || sound_chance(6))
        sound_start(target, (sfx_id)target->info->monster->pain_sound);
    /* One that hasn't noticed the player doesn't get into fights: what another
       monster (or the floor) does to it hurts, and that is all. */
    if (!(source && source->player) && (target->mstate == MS_IDLE || target->mstate == MS_WANDER))
        return;
    /* It turns on whoever hurt it: the player, or another monster (not
       itself, as with its own acid's splash). */
    if (source && source != target && (source->player || alive(source)) &&
        (source->player || source->info->monster) && !in_league(target, source))
        go_for(target, source);
    /* The flinch: not a boss, a turret or a charger in the middle of its rush. */
    const monsterinfo_t *mi = target->info->monster;
    if (!mi->boss && !mi->turret && target->mstate != MS_DEAD && target->mstate < MS_WINDUP &&
        p_random() < (damage * 6 < PAIN_MAX ? damage * 6 : PAIN_MAX)) {
        target->mstate = MS_CHASE;
        set_anim(target, &mi->walk);
        target->tics = PAIN_TICS;
        target->movecount = 0;
        target->waittics = 0;
    }
}

/* --- explosions ------------------------------------------------------------------- */

/* A goblin's or a turret's grenade does this fraction (1/n) of what other
   blasts do. */
#define MONSTER_GRENADE_PART 4

/* Hurts every shootable thing that the blast can see, by `damage` at the
   centre and one point less per unit of distance (Doom's P_RadiusAttack),
   though monsters' grenades hurt less. */
static void radius_attack(mobj_t *bomb, mobj_t *source, int damage)
{
    p_blast_walls(bomb->x, bomb->y, damage);
    for (int i = 0; i < MAXPLAYERS; i++) { /* felt through the ground, less the farther off */
        if (!playeringame[i] || !players[i].mo)
            continue;
        int px = abs(players[i].mo->x - bomb->x) >> FRACBITS;
        int py = abs(players[i].mo->y - bomb->y) >> FRACBITS;
        int far = px > py ? px + py / 2 : py + px / 2;
        if (far < 640)
            split_rumble(&players[i], 80 * (640 - far) / 640, 30 * (640 - far) / 640, 300);
    }
    int part = (bomb->flags & MF_GRENADE) && source && source->info->monster
                   ? MONSTER_GRENADE_PART : 1; /* only the player has no monster info */
    for (mobj_t *mo = mobjs; mo; mo = mo->next) {
        if (mo == bomb || !(mo->flags & MF_SHOOTABLE))
            continue;
        fixed_t dx = abs(mo->x - bomb->x), dy = abs(mo->y - bomb->y);
        fixed_t dist = (dx > dy ? dx : dy) - mo->radius;
        int d = dist > 0 ? dist >> FRACBITS : 0;
        if (d >= damage || !p_check_sight(bomb, mo) ||
            ((bomb->flags & MF_MISSILE) && (same_kind(source, mo) || in_league(source, mo))))
            continue;
        /* Thrown away from the blast as in Doom (P_DamageMobj, mass 100):
           1/8 unit per tic for each point of damage. */
        angle_t an = vector_to_angle(mo->x - bomb->x, mo->y - bomb->y);
        fixed_t thrust = (damage - d) * (FRACUNIT / 8);
        if (mo->x == bomb->x && mo->y == bomb->y)
            an = (angle_t)p_random() << 24; /* right on top: any way */
        /* Scenery stays put (it could end up blocking the way), and so do
           bosses and turrets: too heavy. */
        if (!(mo->flags & MF_BREAKABLE) &&
            (!mo->info->monster || !(mo->info->monster->boss || mo->info->monster->turret))) {
            mo->momx += fixed_mul(thrust, finecosine[an >> ANGLETOFINESHIFT]);
            mo->momy += fixed_mul(thrust, finesine[an >> ANGLETOFINESHIFT]);
        }
        p_damage_mobj(mo, source, (damage - d + part - 1) / part);
    }
}

void p_run_explosives(void)
{
    /* Thrown things (not the player, who moves in p_user.c) slide, slowed by
       friction; monsters and barrels left in the air, by that or by walking
       off a ledge, fall. */
    for (mobj_t *mo = mobjs; mo; mo = mo->next) {
        if (mo->player || mo->info->anim)
            continue;
        bool falls = mo->info->monster || (mo->flags & MF_EXPLODES);
        if (mo->momx || mo->momy) {
            p_xy_movement(mo, false);
            if (falls)
                step_up(mo);
            else
                mo->z = mo->floorz;
        }
        if (falls)
            fall(mo);
    }

    for (mobj_t *mo = mobjs, *next; mo; mo = next) {
        next = mo->next;
        if (!(mo->flags & MF_EXPLODES) || (mo->flags & MF_SHOOTABLE) || --mo->tics > 0)
            continue;
        /* A fireball standing on the floor where the barrel was. Things it
           kills or sets off are only marked, so the list stays intact. */
        p_spawn_effect(mo->x, mo->y, mo->z + 32 * FRACUNIT, p_find_mobjinfo("explosion"));
        sound_start(mo, SFX_BARREL_EXPLODE);
        p_mark_blast(mo->x, mo->y, mo->z, true);
        p_fx_explosion(mo->x, mo->y, mo->z + 32 * FRACUNIT);
        radius_attack(mo, mo->target, BLAST);
        p_remove_mobj(mo);
    }
}

/* --- missiles ------------------------------------------------------------------- */

void p_spawn_missile(mobj_t *source, const mobj_t *target, const mobjinfo_t *info, int damage)
{
    p_spawn_missile_turned(source, target, info, damage, 0);
}

void p_spawn_missile_turned(mobj_t *source, const mobj_t *target, const mobjinfo_t *info,
                            int damage, angle_t turn)
{
    if (!info)
        return;
    mobj_t *mo = p_spawn_mobj(source->x, source->y, info);
    if (!mo)
        return;
    /* From two thirds of the way up the shooter, straight at the middle of
       the target as it is now: moving keeps you out of the way. */
    mo->z = source->z + source->height * 2 / 3 - mo->height / 2;
    mo->angle = vector_to_angle(target->x - source->x, target->y - source->y) + turn;
    fixed_t speed = info->speed * FRACUNIT;
    mo->momx = fixed_mul(speed, finecosine[mo->angle >> ANGLETOFINESHIFT]);
    mo->momy = fixed_mul(speed, finesine[mo->angle >> ANGLETOFINESHIFT]);
    int tics = approx_distance(target->x - source->x, target->y - source->y) / speed;
    mo->momz = (target->z + target->height / 2 - (mo->z + mo->height / 2)) / (tics > 0 ? tics : 1);
    mo->target = source;
    mo->health = damage;
    mo->tics = info->anim_tics;
}

/* A lobbed missile slower than that falls more gently too, so it follows
   the same arc, only later: it never flies higher into the ceiling. */
static fixed_t lob_gravity(const mobjinfo_t *info)
{
    return GRAVITY * info->speed * info->speed / (LOB_ARC_SPEED * LOB_ARC_SPEED);
}

/* A missile that falls as it flies (MF_LOBBED), at its speed across the
   ground and thrown up just enough to come down on the target's middle
   where it is now. */
void p_spawn_lob(mobj_t *source, const mobj_t *target, const mobjinfo_t *info, int damage)
{
    mobj_t *mo = info ? p_spawn_mobj(source->x, source->y, info) : NULL;
    if (!mo)
        return;
    mo->z = source->z + source->height * 3 / 4 - mo->height / 2; /* from the mouth */
    if (mo->z + mo->height > mo->ceilingz)
        mo->z = mo->ceilingz - mo->height;
    mo->angle = vector_to_angle(target->x - source->x, target->y - source->y);
    fixed_t speed = info->speed * FRACUNIT;
    mo->momx = fixed_mul(speed, finecosine[mo->angle >> ANGLETOFINESHIFT]);
    mo->momy = fixed_mul(speed, finesine[mo->angle >> ANGLETOFINESHIFT]);
    int tics = approx_distance(target->x - source->x, target->y - source->y) / speed;
    if (tics < 1)
        tics = 1;
    /* Falling by g more each tic before moving, after t tics it has
       risen t * momz - g * t * (t + 1) / 2. */
    fixed_t dz = target->z + target->height / 2 - (mo->z + mo->height / 2);
    mo->momz = dz / tics + lob_gravity(info) * (tics + 1) / 2;
    mo->target = source;
    mo->health = damage;
    mo->tics = info->anim_tics;
}

static void burst(mobj_t *mo, mobj_t *hit);

void p_spawn_player_missile(mobj_t *source, angle_t angle, fixed_t slope, const mobjinfo_t *info,
                            int damage)
{
    mobj_t *mo = info ? p_spawn_mobj(source->x, source->y, info) : NULL;
    if (!mo)
        return;
    mo->z = source->z + 32 * FRACUNIT - mo->height / 2; /* from the gun */
    if (mo->z + mo->height > mo->ceilingz)
        mo->z = mo->ceilingz - mo->height;
    mo->angle = angle;
    fixed_t speed = info->speed * FRACUNIT;
    mo->momx = fixed_mul(speed, finecosine[angle >> ANGLETOFINESHIFT]);
    mo->momy = fixed_mul(speed, finesine[angle >> ANGLETOFINESHIFT]);
    mo->momz = fixed_mul(speed, slope);
    mo->target = source;
    mo->health = damage;
    mo->tics = info->anim_tics;
    /* Half a step out at once (as in Doom), so it is not drawn from inside
       the shooter's eye; right against a wall it bursts there. */
    mobj_t *thing;
    mo->z += mo->momz / 2;
    if (!p_missile_move(mo, mo->x + mo->momx / 2, mo->y + mo->momy / 2, &thing))
        burst(mo, thing);
}

static void burst(mobj_t *mo, mobj_t *hit)
{
    if (!hit && mo->target && mo->target->player)
        p_hit_wall(mo->x, mo->y, 32, mo->health); /* the player's missile ended on a wall */
    if (hit && (hit->flags & MF_SHOOTABLE) && !same_kind(mo->target, hit) && !in_league(mo->target, hit))
        p_damage_mobj(hit, mo->target, mo->health);
    /* An energy ball scorches what it ends on; acid doesn't burn. */
    if (!hit && !(mo->info->burst && strcmp(mo->info->burst, "acidsplash") == 0))
        p_mark_blast(mo->x, mo->y, mo->z, false);
    if (mo->info->glow)
        p_fx_glow(mo->x, mo->y, true);
    if (mo->info->splash)
        radius_attack(mo, mo->target, mo->info->splash);
    if (mo->info->burst)
        p_spawn_effect(mo->x, mo->y, mo->z + mo->height / 2, p_find_mobjinfo(mo->info->burst));
    sound_start(mo, (sfx_id)mo->info->burst_sound);
    p_remove_mobj(mo);
}

void p_run_missiles(void)
{
    /* Things a burst kills are only marked (a monster's drop is put at the
       head of the list), so the list stays intact as it is walked. */
    for (mobj_t *mo = mobjs, *next; mo; mo = next) {
        next = mo->next;
        if (!(mo->flags & MF_MISSILE))
            continue;
        if (--mo->tics <= 0) {
            mo->frame = (mo->frame + 1) % mo->info->numanim;
            mo->sprite = r_sprite_num(mo->info->anim[mo->frame]);
            mo->tics = mo->info->anim_tics;
        }
        if (mo->flags & MF_LOBBED)
            mo->momz -= lob_gravity(mo->info);
        if (mo->info->glow)
            p_fx_glow(mo->x, mo->y, false);
        /* In steps no longer than its width, so it can't pass through a
           thin thing. */
        fixed_t big = abs(mo->momx) > abs(mo->momy) ? abs(mo->momx) : abs(mo->momy);
        if (abs(mo->momz) > big)
            big = abs(mo->momz);
        int steps = 1 + big / (2 * mo->radius);
        bool hit = false;
        for (int i = 0; i < steps && !hit; i++) {
            mobj_t *thing;
            mo->z += mo->momz / steps;
            if (!p_missile_move(mo, mo->x + mo->momx / steps, mo->y + mo->momy / steps, &thing)) {
                burst(mo, thing);
                hit = true;
            }
        }
    }
}

/* --- grenades -------------------------------------------------------------------- */

/* Quake's grenade, in map units at 35 tics a second: thrown at 600 a
   second forward and 200 up, pulled down by 800 a second squared. A
   bounce keeps all the speed along a surface and half of it into the
   surface (Quake's overbounce of 1.5); landing slower than 60 a second
   up, it stops dead. The fuse burns from the launch. */
#define GRENADE_SPEED   ((600 << FRACBITS) / 35)
#define GRENADE_UP      ((200 << FRACBITS) / 35)
#define GRENADE_GRAVITY GRAVITY
#define GRENADE_STOP    ((60 << FRACBITS) / 35)
#define GRENADE_FUSE    (35 * 5 / 2)
#define GRENADE_Z       (32 * FRACUNIT) /* launched from this high */

mobj_t *p_spawn_grenade(mobj_t *source, angle_t angle, fixed_t slope)
{
    const mobjinfo_t *info = p_find_mobjinfo("grenade");
    mobj_t *mo = info ? p_spawn_mobj(source->x, source->y, info) : NULL;
    if (!mo)
        return NULL;
    mo->z = source->z + GRENADE_Z;
    if (mo->z + mo->height > mo->ceilingz)
        mo->z = mo->ceilingz - mo->height;
    mo->angle = angle;
    mo->momx = fixed_mul(GRENADE_SPEED, finecosine[angle >> ANGLETOFINESHIFT]);
    mo->momy = fixed_mul(GRENADE_SPEED, finesine[angle >> ANGLETOFINESHIFT]);
    mo->momz = GRENADE_UP + fixed_mul(slope, GRENADE_SPEED); /* auto-aim tilts the throw */
    mo->target = source;     /* the owner: gets the blame */
    mo->waittics = GRENADE_FUSE;
    mo->movecount = 0;       /* 1 once it has left the owner, who can then set it off */
    mo->tics = info->anim_tics;
    return mo;
}

/* A grenade thrown by hand to land at the target, give or take: the way
   turned by up to `error` degrees either way, the distance up to twice
   that in percent short or long. It flies at least THROW_TICS tics, faster
   the further it goes, then bounces and rolls like any grenade. */
void p_throw_grenade(mobj_t *source, const mobj_t *target, int error)
{
    mobj_t *mo = p_spawn_grenade(source, 0, 0);
    if (!mo)
        return;
    int turn = (p_random() - p_random()) * error / 255; /* degrees */
    angle_t angle = vector_to_angle(target->x - source->x, target->y - source->y) +
                    (angle_t)(turn * (int)(ANG45 / 45));
    fixed_t dist = approx_distance(target->x - source->x, target->y - source->y);
    dist += (fixed_t)((int64_t)dist * ((p_random() - p_random()) * 2 * error / 255) / 100);
    int tics = (dist / FRACUNIT) / THROW_SPEED;
    if (tics < THROW_TICS)
        tics = THROW_TICS;
    fixed_t speed = dist / tics;
    mo->angle = angle;
    mo->momx = fixed_mul(speed, finecosine[angle >> ANGLETOFINESHIFT]);
    mo->momy = fixed_mul(speed, finesine[angle >> ANGLETOFINESHIFT]);
    fixed_t dz = target->z - mo->z;
    mo->momz = dz / tics + GRENADE_GRAVITY * (tics + 1) / 2;
}

static void grenade_explode(mobj_t *mo)
{
    /* Just like a barrel. Things it kills or sets off are only marked. */
    p_spawn_effect(mo->x, mo->y, mo->z + 32 * FRACUNIT, p_find_mobjinfo("explosion"));
    sound_start(mo, SFX_GRENADE_EXPLODE);
    p_mark_blast(mo->x, mo->y, mo->z, true);
    p_fx_explosion(mo->x, mo->y, mo->z + 32 * FRACUNIT);
    /* (the thrower's kills before and after: what one grenade did) */
    player_t *thrower = mo->target ? mo->target->player : NULL;
    const int before = thrower ? thrower->kills : 0;
    radius_attack(mo, mo->target, mo->info->splash); /* (rules.ini can change it) */
    if (thrower && split_is_local(thrower) && !p_guest_level && thrower->kills - before >= 5)
        ach_unlock(ACH_GRENADE);
    p_remove_mobj(mo);
}

/* Bounces the horizontal speed off a surface facing `normal` (either way
   round: the result is the same). */
static void bounce(mobj_t *mo, angle_t normal)
{
    fixed_t nx = finecosine[normal >> ANGLETOFINESHIFT], ny = finesine[normal >> ANGLETOFINESHIFT];
    fixed_t dot = fixed_mul(mo->momx, nx) + fixed_mul(mo->momy, ny);
    fixed_t k = dot + dot / 2;
    mo->momx -= fixed_mul(k, nx);
    mo->momy -= fixed_mul(k, ny);
}

static bool touches(const mobj_t *a, const mobj_t *b)
{
    fixed_t d = a->radius + b->radius;
    return abs(a->x - b->x) < d && abs(a->y - b->y) < d &&
           a->z < b->z + b->height && a->z + a->height > b->z;
}

void p_run_grenades(void)
{
    for (mobj_t *mo = mobjs, *next; mo; mo = next) {
        next = mo->next;
        if (!(mo->flags & MF_GRENADE))
            continue;
        if (--mo->waittics <= 0) {
            grenade_explode(mo);
            continue;
        }
        if (!mo->movecount && (!mo->target || !touches(mo, mo->target)))
            mo->movecount = 1; /* clear of the owner, who can now set it off */
        if (!mo->momx && !mo->momy && !mo->momz && mo->z <= mo->floorz) {
            /* Lying still: whatever walks into it sets it off, as in Quake. */
            mobj_t *t;
            for (t = mobjs; t; t = t->next)
                if (t != mo && (t->flags & MF_SHOOTABLE) && !(t->flags & MF_BREAKABLE) &&
                    (mo->movecount || t != mo->target) && touches(mo, t))
                    break;
            if (t)
                grenade_explode(mo);
            continue;
        }
        if (--mo->tics <= 0) { /* tumbling */
            mo->frame = (mo->frame + 1) % mo->info->numanim;
            mo->sprite = r_sprite_num(mo->info->anim[mo->frame]);
            mo->tics = mo->info->anim_tics;
        }
        mo->momz -= GRENADE_GRAVITY;
        /* In steps no longer than its width, so it can't skip through
           a thin wall or a monster. */
        fixed_t big = abs(mo->momx) > abs(mo->momy) ? abs(mo->momx) : abs(mo->momy);
        if (abs(mo->momz) > big)
            big = abs(mo->momz);
        int steps = 1 + big / (2 * mo->radius);
        if (steps > 8)
            steps = 8;
        for (int i = 0; i < steps; i++) {
            if (!mo->movecount && (!mo->target || !touches(mo, mo->target)))
                mo->movecount = 1;
            mobj_t *thing;
            const line_t *wall;
            gmove_t r = p_grenade_move(mo, mo->x + mo->momx / steps, mo->y + mo->momy / steps,
                                       mo->z + mo->momz / steps, !mo->movecount, &thing, &wall);
            if (r == GM_OK)
                continue;
            if (r == GM_THING && (thing->flags & MF_SHOOTABLE) && !(thing->flags & MF_BREAKABLE)) {
                grenade_explode(mo); /* a monster, the player or a barrel */
                break;
            }
            if (r == GM_FLOOR && mo->momz < 0) {
                mo->z = mo->floorz;
                mo->momz = -mo->momz / 2;
                if (mo->momz < GRENADE_STOP) {
                    mo->momx = mo->momy = mo->momz = 0; /* comes to rest */
                    break;
                }
            } else if (r == GM_CEILING && mo->momz > 0) {
                mo->momz = -mo->momz / 2;
            } else if (r == GM_WALL) {
                bounce(mo, vector_to_angle(wall->dx, wall->dy) + ANG90);
            } else if (r == GM_THING) {
                bounce(mo, vector_to_angle(mo->x - thing->x, mo->y - thing->y));
            }
            sound_start(mo, SFX_GRENADE_BOUNCE);
            break; /* the rest of this tic's move is lost in the bounce */
        }
    }
}

/* --- noise ------------------------------------------------------------------------- */

static unsigned *heard;   /* per sector: noise number it was reached by */
static int heard_size;
static unsigned noise;
static int *stack;
static int stack_size;
static uint8_t *blocks; /* per sector: sound block lines the noise came through */

static void reach(int n, int through, int *top)
{
    if (heard[n] != noise || blocks[n] > through) {
        heard[n] = noise;
        blocks[n] = (uint8_t)through;
        stack[(*top)++] = n;
    }
}

/* Marks the sectors the player's noise reaches: through openings, round
   corners, not through closed doors. With `links`, also between sectors the
   map links for sound (how Doom maps let monsters shut away hear). */
static void flood_noise(const mobj_t *source, bool links)
{
    noise++;
    int top = 0;
    int start = (int)(source->subsector->sector - sectors);
    heard[start] = noise;
    blocks[start] = 0;
    stack[top++] = start;
    while (top > 0) {
        sector_t *sec = &sectors[stack[--top]];
        int passed = blocks[sec - sectors]; /* "sound block" lines behind it: one is let through */
        if (links && sec->soundlink >= 0)
            reach(sec->soundlink, passed, &top);
        for (int i = 0; i < sec->linecount; i++) {
            const line_t *ld = sec->lines[i];
            if (!ld->backsector || line_opening(ld).range <= 0)
                continue;
            int through = passed + ((ld->flags & ML_SOUNDBLOCK) != 0);
            if (through > 1)
                continue;
            sector_t *other = ld->frontsector == sec ? ld->backsector : ld->frontsector;
            reach((int)(other - sectors), through, &top);
        }
    }
}

void p_noise_alert(mobj_t *source)
{
    if (heard_size < numsectors) {
        unsigned *p = realloc(heard, numsectors * sizeof *p);
        if (!p)
            return;
        heard = p;
        for (int i = heard_size; i < numsectors; i++)
            heard[i] = 0;
        heard_size = numsectors;
    }
    if (stack_size < numsectors) {
        uint8_t *b = realloc(blocks, numsectors * sizeof *b);
        if (!b)
            return;
        blocks = b;
        int *p = realloc(stack, 2 * numsectors * sizeof *p); /* (each sector at most twice) */
        if (!p)
            return;
        stack = p;
        stack_size = numsectors;
    }

    flood_noise(source, false);
    bool closets = false;
    for (mobj_t *mo = mobjs; mo; mo = mo->next) {
        if (!mo->info->monster || (mo->mstate != MS_IDLE && mo->mstate != MS_WANDER))
            continue;
        if (mo->subsector->sector->flags & SF_CLOSET) {
            closets = true;
        } else if (heard[mo->subsector->sector - sectors] == noise &&
                   approx_distance(source->x - mo->x, source->y - mo->y) < HEARRANGE) {
            if (!(mo->flags & MF_AMBUSH) || p_check_sight(mo, source))
                go_for(mo, source);
            else
                mo->flags |= MF_HEARD;
        }
    }
    if (!closets)
        return;
    /* Those waiting in closets to be teleported in hear from any distance, sound links and all. */
    flood_noise(source, true);
    for (mobj_t *mo = mobjs; mo; mo = mo->next)
        if (mo->info->monster && (mo->subsector->sector->flags & SF_CLOSET) &&
            heard[mo->subsector->sector - sectors] == noise)
            wake_for(mo, source);
}
