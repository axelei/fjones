/*
 * Marks on floors (see marks.h). They are painted over each row of floor
 * just after it is drawn: the row is at one depth, so a mark covers a run
 * of its columns, and anything that hides the floor hides the mark too.
 */

#include "r_local.h"

#include "marks.h"

#include <stdlib.h>

#define NOTHING 0xFFFF /* a see-through pixel */

/* The pictures unpacked into squares, which can be read at any point. */
typedef struct {
    int size;
    uint16_t *pixels;
} square_t;
static square_t squares[NUM_MARK_PICS];

/* A mark that may be on screen this frame. */
typedef struct {
    fixed_t height;
    fixed_t depth, side; /* its centre from the eye: ahead, and to the right */
    fixed_t radius;      /* of a circle round its square */
    fixed_t u, v;        /* the corner of its square, in flat coordinates */
    const square_t *square;
} flatmark_t;
static flatmark_t seen[NUM_MARK_SLOTS];
static int numseen;
static const flatmark_t *onplane[NUM_MARK_SLOTS];
static int numonplane;

static const square_t *unpack(const mark_t *m)
{
    square_t *s = &squares[m->pic];
    if (s->pixels)
        return s;
    const sprite_t *spr = r_sprite(m->sprite);
    int size = spr->width > spr->height ? spr->width : spr->height;
    s->pixels = malloc(sizeof *s->pixels * (size_t)size * (size_t)size);
    if (!s->pixels)
        return NULL;
    s->size = size;
    for (int i = 0; i < size * size; i++)
        s->pixels[i] = NOTHING;
    for (int x = 0; x < spr->width; x++)
        for (const uint8_t *post = spr->columns[x]; *post != 0xFF; post += post[1] + 2)
            for (int y = 0; y < post[1] && post[0] + y < size; y++)
                s->pixels[(post[0] + y) * size + x] = post[2 + y];
    return s;
}

void r_find_floor_marks(void)
{
    numseen = 0;
    for (int i = 0; i < NUM_MARK_SLOTS; i++) {
        const mark_t *m = &marks[i];
        if (!m->used || m->side || m->sector->floorheight >= viewz ||
            (r_hide_blood && MARK_IS_BLOOD(m->pic)))
            continue;
        const square_t *s = unpack(m);
        if (!s)
            continue;
        fixed_t radius = s->size * (FRACUNIT * 3 / 4);
        fixed_t dx = m->x - viewx, dy = m->y - viewy;
        fixed_t depth = fixed_mul(dx, viewcos) + fixed_mul(dy, viewsin);
        fixed_t side = fixed_mul(dx, viewsin) - fixed_mul(dy, viewcos);
        /* Behind, far off to a side, or too far to be more than a dot. */
        if (depth + radius < MINZ || depth > (i < MAX_MARKS ? 2048 : 512) * FRACUNIT ||
            abs(side) / 2 > depth + radius)
            continue;
        flatmark_t *f = &seen[numseen++];
        f->height = m->sector->floorheight;
        f->depth = depth;
        f->side = side;
        f->radius = radius;
        f->u = m->x - s->size * (FRACUNIT / 2);
        f->v = -m->y - s->size * (FRACUNIT / 2);
        f->square = s;
    }
}

bool r_plane_marks(fixed_t height)
{
    numonplane = 0;
    for (int i = 0; i < numseen; i++)
        if (seen[i].height == height)
            onplane[numonplane++] = &seen[i];
    return numonplane > 0;
}

void r_draw_floor_marks(fixed_t distance)
{
    for (int i = 0; i < numonplane; i++) {
        const flatmark_t *f = onplane[i];
        if (distance < MINZ || abs(distance - f->depth) > f->radius)
            continue;
        fixed_t scale = fixed_div(projection, distance); /* columns per unit */
        int x1 = centerx + (fixed_mul(f->side - f->radius, scale) >> FRACBITS) - 1;
        int x2 = centerx + (fixed_mul(f->side + f->radius, scale) >> FRACBITS) + 1;
        if (x1 < ds_x1)
            x1 = ds_x1;
        if (x2 > ds_x2)
            x2 = ds_x2;
        if (x1 > x2)
            continue;
        int size = f->square->size;
        const uint16_t *pixels = f->square->pixels;
        fixed_t u = ds_xfrac + ds_xstep * (x1 - ds_x1) - f->u;
        fixed_t v = ds_yfrac + ds_ystep * (x1 - ds_x1) - f->v;
        for (int x = x1; x <= x2; x++, u += ds_xstep, v += ds_ystep) {
            unsigned column = (unsigned)(u >> FRACBITS), row = (unsigned)(v >> FRACBITS);
            if (column >= (unsigned)size || row >= (unsigned)size)
                continue;
            uint16_t p = pixels[row * size + column];
            if (p == NOTHING)
                continue;
            uint8_t *dest = ylookup[ds_y] + columnofs[x];
            uint8_t c = ds_colormap[p];
            for (int k = 0; k < 1 << detailshift; k++)
                dest[k] = c;
        }
    }
}
