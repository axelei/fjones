/*
 * Weather, critters and footsteps (see ambient.h). r_weather.c draws the
 * rain and snow; r_things.c the critters.
 */

#include "ambient.h"

#include "fx.h"
#include "marks.h"
#include "menu.h"
#include "render.h"
#include "sound.h"

#include <stdlib.h>
#include <string.h>

#define WEATHER_REACH 384  /* units around the player that it falls */
#define DROP_HEIGHT   176  /* above the eye, at most, where one starts */
#define NEW_DROPS     14   /* started in a tic at most: each looks for sky */
#define STRIDE        56   /* units a footstep */
#define SCARE         128  /* a critter this near the player runs */
#define AWAKE         1024 /* further than this, critters stand still */

drop_t drops[MAX_DROPS];
int numdrops;
int weather;
critter_t critters[MAX_CRITTERS];

static bool critters_placed;
static int lightning_wait = 200, thunder_wait;
static fixed_t last_x, last_y; /* where the player was, for the steps */
static int walked;             /* units since the last one */
static int step_key;           /* the sound channel the steps have to themselves */
static int critter_keys[MAX_CRITTERS];

enum { A_CHICKEN1, A_CHICKEN2, A_RAT1, A_RAT2, A_RAIN, A_SNOW, NUM_AMBIENT_PICS };
static const char *const names[NUM_AMBIENT_PICS] = {
    "mk_chicken1", "mk_chicken2", "mk_rat1", "mk_rat2", "mk_rain", "mk_snow"
};
static int sprite_nums[NUM_AMBIENT_PICS];
static uint8_t drop_colours[2]; /* rain, snow */

static int dice(int n)
{
    static uint32_t seed = 31;
    seed = seed * 1664525u + 1013904223u;
    return (int)((seed >> 16) % (uint32_t)n);
}

const char *p_init_ambient(void)
{
    for (int i = 0; i < NUM_AMBIENT_PICS; i++)
        if ((sprite_nums[i] = r_sprite_num(names[i])) < 0)
            return r_error();
    /* The rain and snow pictures are one pixel each: just their colour. */
    for (int i = 0; i < 2; i++)
        drop_colours[i] = r_sprite(sprite_nums[A_RAIN + i])->columns[0][2];
    return NULL;
}

uint8_t p_drop_colour(void)
{
    return drop_colours[weather == WEATHER_SNOW];
}

void p_clear_ambient(void)
{
    memset(drops, 0, sizeof drops);
    memset(critters, 0, sizeof critters);
    numdrops = 0;
    critters_placed = false;
    sky_flash = thunder_wait = walked = 0;
}

void p_set_weather(int kind)
{
    if (kind != weather) {
        weather = kind;
        memset(drops, 0, sizeof drops);
    }
}

/* --- weather -------------------------------------------------------------------- */

/* Starts a drop somewhere in the open around the player, ahead mostly. */
static void start_drop(drop_t *d)
{
    const mobj_t *mo = player.mo;
    fixed_t x = mo->x + WEATHER_REACH / 2 * finecosine[mo->angle >> ANGLETOFINESHIFT] +
                (dice(2 * WEATHER_REACH) - WEATHER_REACH) * FRACUNIT;
    fixed_t y = mo->y + WEATHER_REACH / 2 * finesine[mo->angle >> ANGLETOFINESHIFT] +
                (dice(2 * WEATHER_REACH) - WEATHER_REACH) * FRACUNIT;
    const sector_t *sec = point_in_subsector(x, y)->sector;
    /* Only under the sky, and where the player can see: it is not drawn
       behind walls because none starts there. */
    if (sec->ceilingpic != FLAT_SKY || sec->floorheight >= sec->ceilingheight ||
        p_wall_between(mo->x, mo->y, x, y, player.viewz))
        return;
    fixed_t top = player.viewz + DROP_HEIGHT * FRACUNIT;
    if (top > sec->ceilingheight)
        top = sec->ceilingheight;
    int span = (top - sec->floorheight) >> FRACBITS;
    if (span < 8)
        return;
    d->x = x;
    d->y = y;
    d->floor = sec->floorheight;
    d->z = sec->floorheight + dice(span) * FRACUNIT;
    d->falling = true;
}

static void run_weather(void)
{
    numdrops = weather == WEATHER_CLEAR || p_detail_amount < MARKS_NORMAL ? 0
             : p_detail_amount == MARKS_HIGH                              ? MAX_DROPS
                                                                          : MAX_DROPS / 3;
    bool snow = weather == WEATHER_SNOW;
    int started = 0;
    for (int i = 0; i < numdrops; i++) {
        drop_t *d = &drops[i];
        if (!d->falling) {
            if (started++ < NEW_DROPS)
                start_drop(d);
            continue;
        }
        d->z -= (snow ? 2 : 14) * FRACUNIT;
        if (snow) { /* drifts about */
            d->x += (dice(3) - 1) * FRACUNIT;
            d->y += (dice(3) - 1) * FRACUNIT;
        }
        if (d->z <= d->floor)
            d->falling = false;
    }

    /* Lightning, in the heaviest rain: two quick flashes, then the thunder. */
    if (sky_flash > 0)
        sky_flash = sky_flash > 14 ? sky_flash - 14 : 0;
    if (thunder_wait > 0 && --thunder_wait == 0)
        sound_start(NULL, SFX_THUNDER);
    if (weather != WEATHER_RAIN || p_detail_amount < MARKS_HIGH)
        return;
    if (--lightning_wait == 6)
        sky_flash = 100;
    if (lightning_wait <= 0) {
        sky_flash = 144;
        thunder_wait = 12 + dice(50);
        lightning_wait = 250 + dice(500);
    }
}

/* --- footsteps ------------------------------------------------------------------ */

static void run_footsteps(void)
{
    const mobj_t *mo = player.mo;
    int dx = abs(mo->x - last_x) >> FRACBITS, dy = abs(mo->y - last_y) >> FRACBITS;
    last_x = mo->x;
    last_y = mo->y;
    int moved = dx > dy ? dx + dy / 2 : dy + dx / 2;
    /* Not on a teleport, in mid-air, or just drifting to a stop. */
    if (p_detail_amount < MARKS_NORMAL || player.dead || mo->z > mo->floorz || moved > 48 ||
        moved < 2) {
        return;
    }
    walked += moved;
    if (walked < STRIDE)
        return;
    walked = 0;
    static const sfx_id steps[] = { SFX_STEP_STONE, SFX_STEP_GRASS, SFX_STEP_METAL,
                                    SFX_STEP_WATER };
    sound_start_at(&step_key, mo->x, mo->y,
                   steps[r_flat_surface(mo->subsector->sector->floorpic)]);
}

/* --- critters ------------------------------------------------------------------- */

/* Could a critter stand at (x, y)? Its sector, or NULL. */
static const sector_t *standing_room(fixed_t x, fixed_t y)
{
    const sector_t *sec = point_in_subsector(x, y)->sector;
    if (sec->damage || sec->ceilingheight - sec->floorheight < 32 * FRACUNIT)
        return NULL;
    return sec;
}

/* Scatters them about the level, near where the map puts its things: those
   are places that can be walked to. */
static void place_critters(void)
{
    critters_placed = true;
    int count = p_detail_amount < MARKS_NORMAL ? 0
              : p_detail_amount == MARKS_HIGH  ? MAX_CRITTERS
                                               : MAX_CRITTERS / 2;
    int n = 0;
    for (int tries = 0; n < count && tries < 200 && nummapthings; tries++) {
        const mapthing_t *t = &mapthings[dice(nummapthings)];
        fixed_t x = t->x + (dice(97) - 48) * FRACUNIT, y = t->y + (dice(97) - 48) * FRACUNIT;
        const sector_t *sec = standing_room(x, y);
        if (!sec || p_wall_between(t->x, t->y, x, y, sec->floorheight + 8 * FRACUNIT) ||
            (abs(x - player.mo->x) < SCARE * FRACUNIT && abs(y - player.mo->y) < SCARE * FRACUNIT))
            continue;
        critter_t *c = &critters[n++];
        c->x = x;
        c->y = y;
        c->sector = sec;
        c->alive = true;
        /* Chickens out of doors, rats in; now and then the other way about. */
        bool outside = sec->ceilingpic == FLAT_SKY;
        c->kind = outside == (dice(5) != 0) ? CRITTER_CHICKEN : CRITTER_RAT;
    }
}

static void run_critters(void)
{
    if (!critters_placed)
        place_critters();
    const mobj_t *mo = player.mo;
    for (int i = 0; i < MAX_CRITTERS; i++) {
        critter_t *c = &critters[i];
        if (!c->alive)
            continue;
        int px = (c->x - mo->x) >> FRACBITS, py = (c->y - mo->y) >> FRACBITS;
        if (abs(px) > AWAKE || abs(py) > AWAKE)
            continue;
        int speed = c->kind == CRITTER_RAT ? 40 : 24; /* sixteenths of a unit a tic */
        if (--c->timer <= 0) {
            bool scared = abs(px) < SCARE && abs(py) < SCARE;
            angle_t way = scared ? vector_to_angle(c->x - mo->x, c->y - mo->y) +
                                       (angle_t)(dice(64) - 32) * (ANG45 / 32)
                                 : (angle_t)dice(256) << 24;
            if (scared)
                speed *= 2;
            else if (dice(5) < 2)
                speed = 0; /* stops to peck about */
            c->vx = (fixed_t)((int64_t)finecosine[way >> ANGLETOFINESHIFT] * speed / 16);
            c->vy = (fixed_t)((int64_t)finesine[way >> ANGLETOFINESHIFT] * speed / 16);
            c->timer = (int16_t)(scared ? 12 : 20 + dice(60));
        }
        if (!c->vx && !c->vy)
            continue;
        fixed_t x = c->x + c->vx, y = c->y + c->vy;
        const sector_t *sec = standing_room(x, y);
        if (!sec || abs(sec->floorheight - c->sector->floorheight) > 16 * FRACUNIT ||
            p_wall_between(c->x, c->y, x + 6 * c->vx, y + 6 * c->vy,
                           c->sector->floorheight + 8 * FRACUNIT)) {
            c->vx = c->vy = 0;
            c->timer = (int16_t)dice(8); /* turns about */
            continue;
        }
        c->x = x;
        c->y = y;
        c->sector = sec;
    }
}

int p_critter_sprite(const critter_t *c, angle_t view)
{
    bool step = (c->vx || c->vy) && ((leveltime >> 2) & 1);
    int num = sprite_nums[(c->kind == CRITTER_RAT ? A_RAT1 : A_CHICKEN1) + step];
    /* Drawn facing right: mirrored if it heads left across the view. */
    fixed_t across = fixed_mul(c->vx, finesine[view >> ANGLETOFINESHIFT]) -
                     fixed_mul(c->vy, finecosine[view >> ANGLETOFINESHIFT]);
    return across < 0 ? num | SPR_FLIP : num;
}

static void kill_critter(int i)
{
    critter_t *c = &critters[i];
    c->alive = false;
    bool rat = c->kind == CRITTER_RAT;
    fixed_t z = c->sector->floorheight + 6 * FRACUNIT;
    p_fx_critter(c->x, c->y, z, !rat);
    if (settings.blood)
        p_mark_floor(c->x, c->y, MARK_BLOOD1 + dice(3));
    sound_start_at(&critter_keys[i], c->x, c->y, rat ? SFX_RAT : SFX_CHICKEN);
}

void p_shoot_critters(fixed_t x, fixed_t y, fixed_t z, fixed_t x2, fixed_t y2, fixed_t z2)
{
    /* Whole units: the products fit in 32 bits. */
    int dx = (x2 - x) >> FRACBITS, dy = (y2 - y) >> FRACBITS;
    int64_t length = (int64_t)dx * dx + (int64_t)dy * dy;
    if (!length)
        return;
    for (int i = 0; i < MAX_CRITTERS; i++) {
        const critter_t *c = &critters[i];
        if (!c->alive)
            continue;
        int cx = (c->x - x) >> FRACBITS, cy = (c->y - y) >> FRACBITS;
        int64_t along = (int64_t)cx * dx + (int64_t)cy * dy;
        if (along <= 0 || along > length)
            continue;
        int64_t across = (int64_t)cx * dy - (int64_t)cy * dx;
        if (across * across > 144 * length) /* 12 units to either side */
            continue;
        /* Shots are aimed over their heads, at what stands behind: be
           generous about the height. */
        fixed_t at = z + (fixed_t)((int64_t)(z2 - z) * along / length);
        fixed_t floor = c->sector->floorheight;
        if (at >= floor - 8 * FRACUNIT && at <= floor + 48 * FRACUNIT)
            kill_critter(i);
    }
}

void p_blast_critters(fixed_t x, fixed_t y)
{
    for (int i = 0; i < MAX_CRITTERS; i++)
        if (critters[i].alive && abs(critters[i].x - x) < 128 * FRACUNIT &&
            abs(critters[i].y - y) < 128 * FRACUNIT)
            kill_critter(i);
}

void p_run_ambient(void)
{
    if (!player.mo)
        return;
    run_weather();
    run_footsteps();
    run_critters();
}
