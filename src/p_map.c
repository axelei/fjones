/* Movement and collision against lines and things. */

#include "bots.h"
#include "fx.h"
#include "play.h"
#include "sound.h"

#include <stdlib.h>
#include <string.h>
#include "net_hooks.h"

#define MAXSTEP     (24 * FRACUNIT)
#define MAX_SPECIAL 8

fixed_t tmfloorz, tmceilingz;
static fixed_t tmdropoffz; /* the lowest floor under the box */

static mobj_t *tmthing;
static fixed_t tmx, tmy;
static fixed_t tmbbox[4];
static mobj_t *tmspecials[MAX_SPECIAL];
static int numspecials;

static void set_bbox(mobj_t *mo, fixed_t x, fixed_t y)
{
    tmthing = mo;
    tmx = x;
    tmy = y;
    tmbbox[BOXTOP] = y + mo->radius;
    tmbbox[BOXBOTTOM] = y - mo->radius;
    tmbbox[BOXRIGHT] = x + mo->radius;
    tmbbox[BOXLEFT] = x - mo->radius;
}

/* Narrows tmfloorz/tmceilingz by a line the box touches; false if the line
   is a solid wall. */
static bool check_line(const line_t *ld)
{
    if (tmbbox[BOXRIGHT] <= ld->bbox[BOXLEFT] || tmbbox[BOXLEFT] >= ld->bbox[BOXRIGHT] ||
        tmbbox[BOXTOP] <= ld->bbox[BOXBOTTOM] || tmbbox[BOXBOTTOM] >= ld->bbox[BOXTOP])
        return true;
    if (box_on_line_side(tmbbox, ld) != -1)
        return true;
    if (!ld->backsector)
        return false;
    if ((ld->flags & (ML_BLOCKING | ML_BLOCKMONSTERS)) && !(tmthing->flags & (MF_MISSILE | MF_GRENADE)) &&
        ((ld->flags & ML_BLOCKING) || !tmthing->player))
        return false;

    opening_t o = line_opening(ld);
    if (o.top < tmceilingz)
        tmceilingz = o.top;
    if (o.bottom > tmfloorz)
        tmfloorz = o.bottom;
    fixed_t low = ld->frontsector->floorheight < ld->backsector->floorheight ? ld->frontsector->floorheight
                                                                            : ld->backsector->floorheight;
    if (low < tmdropoffz)
        tmdropoffz = low;
    return true;
}

static bool check_lines(void)
{
    sector_t *sec = point_in_subsector(tmx, tmy)->sector;
    tmfloorz = tmdropoffz = sec->floorheight;
    tmceilingz = sec->ceilingheight;
    bool ok = true;
    lineiter_t it;
    lineiter_box(&it, tmbbox[BOXLEFT], tmbbox[BOXBOTTOM], tmbbox[BOXRIGHT], tmbbox[BOXTOP]);
    for (line_t *ld; (ld = lineiter_next(&it));)
        if (!check_line(ld))
            ok = false;
    return ok;
}

static bool check_thing(mobj_t *thing)
{
    if (thing == tmthing || !(thing->flags & (MF_SOLID | MF_SPECIAL)))
        return true;
    fixed_t blockdist = thing->radius + tmthing->radius;
    if (abs(thing->x - tmx) >= blockdist || abs(thing->y - tmy) >= blockdist)
        return true;
    /* Players who stand on one another (a start too small for them all) pass through each other until they
       are apart: a move is only stopped by those it would run into, not those it is already in. */
    if (tmthing->player && thing->player && abs(thing->x - tmthing->x) < blockdist &&
        abs(thing->y - tmthing->y) < blockdist)
        return true;
    /* A person is never stopped by a co-op companion: it is shoved aside (below), and where there is no room
       for it they pass through it. */
    if (tmthing->player && thing->player && thing->player->bot && !tmthing->player->bot && !p_rules.deathmatch)
        return true;
    if (thing->flags & MF_SPECIAL) {
        if (tmthing->player && numspecials < MAX_SPECIAL)
            tmspecials[numspecials++] = thing;
        return true;
    }
    return false;
}

bool p_check_position(mobj_t *mo, fixed_t x, fixed_t y)
{
    set_bbox(mo, x, y);
    numspecials = 0;
    if (!check_lines())
        return false;
    thingiter_t ti;
    thingiter_box(&ti, tmbbox[BOXLEFT], tmbbox[BOXBOTTOM], tmbbox[BOXRIGHT], tmbbox[BOXTOP]);
    for (mobj_t *thing; (thing = thingiter_next(&ti));)
        if (!check_thing(thing))
            return false;
    return true;
}

bool p_predicting;
bool p_replaying;
void (*p_predicted_sound_hook)(int sfx);

static void touch_special(mobj_t *toucher, mobj_t *special)
{
    if (p_predicting)
        return; /* a guest running ahead: the host decides what is picked up */
    const mobjinfo_t *info = special->info;
    player_t *pl = toucher->player;
    if (info->pickup == PICKUP_BACKPACK) {
        if (pl->bot && !p_rules.deathmatch)
            return;
        p_pick_up_backpack(pl, special);
        return;
    }
    if (pl->bot && !bots_may_take(pl, info))
        return;
    /* A keycard is only taken by walking into it: not from the foot of its pole,
       nor from a ledge over it. */
    if ((info->pickup == PICKUP_REDCARD || info->pickup == PICKUP_YELLOWCARD || info->pickup == PICKUP_BLUECARD) &&
        abs(special->z - toucher->floorz) > MAXSTEP)
        return;
    if (!p_give_pickup(pl, info))
        return; /* not needed now: leave it for later */
    pl->stats.score += info->score;
    if (info->pickup == PICKUP_LIFEFORCE)
        p_fx_lifeforce(toucher->x, toucher->y, toucher->z);
    p_player_sound(pl, info->pickup == PICKUP_SHOTGUN || info->pickup == PICKUP_SMG ||
                      info->pickup == PICKUP_LAUNCHER || info->pickup == PICKUP_LIFEFORCE
                      ? SFX_WEAPON_PICKUP
                      : info->pickup == PICKUP_TREASURE ? SFX_TREASURE_PICKUP
                      : info->pickup == PICKUP_REDCARD || info->pickup == PICKUP_YELLOWCARD ||
                            info->pickup == PICKUP_BLUECARD
                          ? SFX_KEY_PICKUP : SFX_ITEM_PICKUP);
    if (info->message != TXT_NONE) {
        pl->message = T(info->message);
        pl->message_tics = 2 * 35;
        if (p_team_has_cards() && (info->pickup == PICKUP_REDCARD || info->pickup == PICKUP_YELLOWCARD ||
                                   info->pickup == PICKUP_BLUECARD))
            for (int i = 0; i < MAXPLAYERS; i++) /* every player is told */
                if (playeringame[i] && players + i != pl) {
                    players[i].message = pl->message;
                    players[i].message_tics = pl->message_tics;
                }
    }
    if (p_rules.deathmatch)
        p_queue_pickup(special);
    p_remove_mobj(special);
}

/* Walking into a ledge too high to climb still picks up what lies on it, if it
   is no higher than the player's head (keycards excepted, see touch_special). */
static void grab_from_below(mobj_t *mo)
{
    mobj_t *touched[MAX_SPECIAL];
    int n = numspecials;
    for (int i = 0; i < n; i++)
        touched[i] = tmspecials[i];
    for (int i = 0; i < n; i++)
        if (touched[i]->z - mo->z <= mo->height)
            touch_special(mo, touched[i]);
}

void p_stand(mobj_t *mo)
{
    p_check_position(mo, mo->x, mo->y);
    mo->floorz = tmfloorz;
    mo->ceilingz = tmceilingz;
    mo->z = mo->floorz;
}

/* Moves the companions a person has walked into out of the way: along with the step taken, and apart. */
static void shove_bots(const mobj_t *mo, fixed_t dx, fixed_t dy)
{
    for (int i = 0; i < MAXPLAYERS; i++) {
        mobj_t *b = playeringame[i] && players[i].bot && !players[i].dead ? players[i].mo : NULL;
        if (!b || abs(b->x - mo->x) >= b->radius + mo->radius || abs(b->y - mo->y) >= b->radius + mo->radius ||
            abs(b->z - mo->z) >= mo->height)
            continue;
        fixed_t ax = b->x > mo->x ? 4 * FRACUNIT : -4 * FRACUNIT, ay = b->y > mo->y ? 4 * FRACUNIT : -4 * FRACUNIT;
        /* on and away; failing that to either side of the step */
        if (!p_try_move(b, b->x + dx + ax, b->y + dy + ay) && !p_try_move(b, b->x - dy + ax, b->y + dx + ay) &&
            !p_try_move(b, b->x + dy + ax, b->y - dx + ay))
            continue;
    }
}

bool p_try_move(mobj_t *mo, fixed_t x, fixed_t y)
{
    /* No-clip: the player goes through walls and things, standing on the
       floor of wherever they are. */
    bool noclip = mo->player && (p_cheats & CHEAT_NOCLIP);
    if (!p_check_position(mo, x, y) && !noclip)
        return false;
    if (noclip) {
        sector_t *sec = point_in_subsector(x, y)->sector;
        tmfloorz = sec->floorheight;
        tmceilingz = sec->ceilingheight;
    } else {
        if (tmceilingz - tmfloorz < mo->height)
            return false; /* doesn't fit */
        if (tmceilingz - mo->z < mo->height)
            return false; /* would hit its head */
        if (tmfloorz - mo->z > MAXSTEP) {
            if (mo->player)
                grab_from_below(mo);
            return false; /* too high to step up */
        }
        /* A walking monster doesn't go over a drop (a charging one can't stop). */
        if (mo->info->monster && mo->mstate != MS_DEAD && mo->mstate != MS_CHARGE &&
            !mo->info->monster->floats && tmfloorz - tmdropoffz > MAXSTEP)
            return false;
    }

    fixed_t oldx = mo->x, oldy = mo->y;
    p_unset_thing_position(mo);
    mo->floorz = tmfloorz;
    mo->ceilingz = tmceilingz;
    mo->x = x;
    mo->y = y;
    p_set_thing_position(mo);

    if (p_predicting) /* (nothing is set off, nobody is teleported: the host says so) */
        return true;
    if (mo->player && mo->player->bot) /* (a bot opens doors and calls lifts, as a monster; no one-time trap or exit) */
        p_monster_triggers(mo, oldx, oldy);
    else if (mo->player)
        p_cross_triggers(mo, oldx, oldy);
    if ((mo->player || mo->info->monster) && p_cross_teleporter(mo, oldx, oldy))
        return true;

    mobj_t *touched[MAX_SPECIAL];
    int n = numspecials;
    for (int i = 0; i < n; i++)
        touched[i] = tmspecials[i];
    for (int i = 0; i < n; i++)
        touch_special(mo, touched[i]);
    if (mo->player && !mo->player->bot && !p_rules.deathmatch)
        shove_bots(mo, x - oldx, y - oldy);
    return true;
}

bool p_missile_move(mobj_t *mo, fixed_t x, fixed_t y, mobj_t **thing)
{
    *thing = NULL;
    set_bbox(mo, x, y);
    if (!check_lines() || mo->z < tmfloorz || mo->z + mo->height > tmceilingz)
        return false;
    thingiter_t ti;
    thingiter_box(&ti, tmbbox[BOXLEFT], tmbbox[BOXBOTTOM], tmbbox[BOXRIGHT], tmbbox[BOXTOP]);
    for (mobj_t *t; (t = thingiter_next(&ti));) {
        if (t == mo || t == mo->target || !(t->flags & (MF_SOLID | MF_SHOOTABLE)))
            continue;
        fixed_t blockdist = t->radius + mo->radius;
        if (abs(t->x - x) >= blockdist || abs(t->y - y) >= blockdist)
            continue;
        if (mo->z >= t->z + t->height || mo->z + mo->height <= t->z)
            continue; /* over or under it */
        *thing = t;
        return false;
    }
    p_unset_thing_position(mo);
    mo->floorz = tmfloorz;
    mo->ceilingz = tmceilingz;
    mo->x = x;
    mo->y = y;
    p_set_thing_position(mo);
    return true;
}

gmove_t p_grenade_move(mobj_t *mo, fixed_t x, fixed_t y, fixed_t z, bool ignore_owner,
                       mobj_t **thing, const line_t **wall)
{
    *thing = NULL;
    *wall = NULL;
    set_bbox(mo, x, y);
    sector_t *sec = point_in_subsector(x, y)->sector;
    fixed_t floor = sec->floorheight, ceiling = sec->ceilingheight;
    /* A one-sided line, or a two-sided one whose opening it doesn't fit
       through at this height (a step, a lintel), is a wall to bounce off. */
    lineiter_t li;
    lineiter_box(&li, tmbbox[BOXLEFT], tmbbox[BOXBOTTOM], tmbbox[BOXRIGHT], tmbbox[BOXTOP]);
    for (const line_t *ld; (ld = lineiter_next(&li));) {
        if (tmbbox[BOXRIGHT] <= ld->bbox[BOXLEFT] || tmbbox[BOXLEFT] >= ld->bbox[BOXRIGHT] ||
            tmbbox[BOXTOP] <= ld->bbox[BOXBOTTOM] || tmbbox[BOXBOTTOM] >= ld->bbox[BOXTOP] ||
            box_on_line_side(tmbbox, ld) != -1)
            continue;
        if (!ld->backsector) {
            *wall = ld;
            return GM_WALL;
        }
        opening_t o = line_opening(ld);
        if (z < o.bottom || z + mo->height > o.top) {
            *wall = ld;
            return GM_WALL;
        }
        if (o.bottom > floor)
            floor = o.bottom;
        if (o.top < ceiling)
            ceiling = o.top;
    }
    if (z < floor)
        return GM_FLOOR;
    if (z + mo->height > ceiling)
        return GM_CEILING;
    thingiter_t ti;
    thingiter_box(&ti, tmbbox[BOXLEFT], tmbbox[BOXBOTTOM], tmbbox[BOXRIGHT], tmbbox[BOXTOP]);
    for (mobj_t *t; (t = thingiter_next(&ti));) {
        if (t == mo || (ignore_owner && t == mo->target) || !(t->flags & (MF_SOLID | MF_SHOOTABLE)))
            continue;
        fixed_t blockdist = t->radius + mo->radius;
        if (abs(t->x - x) >= blockdist || abs(t->y - y) >= blockdist ||
            z >= t->z + t->height || z + mo->height <= t->z)
            continue;
        *thing = t;
        return GM_THING;
    }
    p_unset_thing_position(mo);
    mo->floorz = floor;
    mo->ceilingz = ceiling;
    mo->x = x;
    mo->y = y;
    mo->z = z;
    p_set_thing_position(mo);
    return GM_OK;
}

/* The living things a floor or ceiling that could not move was squeezing
   (see p_crush). */
#define MAX_CRUSHED 64
static mobj_t *crushed[MAX_CRUSHED];
static int num_crushed;

void p_crush(int damage)
{
    for (int i = 0; i < num_crushed; i++)
        if (damage > 0 && (crushed[i]->flags & MF_SHOOTABLE))
            p_damage_mobj(crushed[i], NULL, damage);
    num_crushed = 0;
}

/* Does the thing, its box set (set_bbox), stand in the sector or over
   one of its edges? */
static bool in_sector(const mobj_t *mo, const sector_t *sec)
{
    if (mo->subsector->sector == sec)
        return true;
    for (int i = 0; i < sec->linecount; i++) {
        const line_t *ld = sec->lines[i];
        if (tmbbox[BOXRIGHT] > ld->bbox[BOXLEFT] && tmbbox[BOXLEFT] < ld->bbox[BOXRIGHT] &&
            tmbbox[BOXTOP] > ld->bbox[BOXBOTTOM] && tmbbox[BOXBOTTOM] < ld->bbox[BOXTOP] &&
            box_on_line_side(tmbbox, ld) == -1)
            return true;
    }
    return false;
}

/* A companion bot that a floor or ceiling is about to squeeze steps aside, in the sector or next to it:
   it never holds a lift or a door (the players would be stuck for as long as it stood there). */
static void shove_bot(mobj_t *mo, const sector_t *sec)
{
    for (int r = 8; r <= 96; r += 8)
        for (int k = 0; k < 16; k++) {
            unsigned fine = (unsigned)k * (FINEANGLES / 16);
            fixed_t x = mo->x + r * finecosine[fine], y = mo->y + r * finesine[fine];
            const sector_t *to = point_in_subsector(x, y)->sector;
            bool near = to == sec;
            for (int i = 0; i < sec->linecount && !near; i++)
                near = sec->lines[i]->frontsector == to || sec->lines[i]->backsector == to;
            if (!near || !p_check_position(mo, x, y) || tmceilingz - tmfloorz < mo->height ||
                abs(tmfloorz - mo->floorz) > 24 * FRACUNIT)
                continue;
            p_unset_thing_position(mo);
            mo->x = x;
            mo->y = y;
            p_set_thing_position(mo);
            mo->floorz = mo->z = tmfloorz;
            mo->ceilingz = tmceilingz;
            return;
        }
}

bool p_change_sector(sector_t *sec)
{
    /* Only the things near the sector can be touched by it. */
    fixed_t left = FIXED_MAX, bottom = FIXED_MAX, right = -FIXED_MAX, top = -FIXED_MAX;
    for (int i = 0; i < sec->linecount; i++) {
        const line_t *ld = sec->lines[i];
        if (ld->bbox[BOXLEFT] < left) left = ld->bbox[BOXLEFT];
        if (ld->bbox[BOXBOTTOM] < bottom) bottom = ld->bbox[BOXBOTTOM];
        if (ld->bbox[BOXRIGHT] > right) right = ld->bbox[BOXRIGHT];
        if (ld->bbox[BOXTOP] > top) top = ld->bbox[BOXTOP];
    }
    bool fits = true;
    mobj_t *squeezed[MAX_CRUSHED];
    int num_squeezed = 0;
    mobj_t *bot[MAXPLAYERS];
    int num_bots = 0;
    thingiter_t ti;
    thingiter_box(&ti, left, bottom, right, top);
    for (mobj_t *mo; (mo = thingiter_next(&ti));) {
        bool onfloor = mo->z <= mo->floorz;
        fixed_t room = mo->ceilingz - mo->floorz;
        set_bbox(mo, mo->x, mo->y);
        check_lines();
        mo->floorz = tmfloorz;
        mo->ceilingz = tmceilingz;
        if (onfloor || mo->z < mo->floorz)
            mo->z = mo->floorz;
        if (mo->z + mo->height > mo->ceilingz)
            mo->z = mo->ceilingz - mo->height;
        /* Only the living (and barrels) stop it, not scenery that can be
           smashed, and only those it is
           squeezing: not an item or prop, not something next door that was
           tight already, or doors and floors there would never move. */
        fixed_t left_over = mo->ceilingz - mo->floorz;
        if (left_over < mo->height && left_over < room && (mo->flags & MF_SHOOTABLE) &&
            !(mo->flags & MF_BREAKABLE) && in_sector(mo, sec)) {
            if (mo->player && mo->player->bot && !p_rules.deathmatch) {
                if (num_bots < MAXPLAYERS)
                    bot[num_bots++] = mo; /* (moved after the walk over the things) */
                continue;
            }
            fits = false;
            if (num_squeezed < MAX_CRUSHED)
                squeezed[num_squeezed++] = mo;
        }
    }
    for (int i = 0; i < num_bots; i++)
        shove_bot(bot[i], sec);
    if (!fits) { /* remembered for p_crush; a later call that fits leaves them */
        memcpy(crushed, squeezed, (size_t)num_squeezed * sizeof *squeezed);
        num_crushed = num_squeezed;
    }
    return fits;
}
