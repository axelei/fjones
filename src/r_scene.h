#ifndef FJ_R_SCENE_H
#define FJ_R_SCENE_H

/* What the level looks like, whoever draws it: the rules the software
   renderer and the hardware ones (platform/gpu.c, platform/hw_scene.c) must
   agree on. Drawing is each renderer's own business. */

#include "level.h"
#include "marks.h"
#include "render.h"

/* The sector seen through a seg: NULL for a solid wall, and for a wall that
   only looks like one (from both sides). */
static inline sector_t *r_wall_back(const seg_t *sg)
{
    return sg->backsector && sg->linedef->special == SPECIAL_ILLUSORY ? NULL : sg->backsector;
}

/* How solid the hardware renderers draw shallow water, of 255. */
#define WATER_ALPHA 150

/* Shallow water is drawn as a floor at its surface, while the eye is above
   it: raise the floors before a frame, and put them back after it. */
void r_water_raise(fixed_t eye);
void r_water_restore(void);

/* The real floor, under any water. Only between those two calls. */
static inline fixed_t r_real_floor(const sector_t *s)
{
    return s->water != NO_WATER ? s->bed : s->floorheight;
}

/* False if the mark is not to be drawn on its wall: blood turned off, or the
   wall under it has moved since it was made. Between the water calls. */
static inline bool r_mark_shown(const mark_t *m)
{
    if (r_hide_blood && MARK_IS_BLOOD(m->pic))
        return false;
    return r_real_floor(m->sector) == m->heights[0] && m->sector->ceilingheight == m->heights[1] &&
           (!m->other || (r_real_floor(m->other) == m->heights[2] &&
                          m->other->ceilingheight == m->heights[3]));
}

/* How high a decal's centre is now, on a side of `front`: above its floor, unless
   the wall it is on has moved, which it then has gone with. */
static inline fixed_t r_decal_z(const decal_t *d, const sector_t *front)
{
    if (d->rides) {
        const fixed_t now = d->on_ceiling ? d->rides->ceilingheight : r_real_floor(d->rides);
        if (now != d->ride_from)
            return d->ride_at + now - d->ride_from;
    }
    return r_real_floor(front) + d->z;
}

/* The picture a decal shows now, or -1 if it is not to be drawn. */
static inline int r_decal_pic(const decal_t *d)
{
    if (d->blood && r_hide_blood)
        return -1;
    return d->onpic >= 0 && d->line->switchtics != 0 ? d->onpic : d->pic;
}

/* Is a thing drawn, by where its origin is from the eye, `ahead` and to a
   `side`? Not if it is nearly on top of it, or far out of view for how near it
   is: a picture standing there would cover the screen. (r_things.c does the
   same in fixed point.) */
static inline bool r_thing_in_view(float ahead, float side)
{
    return ahead >= 4.0f && side <= 4.0f * ahead && side >= -4.0f * ahead;
}

/* --- for the hardware renderers, which draw walls and floors as polygons --- */

/* A piece of wall between two heights; the texture's top edge is at tex_top
   (pegging, row offset and sliding included). */
typedef struct {
    int texture;
    fixed_t bottom, top, tex_top;
} r_wallpart_t;

/* The textured parts of a seg's side: the middle of a solid wall, or the upper
   and lower parts of an opening. Returns how many. */
int r_wall_parts(const seg_t *sg, r_wallpart_t part[2]);

/* The texture column at the seg's first end. */
fixed_t r_wall_u(const seg_t *sg);

/* Where a grate `height` tall goes in the seg's opening; false if there is no
   opening. */
bool r_wall_grate(const seg_t *sg, int height, int piece, fixed_t *bottom, fixed_t *top, fixed_t *tex_top);

/* The decals and marks of a seg's side: each picture, the column of the side
   where it starts, and the height of its middle. Between the water calls. */
void r_for_each_sticker(const seg_t *sg, void (*fn)(int sprite, int left, fixed_t middle, void *user),
                        void *user);

/* The floor of each subsector as a convex polygon of at most 64 corners,
   found from the BSP's cuts and then the segs' own lines. The nodes' boxes,
   which hold only the walls, are grown to hold these too: the walk of what can
   be seen would otherwise leave out a floor whose walls are all off screen. */
typedef struct {
    float x, y;
} r_point_t;
void r_floor_polys(void (*store)(int subsector, const r_point_t *p, int n));

#endif
