/*
 * Where the marks of the fighting go (see marks.h); r_segs.c draws the ones
 * on walls, r_marks.c the ones on floors.
 */

#include "marks.h"

#include "fx.h"

#include "render.h"

#include <stdlib.h>
#include <string.h>

#define BLAST_REACH 56 /* how far from a barrel or grenade walls are scorched */
#define BURN_REACH  24
#define BLOOD_REACH 96 /* how far behind its victim blood reaches a wall */

mark_t marks[NUM_MARK_SLOTS];

static const char *const names[NUM_MARK_PICS] = {
    "mk_hole", "mk_blood1", "mk_blood2", "mk_blood3", "mk_pool", "mk_scorch", "mk_burn",
    "mk_case1", "mk_case2", "mk_shell1", "mk_shell2",
    "mk_print1", "mk_print2", "mk_print3", "mk_print4"
};
static int sprite_nums[NUM_MARK_PICS];
int p_detail_amount = MARKS_NORMAL;
static int next_mark, next_casing;

/* Its own dice: the marks must not change how the game plays. */
static int dice(int n)
{
    static uint32_t seed = 1;
    seed = seed * 1664525u + 1013904223u;
    return (int)((seed >> 16) % (uint32_t)n);
}

const char *p_init_marks(void)
{
    for (int i = 0; i < NUM_MARK_PICS; i++)
        if ((sprite_nums[i] = r_sprite_num(names[i])) < 0)
            return r_error();
    return NULL;
}

void p_forget_marks(void)
{
    memset(marks, 0, sizeof marks);
    next_mark = next_casing = 0;
}

static void unlink_mark(mark_t *m)
{
    if (!m->used || !m->side)
        return;
    for (mark_t **p = &m->side->marks; *p; p = &(*p)->next)
        if (*p == m) {
            *p = m->next;
            break;
        }
}

void p_set_marks(int new_amount)
{
    if (new_amount == p_detail_amount)
        return;
    p_detail_amount = new_amount;
    p_clear_fx(false);
    for (int i = 0; i < NUM_MARK_SLOTS; i++)
        unlink_mark(&marks[i]);
    p_forget_marks();
}

/* Empties a slot for a new mark. */
static mark_t *take(mark_t *m, int pic)
{
    unlink_mark(m);
    memset(m, 0, sizeof *m);
    m->used = true;
    m->pic = (uint8_t)pic;
    m->sprite = sprite_nums[pic];
    return m;
}

/* The next slot, emptied. NULL with marks off. */
static mark_t *new_mark(int pic)
{
    static const int limits[MARKS_COUNT] = { 0, 32, 64, MAX_MARKS };
    int limit = limits[p_detail_amount];
    if (!limit)
        return NULL;
    mark_t *m = &marks[next_mark];
    next_mark = (next_mark + 1) % limit;
    return take(m, pic);
}

/* The floor under (x, y), if it can be marked: not lava and the like, nor
   one that slides. */
static const sector_t *markable_floor(fixed_t x, fixed_t y)
{
    const sector_t *sec = point_in_subsector(x, y)->sector;
    if (sec->damage || sec->scrollx || sec->scrolly || sec->floorpic == FLAT_SKY)
        return NULL;
    return sec;
}

static void put_on_floor(mark_t *m, const sector_t *sec, fixed_t x, fixed_t y)
{
    if (!m)
        return;
    m->sector = sec;
    m->x = x;
    m->y = y;
}

void p_mark_floor(fixed_t x, fixed_t y, int pic)
{
    const sector_t *sec = p_detail_amount < MARKS_NORMAL ? NULL : markable_floor(x, y);
    if (sec)
        put_on_floor(new_mark(pic), sec, x, y);
}

/* Puts a mark on a side of a line, `along` units from the line's first
   vertex, at height z, if there is wall there. */
static void mark_side(const line_t *ld, int side, fixed_t along, fixed_t z, int pic)
{
    if (ld->special == SPECIAL_ILLUSORY || ld->sidenum[side] < 0)
        return;
    side_t *sd = &sides[ld->sidenum[side]];
    if (sd->scrollx || sd->scrolly)
        return;
    const sector_t *front = sd->sector;
    const sector_t *back = side ? ld->frontsector : ld->backsector;
    if (z < front->floorheight || z > front->ceilingheight)
        return;
    if (ld->backsector) {
        /* The wall is only below the other floor and above its ceiling. */
        if (z >= back->floorheight && z <= back->ceilingheight)
            return;
        if (z > back->ceilingheight &&
            (sd->toptexture < 0 ||
             (front->ceilingpic == FLAT_SKY && back->ceilingpic == FLAT_SKY)))
            return;
        if (z < back->floorheight && sd->bottomtexture < 0)
            return;
    } else {
        back = NULL;
    }

    fixed_t length = fixed_hypot(ld->dx, ld->dy);
    if (side)
        along = length - along; /* the back side starts at the other end */
    if (along < 0 || along > length)
        return;
    mark_t *m = new_mark(pic);
    if (!m)
        return;
    m->side = sd;
    m->sector = front;
    m->other = back;
    m->x = along;
    m->y = z - front->floorheight;
    m->width = (int16_t)r_sprite(m->sprite)->width;
    m->left = (int16_t)((m->x >> FRACBITS) - m->width / 2);
    m->heights[0] = front->floorheight;
    m->heights[1] = front->ceilingheight;
    m->heights[2] = back ? back->floorheight : 0;
    m->heights[3] = back ? back->ceilingheight : 0;
    m->next = sd->marks;
    sd->marks = m;
}

/* How far along the line, in units, the point nearest to (x, y) is. */
static fixed_t nearest_along(const line_t *ld, fixed_t x, fixed_t y)
{
    fixed_t length = fixed_hypot(ld->dx, ld->dy);
    if (length <= 0)
        return 0;
    int64_t dot = (int64_t)(x - ld->v1->x) * ld->dx + (int64_t)(y - ld->v1->y) * ld->dy;
    int64_t a = dot / length;
    return a < 0 ? 0 : a > length ? length : (fixed_t)a;
}

void p_mark_wall_hit(const line_t *ld, int side, fixed_t x, fixed_t y, fixed_t z)
{
    if (p_detail_amount != MARKS_OFF)
        mark_side(ld, side, nearest_along(ld, x, y), z, MARK_HOLE);
}

void p_mark_blast(fixed_t x, fixed_t y, fixed_t z, bool big)
{
    if (p_detail_amount == MARKS_OFF)
        return;
    int pic = big ? MARK_SCORCH : MARK_BURN;
    int reach = big ? BLAST_REACH : BURN_REACH;
    const sector_t *sec = point_in_subsector(x, y)->sector;
    if (z - sec->floorheight < reach * FRACUNIT)
        p_mark_floor(x, y, pic);

    /* The walls close by, as high up as the blast. */
    fixed_t at = z + (big ? 24 : 4) * FRACUNIT;
    int left = 3; /* at a corner, not every line around */
    lineiter_t li;
    lineiter_box(&li, x - reach * FRACUNIT, y - reach * FRACUNIT,
                 x + reach * FRACUNIT, y + reach * FRACUNIT);
    for (const line_t *ld; left && (ld = lineiter_next(&li));) {
        fixed_t along = nearest_along(ld, x, y);
        fixed_t length = fixed_hypot(ld->dx, ld->dy);
        if (length < 16 * FRACUNIT)
            continue;
        fixed_t cx = ld->v1->x + (fixed_t)((int64_t)ld->dx * along / length);
        fixed_t cy = ld->v1->y + (fixed_t)((int64_t)ld->dy * along / length);
        int64_t rx = x - cx, ry = y - cy, reach_f = (int64_t)reach * FRACUNIT;
        if (rx * rx + ry * ry > reach_f * reach_f)
            continue;
        mark_side(ld, point_on_line_side(x, y, ld), along, at, pic);
        left--;
    }
}

/* The first wall met going from (x, y) by (dx, dy) units at height z: the
   line, how far there (0..1) and how far along the line; NULL if the way is
   clear. */
static const line_t *first_wall(fixed_t x, fixed_t y, fixed_t dx, fixed_t dy, fixed_t z, fixed_t *along)
{
    const line_t *best = NULL;
    fixed_t best_t = FRACUNIT, best_along = 0;
    fixed_t x1 = x + dx, y1 = y + dy;
    lineiter_t li;
    lineiter_box(&li, x < x1 ? x : x1, y < y1 ? y : y1, x < x1 ? x1 : x, y < y1 ? y1 : y);
    for (const line_t *ld; (ld = lineiter_next(&li));) {
        fixed_t t, u; /* along the way, and along the line */
        if (!fixed_ray_line(dx, dy, ld->v1->x - x, ld->v1->y - y, ld->dx, ld->dy, &t, &u))
            continue;
        if (t < 0 || t >= best_t || u < 0 || u > FRACUNIT)
            continue;
        if (ld->backsector) {
            opening_t o = line_opening(ld);
            if (z >= o.bottom && z <= o.top)
                continue; /* goes through */
        }
        best = ld;
        best_t = t;
        best_along = fixed_mul(u, fixed_hypot(ld->dx, ld->dy));
    }
    if (along)
        *along = best_along;
    return best;
}

void p_mark_casing(fixed_t x, fixed_t y, int pic)
{
    const sector_t *sec = p_detail_amount < MARKS_HIGH ? NULL : markable_floor(x, y);
    if (!sec)
        return;
    mark_t *m = &marks[MAX_MARKS + next_casing];
    next_casing = (next_casing + 1) % MAX_CASINGS;
    put_on_floor(take(m, pic), sec, x, y);
}

bool p_in_pool(fixed_t x, fixed_t y, fixed_t z)
{
    for (int i = 0; i < MAX_MARKS; i++) {
        const mark_t *m = &marks[i];
        if (m->used && !m->side && m->pic == MARK_POOL && m->sector->floorheight == z &&
            abs(m->x - x) < 12 * FRACUNIT && abs(m->y - y) < 12 * FRACUNIT)
            return true;
    }
    return false;
}

bool p_wall_between(fixed_t x, fixed_t y, fixed_t x2, fixed_t y2, fixed_t z)
{
    return first_wall(x, y, x2 - x, y2 - y, z, NULL) != NULL;
}

void p_mark_blood(fixed_t x, fixed_t y, fixed_t z, angle_t angle)
{
    if (p_detail_amount == MARKS_OFF)
        return;
    int pic = MARK_BLOOD1 + dice(3);
    if (dice(4) == 0)
        p_mark_floor(x + (dice(49) - 24) * FRACUNIT, y + (dice(49) - 24) * FRACUNIT, pic);
    if (dice(4) != 0)
        return;

    /* The nearest wall the blood reaches, carrying on the way the shot was
       going and dropping a little. */
    fixed_t dx = finecosine[angle >> ANGLETOFINESHIFT] * BLOOD_REACH;
    fixed_t dy = finesine[angle >> ANGLETOFINESHIFT] * BLOOD_REACH;
    fixed_t at = z - dice(16) * FRACUNIT;
    fixed_t along;
    const line_t *best = first_wall(x, y, dx, dy, at, &along);
    if (best)
        mark_side(best, point_on_line_side(x, y, best), along, at, pic);
}
