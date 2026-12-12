/* Player movement and the per-tic update. */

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

/* A damaging floor (toxic sludge, lava) hurts whoever stands on it, the
   floor's rate a second, in one hit a second; asbestos boots turn it away.
   Standing on it means resting on that sector's own floor: someone whose centre
   is over the pool but who rests on a higher ledge at its rim (the feet's
   floor is the highest under them) is not hurt. */
static void check_hazard(mobj_t *mo)
{
    const sector_t *sec = mo->subsector->sector;
    if (sec->damage <= 0 || mo->z > sec->floorheight || player.bootstics > 0)
        return;
    if (leveltime % 35 == 0) {
        if (sec->flags2 & SF2_ENDHURT) { /* Doom's way out: it can't kill, and ends the level */
            p_cheats &= ~CHEAT_GOD;
            int hit = player.stats.health - 1 < sec->damage ? player.stats.health - 1 : sec->damage;
            if (hit > 0)
                p_damage_mobj(mo, NULL, hit);
            if (player.stats.health <= 10)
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
    fixed_t max = mo == player.mo && player.berserktics > 0 ? MAXMOVE * 3 / 2 : MAXMOVE;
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

static void z_movement(mobj_t *mo)
{
    /* Stepped up: smooth the view instead of jumping it. */
    if (mo->z < mo->floorz) {
        player.viewheight -= mo->floorz - mo->z;
        player.deltaviewheight = (VIEWHEIGHT - player.viewheight) >> 3;
    }

    mo->z += mo->momz;
    if (mo->z <= mo->floorz) {
        if (mo->momz < 0) {
            if (mo->momz < -GRAVITY * 8) {
                player.deltaviewheight = mo->momz >> 3; /* landing squat */
                if (!player.dead) {
                    sound_start(mo, SFX_OOF);
                    input_rumble(55, 0, 150);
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

static void calc_height(void)
{
    mobj_t *mo = player.mo;

    player.bob = (fixed_mul(mo->momx, mo->momx) + fixed_mul(mo->momy, mo->momy)) >> 2;
    if (player.bob > MAXBOB)
        player.bob = MAXBOB;

    player.viewheight += player.deltaviewheight;
    if (player.viewheight > VIEWHEIGHT) {
        player.viewheight = VIEWHEIGHT;
        player.deltaviewheight = 0;
    }
    if (player.viewheight < VIEWHEIGHT / 2) {
        player.viewheight = VIEWHEIGHT / 2;
        if (player.deltaviewheight <= 0)
            player.deltaviewheight = 1;
    }
    if (player.deltaviewheight) {
        player.deltaviewheight += FRACUNIT / 4;
        if (!player.deltaviewheight)
            player.deltaviewheight = 1;
    }

    fixed_t bob = 0;
    if (mo->z <= mo->floorz) {
        unsigned angle = (FINEANGLES / 20 * leveltime) & FINEMASK;
        bob = fixed_mul(player.bob / 2, finesine[angle]);
    }
    player.viewz = mo->z + player.viewheight + bob;
    if (player.viewz > mo->ceilingz - 4 * FRACUNIT)
        player.viewz = mo->ceilingz - 4 * FRACUNIT;
}

/* Dead: no control; the view sinks to the floor while momentum dies out. */
static void death_think(void)
{
    mobj_t *mo = player.mo;
    player.deadtics++;
    p_xy_movement(mo, false);
    z_movement(mo);
    player.bob = 0;
    player.deltaviewheight = 0;
    if (player.viewheight > 6 * FRACUNIT)
        player.viewheight -= FRACUNIT;
    player.viewz = mo->z + player.viewheight;
}

int p_cheats;

void p_ticker(const ticcmd_t *cmd)
{
    mobj_t *mo = player.mo;
    leveltime++;

    if (player.dead) {
        static const ticcmd_t nothing = { .weapon = WP_NONE };
        death_think();
        p_tick_weapon(&player, &nothing);
        p_run_movers();
        p_run_monsters();
        p_run_missiles();
        p_run_grenades();
        p_run_explosives();
        p_run_effects();
        if (player.damagecount > 0)
            player.damagecount--;
        if (player.message_tics > 0 && --player.message_tics == 0)
            player.message = NULL;
        sound_update();
        return;
    }

    mo->angle += (angle_t)cmd->turn << 16;
    if (cmd->center_view)
        player.pitch = 0;
    player.pitch += cmd->look;
    if (player.pitch > MAXPITCH)
        player.pitch = MAXPITCH;
    if (player.pitch < -MAXPITCH)
        player.pitch = -MAXPITCH;
    if (mo->z <= mo->floorz) {
        fixed_t unit = player.berserktics > 0 ? 3072 : 2048; /* berserk: 3/2 */
        if (cmd->forward)
            thrust(mo, mo->angle, cmd->forward * unit);
        if (cmd->side)
            thrust(mo, mo->angle - ANG90, cmd->side * unit);
    }
    p_xy_movement(mo, cmd->forward || cmd->side);
    z_movement(mo);
    calc_height();

    p_check_secret(&player);
    check_hazard(mo);
    if (cmd->use)
        p_use_lines(&player);
    p_tick_weapon(&player, cmd);
    p_run_monsters();
    p_run_missiles();
    p_run_grenades();
    p_run_explosives();
    p_run_effects();
    if (player.damagecount > 0)
        player.damagecount--;
    p_run_movers();

    if (player.bonustics > 0)
        player.bonustics--;
    if (player.berserktics > 0)
        player.berserktics--;
    if (player.bootstics > 0)
        player.bootstics--;
    if (player.invulntics > 0)
        player.invulntics--;
    if (player.message_tics > 0 && --player.message_tics == 0)
        player.message = NULL;
    if (player.stats.cheated)
        player.stats.score = 0;
    frankie_tick();
    sound_update();
}
