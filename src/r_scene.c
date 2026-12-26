/* See r_scene.h. */

#include "r_scene.h"

#include <string.h>

#include "r_local.h"

void r_water_raise(fixed_t eye)
{
    for (int i = 0; i < numsectors; i++) {
        sector_t *s = &sectors[i];
        if (s->water == NO_WATER)
            continue;
        s->bed = s->floorheight;
        s->floorheight = sector_seen_floor(s, eye);
    }
}

void r_water_restore(void)
{
    for (int i = 0; i < numsectors; i++)
        if (sectors[i].water != NO_WATER)
            sectors[i].floorheight = sectors[i].bed;
}

int r_wall_parts(const seg_t *sg, r_wallpart_t part[2])
{
    const side_t *sd = sg->sidedef;
    const line_t *ld = sg->linedef;
    const sector_t *fs = sg->frontsector, *bs = r_wall_back(sg);
    if (!sd || !fs)
        return 0;
    const int count = r_texture_count();
    const fixed_t shift = sd->rowoffset + r_scroll_offset(sd->scrolly);
    const fixed_t fc = fs->ceilingheight, ff = fs->floorheight;
    int n = 0;
    if (!bs) {
        const int t = sd->midtexture;
        if (t >= 0 && t < count) {
            const fixed_t top = (ld->flags & ML_DONTPEGBOTTOM) ? ff + textures[t].height * FRACUNIT : fc;
            part[n++] = (r_wallpart_t){ t, ff, fc, top + shift };
        }
        return n;
    }
    const fixed_t bc = bs->ceilingheight, bf = bs->floorheight;
    const bool both_sky = fs->ceilingpic == FLAT_SKY && bs->ceilingpic == FLAT_SKY;
    if (bc < fc && !both_sky && sd->toptexture >= 0 && sd->toptexture < count) {
        const int t = sd->toptexture;
        const fixed_t top = (ld->flags & ML_DONTPEGTOP) ? fc : bc + textures[t].height * FRACUNIT;
        part[n++] = (r_wallpart_t){ t, bc, fc, top + shift };
    }
    if (bf > ff && sd->bottomtexture >= 0 && sd->bottomtexture < count) {
        const fixed_t top = (ld->flags & ML_DONTPEGBOTTOM) ? fc : bf;
        part[n++] = (r_wallpart_t){ sd->bottomtexture, ff, bf, top + shift };
    }
    return n;
}

fixed_t r_wall_u(const seg_t *sg)
{
    return sg->sidedef->textureoffset + sg->offset + r_scroll_offset(sg->sidedef->scrollx);
}

bool r_wall_grate(const seg_t *sg, int height, int piece, fixed_t *bottom, fixed_t *top, fixed_t *tex_top)
{
    const sector_t *fs = sg->frontsector, *bs = r_wall_back(sg);
    if (!fs || !bs)
        return false;
    const fixed_t hi = fs->ceilingheight < bs->ceilingheight ? fs->ceilingheight : bs->ceilingheight;
    const fixed_t lo = fs->floorheight > bs->floorheight ? fs->floorheight : bs->floorheight;
    if (hi <= lo)
        return false;
    /* Hung from the lower ceiling, or standing on the higher floor if it is
       short or the line is pegged to the bottom (a fence in an open yard). */
    const fixed_t tall = height * FRACUNIT;
    const bool stands = height <= 32 || (sg->linedef->flags & ML_DONTPEGBOTTOM);
    /* Where the opening is taller than the picture, a hung one repeats down to
       the floor (piece 1, 2...), or there is a bare gap that blocks all the same. */
    if (piece > 0 && (stands || hi - piece * tall <= lo))
        return false;
    *tex_top = stands ? lo + tall : hi - piece * tall;
    *bottom = *tex_top - tall > lo ? *tex_top - tall : lo;
    *top = *tex_top < hi ? *tex_top : hi;
    return true;
}

void r_for_each_sticker(const seg_t *sg, void (*fn)(int sprite, int left, fixed_t middle, void *user),
                        void *user)
{
    const side_t *sd = sg->sidedef;
    const fixed_t floor_z = r_real_floor(sg->frontsector);
    for (int i = 0; i < sd->numdecals; i++) {
        const decal_t *d = &sd->decals[i];
        const int pic = r_decal_pic(d);
        if (pic >= 0)
            fn(pic, (d->x >> FRACBITS) - r_sprite(pic)->width / 2, r_decal_z(d, sg->frontsector), user);
    }
    for (const mark_t *m = sd->marks; m; m = m->next)
        if (r_mark_shown(m))
            fn(m->sprite, m->left, floor_z + m->y, user);
}

/* --- subsector floors --------------------------------------------------------- */

/* Clips a polygon to the half plane where side * cross(d, p - o) >= 0. */
static int clip_poly(const r_point_t *in, int n, r_point_t *out, float ox, float oy, float dx, float dy, int side)
{
    int m = 0;
    for (int i = 0; i < n && m <= 60; i++) {
        r_point_t a = in[i], b = in[(i + 1) % n];
        float sa = (float)side * (dx * (a.y - oy) - dy * (a.x - ox));
        float sb = (float)side * (dx * (b.y - oy) - dy * (b.x - ox));
        if (sa >= 0)
            out[m++] = a;
        if ((sa >= 0) != (sb >= 0)) {
            float t = sa / (sa - sb);
            out[m++] = (r_point_t){ a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t };
        }
    }
    return m;
}

static inline float fl(fixed_t v)
{
    return (float)v / 65536.0f;
}

/* Grows a node's box (BOXTOP ...) to hold another. */
static void widen(fixed_t *box, const fixed_t *by)
{
    if (by[BOXTOP] > box[BOXTOP]) box[BOXTOP] = by[BOXTOP];
    if (by[BOXBOTTOM] < box[BOXBOTTOM]) box[BOXBOTTOM] = by[BOXBOTTOM];
    if (by[BOXLEFT] < box[BOXLEFT]) box[BOXLEFT] = by[BOXLEFT];
    if (by[BOXRIGHT] > box[BOXRIGHT]) box[BOXRIGHT] = by[BOXRIGHT];
}

/* Each node cuts the region its subtree holds in two; at a subsector the
   segs' own lines cut off what is outside the level. Single precision keeps
   the frames small: the 3DS has little stack. */
static void walk(unsigned node, const r_point_t *poly, int n, int depth,
                 void (*store)(int subsector, const r_point_t *p, int n), fixed_t *bounds)
{
    r_point_t a[64], b[64];
    if (n < 3 || depth > 200)
        return;
    if (node & NF_SUBSECTOR) {
        int ss = (int)(node & ~NF_SUBSECTOR);
        const subsector_t *s = &subsectors[ss];
        memcpy(a, poly, (size_t)n * sizeof *a);
        for (int k = 0; k < s->numlines && n >= 3; k++) {
            const seg_t *sg = &segs[s->firstline + k];
            float x1 = fl(sg->v1->x), y1 = fl(sg->v1->y);
            /* the front of a seg is its right: cross(d, p - v1) <= 0 */
            n = clip_poly(a, n, b, x1, y1, fl(sg->v2->x) - x1, fl(sg->v2->y) - y1, -1);
            memcpy(a, b, (size_t)n * sizeof *a);
        }
        if (n >= 3) {
            store(ss, a, n);
            for (int k = 0; k < n; k++) {
                const fixed_t x = (fixed_t)(a[k].x * 65536.0f), y = (fixed_t)(a[k].y * 65536.0f);
                const fixed_t corner[4] = { y, y, x, x };
                widen(bounds, corner);
            }
        }
        return;
    }
    node_t *nd = &nodes[node];
    for (int side = 0; side < 2; side++) {
        /* child 0 is the right side (cross <= 0), child 1 the left (cross >= 0) */
        int m = clip_poly(poly, n, b, fl(nd->x), fl(nd->y), fl(nd->dx), fl(nd->dy), side ? 1 : -1);
        walk(nd->children[side], b, m, depth + 1, store, nd->bbox[side]);
        widen(bounds, nd->bbox[side]);
    }
}

void r_floor_polys(void (*store)(int subsector, const r_point_t *p, int n))
{
    if (numnodes <= 0)
        return;
    float lo_x = 1e30f, lo_y = 1e30f, hi_x = -1e30f, hi_y = -1e30f;
    for (int i = 0; i < numvertices; i++) {
        float x = fl(vertices[i].x), y = fl(vertices[i].y);
        if (x < lo_x) lo_x = x;
        if (x > hi_x) hi_x = x;
        if (y < lo_y) lo_y = y;
        if (y > hi_y) hi_y = y;
    }
    r_point_t box[4] = { { lo_x - 64, lo_y - 64 }, { hi_x + 64, lo_y - 64 },
                         { hi_x + 64, hi_y + 64 }, { lo_x - 64, hi_y + 64 } };
    fixed_t whole[4] = { FIXED_MIN, FIXED_MAX, FIXED_MAX, FIXED_MIN };
    walk(level_root_node(), box, 4, 0, store, whole);
}
