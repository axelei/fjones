/* See hw.h. Each frame the software renderer's own walk of the BSP says which
   walls and subsectors can be seen; their polygons are clipped to the view
   here and handed to the backend. Textures are made as they are first seen. */

#include "hw.h"

#ifdef FJ_HW

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "ambient.h"
#include "level.h"
#include "marks.h"
#include "play.h"
#include "r_local.h"
#include "render.h"

#define NEAR_Z  8.0f /* the player keeps farther than this from walls */
#define FAR_Z   20000.0f
#define SKY_Z   16000.0f
#define PIECE   128.0f /* walls are cut so that their light follows the distance */

#ifdef __DJGPP__ /* its maths library is older than these */
static inline float fminf(float a, float b)
{
    return a < b ? a : b;
}
static inline float fmaxf(float a, float b)
{
    return a > b ? a : b;
}
#endif

enum { TEX_WALL, TEX_FLAT, TEX_SPRITE, TEX_GRATE };

/* A texture as made: what (u, v) in pixels of the original is in it. */
typedef struct {
    hw_tex_t *tex;
    float su, sv;
    int w, h; /* the original's size */
    bool tried;
} entry_t;

static bool on;
static bool level_dirty = true;

static entry_t *wall_tex, *flat_tex, *grate_tex;
/* Each sprite's colour swaps, made as the sprite is first seen. */
static entry_t *sprite_tex[1024]; /* MAX_SPRITES of r_data.c */
static entry_t sky_tex, drop_tex;
static int num_wall_tex, num_flat_tex;
#define SPRITES 1024

static void flush(void);

/* A texture the backend has dropped is forgotten, to be made again. */
static void check(entry_t *e)
{
    if (e->tex && hwb_tex_lost(e->tex)) {
        hwb_tex_free(e->tex);
        e->tex = NULL;
        e->tried = false;
    }
}

/* --- textures --------------------------------------------------------------------------- */

static int pot(int n, int limit)
{
    int p = 16; /* the least all of them take */
    while (p < n && p < limit)
        p *= 2;
    return p;
}

/* From w x h indices, row by row. A sprite is put at the top left of a
   larger see-through one (drawn smaller if too large for the machine); what
   repeats is stretched to the next size that does. */
static void make_entry(entry_t *e, const uint8_t *src, int w, int h, int kind)
{
    int pw = pot(w, hwb_max_tex), ph = pot(h, hwb_max_tex);
    bool pad = kind == TEX_SPRITE && w <= pw && h <= ph;
    const bool big = (size_t)pw * (size_t)ph > HW_PIXELS; /* a backend that takes more */
    uint8_t *px = big ? malloc((size_t)pw * (size_t)ph) : hw_scratch();
    e->w = w;
    e->h = h;
    if (!px)
        return;
    if (pad) {
        memset(px, 0xFF, (size_t)pw * (size_t)ph);
        for (int y = 0; y < h; y++)
            memcpy(px + (size_t)y * (size_t)pw, src + (size_t)y * (size_t)w, (size_t)w);
        e->su = 1.0f / (float)pw;
        e->sv = 1.0f / (float)ph;
    } else {
        for (int y = 0; y < ph; y++)
            for (int x = 0; x < pw; x++)
                px[(size_t)y * (size_t)pw + (size_t)x] = src[(size_t)(y * h / ph) * (size_t)w + (size_t)(x * w / pw)];
        e->su = 1.0f / (float)w;
        e->sv = 1.0f / (float)h;
    }
    flush(); /* a new texture may take the place of one waiting to be drawn */
    e->tex = hwb_tex_new(px, pw, ph, gfx_base_palette, kind != TEX_SPRITE);
    if (big)
        free(px);
}

/* 0xFF is taken to mean see-through: a pixel that is that colour gets its
   nearest neighbour in the palette instead. */
static uint8_t opaque(uint8_t i)
{
    static int stand_in = -1;
    if (i != 0xFF)
        return i;
    if (stand_in < 0) {
        long best = -1;
        const gfx_color c = gfx_base_palette[0xFF];
        for (int k = 0; k < 255; k++) {
            long r = gfx_base_palette[k].r - c.r, g = gfx_base_palette[k].g - c.g, b = gfx_base_palette[k].b - c.b;
            long d = 2 * r * r + 4 * g * g + 3 * b * b;
            if (best < 0 || d < best) {
                best = d;
                stand_in = k;
            }
        }
    }
    return (uint8_t)stand_in;
}

static const entry_t *texture_entry(const texture_t *t, entry_t *e)
{
    check(e);
    if (!e->tried) {
        e->tried = true;
        const int w = t->width, h = t->height, pw = pot(w, hwb_max_tex), ph = pot(h, hwb_max_tex);
        const bool big = (size_t)pw * (size_t)ph > HW_PIXELS;
        uint8_t *px = big ? malloc((size_t)pw * (size_t)ph) : hw_scratch();
        e->w = w;
        e->h = h;
        if (px) { /* stretched to a size that repeats, straight from its columns */
            for (int y = 0; y < ph; y++)
                for (int x = 0; x < pw; x++)
                    px[y * pw + x] = opaque(t->pixels[(x * w / pw) * h + y * h / ph]);
            e->su = 1.0f / (float)w;
            e->sv = 1.0f / (float)h;
            flush();
            e->tex = hwb_tex_new(px, pw, ph, gfx_base_palette, true);
            if (big)
                free(px);
        }
    }
    return e->tex ? e : NULL;
}

static const entry_t *wall_entry(int num)
{
    return num >= 0 && num < num_wall_tex ? texture_entry(&textures[num], &wall_tex[num]) : NULL;
}

static const entry_t *flat_entry(int num)
{
    if (num < 0 || num >= num_flat_tex)
        return NULL;
    entry_t *e = &flat_tex[num];
    check(e);
    if (!e->tried) {
        e->tried = true;
        uint8_t *px = hw_scratch() + HW_PIXELS;
        const uint8_t *f = r_flat_pixels(num);
        for (int i = 0; i < 64 * 64; i++)
            px[i] = opaque(f[i]);
        make_entry(e, px, 64, 64, TEX_FLAT);
    }
    return e->tex ? e : NULL;
}

/* A sprite (without SPR_FLIP) in a colour swap. */
static const entry_t *sprite_entry(int num, int tr, int kind)
{
    if (num < 0 || tr < 0 || tr >= NUMTRANSLATIONS || num >= SPRITES)
        return NULL;
    if (kind != TEX_GRATE && !sprite_tex[num] &&
        !(sprite_tex[num] = calloc(NUMTRANSLATIONS, sizeof **sprite_tex)))
        return NULL;
    entry_t *e = kind == TEX_GRATE ? &grate_tex[num] : &sprite_tex[num][tr];
    check(e);
    if (!e->tried) {
        e->tried = true;
        const sprite_t *spr = r_sprite(num);
        int w = spr->width, h = spr->height;
        const bool big = (size_t)w * (size_t)h > HW_SPARE;
        uint8_t *px = w <= 0 || h <= 0 ? NULL : big ? malloc((size_t)w * (size_t)h) : hw_scratch() + HW_PIXELS;
        if (px) {
            memset(px, 0xFF, (size_t)w * (size_t)h);
            for (int x = 0; x < w; x++)
                for (const uint8_t *post = spr->columns[x]; *post != 0xFF; post += post[1] + 2)
                    for (int y = 0; y < post[1]; y++) {
                        uint8_t c = post[2 + y];
                        px[(post[0] + y) * w + x] = opaque(tr > 0 ? r_translations[tr][c] : c);
                    }
            make_entry(e, px, w, h, kind);
            if (big)
                free(px);
        }
    }
    return e->tex ? e : NULL;
}

static void free_entries(entry_t *e, int n)
{
    for (int i = 0; e && i < n; i++)
        if (e[i].tex)
            hwb_tex_free(e[i].tex);
}

/* --- the level ------------------------------------------------------------------------- */

typedef struct {
    float x, y;
} pt;

static pt *poly_xy;
static int *poly_start, *poly_count, poly_total, poly_cap;
static uint32_t *sector_seen; /* the frame each was last walked */
static uint32_t frame_no;

static int *vis_sub, *vis_seg;
static int nvis_sub, nvis_seg, max_vis_sub, max_vis_seg;

static void free_level(void)
{
    free_entries(wall_tex, num_wall_tex);
    free_entries(flat_tex, num_flat_tex);
    for (int i = 0; i < SPRITES; i++) {
        free_entries(sprite_tex[i], NUMTRANSLATIONS);
        free(sprite_tex[i]);
        sprite_tex[i] = NULL;
    }
    free_entries(grate_tex, SPRITES);
    free_entries(&sky_tex, 1);
    free_entries(&drop_tex, 1);
    free(wall_tex);
    free(flat_tex);
    free(grate_tex);
    wall_tex = flat_tex = grate_tex = NULL;
    memset(&sky_tex, 0, sizeof sky_tex);
    memset(&drop_tex, 0, sizeof drop_tex);
    num_wall_tex = num_flat_tex = 0;
    free(poly_xy);
    free(poly_start);
    free(poly_count);
    free(sector_seen);
    free(vis_sub);
    free(vis_seg);
    poly_xy = NULL;
    poly_start = poly_count = NULL;
    sector_seen = NULL;
    vis_sub = vis_seg = NULL;
    poly_total = poly_cap = max_vis_sub = max_vis_seg = 0;
    level_dirty = true;
}

/* Clips a polygon to the half plane where side * cross(d, p - o) >= 0. */
static int clip_poly(const pt *in, int n, pt *out, float ox, float oy, float dx, float dy, int side)
{
    int m = 0;
    for (int i = 0; i < n && m <= 60; i++) {
        pt a = in[i], b = in[(i + 1) % n];
        float sa = (float)side * (dx * (a.y - oy) - dy * (a.x - ox));
        float sb = (float)side * (dx * (b.y - oy) - dy * (b.x - ox));
        if (sa >= 0)
            out[m++] = a;
        if ((sa >= 0) != (sb >= 0)) {
            float t = sa / (sa - sb);
            out[m++] = (pt){ a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t };
        }
    }
    return m;
}

static inline float fl(fixed_t v)
{
    return (float)v / 65536.0f;
}

static void store_poly(int subsector, const pt *p, int n)
{
    if (n < 3)
        return;
    if (poly_total + n > poly_cap) {
        int cap = poly_cap ? poly_cap * 2 : 4090; /* just under 32 KB */
        while (poly_total + n > cap)
            cap *= 2;
        pt *grown = realloc(poly_xy, (size_t)cap * sizeof *poly_xy);
        if (!grown)
            return;
        poly_xy = grown;
        poly_cap = cap;
    }
    poly_start[subsector] = poly_total;
    poly_count[subsector] = n;
    memcpy(poly_xy + poly_total, p, (size_t)n * sizeof *p);
    poly_total += n;
}

/* The floor of each subsector: the BSP's cuts, then its own segs'. */
static void walk(unsigned node, const pt *poly, int n, int depth)
{
    pt a[64], b[64];
    if (n < 3 || depth > 200)
        return;
    if (node & NF_SUBSECTOR) {
        int ss = (int)(node & ~NF_SUBSECTOR);
        const subsector_t *s = &subsectors[ss];
        memcpy(a, poly, (size_t)n * sizeof *a);
        for (int k = 0; k < s->numlines && n >= 3; k++) {
            const seg_t *sg = &segs[s->firstline + k];
            float x1 = fl(sg->v1->x), y1 = fl(sg->v1->y);
            n = clip_poly(a, n, b, x1, y1, fl(sg->v2->x) - x1, fl(sg->v2->y) - y1, -1);
            memcpy(a, b, (size_t)n * sizeof *a);
        }
        store_poly(ss, a, n);
        return;
    }
    const node_t *nd = &nodes[node];
    for (int side = 0; side < 2; side++) {
        int m = clip_poly(poly, n, b, fl(nd->x), fl(nd->y), fl(nd->dx), fl(nd->dy), side ? 1 : -1);
        walk(nd->children[side], b, m, depth + 1);
    }
}

static bool build_level(void)
{
    free_level();
    num_wall_tex = r_texture_count();
    num_flat_tex = r_flat_count();
    wall_tex = calloc((size_t)(num_wall_tex + 1), sizeof *wall_tex);
    flat_tex = calloc((size_t)(num_flat_tex + 1), sizeof *flat_tex);
    grate_tex = calloc(SPRITES, sizeof *grate_tex);
    poly_start = calloc((size_t)numsubsectors + 1, sizeof *poly_start);
    poly_count = calloc((size_t)numsubsectors + 1, sizeof *poly_count);
    sector_seen = calloc((size_t)numsectors + 1, sizeof *sector_seen);
    if (!wall_tex || !flat_tex || !grate_tex || !poly_start || !poly_count || !sector_seen ||
        numnodes <= 0)
        return false;
    float lo_x = 1e30f, lo_y = 1e30f, hi_x = -1e30f, hi_y = -1e30f;
    for (int i = 0; i < numvertices; i++) {
        float x = fl(vertices[i].x), y = fl(vertices[i].y);
        lo_x = fminf(lo_x, x);
        hi_x = fmaxf(hi_x, x);
        lo_y = fminf(lo_y, y);
        hi_y = fmaxf(hi_y, y);
    }
    pt box[4] = { { lo_x - 64, lo_y - 64 }, { hi_x + 64, lo_y - 64 }, { hi_x + 64, hi_y + 64 }, { lo_x - 64, hi_y + 64 } };
    walk(level_root_node(), box, 4, 0);
    if (skytexture >= 0)
        texture_entry(&textures[skytexture], &sky_tex);
    level_dirty = false;
    return true;
}

static void level_loaded(void)
{
    free_level(); /* built at the next frame */
}

/* --- clipping and drawing ---------------------------------------------------------------- */

static hw_frame_t frame;
static float eye_x, eye_y, eye_z, cos_a, sin_a, shear, tint;
/* Below 1 for what lies on a surface: the same place on the screen, nearer
   to the depth test. */
static float nearer = 1.0f;

#define BATCH 678 /* just under 16 KB */
static hw_vertex_t *batch; /* while it is on */
static uint8_t *scratch;

uint8_t *hw_scratch(void)
{
    return scratch;
}
static int nbatch;
static const hw_tex_t *batch_tex;
static bool batch_blend;

static void flush(void)
{
    if (nbatch)
        hwb_draw(batch_tex, batch, nbatch, batch_blend);
    nbatch = 0;
}

typedef struct {
    float x, y, z, u, v;
} vert_t;

/* World to view: the height is sheared, as the software renderer looks up and down. */
static vert_t view(float wx, float wy, float wz, float u, float v)
{
    float dx = wx - eye_x, dy = wy - eye_y;
    float z = dx * cos_a + dy * sin_a;
    return (vert_t){ dx * sin_a - dy * cos_a, wz - eye_z - shear * z, z, u, v };
}

static float plane_dist(const vert_t *p, int plane)
{
    switch (plane) {
    case 0: return p->z - NEAR_Z;
    case 1: return p->z * frame.tx - p->x;
    case 2: return p->z * frame.tx + p->x;
    case 3: return p->z * frame.ty - p->y;
    default: return p->z * frame.ty + p->y;
    }
}

/* The software light tables: map = (15 - light / 16) * 4 - 1280 / distance,
   0 (bright) to 31. A light below 0 is full bright. */
static uint32_t shade(int light, float dist, uint32_t alpha)
{
    float lit = 1.0f;
    if (light >= 0) {
        float map = (float)((15 - (light >> 4)) * 4) - 1280.0f / (dist > 1.0f ? dist : 1.0f);
        map = map < 0 ? 0 : map > 31 ? 31 : map;
        lit = 1.0f - map / 32.0f;
    }
    uint32_t r = (uint32_t)((lit + (1.0f - lit) * tint) * 255.0f);
    uint32_t gb = (uint32_t)(lit * (1.0f - tint) * 255.0f);
    return alpha << 24 | gb << 16 | gb << 8 | r;
}

/* A convex polygon, already clipped, as triangles of the batch. */
static void emit(const entry_t *e, const vert_t *a, int n, int light, int alpha)
{
    bool blend = alpha < 255;
    if (batch_tex != e->tex || batch_blend != blend || nbatch + (n - 2) * 3 > BATCH) {
        flush();
        batch_tex = e->tex;
        batch_blend = blend;
    }
    hw_vertex_t out[72];
    /* Keep the texture coordinates small: whole repeats don't show. */
    float bu = 1e30f, bv = 1e30f;
    for (int i = 0; i < n; i++) {
        bu = fminf(bu, a[i].u);
        bv = fminf(bv, a[i].v);
    }
    bu = floorf(bu * e->su);
    bv = floorf(bv * e->sv);
    float middle = 0;
    for (int i = 0; i < n; i++)
        middle += a[i].z / (float)n;
    for (int i = 0; i < n; i++)
        out[i] = (hw_vertex_t){ a[i].u * e->su - bu, a[i].v * e->sv - bv,
                                shade(light, hwb_flat_light ? middle : a[i].z, (uint32_t)alpha),
                                a[i].x * nearer, a[i].y * nearer, a[i].z * nearer };
    for (int k = 1; k < n - 1; k++) {
        batch[nbatch++] = out[0];
        batch[nbatch++] = out[k];
        batch[nbatch++] = out[k + 1];
    }
}

/* Keeps the part of a polygon where d, one number a corner, is not negative.
   d changes evenly across the polygon. */
static int cut(const vert_t *a, const float *d, int n, vert_t *b)
{
    int m = 0;
    for (int i = 0; i < n && m < 70; i++) {
        int j = (i + 1) % n;
        if (d[i] >= 0)
            b[m++] = a[i];
        if ((d[i] >= 0) != (d[j] >= 0)) {
            float t = d[i] / (d[i] - d[j]);
            b[m++] = (vert_t){ a[i].x + (a[j].x - a[i].x) * t, a[i].y + (a[j].y - a[i].y) * t,
                               a[i].z + (a[j].z - a[i].z) * t, a[i].u + (a[j].u - a[i].u) * t,
                               a[i].v + (a[j].v - a[i].v) * t };
        }
    }
    return m;
}

/* A convex polygon of n <= 60 corners, clipped and sent. */
static void polygon(const entry_t *e, const vert_t *in, int n, int light, int alpha)
{
    vert_t a[72], b[72];
    memcpy(a, in, (size_t)n * sizeof *a);
    for (int plane = 0; plane < 5 && n >= 3; plane++) {
        int m = 0;
        float d[72];
        bool crosses = false;
        for (int i = 0; i < n; i++) {
            d[i] = plane_dist(&a[i], plane);
            crosses |= d[i] < 0;
        }
        if (!crosses)
            continue;
        m = cut(a, d, n, b);
        n = m;
        memcpy(a, b, (size_t)n * sizeof *a);
    }
    if (n < 3)
        return;

    /* The light is worked out at the corners and evened out between them,
       while it falls off fast with distance close by: large polygons are cut
       at these distances, or their triangles show. */
    static const float smooth[] = { 48, 80, 128, 208, 352, 640 };
    /* With one shade a polygon, about a light table apart. */
    static const float flat[] = { 44, 50, 57, 66, 77, 91, 108, 130, 160, 200, 260, 360, 560, 900 };
    const float *bands = hwb_flat_light ? flat : smooth;
    const size_t nbands = hwb_flat_light ? sizeof flat / sizeof flat[0] : sizeof smooth / sizeof smooth[0];
    float near_z = a[0].z, far_z = a[0].z;
    for (int i = 1; i < n; i++) {
        near_z = fminf(near_z, a[i].z);
        far_z = fmaxf(far_z, a[i].z);
    }
    if (light >= 0 && shade(light, near_z, 255) != shade(light, far_z, 255)) {
        for (size_t k = 0; k < nbands && n >= 3; k++) {
            float z = bands[k];
            if (z <= near_z)
                continue;
            if (z >= far_z)
                break;
            float d[72];
            for (int i = 0; i < n; i++)
                d[i] = z - a[i].z;
            int m = cut(a, d, n, b); /* this side of it */
            if (m >= 3)
                emit(e, b, m, light, alpha);
            for (int i = 0; i < n; i++)
                d[i] = -d[i];
            n = cut(a, d, n, b); /* and beyond */
            memcpy(a, b, (size_t)n * sizeof *a);
            near_z = z;
        }
    }
    if (n >= 3)
        emit(e, a, n, light, alpha);
}

/* A vertical piece from (x1, y1) to (x2, y2), between heights zb and zt; the
   texture's top edge is at world height tex_top, and u1, u2 are its columns
   at the two ends. */
static void quad(const entry_t *e, float x1, float y1, float x2, float y2, float zb, float zt, float tex_top,
                 float u1, float u2, int light, int alpha)
{
    if (zt <= zb)
        return;
    float len = fabsf(x2 - x1) + fabsf(y2 - y1);
    int pieces = light >= 0 ? (int)(len / PIECE) + 1 : 1;
    if (pieces > 16)
        pieces = 16;
    float vt = tex_top - zt, vb = tex_top - zb;
    for (int i = 0; i < pieces; i++) {
        float s = (float)i / (float)pieces, t = (float)(i + 1) / (float)pieces;
        float ax = x1 + (x2 - x1) * s, ay = y1 + (y2 - y1) * s;
        float bx = x1 + (x2 - x1) * t, by = y1 + (y2 - y1) * t;
        float au = u1 + (u2 - u1) * s, bu = u1 + (u2 - u1) * t;
        vert_t v[4] = { view(ax, ay, zt, au, vt), view(bx, by, zt, bu, vt), view(bx, by, zb, bu, vb),
                        view(ax, ay, zb, au, vb) };
        polygon(e, v, 4, light, alpha);
    }
}

/* --- walls, floors ------------------------------------------------------------------------ */

/* False if the wall under a mark has moved since it was made. */
static bool mark_in_place(const mark_t *m)
{
    return m->sector->floorheight == m->heights[0] && m->sector->ceilingheight == m->heights[1] &&
           (!m->other || (m->other->floorheight == m->heights[2] && m->other->ceilingheight == m->heights[3]));
}

/* A picture stuck on a wall: its columns a to a + width along the side, its
   middle zc; cut off to the wall part between zlo and zhi and this seg. */
static void stick(const seg_t *sg, float slide, int num, float a, float zc, float zlo, float zhi, int light)
{
    const entry_t *e = sprite_entry(num, 0, TEX_SPRITE);
    if (!e)
        return;
    float x1 = fl(sg->v1->x), y1 = fl(sg->v1->y), x2 = fl(sg->v2->x), y2 = fl(sg->v2->y);
    float len = hypotf(x2 - x1, y2 - y1);
    if (len <= 0)
        return;
    float su = fl(sg->offset) + slide;
    float lo = fmaxf(a, su), hi = fminf(a + (float)e->w, su + len);
    if (hi <= lo)
        return;
    float t1 = (lo - su) / len, t2 = (hi - su) / len;
    float nx = (y2 - y1) / len * 0.5f, ny = -(x2 - x1) / len * 0.5f; /* the front is the right side */
    float top = zc + (float)e->h / 2;
    float zt = fminf(top, zhi), zb = fmaxf(top - (float)e->h, zlo);
    nearer = 0.996f;
    quad(e, x1 + (x2 - x1) * t1 + nx, y1 + (y2 - y1) * t1 + ny, x1 + (x2 - x1) * t2 + nx,
         y1 + (y2 - y1) * t2 + ny, zb, zt, top, lo - a, hi - a, light, 255);
    nearer = 1.0f;
}

/* The decals and marks of a side, on one of its wall parts. */
static void stickers(const seg_t *sg, const side_t *sd, float zlo, float zhi, int light)
{
    float floor_z = fl(sg->frontsector->floorheight);
    float slide = fl(r_scroll_offset(sd->scrollx));
    for (int i = 0; i < sd->numdecals; i++) {
        const decal_t *d = &sd->decals[i];
        if (d->blood && r_hide_blood)
            continue;
        int pic = d->onpic >= 0 && d->line->switchtics != 0 ? d->onpic : d->pic;
        const sprite_t *spr = r_sprite(pic);
        stick(sg, slide, pic, (float)((d->x >> FRACBITS) - spr->width / 2), floor_z + fl(d->z), zlo, zhi, light);
    }
    for (const mark_t *m = sd->marks; m; m = m->next) {
        if (!mark_in_place(m) || (r_hide_blood && MARK_IS_BLOOD(m->pic)))
            continue;
        stick(sg, slide, m->sprite, (float)m->left, floor_z + fl(m->y), zlo, zhi, light);
    }
}

static void wall(const seg_t *sg)
{
    const side_t *sd = sg->sidedef;
    const line_t *ld = sg->linedef;
    const sector_t *fs = sg->frontsector, *bs = sg->backsector;
    if (!sd || !fs)
        return;
    if (bs && ld->special == SPECIAL_ILLUSORY)
        bs = NULL;
    float x1 = fl(sg->v1->x), y1 = fl(sg->v1->y), x2 = fl(sg->v2->x), y2 = fl(sg->v2->y);
    float len = hypotf(x2 - x1, y2 - y1);
    float u1 = fl(sd->textureoffset + sg->offset + r_scroll_offset(sd->scrollx));
    float u2 = u1 + len;
    float roff = fl(sd->rowoffset + r_scroll_offset(sd->scrolly));
    int light = sector_light(fs);
    float fc = fl(fs->ceilingheight), ff = fl(fs->floorheight);
    const entry_t *e;
    if (!bs) {
        if ((e = wall_entry(sd->midtexture)) != NULL) {
            float top = (ld->flags & ML_DONTPEGBOTTOM) ? ff + (float)e->h : fc;
            quad(e, x1, y1, x2, y2, ff, fc, top + roff, u1, u2, light, 255);
            stickers(sg, sd, ff, fc, light);
        }
        return;
    }
    float bc = fl(bs->ceilingheight), bf = fl(bs->floorheight);
    bool both_sky = fs->ceilingpic == FLAT_SKY && bs->ceilingpic == FLAT_SKY;
    if (bc < fc && !both_sky && (e = wall_entry(sd->toptexture)) != NULL) {
        float top = (ld->flags & ML_DONTPEGTOP) ? fc : bc + (float)e->h;
        quad(e, x1, y1, x2, y2, bc, fc, top + roff, u1, u2, light, 255);
        stickers(sg, sd, bc, fc, light);
    }
    if (bf > ff && (e = wall_entry(sd->bottomtexture)) != NULL) {
        float top = (ld->flags & ML_DONTPEGBOTTOM) ? fc : bf;
        quad(e, x1, y1, x2, y2, ff, bf, top + roff, u1, u2, light, 255);
        stickers(sg, sd, ff, bf, light);
    }
    if (sd->maskedpic >= 0 && (e = sprite_entry(sd->maskedpic, 0, TEX_GRATE)) != NULL) {
        /* A grate across the opening: hung from the lower ceiling, or standing
           on the higher floor if it is short. */
        float top = fminf(fc, bc), bottom = fmaxf(ff, bf);
        float tex_top = e->h <= 32 ? bottom + (float)e->h : top;
        if (top > bottom)
            quad(e, x1, y1, x2, y2, fmaxf(tex_top - (float)e->h, bottom), fminf(tex_top, top), tex_top, u1, u2,
                 light, 255);
    }
}

static void flats(int subsector)
{
    int n = poly_count[subsector];
    if (n < 3 || n > 60)
        return;
    const sector_t *sec = subsectors[subsector].sector;
    const pt *p = poly_xy + poly_start[subsector];
    int light = sector_light(sec);
    float sx = fl(r_scroll_offset(sec->scrollx)), sy = fl(r_scroll_offset(sec->scrolly));
    for (int pass = 0; pass < 2; pass++) {
        const entry_t *e = flat_entry(pass ? sec->ceilingpic : sec->floorpic);
        if (!e)
            continue; /* the sky, or one that did not load */
        float z = fl(pass ? sec->ceilingheight : sec->floorheight);
        if (pass ? eye_z > z : eye_z < z)
            continue; /* seen from behind */
        vert_t v[60];
        for (int k = 0; k < n; k++)
            v[k] = view(p[k].x, p[k].y, z, p[k].x - sx, -p[k].y + sy);
        polygon(e, v, n, light, 255);
    }
}

/* --- things -------------------------------------------------------------------------------- */

typedef struct {
    r_sprite_inst_t in;
    float dist;
} seen_t;
static seen_t *trans;
static int ntrans, max_trans;

static void thing(const r_sprite_inst_t *in)
{
    bool flip = (in->sprite & SPR_FLIP) != 0;
    const entry_t *e = sprite_entry(in->sprite & ~SPR_FLIP, in->translation, TEX_SPRITE);
    if (!e)
        return;
    const sprite_t *spr = r_sprite(in->sprite & ~SPR_FLIP);
    float w = (float)spr->width, h = (float)spr->height;
    float lo = flip ? w - (float)spr->leftoffset : (float)spr->leftoffset;
    float top = fl(in->z) + (float)spr->topoffset;
    /* Feet drawn below the ground they stand on: the software renderer shows
       them over the floor, the depth test would not. */
    float ground = fl(in->sector ? in->sector->floorheight : in->z);
    if (fl(in->z) >= ground && fl(in->z) - ground < 1.0f && top - h < ground)
        top = ground + h;
    int light = -1;
    if (!in->bright) {
        light = sector_light(in->sector) + r_extralight * 16;
        light = light < 0 ? 0 : light > 255 ? 255 : light;
    }
    /* It stands facing the way the view looks: right is (sin, -cos). */
    float px = fl(in->x), py = fl(in->y);
    float x1 = px - sin_a * lo, y1 = py + cos_a * lo, x2 = px + sin_a * (w - lo), y2 = py - cos_a * (w - lo);
    float u1 = flip ? w : 0, u2 = flip ? 0 : w;
    vert_t v[4] = { view(x1, y1, top, u1, 0), view(x2, y2, top, u2, 0), view(x2, y2, top - h, u2, h),
                    view(x1, y1, top - h, u1, h) };
    polygon(e, v, 4, light, in->alpha > 0 && in->alpha < 255 ? in->alpha : 255);
}

static void each_thing(const r_sprite_inst_t *in, void *user)
{
    (void)user;
    if (in->sector && sector_seen[in->sector - sectors] != frame_no)
        return; /* in a room that is not in sight */
    if (in->alpha <= 0) {
        thing(in);
        return;
    }
    if (ntrans == max_trans) {
        int cap = max_trans ? max_trans * 2 : 64;
        seen_t *grown = realloc(trans, (size_t)cap * sizeof *grown);
        if (!grown)
            return;
        trans = grown;
        max_trans = cap;
    }
    float dx = fl(in->x) - eye_x, dy = fl(in->y) - eye_y;
    trans[ntrans++] = (seen_t){ *in, dx * dx + dy * dy };
}

static int far_first(const void *a, const void *b)
{
    float d = ((const seen_t *)b)->dist - ((const seen_t *)a)->dist;
    return d > 0 ? 1 : d < 0 ? -1 : 0;
}

/* Marks lying flat on the floor. */
static void floor_marks(void)
{
    for (int i = 0; i < NUM_MARK_SLOTS; i++) {
        const mark_t *m = &marks[i];
        if (!m->used || m->side || (r_hide_blood && MARK_IS_BLOOD(m->pic)) ||
            sector_seen[m->sector - sectors] != frame_no)
            continue;
        const entry_t *e = sprite_entry(m->sprite, 0, TEX_SPRITE);
        if (!e)
            continue;
        float w = (float)e->w, h = (float)e->h, size = fmaxf(w, h);
        float x0 = fl(m->x) - size / 2, y0 = fl(m->y) + size / 2;
        float z = fl(m->sector->floorheight) + 0.5f;
        vert_t v[4] = { view(x0, y0, z, 0, 0), view(x0 + w, y0, z, w, 0), view(x0 + w, y0 - h, z, w, h),
                        view(x0, y0 - h, z, 0, h) };
        nearer = 0.996f;
        polygon(e, v, 4, sector_light(m->sector), 255);
        nearer = 1.0f;
    }
}

/* Rain and snow: where each drop is, an upright streak or a speck. */
static void drops_fall(void)
{
    if (!numdrops)
        return;
    check(&drop_tex);
    if (!drop_tex.tried) {
        uint8_t *px = hw_scratch() + HW_PIXELS;
        memset(px, opaque(p_drop_colour()), 8 * 8);
        drop_tex.tried = true;
        make_entry(&drop_tex, px, 8, 8, TEX_GRATE);
    }
    if (!drop_tex.tex)
        return;
    bool snow = weather == WEATHER_SNOW;
    float hw = snow ? 0.9f : 0.5f, len = snow ? 1.8f : 10.0f;
    for (int i = 0; i < numdrops; i++) {
        const drop_t *d = &drops[i];
        if (!d->falling)
            continue;
        float x = fl(d->x), y = fl(d->y), z = fl(d->z);
        quad(&drop_tex, x - sin_a * hw, y + cos_a * hw, x + sin_a * hw, y - cos_a * hw, z - len, z, z, 0, 8, -1,
             snow ? 230 : 190);
    }
}

/* The sky: a cylinder round the player, 1024 columns for the full turn, drawn
   far off behind everything, in upright strips. */
static void sky(float angle, float focal, float horizon)
{
    if (skytexture < 0 || !texture_entry(&textures[skytexture], &sky_tex))
        return;
    const int strips = 12;
    float vh = (float)frame.view_h;
    /* Looking up past its top shows it again, mirrored. */
    float turn = horizon + (4.0f - 100.0f) * focal / 160.0f;
    for (int band = 0; band < 2; band++) {
        float y0 = band ? fmaxf(turn, 0) : 0, y1 = band ? vh : fminf(turn, vh);
        if (y1 <= y0)
            continue;
        float row0 = 100.0f + (y0 - horizon) * 160.0f / focal, row1 = 100.0f + (y1 - horizon) * 160.0f / focal;
        if (!band) {
            row0 = 8.0f - row0;
            row1 = 8.0f - row1;
        }
        float base = 0;
        for (int i = 0; i < strips; i++) {
            float nx0 = (float)i / strips * 2 - 1, nx1 = (float)(i + 1) / strips * 2 - 1;
            float u0 = (angle - atanf(nx0 * frame.tx)) * (1024.0f / 6.2831853f);
            float u1 = (angle - atanf(nx1 * frame.tx)) * (1024.0f / 6.2831853f);
            if (i == 0)
                base = floorf(u0 * sky_tex.su) / sky_tex.su;
            float x0 = nx0 * frame.tx * SKY_Z, x1 = nx1 * frame.tx * SKY_Z;
            float top = (vh / 2 - y0) * SKY_Z / focal, bottom = (vh / 2 - y1) * SKY_Z / focal;
            vert_t v[4] = { { x0, top, SKY_Z, u0 - base, row0 }, { x1, top, SKY_Z, u1 - base, row0 },
                            { x1, bottom, SKY_Z, u1 - base, row1 }, { x0, bottom, SKY_Z, u0 - base, row1 } };
            polygon(&sky_tex, v, 4, -1, 255);
        }
    }
}

/* --- the frame ---------------------------------------------------------------------------- */

static void seen_subsector(int num)
{
    if (nvis_sub == max_vis_sub) {
        int cap = max_vis_sub ? max_vis_sub * 2 : 256;
        int *grown = realloc(vis_sub, (size_t)cap * sizeof *grown);
        if (!grown)
            return;
        vis_sub = grown;
        max_vis_sub = cap;
    }
    vis_sub[nvis_sub++] = num;
    sector_seen[subsectors[num].sector - sectors] = frame_no;
}

static void seen_seg(const seg_t *sg)
{
    int num = (int)(sg - segs);
    /* A wall part hidden behind pillars comes in several runs: once is enough. */
    if (nvis_seg && vis_seg[nvis_seg - 1] == num)
        return;
    if (nvis_seg == max_vis_seg) {
        int cap = max_vis_seg ? max_vis_seg * 2 : 256;
        int *grown = realloc(vis_seg, (size_t)cap * sizeof *grown);
        if (!grown)
            return;
        vis_seg = grown;
        max_vis_seg = cap;
    }
    vis_seg[nvis_seg++] = num;
}

static void hw_view(fixed_t x, fixed_t y, fixed_t z, angle_t angle, fixed_t look)
{
    /* The textures have the palette's colours in them: brightness changes them. */
    static gfx_color built_with[256];
    if (memcmp(built_with, gfx_base_palette, sizeof built_with) != 0) {
        memcpy(built_with, gfx_base_palette, sizeof built_with);
        level_dirty = true;
    }
    if (level_dirty && !build_level())
        return;
    frame_no++;
    float a = (float)angle * (6.2831853f / 4294967296.0f);
    eye_x = fl(x);
    eye_y = fl(y);
    eye_z = fl(z);
    cos_a = cosf(a);
    sin_a = sinf(a);
    shear = fl(look);
    tint = (float)gfx_tint_red / 256.0f;
    float half = (float)r_fov_degrees() * (3.14159265f / 360.0f);
    float focal = (float)r_view_w / 2 / tanf(half);
    frame = (hw_frame_t){ gfx_width, gfx_height, r_view_h, (float)r_view_w / 2 / focal, (float)r_view_h / 2 / focal,
                          NEAR_Z, FAR_Z };

    /* Shallow water is drawn as a floor at its surface, while the eye is above it. */
    for (int i = 0; i < numsectors; i++) {
        sector_t *s = &sectors[i];
        if (s->water == NO_WATER)
            continue;
        s->bed = s->floorheight;
        s->floorheight = sector_seen_floor(s, z);
    }
    nvis_sub = nvis_seg = 0;
    r_walk_visible(seen_subsector, seen_seg);

    hwb_begin(&frame);
    batch_tex = NULL;
    sky(a, focal, (float)r_view_h / 2 + shear * focal);
    for (int i = 0; i < nvis_seg; i++)
        wall(&segs[vis_seg[i]]);
    for (int i = 0; i < nvis_sub; i++)
        flats(vis_sub[i]);
    floor_marks();
    ntrans = 0;
    r_for_each_sprite(each_thing, NULL);
    qsort(trans, (size_t)ntrans, sizeof *trans, far_first);
    for (int i = 0; i < ntrans; i++)
        thing(&trans[i].in);
    drops_fall();
    flush();
    hwb_end();

    for (int i = 0; i < numsectors; i++)
        if (sectors[i].water != NO_WATER)
            sectors[i].floorheight = sectors[i].bed;
}

bool hw_start(void)
{
    if (on)
        return true;
    batch = malloc(BATCH * sizeof *batch);
    scratch = malloc(HW_PIXELS + HW_SPARE);
    if (!batch || !scratch || !hwb_init()) {
        free(batch);
        free(scratch);
        batch = NULL;
        scratch = NULL;
        return false;
    }
    on = true;
    level_dirty = true;
    r_gpu_view = hw_view;
    r_gpu_level = level_loaded;
    return true;
}

void hw_stop(void)
{
    if (!on)
        return;
    r_gpu_view = NULL;
    r_gpu_level = NULL;
    free_level();
    free(trans);
    trans = NULL;
    max_trans = 0;
    hwb_shutdown();
    free(batch);
    free(scratch);
    batch = NULL;
    scratch = NULL;
    on = false;
}

bool hw_on(void)
{
    return on;
}

#endif
