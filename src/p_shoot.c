/*
 * Shots and sight: a hitscan trace from the gun along a line, against
 * walls, floors, ceilings and solid things, and what each weapon fires
 * along it. A bullet or pellet leaves a puff of smoke where it hits, or
 * blood on a monster, which it hurts; the knife only reaches MELEERANGE
 * and strikes a spark. Monsters use the same line tests to see.
 *
 * The maps are small, so traces test every line and thing, like the
 * collision code. Positions are taken down to 1/256 unit so the cross
 * products fit in 64 bits.
 */

#include "split.h"
#include "achievements.h"
#include "ambient.h"
#include "fx.h"
#include "input.h"
#include "marks.h"
#include "menu.h"
#include "play.h"
#include "sound.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "net_hooks.h"

#define SHOOTHEIGHT (36 * FRACUNIT) /* gun height above the shooter's feet */
#define PULLBACK    (4 * FRACUNIT)  /* effects sit this far in front of a surface */

typedef struct {
    fixed_t frac;  /* 0..FRACUNIT along the trace */
    line_t *line;  /* the line crossed, or NULL ... */
    mobj_t *thing; /* ... the thing hit */
} intercept_t;

static bool no_puff; /* this pellet leaves no smoke or spray: fewer of them */
static bool pellets; /* many at once: each sheds less blood */
static const line_t *shot_wall; /* the wall the last trace ended on */
static intercept_t *intercepts;
static int maxintercepts;

static bool add_intercept(fixed_t frac, line_t *line, mobj_t *thing, int *n)
{
    if (*n == maxintercepts) {
        int size = maxintercepts ? maxintercepts * 2 : 64;
        intercept_t *p = realloc(intercepts, size * sizeof *p);
        if (!p)
            return false;
        intercepts = p;
        maxintercepts = size;
    }
    intercepts[(*n)++] = (intercept_t){ frac, line, thing };
    return true;
}

static int compare_intercepts(const void *a, const void *b)
{
    fixed_t fa = ((const intercept_t *)a)->frac, fb = ((const intercept_t *)b)->frac;
    return (fa > fb) - (fa < fb);
}

/* num / den as a fraction of FRACUNIT, for 0 <= num <= den: both are
   scaled down until a 32-bit divide does (a 64-bit one is slow on a 486). */
static fixed_t ratio(int64_t num, int64_t den)
{
    while (den >= 0x40000000) {
        num >>= 15;
        den >>= 15;
    }
    while (den >= 0x8000) {
        num >>= 1;
        den >>= 1;
    }
    return den > 0 ? (fixed_t)(((int32_t)num << FRACBITS) / (int32_t)den) : 0;
}

/* A segment from (x0, y0) to (x1, y1), set up for crossing tests. */
typedef struct {
    fixed_t x0, y0;
    int32_t px, py, dx, dy;            /* 1/256 units: values fit in 32 bits,
                                          their products (one multiply) in 64 */
    fixed_t left, right, bottom, top;  /* bounding box */
    int32_t ix, iy, idx, idy, margin;  /* whole units, for a quick side test */
} segment_t;

static void segment(segment_t *s, fixed_t x0, fixed_t y0, fixed_t x1, fixed_t y1)
{
    s->x0 = x0;
    s->y0 = y0;
    s->px = x0 >> 8;
    s->py = y0 >> 8;
    s->dx = (x1 >> 8) - s->px;
    s->dy = (y1 >> 8) - s->py;
    s->left = x0 < x1 ? x0 : x1;
    s->right = x0 < x1 ? x1 : x0;
    s->bottom = y0 < y1 ? y0 : y1;
    s->top = y0 < y1 ? y1 : y0;
    s->ix = x0 >> FRACBITS;
    s->iy = y0 >> FRACBITS;
    s->idx = (x1 >> FRACBITS) - s->ix;
    s->idy = (y1 >> FRACBITS) - s->iy;
    /* Rounding to whole units errs by less than this. */
    s->margin = 2 * (abs(s->idx) + abs(s->idy)) + 2;
}

/* True if the segment crosses the line; *frac = where, along the segment. */
static bool crosses(const segment_t *s, const line_t *ld, fixed_t *frac)
{
    /* Most lines are rejected by the box or by a 32-bit side test. */
    if (ld->bbox[BOXRIGHT] < s->left || ld->bbox[BOXLEFT] > s->right ||
        ld->bbox[BOXTOP] < s->bottom || ld->bbox[BOXBOTTOM] > s->top)
        return false;
    int32_t s1 = ((ld->v1->x >> FRACBITS) - s->ix) * s->idy - ((ld->v1->y >> FRACBITS) - s->iy) * s->idx;
    int32_t s2 = ((ld->v2->x >> FRACBITS) - s->ix) * s->idy - ((ld->v2->y >> FRACBITS) - s->iy) * s->idx;
    if ((s1 > s->margin && s2 > s->margin) || (s1 < -s->margin && s2 < -s->margin))
        return false; /* both ends on the same side */
    int32_t lx = ld->dx >> 8, ly = ld->dy >> 8;
    int64_t den = (int64_t)s->dx * ly - (int64_t)s->dy * lx;
    if (den == 0)
        return false; /* parallel */
    int32_t ax = (ld->v1->x >> 8) - s->px, ay = (ld->v1->y >> 8) - s->py;
    int64_t t = (int64_t)ax * ly - (int64_t)ay * lx; /* along the segment */
    int64_t u = (int64_t)ax * s->dy - (int64_t)ay * s->dx; /* along the line */
    if (den < 0) {
        den = -den;
        t = -t;
        u = -u;
    }
    if (t <= 0 || t > den || u < 0 || u > den)
        return false;
    *frac = ratio(t, den);
    return true;
}

/* Distance along the trace at which height z0 + slope * d reaches h. */
static fixed_t plane_distance(fixed_t h, fixed_t z0, fixed_t slope, fixed_t fallback)
{
    if (slope == 0)
        return fallback; /* level: only a moving floor can be in the way */
    return (fixed_t)(((int64_t)(h - z0) * FRACUNIT) / slope); /* (a multiplication: shifting a negative number is not defined) */
}

/* The lines and solid things along a line from the shooter, sorted by
   distance into intercepts[]; returns how many, or -1 out of memory. */
static int gather(const mobj_t *shooter, angle_t angle, fixed_t range)
{
    unsigned fine = angle >> ANGLETOFINESHIFT;
    fixed_t cosine = finecosine[fine], sine = finesine[fine];
    fixed_t x0 = shooter->x, y0 = shooter->y;
    segment_t s;
    segment(&s, x0, y0, x0 + fixed_mul(range, cosine), y0 + fixed_mul(range, sine));
    int32_t len = range >> 8;
    int n = 0;

    lineiter_t li;
    lineiter_box(&li, s.left, s.bottom, s.right, s.top);
    for (line_t *ld; (ld = lineiter_next(&li));) {
        fixed_t frac;
        if (crosses(&s, ld, &frac) && !add_intercept(frac, ld, NULL, &n))
            return -1;
    }

    thingiter_t ti;
    thingiter_box(&ti, s.left, s.bottom, s.right, s.top);
    for (mobj_t *mo; (mo = thingiter_next(&ti));) {
        if (mo == shooter || !(mo->flags & MF_SOLID) ||
            mo->x + mo->radius < s.left || mo->x - mo->radius > s.right ||
            mo->y + mo->radius < s.bottom || mo->y - mo->radius > s.top)
            continue;
        /* Without dividing (slow on a 486): the centre is ahead within
           range and no further than the radius off the trace. */
        int32_t cx = (mo->x >> 8) - s.px, cy = (mo->y >> 8) - s.py;
        int32_t r = mo->radius >> 8;
        int64_t dot = (int64_t)cx * s.dx + (int64_t)cy * s.dy;
        int64_t cross = (int64_t)cx * s.dy - (int64_t)cy * s.dx;
        int64_t lensq = (int64_t)len * len;
        if (dot <= 0 || dot > lensq || llabs(cross) > (int64_t)r * len)
            continue;
        /* Hit the front of the thing: radius r before its centre, which
           is dot / len along. */
        fixed_t centre = ratio(dot, lensq), radius = ratio(r, len);
        if (!add_intercept(centre > radius ? centre - radius : 0, NULL, mo, &n))
            return -1;
    }

    if (n > 1) /* (qsort is not given a null pointer when there is nothing) */
        qsort(intercepts, n, sizeof *intercepts, compare_intercepts);
    return n;
}

/* Auto-aim, as Doom's P_AimLineAttack: the slope to the middle of the
   first shootable thing along the angle that can be seen, through a
   window that openings narrow, starting 100/160 up and down. A player
   looking up or down only gets help near where they look: 5/32 either
   side. False if there is none, with the slope of the look (level, for
   anyone else). Scenery that can be smashed is aimed at only by the
   player, and only when there is nothing alive behind it. */
static bool aim(const mobj_t *shooter, angle_t angle, fixed_t range, fixed_t *slope)
{
    fixed_t look = shooter->player ? shooter->player->pitch : 0;
    fixed_t reach = 100 * FRACUNIT / 160;
    if (abs(look) >= LOOK_KEY_STEP)
        reach = 5 * FRACUNIT / 32;
    else
        look = 0; /* as good as level */
    if (range <= MELEERANGE)
        reach = 2 * FRACUNIT; /* the knife: steeper, as what it strikes is close (p_melee_level says how far up or down) */
    *slope = look;
    /* Without auto-aim the player's shots go where they look. (The knife
       still finds what is within reach.) */
    if (shooter->player && !settings.auto_aim && range > MELEERANGE) {
        *slope = shooter->player->pitch;
        return false;
    }
    int n = gather(shooter, angle, range);
    fixed_t z0 = shooter->z + SHOOTHEIGHT;
    fixed_t top = look + reach, bottom = look - reach;
    fixed_t scenery = 0;
    bool found_scenery = false;
    for (int i = 0; i < n; i++) {
        fixed_t d = fixed_mul(intercepts[i].frac, range);
        if (d < FRACUNIT)
            d = FRACUNIT;
        const line_t *ld = intercepts[i].line;
        if (ld) {
            if (!ld->backsector || ld->special == SPECIAL_ILLUSORY)
                break;
            opening_t o = line_opening(ld);
            if (o.range <= 0)
                break;
            fixed_t b = fixed_div(o.bottom - z0, d), t = fixed_div(o.top - z0, d);
            if (b > bottom)
                bottom = b;
            if (t < top)
                top = t;
            if (top <= bottom)
                break;
            continue;
        }
        const mobj_t *mo = intercepts[i].thing;
        if (!(mo->flags & MF_SHOOTABLE))
            continue;
        fixed_t t = fixed_div(mo->z + mo->height - z0, d), b = fixed_div(mo->z - z0, d);
        if (t < bottom || b > top)
            continue; /* out of sight above or below */
        if (t > top)
            t = top;
        if (b < bottom)
            b = bottom;
        if (range <= MELEERANGE) { /* a step down: the knife goes for what is above the floor the player is on */
            fixed_t ground = fixed_div(shooter->z + FRACUNIT - z0, d);
            if (b < ground && ground < t)
                b = ground;
        }
        if (mo->flags & MF_BREAKABLE) {
            if (shooter->player && !found_scenery) {
                scenery = (t + b) / 2;
                found_scenery = true;
            }
            continue;
        }
        *slope = (t + b) / 2;
        return true;
    }
    if (found_scenery)
        *slope = scenery;
    return found_scenery;
}

static fixed_t aim_slope(const mobj_t *shooter, angle_t angle, fixed_t range)
{
    fixed_t slope;
    aim(shooter, angle, range, &slope);
    return slope;
}

hit_t p_trace_shot(const mobj_t *shooter, angle_t angle, fixed_t slope, fixed_t range,
                   fixed_t *hx, fixed_t *hy, fixed_t *hz, mobj_t **hthing)
{
    unsigned fine = angle >> ANGLETOFINESHIFT;
    fixed_t cosine = finecosine[fine], sine = finesine[fine];
    fixed_t x0 = shooter->x, y0 = shooter->y, z0 = shooter->z + SHOOTHEIGHT;
    int n = gather(shooter, angle, range);
    if (n < 0)
        return HIT_NONE;

    const sector_t *sec = shooter->subsector->sector;
    hit_t hit = HIT_NONE;
    fixed_t dist = 0;
    mobj_t *thing = NULL;
    const line_t *line = NULL;
    for (int i = 0; i <= n && hit == HIT_NONE; i++) {
        /* After the last intercept, look as far as the range. */
        fixed_t frac = i < n ? intercepts[i].frac : FRACUNIT;
        fixed_t d = fixed_mul(frac, range);
        fixed_t z = z0 + fixed_mul(slope, d);

        /* Did it reach the floor or ceiling of the sector it is in first? */
        if (z < sec->floorheight) {
            dist = plane_distance(sec->floorheight, z0, slope, d);
            hit = HIT_FLOOR;
            break;
        }
        if (z > sec->ceilingheight) {
            dist = plane_distance(sec->ceilingheight, z0, slope, d);
            hit = sec->ceilingpic == FLAT_SKY ? HIT_SKY : HIT_CEILING;
            break;
        }
        if (i == n)
            break;

        const intercept_t *in = &intercepts[i];
        if (in->thing) {
            if (z >= in->thing->z && z <= in->thing->z + in->thing->height) {
                dist = d;
                hit = HIT_THING;
                thing = in->thing;
            }
            continue;
        }
        const line_t *ld = line = in->line;
        dist = d;
        if (!ld->backsector || ld->special == SPECIAL_ILLUSORY) {
            hit = HIT_WALL;
            continue;
        }
        opening_t o = line_opening(ld);
        if (z > o.top) {
            /* An upper wall between two skies is sky too. */
            hit = ld->frontsector->ceilingpic == FLAT_SKY && ld->backsector->ceilingpic == FLAT_SKY
                      ? HIT_SKY : HIT_WALL;
        } else if (z < o.bottom) {
            hit = HIT_WALL;
        } else {
            /* Through the opening, into the sector on the far side. */
            sec = point_on_line_side(x0, y0, ld) == 0 ? ld->backsector : ld->frontsector;
        }
    }

    if (hit == HIT_NONE || hit == HIT_SKY)
        return hit;
    if (hit == HIT_WALL)
        shot_wall = line;
    fixed_t back = hit == HIT_FLOOR || hit == HIT_CEILING ? 0 : PULLBACK;
    dist = dist > back ? dist - back : 0;
    *hx = x0 + fixed_mul(dist, cosine);
    *hy = y0 + fixed_mul(dist, sine);
    *hz = hit == HIT_FLOOR ? sec->floorheight
        : hit == HIT_CEILING ? sec->ceilingheight
        : z0 + fixed_mul(slope, dist);
    if (hthing)
        *hthing = thing;
    return hit;
}

bool p_check_sight(const mobj_t *a, const mobj_t *b)
{
    /* From eye to eye (3/4 of the height). */
    fixed_t za = a->z + a->height - (a->height >> 2);
    fixed_t zb = b->z + b->height - (b->height >> 2);
    segment_t s;
    segment(&s, a->x, a->y, b->x, b->y);
    lineiter_t li;
    lineiter_box(&li, s.left, s.bottom, s.right, s.top);
    for (const line_t *ld; (ld = lineiter_next(&li));) {
        fixed_t frac;
        if (!crosses(&s, ld, &frac))
            continue;
        if (!ld->backsector || ld->special == SPECIAL_ILLUSORY)
            return false;
        opening_t o = line_opening(ld);
        fixed_t z = za + fixed_mul(zb - za, frac);
        if (o.range <= 0 || z < o.bottom || z > o.top)
            return false;
    }
    return true;
}

/* A random offset of up to 255 << shift, more often small than large. */
static int spread(int shift)
{
    return (p_random() - p_random()) * (1 << shift);
}

/* One bullet, pellet or swing: hurts what it hits if that can be hurt;
   blood on a monster or the player, `effect` on anything else. Returns
   1 if it drew blood, 0 if it hit something else, -1 if nothing. */
static int shoot(mobj_t *shooter, angle_t angle, fixed_t slope, fixed_t range,
                  int damage, const char *effect)
{
    fixed_t x, y, z;
    mobj_t *thing = NULL;
    hit_t hit = p_trace_shot(shooter, angle, slope, range, &x, &y, &z, &thing);
    if (hit == HIT_NONE || hit == HIT_SKY)
        return -1;
    if (hit == HIT_THING && range <= MELEERANGE && !p_melee_level(shooter, thing))
        return -1; /* the knife, at something up or down a ledge: it cuts the air */
    if (shooter->player) {
        /* a little past where it landed, which is just short of a wall */
        unsigned fine = angle >> ANGLETOFINESHIFT;
        p_shoot_triggers(shooter->x, shooter->y, x + 8 * finecosine[fine], y + 8 * finesine[fine]);
        if (hit == HIT_WALL)
            p_hit_wall(x, y, 8, damage);
    }
    /* Monsters and the player bleed; a barrel just takes the hit. */
    bool bleeds = hit == HIT_THING && (thing->info->monster || thing->player);
    /* A turret is all machine: sparks. One half machine: a hit finds flesh or
       metal. (Thrown with blood on or off: the game's numbers must not depend on
       a setting.) */
    const bool turret = bleeds && thing->info->monster && thing->info->monster->turret;
    const bool metal = turret || (bleeds && thing->info->monster && thing->info->monster->metal && (p_random() & 1));
    if (!no_puff)
        p_spawn_effect(x, y, z, p_find_mobjinfo(metal ? "spark" : !bleeds ? effect : settings.blood ? "blood" : "puff"));
    if (shooter->player)
        p_shoot_critters(shooter->x, shooter->y, shooter->z + shooter->height / 2, x, y, z);
    if (metal) {
        p_fx_sparks(x, y, z);
    } else if (bleeds && settings.blood) {
        p_mark_blood(x, y, z, angle);
        p_fx_blood(x, y, z, angle, pellets);
    } else if (strcmp(effect, "puff") == 0) { /* a bullet, not the knife */
        if (hit == HIT_WALL) {
            int side = point_on_line_side(shooter->x, shooter->y, shot_wall);
            p_mark_wall_hit(shot_wall, side, x, y, z);
            p_fx_wall_hit(shot_wall, side, x, y, z);
        } else if (hit == HIT_FLOOR)
            p_mark_floor(x, y, MARK_HOLE);
    }
    if (hit == HIT_THING && (thing->flags & MF_SHOOTABLE))
        p_damage_mobj(thing, shooter, damage);
    return bleeds && !turret ? 1 : 0; /* (the knife rings on a turret as on a wall) */
}

void p_monster_shot(mobj_t *mo, const mobj_t *target, int damage)
{
    /* Turned to the target, auto-aimed up or down like the player's shots
       (at whatever can be hurt first in that direction, which may be a
       barrel in the way), then up to about 20 degrees off sideways. If
       nothing is in view, straight at the middle of the target. */
    angle_t angle = vector_to_angle(target->x - mo->x, target->y - mo->y);
    fixed_t slope;
    if (!aim(mo, angle, MISSILERANGE, &slope)) {
        fixed_t dist = approx_distance(target->x - mo->x, target->y - mo->y);
        fixed_t dz = target->z + target->height / 2 - (mo->z + SHOOTHEIGHT);
        slope = dist > FRACUNIT ? fixed_div(dz, dist) : 0;
    }
    shoot(mo, angle + spread(20), slope, MISSILERANGE, damage, "puff");
}

static void fire_weapon(player_t *pl)
{
    if (split_is_local(pl) && pl->stats.readyweapon != WP_MELEE)
        ach_level_note(ACHF_SHOT);
    mobj_t *mo = pl->mo;
    /* The gun kicks in the hand: heavy motor, light motor, milliseconds. */
    static const short kick[NUMWEAPONS][3] = {
        [WP_PISTOL] = { 0, 40, 80 },    [WP_SHOTGUN] = { 75, 50, 180 },
        [WP_SMG] = { 0, 35, 60 },       [WP_LAUNCHER] = { 60, 20, 150 },
        [WP_PLASMA] = { 15, 30, 70 },
    };
    const short *k = kick[pl->stats.readyweapon];
    if (k[2])
        split_rumble(pl, k[0], k[1], k[2]);
    const weaponinfo_t *wi = &weaponinfo[pl->stats.readyweapon];
    switch (pl->stats.readyweapon) {
    case WP_MELEE: {
        int damage = (p_random() % wi->dice + 1) * wi->damage;
        if (pl->berserktics > 0)
            damage *= 2; /* the berserker cuts twice as deep */
        int r = shoot(mo, mo->angle + spread(16), aim_slope(mo, mo->angle, MELEERANGE), MELEERANGE,
                      damage, "spark");
        sound_start(mo, r > 0 ? SFX_KNIFE_HIT : r == 0 ? SFX_KNIFE_WALL : SFX_KNIFE_SWING);
        break;
    }
    case WP_PISTOL:
    case WP_SMG: {
        /* Accurate when tapped, wandering when the trigger is held. */
        fixed_t aim = aim_slope(mo, mo->angle, MISSILERANGE);
        shoot(mo, mo->angle + (pl->attacktics > 8 ? spread(17) : 0), aim + spread(3),
              MISSILERANGE, wi->damage * (p_random() % wi->dice + 1), "puff");
        sound_start(mo, pl->stats.readyweapon == WP_SMG ? SFX_SMG : SFX_PISTOL);
        p_fx_casing(mo, false, 1);
        p_noise_alert(mo);
        break;
    }
    case WP_LAUNCHER: {
        /* Thrown on a Quake arc, tilted towards whatever auto-aim finds,
           or else where the player looks. */
        fixed_t slope = aim_slope(mo, mo->angle, MISSILERANGE);
        p_spawn_grenade(mo, mo->angle, slope);
        sound_start(mo, SFX_GLAUNCHER);
        p_noise_alert(mo);
        break;
    }
    case WP_PLASMA: {
        /* Fast bolts that burst in a small blast where they hit. */
        fixed_t slope = aim_slope(mo, mo->angle, MISSILERANGE);
        p_spawn_player_missile(mo, mo->angle, slope, p_find_mobjinfo("plasmabolt"),
                               wi->damage * (p_random() % wi->dice + 1));
        sound_start(mo, SFX_PLASMA);
        p_noise_alert(mo);
        break;
    }
    case WP_SHOTGUN: {
        fixed_t aim = aim_slope(mo, mo->angle, MISSILERANGE);
        pellets = true;
        for (int i = 0; i < wi->pellets; i++) {
            no_puff = settings.marks <= MARKS_LOW && i % 4 != 0; /* three in ten */
            shoot(mo, mo->angle + spread(18), aim + spread(4), MISSILERANGE,
                  wi->damage * (p_random() % wi->dice + 1), "puff");
        }
        no_puff = pellets = false;
        sound_start(mo, SFX_SHOTGUN);
        p_fx_casing(mo, true, 2);
        p_noise_alert(mo);
        break;
    }
    default:
        break;
    }
}

void p_fire_weapon(player_t *pl)
{
    /* A guest fires at what it saw, which was a little while ago: things go back there for the shot. */
    bool lag = p_rules.net && p_rules.antilag && pl->lag_tics > 0;
    if (lag)
        al_rewind(pl->mo, pl->lag_tics);
    fire_weapon(pl);
    if (lag)
        al_restore();
}
