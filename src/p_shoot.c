/*
 * Shots: a hitscan trace from the gun along a line, against walls, floors,
 * ceilings and solid things, and what each weapon fires along it. Where a
 * bullet or pellet hits, a puff of smoke appears; the knife only reaches
 * MELEERANGE and strikes a spark.
 *
 * The maps are small, so the trace tests every line and thing, like the
 * collision code. Positions are taken down to 1/256 unit so the cross
 * products fit in 64 bits.
 */

#include "play.h"

#include <stdint.h>
#include <stdlib.h>

#define SHOOTHEIGHT (36 * FRACUNIT) /* gun height above the shooter's feet */
#define PULLBACK    (4 * FRACUNIT)  /* effects sit this far in front of a surface */
#define PELLETS     10              /* shotgun pellets per shot */

typedef struct {
    fixed_t frac;        /* 0..FRACUNIT along the trace */
    const line_t *line;  /* the line crossed, or NULL ... */
    const mobj_t *thing; /* ... the thing hit */
} intercept_t;

static intercept_t *intercepts;
static int maxintercepts;

static bool add_intercept(fixed_t frac, const line_t *line, const mobj_t *thing, int *n)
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

/* Distance along the trace at which height z0 + slope * d reaches h. */
static fixed_t plane_distance(fixed_t h, fixed_t z0, fixed_t slope, fixed_t fallback)
{
    if (slope == 0)
        return fallback; /* level: only a moving floor can be in the way */
    return (fixed_t)(((int64_t)(h - z0) << FRACBITS) / slope);
}

hit_t p_trace_shot(const mobj_t *shooter, angle_t angle, fixed_t slope, fixed_t range,
                   fixed_t *hx, fixed_t *hy, fixed_t *hz)
{
    unsigned fine = angle >> ANGLETOFINESHIFT;
    fixed_t cosine = finecosine[fine], sine = finesine[fine];
    fixed_t x0 = shooter->x, y0 = shooter->y, z0 = shooter->z + SHOOTHEIGHT;

    /* The trace and the lines in 1/256 units: values fit in 32 bits, and
       their products (32x32 -> 64, a single multiply) in 64. */
    int32_t px = x0 >> 8, py = y0 >> 8;
    int32_t dx = fixed_mul(range, cosine) >> 8;
    int32_t dy = fixed_mul(range, sine) >> 8;
    int32_t len = range >> 8;
    int n = 0;

    /* Box around the trace: most lines are rejected with a few compares. */
    fixed_t x1 = x0 + fixed_mul(range, cosine), y1 = y0 + fixed_mul(range, sine);
    fixed_t left = x0 < x1 ? x0 : x1, right = x0 < x1 ? x1 : x0;
    fixed_t bottom = y0 < y1 ? y0 : y1, top = y0 < y1 ? y1 : y0;
    /* The trace in whole units, for a quick 32-bit side test. Rounding
       errs by less than `margin`, so only clear cases are rejected. */
    int32_t ix = x0 >> FRACBITS, iy = y0 >> FRACBITS;
    int32_t idx = (x1 >> FRACBITS) - ix, idy = (y1 >> FRACBITS) - iy;
    int32_t margin = 2 * (abs(idx) + abs(idy)) + 2;

    for (int i = 0; i < numlines; i++) {
        const line_t *ld = &lines[i];
        if (ld->bbox[BOXRIGHT] < left || ld->bbox[BOXLEFT] > right ||
            ld->bbox[BOXTOP] < bottom || ld->bbox[BOXBOTTOM] > top)
            continue;
        int32_t s1 = ((ld->v1->x >> FRACBITS) - ix) * idy - ((ld->v1->y >> FRACBITS) - iy) * idx;
        int32_t s2 = ((ld->v2->x >> FRACBITS) - ix) * idy - ((ld->v2->y >> FRACBITS) - iy) * idx;
        if ((s1 > margin && s2 > margin) || (s1 < -margin && s2 < -margin))
            continue; /* both ends on the same side of the trace */
        int32_t lx = ld->dx >> 8, ly = ld->dy >> 8;
        int64_t den = (int64_t)dx * ly - (int64_t)dy * lx;
        if (den == 0)
            continue; /* parallel */
        int32_t ax = (ld->v1->x >> 8) - px, ay = (ld->v1->y >> 8) - py;
        int64_t t = (int64_t)ax * ly - (int64_t)ay * lx; /* along the trace */
        int64_t u = (int64_t)ax * dy - (int64_t)ay * dx; /* along the line */
        if (den < 0) {
            den = -den;
            t = -t;
            u = -u;
        }
        if (t <= 0 || t > den || u < 0 || u > den)
            continue;
        if (!add_intercept(ratio(t, den), ld, NULL, &n))
            return HIT_NONE;
    }

    for (const mobj_t *mo = mobjs; mo; mo = mo->next) {
        if (mo == shooter || !(mo->flags & MF_SOLID) ||
            mo->x + mo->radius < left || mo->x - mo->radius > right ||
            mo->y + mo->radius < bottom || mo->y - mo->radius > top)
            continue;
        /* Without dividing (slow on a 486): the centre is ahead within
           range and no further than the radius off the trace. */
        int32_t cx = (mo->x >> 8) - px, cy = (mo->y >> 8) - py;
        int32_t r = mo->radius >> 8;
        int64_t dot = (int64_t)cx * dx + (int64_t)cy * dy;
        int64_t cross = (int64_t)cx * dy - (int64_t)cy * dx;
        int64_t lensq = (int64_t)len * len;
        if (dot <= 0 || dot > lensq || llabs(cross) > (int64_t)r * len)
            continue;
        /* Hit the front of the thing: radius r before its centre, which
           is dot / len along. */
        fixed_t centre = ratio(dot, lensq), radius = ratio(r, len);
        if (!add_intercept(centre > radius ? centre - radius : 0, NULL, mo, &n))
            return HIT_NONE;
    }

    qsort(intercepts, n, sizeof *intercepts, compare_intercepts);

    const sector_t *sec = shooter->subsector->sector;
    hit_t hit = HIT_NONE;
    fixed_t dist = 0;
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
            }
            continue;
        }
        const line_t *ld = in->line;
        dist = d;
        if (!ld->backsector) {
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
    fixed_t back = hit == HIT_FLOOR || hit == HIT_CEILING ? 0 : PULLBACK;
    dist = dist > back ? dist - back : 0;
    *hx = x0 + fixed_mul(dist, cosine);
    *hy = y0 + fixed_mul(dist, sine);
    *hz = hit == HIT_FLOOR ? sec->floorheight
        : hit == HIT_CEILING ? sec->ceilingheight
        : z0 + fixed_mul(slope, dist);
    return hit;
}

/* A random offset of up to 255 << shift, more often small than large. */
static int spread(int shift)
{
    return (p_random() - p_random()) * (1 << shift);
}

static void shoot(const mobj_t *shooter, angle_t angle, fixed_t slope, fixed_t range,
                  const char *effect)
{
    fixed_t x, y, z;
    hit_t hit = p_trace_shot(shooter, angle, slope, range, &x, &y, &z);
    if (hit == HIT_NONE || hit == HIT_SKY)
        return;
    p_spawn_effect(x, y, z, p_find_mobjinfo(effect));
}

void p_fire_weapon(player_t *pl)
{
    const mobj_t *mo = pl->mo;
    switch (pl->stats.readyweapon) {
    case WP_MELEE:
        shoot(mo, mo->angle + spread(16), 0, MELEERANGE, "spark");
        break;
    case WP_PISTOL:
        /* Accurate when tapped, wandering when the trigger is held. */
        shoot(mo, mo->angle + (pl->attacktics > 8 ? spread(17) : 0), spread(3),
              MISSILERANGE, "puff");
        break;
    case WP_SHOTGUN:
        for (int i = 0; i < PELLETS; i++)
            shoot(mo, mo->angle + spread(18), spread(4), MISSILERANGE, "puff");
        break;
    default:
        break;
    }
}
