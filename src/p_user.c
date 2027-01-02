/* Player movement and the per-tic update. */

#include <string.h>

#include "split.h"
#include "bots.h"
#include "input.h"
#include "frankie.h"
#include "play.h"
#include "sound.h"

#include <stdlib.h>

#define VIEWHEIGHT (41 * FRACUNIT)
#define MAXBOB     (16 * FRACUNIT)
#define GRAVITY    FRACUNIT
#define FRICTION   0xe800
#define STOPSPEED  0x1000
#define MAXMOVE    (30 * FRACUNIT)

static void thrust(mobj_t *mo, angle_t angle, fixed_t move)
{
    /* On ice the feet get little purchase (the top speed stays about the same); mud holds them. */
    const sector_t *sec = mo->subsector->sector;
    if (sec->friction && mo->z <= mo->floorz) {
        if (sec->friction > FRICTION)
            move = (fixed_t)((int64_t)move * (0x10000 - sec->friction) / (0x10000 - FRICTION));
        else
            move = (fixed_t)((int64_t)move * sec->friction / FRICTION);
    }
    angle >>= ANGLETOFINESHIFT;
    mo->momx += fixed_mul(move, finecosine[angle]);
    mo->momy += fixed_mul(move, finesine[angle]);
}

/* A damaging floor (lava) hurts whoever stands on it, the
   floor's rate a second, in one hit a second; asbestos boots turn it away.
   Standing on it means resting on that sector's own floor: someone whose centre
   is over the pool but who rests on a higher ledge at its rim (the feet's
   floor is the highest under them) is not hurt. */
static void check_hazard(player_t *pl)
{
    mobj_t *mo = pl->mo;
    const sector_t *sec = mo->subsector->sector;
    if (sec->damage <= 0 || mo->z > sec->floorheight)
        return;
    if (pl->bootstics > 0) {
        if (pl->bootstics == BOOTS_TICS)
            pl->bootstics--; /* first use: the time starts to run */
        return;
    }
    if (leveltime % 35 == 0) {
        if (sec->flags2 & SF2_ENDHURT) { /* Doom's way out: it can't kill, and ends the level */
            p_cheats &= ~CHEAT_GOD;
            int hit = pl->stats.health - 1 < sec->damage ? pl->stats.health - 1 : sec->damage;
            if (hit > 0)
                p_damage_mobj(mo, NULL, hit);
            if (pl->stats.health <= 10 && !pl->bot)
                level_exited = true;
            return;
        }
        p_damage_mobj(mo, NULL, sec->damage);
    }
}

/* How much speed something on the ground here keeps each tic. */
static fixed_t friction_under(const mobj_t *mo)
{
    const sector_t *sec = mo->subsector->sector;
    return sec->friction && mo->z <= mo->floorz ? sec->friction : FRICTION;
}

void p_xy_movement(mobj_t *mo, bool pushing)
{
    /* The berserker runs faster than the usual top speed. */
    fixed_t max = mo->player && mo->player->berserktics > 0 ? MAXMOVE * 3 / 2 : MAXMOVE;
    if (mo->momx > max)
        mo->momx = max;
    else if (mo->momx < -max)
        mo->momx = -max;
    if (mo->momy > max)
        mo->momy = max;
    else if (mo->momy < -max)
        mo->momy = -max;

    /* Big moves go in halves so thin walls can't be skipped. */
    fixed_t xmove = mo->momx, ymove = mo->momy;
    while (xmove || ymove) {
        fixed_t ptryx, ptryy;
        if (abs(xmove) > MAXMOVE / 2 || abs(ymove) > MAXMOVE / 2) {
            ptryx = mo->x + xmove / 2;
            ptryy = mo->y + ymove / 2;
            xmove /= 2;
            ymove /= 2;
        } else {
            ptryx = mo->x + xmove;
            ptryy = mo->y + ymove;
            xmove = ymove = 0;
        }
        if (!p_try_move(mo, ptryx, ptryy)) {
            /* Slide along the obstacle on whichever axis is free. */
            if (p_try_move(mo, ptryx, mo->y))
                mo->momy = 0;
            else if (p_try_move(mo, mo->x, ptryy))
                mo->momx = 0;
            else
                mo->momx = mo->momy = 0;
            break;
        }
    }

    if (mo->z > mo->floorz)
        return; /* no friction in the air */
    if (!pushing && abs(mo->momx) < STOPSPEED && abs(mo->momy) < STOPSPEED) {
        mo->momx = mo->momy = 0;
    } else {
        fixed_t keep = friction_under(mo);
        mo->momx = fixed_mul(mo->momx, keep);
        mo->momy = fixed_mul(mo->momy, keep);
    }
}

static void z_movement(player_t *pl)
{
    mobj_t *mo = pl->mo;
    /* Stepped up: smooth the view instead of jumping it. */
    if (mo->z < mo->floorz) {
        pl->viewheight -= mo->floorz - mo->z;
        pl->deltaviewheight = (VIEWHEIGHT - pl->viewheight) >> 3;
    }

    mo->z += mo->momz;
    if (mo->z <= mo->floorz) {
        if (mo->momz < 0) {
            if (mo->momz < -GRAVITY * 8) {
                pl->deltaviewheight = mo->momz >> 3; /* landing squat */
                if (!pl->dead && !p_predicting) {
                    sound_start(mo, SFX_OOF);
                    split_rumble(pl, 55, 0, 150);
                }
            }
            mo->momz = 0;
        }
        mo->z = mo->floorz;
    } else {
        mo->momz = mo->momz ? mo->momz - GRAVITY : -GRAVITY * 2;
    }

    if (mo->z + mo->height > mo->ceilingz) {
        if (mo->momz > 0)
            mo->momz = 0;
        mo->z = mo->ceilingz - mo->height;
    }
}

static void calc_height(player_t *pl)
{
    mobj_t *mo = pl->mo;

    pl->bob = (fixed_mul(mo->momx, mo->momx) + fixed_mul(mo->momy, mo->momy)) >> 2;
    if (pl->bob > MAXBOB)
        pl->bob = MAXBOB;

    pl->viewheight += pl->deltaviewheight;
    if (pl->viewheight > VIEWHEIGHT) {
        pl->viewheight = VIEWHEIGHT;
        pl->deltaviewheight = 0;
    }
    if (pl->viewheight < VIEWHEIGHT / 2) {
        pl->viewheight = VIEWHEIGHT / 2;
        if (pl->deltaviewheight <= 0)
            pl->deltaviewheight = 1;
    }
    if (pl->deltaviewheight) {
        pl->deltaviewheight += FRACUNIT / 4;
        if (!pl->deltaviewheight)
            pl->deltaviewheight = 1;
    }

    fixed_t bob = 0;
    if (mo->z <= mo->floorz) {
        unsigned angle = (FINEANGLES / 20 * leveltime) & FINEMASK;
        bob = fixed_mul(pl->bob / 2, finesine[angle]);
    }
    pl->viewz = mo->z + pl->viewheight + bob;
    if (pl->viewz > mo->ceilingz - 4 * FRACUNIT)
        pl->viewz = mo->ceilingz - 4 * FRACUNIT;
}

/* Dead: no control; the view sinks to the floor while momentum dies out. */
static void death_think(player_t *pl)
{
    mobj_t *mo = pl->mo;
    pl->deadtics++;
    p_xy_movement(mo, false);
    z_movement(pl);
    pl->bob = 0;
    pl->deltaviewheight = 0;
    if (pl->viewheight > 6 * FRACUNIT)
        pl->viewheight -= FRACUNIT;
    pl->viewz = mo->z + pl->viewheight;
}

int p_cheats;

/* What a living player does in a tic before the world moves: turning, walking, using,
   firing. */
static void player_think(player_t *pl, const ticcmd_t *cmd)
{
    mobj_t *mo = pl->mo;
    mo->angle += (angle_t)cmd->turn << 16;
    if (cmd->center_view)
        pl->pitch = 0;
    pl->pitch += cmd->look;
    if (pl->pitch > MAXPITCH)
        pl->pitch = MAXPITCH;
    if (pl->pitch < -MAXPITCH)
        pl->pitch = -MAXPITCH;
    if (mo->z <= mo->floorz) {
        fixed_t unit = pl->berserktics > 0 ? 3072 : 2048; /* berserk: 3/2 */
        if (cmd->forward)
            thrust(mo, mo->angle, cmd->forward * unit);
        if (cmd->side)
            thrust(mo, mo->angle - ANG90, cmd->side * unit);
    }
    p_xy_movement(mo, cmd->forward || cmd->side);
    z_movement(pl);
    calc_height(pl);

    if (!pl->bot)
        p_check_secret(pl);
    check_hazard(pl);
    if (cmd->use && pl->bot)
        p_open_door(pl);
    else if (cmd->use)
        p_use_lines(pl);
    p_tick_weapon(pl, cmd);
}

/* The counters that run down after the world has moved. */
static void player_after(player_t *pl)
{
    if (pl->damagecount > 0)
        pl->damagecount--;
    if (pl->dead) {
        if (pl->message_tics > 0 && --pl->message_tics == 0)
            pl->message = NULL;
        return;
    }
    if (pl->bonustics > 0)
        pl->bonustics--;
    if (pl->berserktics > 0 && pl->berserktics < BERSERK_TICS)
        pl->berserktics--;
    if (pl->bootstics > 0 && pl->bootstics < BOOTS_TICS)
        pl->bootstics--;
    if (pl->invulntics > 0)
        pl->invulntics--;
    if (pl->message_tics > 0 && --pl->message_tics == 0)
        pl->message = NULL;
    if (pl->stats.cheated)
        pl->stats.score = 0;
}

/* A guest plays its own player's movement ahead of the host (and again when the host says where it
   was): what a tic of player_think does to where it is and how it looks, and nothing else. */
void p_predict_move(player_t *pl, const ticcmd_t *cmd)
{
    mobj_t *mo = pl->mo;
    if (!mo)
        return;
    bool was = p_predicting;
    p_predicting = true;
    if (pl->dead) {
        death_think(pl);
    } else {
        mo->angle += (angle_t)cmd->turn << 16;
        if (cmd->center_view)
            pl->pitch = 0;
        pl->pitch += cmd->look;
        if (pl->pitch > MAXPITCH)
            pl->pitch = MAXPITCH;
        if (pl->pitch < -MAXPITCH)
            pl->pitch = -MAXPITCH;
        if (mo->z <= mo->floorz) {
            fixed_t unit = pl->berserktics > 0 ? 3072 : 2048;
            if (cmd->forward)
                thrust(mo, mo->angle, cmd->forward * unit);
            if (cmd->side)
                thrust(mo, mo->angle - ANG90, cmd->side * unit);
        }
        p_xy_movement(mo, cmd->forward || cmd->side);
        z_movement(pl);
        calc_height(pl);
    }
    p_tick_weapon(pl, cmd); /* (its animation: what it does is the host's) */
    p_predicting = was;
}

#define DEAD_WAIT 35 /* dead this long before starting again */

void p_ticker(const ticcmd_t *in)
{
    ticcmd_t cmds[MAXPLAYERS];
    memcpy(cmds, in, sizeof cmds);
    bots_think(cmds);
    static const ticcmd_t nothing = { .weapon = WP_NONE };
    leveltime++;

    for (int i = 0; i < MAXPLAYERS; i++) {
        player_t *pl = &players[i];
        if (!playeringame[i] || !pl->mo || cmds[i].skip)
            continue;
        if (pl->dead) { /* no control; the view sinks to the floor */
            death_think(pl);
            p_tick_weapon(pl, &nothing);
            if (p_rules.net && pl->deadtics > DEAD_WAIT &&
                ((p_rules.respawn == RESPAWN_KEY && (cmds[i].use || cmds[i].attack)) ||
                 (p_rules.respawn == RESPAWN_DELAY && pl->deadtics > p_rules.respawn_tics)))
                p_respawn_player(i);
        } else {
            player_think(pl, &cmds[i]);
        }
    }
    if (p_rules.net && p_rules.respawn == RESPAWN_LEVEL && !p_any_player_alive())
        for (int i = 0; i < MAXPLAYERS; i++) /* all are dead: the level goes on for all, from the start */
            if (playeringame[i])
                p_respawn_player(i);
    if (p_rules.net)
        p_check_backpacks();
    if (p_rules.deathmatch)
        p_run_pickups();
    p_run_corpses();
    p_run_monsters();
    p_run_missiles();
    p_run_grenades();
    p_run_explosives();
    p_run_effects();
    p_run_movers();
    for (int i = 0; i < MAXPLAYERS; i++) {
        if (!playeringame[i] || !players[i].mo)
            continue;
        player_after(&players[i]);
        p_player_look(&players[i]);
    }
    for (int i = 0; i < MAXPLAYERS; i++)
        if (playeringame[i] && !players[i].dead && split_is_local(&players[i])) {
            frankie_tick(); /* (while anyone at this screen lives) */
            break;
        }
    if (p_rules.net && p_rules.antilag)
        al_record(); /* (the things have moved: where they are now is what a shot a little later may need) */
    sound_update();
}

void p_tick_one(const ticcmd_t *cmd)
{
    ticcmd_t cmds[MAXPLAYERS];
    for (int i = 0; i < MAXPLAYERS; i++)
        cmds[i] = (ticcmd_t){ .weapon = WP_NONE };
    cmds[consoleplayer] = *cmd;
    p_ticker(cmds);
}
