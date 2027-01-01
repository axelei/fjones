/*
 * The passing effects of the DETAIL AMOUNT option (see fx.h). r_things.c
 * draws the particles; the light of a blast is each sector's `flash`.
 */

#include "fx.h"

#include "ambient.h"
#include "marks.h"
#include "menu.h"
#include "render.h"

#include <stdlib.h>
#include <string.h>

#define GRAVITY_BITS (FRACUNIT * 5 / 8) /* what falling bits gain a tic */
#define MAX_FLASHES  24                 /* sectors lit at once */
#define FLASH_FADE   10                 /* light levels a tic */
#define SHAKE_REACH  640                /* units: nearer blasts shake the view */
#define STEPS        10                 /* footprints after a pool */
#define STRIDE       28                 /* units between them */
#define HURT_SHOWN   24                 /* tics the side hit from stays marked */

enum { FLY_CASING, FLY_DEBRIS, FLY_SPARK, FLY_SMOKE, FLY_BLOOD, FLY_FEATHER, FLY_SPARKLE };

int p_hurt_tics[FX_VIEWS][4];

particle_t particles[MAX_PARTICLES];
static int next_particle;

static sector_t *lit[MAX_FLASHES];
static int numlit;

static int shake[FX_VIEWS]; /* how hard, in quarter units; wears off */

/* Whose eyes `i` are: player i's in a split screen, else the viewed player's. */
static const player_t *fx_viewer(int i)
{
#if FJ_SPLITSCREEN
    if (p_locals > 1)
        return i < p_locals && playeringame[i] ? &players[i] : NULL;
#endif
    return i ? NULL : VIEWPLAYER;
}

static int bloody;            /* footprints left to leave */
static fixed_t step_x, step_y; /* where the last one was */
static bool left_foot;

enum { P_CASE, P_SHELL, P_CHIP1, P_CHIP2, P_CHIP3, P_SPARK, P_PUFF1, P_PUFF2, P_PUFF3, P_PUFF4,
       P_DROP1, P_DROP2, P_FEATHER, NUM_FX_PICS };
static const char *const names[NUM_FX_PICS] = {
    "mkflycas", "mkflyshl", "mkchip1", "mkchip2", "mkchip3", "mkspark",
    "puff1", "puff2", "puff3", "puff4", "mkdrop1", "mkdrop2", "mkfeathr"
};
static int sprite_nums[NUM_FX_PICS];

static int dice(int n)
{
    static uint32_t seed = 7;
    seed = seed * 1664525u + 1013904223u;
    return (int)((seed >> 16) % (uint32_t)n);
}

/* A random speed between -range and range, in sixteenths of a unit. */
static fixed_t scatter(int range)
{
    return (fixed_t)(dice(2 * range + 1) - range) * (FRACUNIT / 16);
}

const char *p_init_fx(void)
{
    for (int i = 0; i < NUM_FX_PICS; i++)
        if ((sprite_nums[i] = r_sprite_num(names[i])) < 0)
            return r_error();
    return p_init_ambient();
}

void p_clear_fx(bool level_gone)
{
    if (!level_gone)
        for (int i = 0; i < numlit; i++)
            lit[i]->flash = 0;
    numlit = 0;
    memset(particles, 0, sizeof particles);
    next_particle = 0;
    memset(shake, 0, sizeof shake);
    bloody = 0;
    memset(p_hurt_tics, 0, sizeof p_hurt_tics);
    p_clear_ambient();
}

/* A new particle at (x, y, z); when all are in use, the oldest slot's. */
static particle_t *launch(int kind, int pic, fixed_t x, fixed_t y, fixed_t z, int life)
{
    particle_t *p = &particles[next_particle];
    next_particle = (next_particle + 1) % MAX_PARTICLES;
    memset(p, 0, sizeof *p);
    p->kind = (uint8_t)kind;
    p->sprite = sprite_nums[pic];
    p->x = x;
    p->y = y;
    p->z = z;
    p->sector = point_in_subsector(x, y)->sector;
    p->tics = p->life = (int16_t)life;
    return p;
}

void p_fx_casing(const mobj_t *shooter, bool shells, int count)
{
    if (p_detail_amount < MARKS_HIGH)
        return;
    /* Where the gun is: the player's ahead of the eye and a little to the
       right (far enough ahead not to look huge), a monster's at its chest. */
    bool mine = VIEWPLAYER->mo && shooter == VIEWPLAYER->mo;
    int reach = mine ? 34 : shooter->radius >> FRACBITS;
    fixed_t high = mine ? 31 * FRACUNIT : shooter->height / 8 * 5;
    fixed_t c = finecosine[shooter->angle >> ANGLETOFINESHIFT];
    fixed_t s = finesine[shooter->angle >> ANGLETOFINESHIFT];
    for (int i = 0; i < count; i++) {
        particle_t *p = launch(FLY_CASING, shells ? P_SHELL : P_CASE,
                               shooter->x + reach * c + 7 * s, shooter->y + reach * s - 7 * c,
                               shooter->z + high, 70);
        /* Off to the right, a little forward, and up before it falls. */
        fixed_t ahead = FRACUNIT / 2 + scatter(12);
        fixed_t right = 2 * FRACUNIT + FRACUNIT / 2 + scatter(14);
        p->vx = shooter->momx + fixed_mul(ahead, c) + fixed_mul(right, s);
        p->vy = shooter->momy + fixed_mul(ahead, s) - fixed_mul(right, c);
        p->vz = 3 * FRACUNIT + scatter(12);
        p->pic = (uint8_t)((shells ? MARK_SHELL1 : MARK_CASE1) + dice(2));
    }
}

/* Sparks off metal. */
static void sparks(fixed_t x, fixed_t y, fixed_t z)
{
    for (int i = 0; i < 3; i++) {
        particle_t *p = launch(FLY_SPARK, P_SPARK, x, y, z, 6 + dice(10));
        p->bright = true;
        p->vx = scatter(40);
        p->vy = scatter(40);
        p->vz = FRACUNIT + scatter(32);
    }
}

void p_fx_sparks(fixed_t x, fixed_t y, fixed_t z)
{
    if (p_detail_amount >= MARKS_NORMAL)
        sparks(x, y, z);
}

void p_fx_wall_hit(const line_t *ld, int side, fixed_t x, fixed_t y, fixed_t z)
{
    if (p_detail_amount < MARKS_NORMAL || ld->sidenum[side] < 0)
        return;
    const side_t *sd = &sides[ld->sidenum[side]];
    int texture = sd->midtexture;
    if (ld->backsector) {
        const sector_t *back = side ? ld->frontsector : ld->backsector;
        texture = z > back->ceilingheight ? sd->toptexture : sd->bottomtexture;
    }
    if (texture < 0 || !r_texture_is_metal(texture))
        return;
    sparks(x, y, z);
}

void p_fx_debris(fixed_t x, fixed_t y, fixed_t z, bool stone)
{
    if (p_detail_amount < MARKS_NORMAL)
        return;
    for (int i = p_detail_amount == MARKS_HIGH ? 18 : 7; i > 0; i--) {
        int pic = stone ? (dice(4) ? P_CHIP1 : P_CHIP3) : P_CHIP2 + dice(2);
        particle_t *p = launch(FLY_DEBRIS, pic, x + scatter(160), y + scatter(160),
                               z + scatter(192), 50 + dice(60));
        p->vx = scatter(56);
        p->vy = scatter(56);
        p->vz = 3 * FRACUNIT + scatter(48);
    }
}

/* Lights a sector by `amount`, if that is more than it is lit already. */
static void light(sector_t *sec, int amount)
{
    if (sec->flash >= amount)
        return;
    if (!sec->flash) {
        if (numlit == MAX_FLASHES)
            return;
        lit[numlit++] = sec;
    }
    sec->flash = (uint8_t)amount;
}

/* The sector at (x, y) by `amount`, those next to it by half. */
static void light_around(fixed_t x, fixed_t y, int amount)
{
    sector_t *sec = point_in_subsector(x, y)->sector;
    light(sec, amount);
    for (int i = 0; i < sec->linecount; i++) {
        const line_t *ld = sec->lines[i];
        if (!ld->backsector)
            continue;
        sector_t *other = ld->frontsector == sec ? ld->backsector : ld->frontsector;
        if (other != sec && other->floorheight < other->ceilingheight) /* not a shut door */
            light(other, amount / 2);
    }
}

void p_fx_explosion(fixed_t x, fixed_t y, fixed_t z)
{
    if (p_detail_amount < MARKS_NORMAL)
        return;
    bool high = p_detail_amount == MARKS_HIGH;
    for (int i = high ? 9 : 4; i > 0; i--) {
        particle_t *p = launch(FLY_SMOKE, P_PUFF1, x + scatter(384), y + scatter(384),
                               z + 8 * FRACUNIT + scatter(256),
                               high ? 60 + dice(60) : 25 + dice(20));
        p->vx = scatter(6);
        p->vy = scatter(6);
        p->vz = FRACUNIT / 4 + dice(FRACUNIT / 2);
    }
    light_around(x, y, 112);
    p_blast_critters(x, y);
    for (int i = 0; i < FX_VIEWS; i++) {
        const player_t *pl = fx_viewer(i);
        if (!pl || !pl->mo)
            continue;
        int dx = abs(pl->mo->x - x) >> FRACBITS, dy = abs(pl->mo->y - y) >> FRACBITS;
        int distance = dx > dy ? dx + dy / 2 : dy + dx / 2;
        int hard = distance < SHAKE_REACH ? 20 * (SHAKE_REACH - distance) / SHAKE_REACH : 0;
        if (hard > shake[i])
            shake[i] = hard;
    }
}

/* A drop of blood from (x, y, z), thrown the way `angle` points. */
static void spurt(fixed_t x, fixed_t y, fixed_t z, angle_t angle)
{
    particle_t *p = launch(FLY_BLOOD, P_DROP1 + dice(2), x, y, z, 60);
    fixed_t speed = FRACUNIT + scatter(24);
    p->vx = fixed_mul(speed, finecosine[angle >> ANGLETOFINESHIFT]) + scatter(24);
    p->vy = fixed_mul(speed, finesine[angle >> ANGLETOFINESHIFT]) + scatter(24);
    p->vz = 2 * FRACUNIT + FRACUNIT / 2 + scatter(32);
    p->pic = dice(4) == 0; /* leaves a stain where it lands */
}

void p_fx_blood(fixed_t x, fixed_t y, fixed_t z, angle_t angle, bool pellet)
{
    if (p_detail_amount < MARKS_LOW)
        return;
    int count = p_detail_amount == MARKS_HIGH ? 10 : p_detail_amount == MARKS_NORMAL ? 6 : 3;
    if (pellet)
        count = (count + 2) / 3;
    /* Most carries on the way the shot went, some comes back out. */
    for (int i = 0; i < count; i++)
        spurt(x, y, z, i % 3 ? angle : angle + ANG180);
}

void p_fx_critter(fixed_t x, fixed_t y, fixed_t z, bool feathers)
{
    bool high = p_detail_amount == MARKS_HIGH;
    if (feathers)
        for (int i = high ? 14 : 8; i > 0; i--) {
            particle_t *p = launch(FLY_FEATHER, P_FEATHER, x, y, z, 60 + dice(40));
            p->vx = scatter(28);
            p->vy = scatter(28);
            p->vz = 2 * FRACUNIT + scatter(24);
        }
    if (settings.blood)
        for (int i = high ? 8 : 4; i > 0; i--)
            spurt(x, y, z, (angle_t)dice(256) << 24);
}

void p_fx_lifeforce(fixed_t x, fixed_t y, fixed_t z)
{
    if (p_detail_amount < MARKS_LOW)
        return;
    light_around(x, y, 140);
    for (int i = p_detail_amount == MARKS_HIGH ? 40 : p_detail_amount == MARKS_NORMAL ? 24 : 12; i > 0; i--) {
        particle_t *p = launch(FLY_SPARKLE, P_SPARK, x + scatter(96), y + scatter(96), z + dice(40) * FRACUNIT,
                               30 + dice(30));
        p->bright = true;
        p->vx = scatter(5);
        p->vy = scatter(5);
        p->vz = FRACUNIT / 2 + dice(FRACUNIT);
    }
}

void p_fx_hurt(const player_t *victim, const mobj_t *source)
{
    const mobj_t *mo = victim->mo;
    if (p_detail_amount < MARKS_LOW || !source || source == mo)
        return;
    angle_t from = vector_to_angle(source->x - mo->x, source->y - mo->y) - mo->angle;
    for (int i = 0; i < FX_VIEWS; i++)
        if (fx_viewer(i) == victim)
            p_hurt_tics[i][((from + ANG45) / ANG90) & 3] = HURT_SHOWN;
}

void p_fx_glow(fixed_t x, fixed_t y, bool burst)
{
    if (p_detail_amount == MARKS_HIGH)
        light_around(x, y, burst ? 80 : 40);
}

void p_fx_shake(int view, fixed_t *height, fixed_t *pitch)
{
    int way = leveltime & 1 ? shake[view] : -shake[view];
    *height = way * (FRACUNIT / 4);
    *pitch = way * (FRACUNIT / 1024);
}

/* A bit in flight for a tic. False once it is over. */
static bool fly(particle_t *p)
{
    if (--p->tics <= 0)
        return false;
    if (p->kind == FLY_SMOKE) {
        /* Thins out as it goes: the puff's four pictures in turn. */
        p->sprite = sprite_nums[P_PUFF1 + 3 - (p->tics * 4 - 1) / p->life];
        p->x += p->vx;
        p->y += p->vy;
        if (p->z + p->vz < p->sector->ceilingheight - 12 * FRACUNIT)
            p->z += p->vz;
        return true;
    }
    if (p->kind == FLY_SPARKLE) {
        /* Drifts up and slows, no weight to it. */
        p->x += p->vx;
        p->y += p->vy;
        if (p->z + p->vz < p->sector->ceilingheight - 4 * FRACUNIT)
            p->z += p->vz;
        p->vx -= p->vx / 16;
        p->vy -= p->vy / 16;
        p->vz -= p->vz / 24;
        return true;
    }
    if (!p->vx && !p->vy && !p->vz)
        return true; /* lying still */

    fixed_t x = p->x + p->vx, y = p->y + p->vy;
    if (p_wall_between(p->x, p->y, x, y, p->z)) {
        p->vx = p->vy = 0; /* drops at the foot of it */
    } else {
        p->x = x;
        p->y = y;
        p->sector = point_in_subsector(x, y)->sector;
    }
    p->z += p->vz;
    if (p->kind != FLY_FEATHER)
        p->vz -= GRAVITY_BITS;
    else { /* floats down, slowing as it drifts */
        if (p->vz > -FRACUNIT / 2)
            p->vz -= GRAVITY_BITS / 4;
        p->vx -= p->vx / 12;
        p->vy -= p->vy / 12;
    }
    if (p->z > p->sector->floorheight)
        return true;

    p->z = p->sector->floorheight;
    if (p->kind == FLY_CASING) {
        p_mark_casing(p->x, p->y, p->pic);
        return false;
    }
    if (p->kind == FLY_BLOOD) {
        if (p->pic && p_detail_amount == MARKS_HIGH && settings.blood)
            p_mark_floor(p->x, p->y, MARK_BLOOD1 + dice(3));
        return false;
    }
    if (p->kind == FLY_SPARK)
        return false;
    p->vx = p->vy = p->vz = 0;
    return true;
}

/* A pool of blood walked through leaves the player's prints behind. */
static void footprints(void)
{
    const mobj_t *mo = VIEWPLAYER->mo;
    if (p_detail_amount < MARKS_HIGH || !settings.blood || !mo || mo->z > mo->floorz)
        return;
    if (p_in_pool(mo->x, mo->y, mo->z)) {
        bloody = STEPS;
        step_x = mo->x;
        step_y = mo->y;
        return;
    }
    if (!bloody)
        return;
    int dx = (mo->x - step_x) >> FRACBITS, dy = (mo->y - step_y) >> FRACBITS;
    if (dx * dx + dy * dy < STRIDE * STRIDE)
        return;
    step_x = mo->x;
    step_y = mo->y;
    bloody--;
    left_foot = !left_foot;
    /* The way walked, to the nearest of the four lines a print can lie. */
    angle_t way = mo->angle;
    if (abs(mo->momx) > FRACUNIT / 4 || abs(mo->momy) > FRACUNIT / 4)
        way = vector_to_angle(mo->momx, mo->momy);
    fixed_t off = left_foot ? 6 : -6;
    p_mark_floor(mo->x - off * finesine[way >> ANGLETOFINESHIFT],
                 mo->y + off * finecosine[way >> ANGLETOFINESHIFT],
                 MARK_PRINT1 + (((way + ANG45 / 2) / ANG45) & 3));
}

void p_run_fx(void)
{
    for (int i = 0; i < MAX_PARTICLES; i++)
        if (particles[i].tics && !fly(&particles[i]))
            particles[i].tics = 0;

    for (int i = 0; i < numlit;) {
        if (lit[i]->flash > FLASH_FADE) {
            lit[i++]->flash -= FLASH_FADE;
        } else {
            lit[i]->flash = 0;
            lit[i] = lit[--numlit];
        }
    }

    for (int v = 0; v < FX_VIEWS; v++) {
        if (shake[v])
            shake[v] -= shake[v] > 8 ? 2 : 1;
        for (int i = 0; i < 4; i++)
            if (p_hurt_tics[v][i])
                p_hurt_tics[v][i]--;
    }
    footprints();
    p_run_ambient();
}
