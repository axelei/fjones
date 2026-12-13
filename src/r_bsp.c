/*
 * BSP traversal. Subsectors are visited nearest first; each wall segment is
 * clipped against the screen columns already covered by solid walls, so no
 * wall pixel is drawn twice and hidden parts of the map are skipped.
 */

#include "r_local.h"

#include <stdlib.h>

drawseg_t drawsegs[MAXDRAWSEGS], *ds_p;
seg_t *curline;
void (*r_hw_subsector)(int num);
void (*r_hw_seg)(const seg_t *seg);
sector_t *frontsector, *backsector;

/* Column ranges fully occluded by solid walls, sorted, with sentinels. */
typedef struct {
    int first, last;
} cliprange_t;

/* At most one range per two columns, plus the sentinels. */
static VIEW_TABLE(cliprange_t, solidsegs, R_MAX_W / 2 + 4);
static cliprange_t *newend;

bool r_bsp_resize(int w)
{
    return TABLE_SIZE(solidsegs, w / 2 + 4);
}

void r_clear_draw_segs(void)
{
    ds_p = drawsegs;
}

void r_clear_clip_segs(void)
{
    solidsegs[0].first = -0x7fffffff;
    solidsegs[0].last = -1;
    solidsegs[1].first = viewwidth;
    solidsegs[1].last = 0x7fffffff;
    newend = solidsegs + 2;
}

/* Draws the visible parts of a solid wall and marks its columns occluded. */
static void clip_solid_wall_segment(int first, int last)
{
    cliprange_t *start = solidsegs, *next;
    while (start->last < first - 1)
        start++;

    if (first < start->first) {
        if (last < start->first - 1) {
            /* Entirely visible: insert a new clip range before start. */
            r_store_wall_range(first, last);
            next = newend;
            newend++;
            while (next != start) {
                *next = *(next - 1);
                next--;
            }
            next->first = first;
            next->last = last;
            return;
        }
        r_store_wall_range(first, start->first - 1);
        start->first = first;
    }
    if (last <= start->last)
        return;

    next = start;
    while (last >= (next + 1)->first - 1) {
        r_store_wall_range(next->last + 1, (next + 1)->first - 1);
        next++;
        if (last <= next->last) {
            start->last = next->last;
            goto crunch;
        }
    }
    r_store_wall_range(next->last + 1, last);
    start->last = last;

crunch:
    /* Remove the ranges merged into start. */
    if (next == start)
        return;
    while (next++ != newend)
        *++start = *next;
    newend = start + 1;
}

/* Draws the visible parts of a wall that can be seen past (a window or
   step); occlusion is unchanged. */
static void clip_pass_wall_segment(int first, int last)
{
    cliprange_t *start = solidsegs;
    while (start->last < first - 1)
        start++;

    if (first < start->first) {
        if (last < start->first - 1) {
            r_store_wall_range(first, last);
            return;
        }
        r_store_wall_range(first, start->first - 1);
    }
    if (last <= start->last)
        return;

    while (last >= (start + 1)->first - 1) {
        r_store_wall_range(start->last + 1, (start + 1)->first - 1);
        start++;
        if (last <= start->last)
            return;
    }
    r_store_wall_range(start->last + 1, last);
}

static void add_line(seg_t *line)
{
    curline = line;

    angle_t angle1 = r_point_to_angle(line->v1->x, line->v1->y);
    angle_t angle2 = r_point_to_angle(line->v2->x, line->v2->y);

    /* Back side, or edge on: not visible. */
    angle_t span = angle1 - angle2;
    if (span >= ANG180)
        return;

    rw_angle1 = angle1;
    angle1 -= viewangle;
    angle2 -= viewangle;

    /* Clip to the field of view. */
    angle_t tspan = angle1 + clipangle;
    if (tspan > 2 * clipangle) {
        tspan -= 2 * clipangle;
        if (tspan >= span)
            return;
        angle1 = clipangle;
    }
    tspan = clipangle - angle2;
    if (tspan > 2 * clipangle) {
        tspan -= 2 * clipangle;
        if (tspan >= span)
            return;
        angle2 = 0u - clipangle;
    }

    int x1 = viewangletox[(angle1 + ANG90) >> ANGLETOFINESHIFT];
    int x2 = viewangletox[(angle2 + ANG90) >> ANGLETOFINESHIFT];
    if (x1 == x2)
        return;

    backsector = line->backsector;
    if (backsector && line->linedef->special == SPECIAL_ILLUSORY)
        backsector = NULL; /* looks like a wall, from both sides */
    if (!backsector) {
        clip_solid_wall_segment(x1, x2 - 1);
        return;
    }
    /* Closed door. */
    if (backsector->ceilingheight <= frontsector->floorheight ||
        backsector->floorheight >= frontsector->ceilingheight) {
        clip_solid_wall_segment(x1, x2 - 1);
        return;
    }
    /* Window or step. */
    if (backsector->ceilingheight != frontsector->ceilingheight ||
        backsector->floorheight != frontsector->floorheight) {
        clip_pass_wall_segment(x1, x2 - 1);
        return;
    }
    /* Same heights: only draw if the planes differ in look. */
    if (backsector->ceilingpic == frontsector->ceilingpic &&
        backsector->floorpic == frontsector->floorpic &&
        sector_light(backsector) == sector_light(frontsector) &&
        line->sidedef->midtexture < 0 && line->sidedef->maskedpic < 0)
        return;
    clip_pass_wall_segment(x1, x2 - 1);
}

/* Is any part of the bounding box potentially visible? */
static bool check_bbox(const fixed_t *bspcoord)
{
    static const int checkcoord[12][4] = {
        { 3, 0, 2, 1 }, { 3, 0, 2, 0 }, { 3, 1, 2, 0 }, { 0, 0, 0, 0 },
        { 2, 0, 2, 1 }, { 0, 0, 0, 0 }, { 3, 1, 3, 0 }, { 0, 0, 0, 0 },
        { 2, 0, 3, 1 }, { 2, 1, 3, 1 }, { 2, 1, 3, 0 }, { 0, 0, 0, 0 }
    };

    int boxx = viewx <= bspcoord[BOXLEFT] ? 0 : viewx < bspcoord[BOXRIGHT] ? 1 : 2;
    int boxy = viewy >= bspcoord[BOXTOP] ? 0 : viewy > bspcoord[BOXBOTTOM] ? 1 : 2;
    int boxpos = (boxy << 2) + boxx;
    if (boxpos == 5)
        return true;

    fixed_t x1 = bspcoord[checkcoord[boxpos][0]];
    fixed_t y1 = bspcoord[checkcoord[boxpos][1]];
    fixed_t x2 = bspcoord[checkcoord[boxpos][2]];
    fixed_t y2 = bspcoord[checkcoord[boxpos][3]];

    angle_t angle1 = r_point_to_angle(x1, y1) - viewangle;
    angle_t angle2 = r_point_to_angle(x2, y2) - viewangle;
    angle_t span = angle1 - angle2;
    if (span >= ANG180)
        return true;

    angle_t tspan = angle1 + clipangle;
    if (tspan > 2 * clipangle) {
        tspan -= 2 * clipangle;
        if (tspan >= span)
            return false;
        angle1 = clipangle;
    }
    tspan = clipangle - angle2;
    if (tspan > 2 * clipangle) {
        tspan -= 2 * clipangle;
        if (tspan >= span)
            return false;
        angle2 = 0u - clipangle;
    }

    int sx1 = viewangletox[(angle1 + ANG90) >> ANGLETOFINESHIFT];
    int sx2 = viewangletox[(angle2 + ANG90) >> ANGLETOFINESHIFT];
    if (sx1 == sx2)
        return false;
    sx2--;

    const cliprange_t *start = solidsegs;
    while (start->last < sx2)
        start++;
    return !(sx1 >= start->first && sx2 <= start->last);
}

static void render_subsector(int num)
{
    subsector_t *sub = &subsectors[num];
    frontsector = sub->sector;

    if (r_hw_subsector) {
        r_hw_subsector(num);
        for (int i = 0; i < sub->numlines; i++)
            add_line(&segs[sub->firstline + i]);
        return;
    }

    floorplane = frontsector->floorheight < viewz
               ? r_find_plane(frontsector->floorheight, frontsector->floorpic,
                              sector_light(frontsector), r_scroll_offset(frontsector->scrollx),
                              r_scroll_offset(frontsector->scrolly))
               : NULL;
    ceilingplane = (frontsector->ceilingheight > viewz || frontsector->ceilingpic == FLAT_SKY)
                 ? r_find_plane(frontsector->ceilingheight, frontsector->ceilingpic,
                                frontsector->ceilingpic == FLAT_SKY ? frontsector->skypic + 1
                                                                    : sector_light(frontsector),
                                0, 0)
                 : NULL;

    r_add_sprites(frontsector);

    seg_t *line = &segs[sub->firstline];
    for (int i = 0; i < sub->numlines; i++)
        add_line(line++);
}

void r_render_bsp_node(unsigned bspnum)
{
    while (!(bspnum & NF_SUBSECTOR)) {
        const node_t *bsp = &nodes[bspnum];
        int side = point_on_node_side(viewx, viewy, bsp);
        /* Near side first (recursively), then the far side if visible. */
        r_render_bsp_node(bsp->children[side]);
        if (!check_bbox(bsp->bbox[side ^ 1]))
            return;
        bspnum = bsp->children[side ^ 1];
    }
    render_subsector((int)(bspnum & ~NF_SUBSECTOR));
}
