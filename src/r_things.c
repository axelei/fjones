/*
 * Sprites: things in the visited sectors are projected to screen columns
 * during the BSP walk, then drawn back to front after the walls, each
 * clipped against the wall segments in front of it.
 */

#include "r_local.h"
#include "marks.h"

#include "ambient.h"
#include "fx.h"

#include <stdlib.h>

#define MAXVISSPRITES 256

typedef struct {
    int x1, x2;
    fixed_t gx, gy;        /* for line side tests */
    fixed_t gz, gzt;       /* bottom and top in world space */
    fixed_t water;         /* the surface it stands under, or NO_WATER */
    fixed_t startfrac, xiscale;
    fixed_t scale;
    fixed_t texturemid;
    const sprite_t *sprite;
    const uint8_t *colormap;
    const uint8_t *translation; /* or NULL */
} vissprite_t;

VIEW_TABLE(int16_t, screenheightarray, R_MAX_W);
VIEW_TABLE(int16_t, negonearray, R_MAX_W);
static VIEW_TABLE(int16_t, clipbot, R_MAX_W);
static VIEW_TABLE(int16_t, cliptop, R_MAX_W);

bool r_things_resize(int w)
{
    return TABLE_SIZE(screenheightarray, w) && TABLE_SIZE(negonearray, w) &&
           TABLE_SIZE(clipbot, w) && TABLE_SIZE(cliptop, w);
}

static vissprite_t vissprites[MAXVISSPRITES], *vissprite_p;
static const uint8_t *const *spritelights;

/* Current clip edges for the sprite being drawn. */
static const int16_t *mfloorclip, *mceilingclip;
static fixed_t spryscale, sprtopscreen;

void r_clear_sprites(void)
{
    vissprite_p = vissprites;
}

static void project_sprite(const mobj_t *thing)
{
    fixed_t tr_x = thing->x - viewx;
    fixed_t tr_y = thing->y - viewy;

    /* Depth along the view direction. */
    fixed_t gxt = fixed_mul(tr_x, viewcos);
    fixed_t gyt = -fixed_mul(tr_y, viewsin);
    fixed_t tz = gxt - gyt;
    if (tz < MINZ)
        return;
    fixed_t xscale = fixed_div(projection, tz);

    /* Sideways offset; reject things far outside the 90 degree view. */
    gxt = -fixed_mul(tr_x, viewsin);
    gyt = fixed_mul(tr_y, viewcos);
    fixed_t tx = -(gyt + gxt);
    if (abs(tx) > (tz << 2))
        return;

    /* Things seen from all sides pick the rotation facing the viewer:
       0 = looking at us, then 45 degrees further round each. */
    int num = thing->sprite;
    if (thing->rotations) {
        angle_t an = r_point_to_angle(thing->x, thing->y) - thing->angle + (ANG45 / 2) * 9;
        num = thing->rotations[an >> 29];
    }
    bool flip = (num & SPR_FLIP) != 0;
    const sprite_t *spr = r_sprite(num & ~SPR_FLIP);
    /* Mirrored, the origin is as far from the right edge as it was from
       the left. */
    tx -= (flip ? spr->width - spr->leftoffset : spr->leftoffset) * FRACUNIT;
    int x1 = (centerxfrac + fixed_mul(tx, xscale)) >> FRACBITS;
    if (x1 >= viewwidth)
        return;
    tx += spr->width * FRACUNIT;
    int x2 = ((centerxfrac + fixed_mul(tx, xscale)) >> FRACBITS) - 1;
    if (x2 < 0)
        return;
    if (vissprite_p == vissprites + MAXVISSPRITES) {
        r_overflow_sprites++;
        return;
    }

    vissprite_t *vis = vissprite_p++;
    vis->sprite = spr;
    vis->scale = xscale << detailshift;
    vis->gx = thing->x;
    vis->gy = thing->y;
    vis->gz = thing->z;
    {
        const sector_t *s = point_in_subsector(thing->x, thing->y)->sector;
        /* (the floor is the surface while the eye is above it) */
        vis->water = s->water != NO_WATER && s->floorheight == s->water && thing->z < s->water ? s->water
                                                                                            : NO_WATER;
    }
    vis->gzt = thing->z + spr->topoffset * FRACUNIT;
    vis->texturemid = vis->gzt - viewz;
    vis->x1 = x1 < 0 ? 0 : x1;
    vis->x2 = x2 >= viewwidth ? viewwidth - 1 : x2;
    vis->xiscale = fixed_div(FRACUNIT, xscale);
    vis->startfrac = 0;
    if (flip) { /* columns right to left */
        vis->startfrac = spr->width * FRACUNIT - 1;
        vis->xiscale = -vis->xiscale;
    }
    if (vis->x1 > x1)
        vis->startfrac += vis->xiscale * (vis->x1 - x1);

    vis->translation = thing->translation ? r_translations[thing->translation] : NULL;
    if (thing->flags & MF_FULLBRIGHT) {
        vis->colormap = colormaps;
    } else {
        vis->colormap = spritelights[r_scale_light(xscale << detailshift)];
    }
}

bool r_hide_clutter;
bool r_hide_blood;
#define CLUTTER_REACH (768 * FRACUNIT)
#define CASING_REACH  (512 * FRACUNIT)

/* Scenery that can be walked over (bones, wreckage), too far off to
   matter. Whatever blocks the way is always drawn. */
static bool far_clutter(const mobj_t *thing)
{
    return !(thing->flags & (MF_SOLID | MF_SPECIAL | MF_SHOOTABLE | MF_MISSILE | MF_GRENADE |
                             MF_EXPLODES)) &&
           !thing->info->monster && !thing->info->anim &&
           (abs(thing->x - viewx) > CLUTTER_REACH || abs(thing->y - viewy) > CLUTTER_REACH);
}

void r_add_sprites(sector_t *sec)
{
    /* A sector may span several subsectors; add its things once. */
    if (sec->validcount == validcount)
        return;
    sec->validcount = validcount;

    int lightnum = (sector_light(sec) >> LIGHTSEGSHIFT) + r_extralight;
    if (lightnum < 0)
        lightnum = 0;
    if (lightnum >= LIGHTLEVELS)
        lightnum = LIGHTLEVELS - 1;
    spritelights = scalelight[lightnum];

    for (const mobj_t *thing = sec->thinglist; thing; thing = thing->snext)
        if (!(thing->flags & MF_NODRAW) && thing->sprite >= 0 &&
            !(r_hide_clutter && far_clutter(thing)))
            project_sprite(thing);
}

/* The light of the sector something loose is in. */
static void light_for(const sector_t *sec)
{
    int lightnum = (sector_light(sec) >> LIGHTSEGSHIFT) + r_extralight;
    if (lightnum < 0)
        lightnum = 0;
    if (lightnum >= LIGHTLEVELS)
        lightnum = LIGHTLEVELS - 1;
    spritelights = scalelight[lightnum];
}

/* The bits in flight (fx.h) and the critters (ambient.h), drawn as things
   are. */
void r_add_particles(void)
{
    static const mobjinfo_t plain; /* no colour swap */
    static mobj_t thing;
    thing.info = &plain;
    for (int i = 0; i < MAX_PARTICLES; i++) {
        const particle_t *p = &particles[i];
        if (!p->tics)
            continue;
        light_for(p->sector);
        thing.x = p->x;
        thing.y = p->y;
        thing.z = p->z;
        thing.sprite = p->sprite;
        thing.flags = p->bright ? MF_FULLBRIGHT : 0;
        project_sprite(&thing);
    }
    /* Spent casings lie in the slots after the other marks. Far off they are
       less than a pixel: left out. */
    for (int i = MAX_MARKS; i < NUM_MARK_SLOTS; i++) {
        const mark_t *m = &marks[i];
        if (!m->used || abs(m->x - viewx) > CASING_REACH || abs(m->y - viewy) > CASING_REACH)
            continue;
        light_for(m->sector);
        thing.x = m->x;
        thing.y = m->y;
        thing.z = m->sector->floorheight;
        thing.sprite = m->sprite;
        thing.flags = 0;
        project_sprite(&thing);
    }
    for (int i = 0; i < MAX_CRITTERS; i++) {
        const critter_t *c = &critters[i];
        if (!c->alive)
            continue;
        light_for(c->sector);
        thing.x = c->x;
        thing.y = c->y;
        thing.z = c->sector->floorheight;
        thing.sprite = p_critter_sprite(c, viewangle);
        thing.flags = 0;
        project_sprite(&thing);
    }
}

static void (*maskedcolfunc)(void);

/* A see-through grate: every other pixel of the column, in a checkerboard. */
static void dither_column(void)
{
    int top = dc_yl, bottom = dc_yh;
    for (int y = top + ((top ^ dc_x) & 1); y <= bottom; y += 2) {
        dc_yl = dc_yh = y;
        colfunc();
    }
    dc_yl = top;
    dc_yh = bottom;
}

static void draw_masked_column(const uint8_t *column)
{
    fixed_t basetexturemid = dc_texturemid;
    for (; *column != 0xFF; column += column[1] + 2) {
        fixed_t topscreen = sprtopscreen + spryscale * column[0];
        fixed_t bottomscreen = topscreen + spryscale * column[1];
        dc_yl = (topscreen + FRACUNIT - 1) >> FRACBITS;
        dc_yh = (bottomscreen - 1) >> FRACBITS;
        if (dc_yh >= mfloorclip[dc_x])
            dc_yh = mfloorclip[dc_x] - 1;
        if (dc_yl <= mceilingclip[dc_x])
            dc_yl = mceilingclip[dc_x] + 1;
        dc_texturemid = basetexturemid - column[0] * FRACUNIT;
        /* The scale and its inverse are both rounded, so the rows at either
           end can fall just outside the post's pixels: leave those out. */
        while (dc_yl <= dc_yh && dc_texturemid + (dc_yl - centery) * dc_iscale < 0)
            dc_yl++;
        while (dc_yl <= dc_yh &&
               dc_texturemid + (dc_yh - centery) * dc_iscale >= column[1] * FRACUNIT)
            dc_yh--;
        if (dc_yl <= dc_yh) {
            dc_source = column + 2;
            maskedcolfunc();
        }
    }
    dc_texturemid = basetexturemid;
}

static void draw_vis_sprite(const vissprite_t *vis)
{
    dc_colormap = vis->colormap;
    dc_translation = vis->translation;
    maskedcolfunc = vis->translation ? transcolfunc : colfunc;
    dc_iscale = abs(vis->xiscale) >> detailshift;
    dc_texturemid = vis->texturemid;
    dc_mask = 255;
    spryscale = vis->scale;
    sprtopscreen = centeryfrac - fixed_mul(dc_texturemid, spryscale);

    fixed_t frac = vis->startfrac;
    for (dc_x = vis->x1; dc_x <= vis->x2; dc_x++, frac += vis->xiscale) {
        int col = frac >> FRACBITS;
        if (col < 0)
            col = 0;
        if (col >= vis->sprite->width)
            col = vis->sprite->width - 1;
        draw_masked_column(vis->sprite->columns[col]);
    }
}

/* 0 = in front of the seg (the side facing the viewer), 1 = behind. */
static int point_on_seg_side(fixed_t x, fixed_t y, const seg_t *seg)
{
    fixed_t lx = seg->v1->x, ly = seg->v1->y;
    fixed_t ldx = seg->v2->x - lx, ldy = seg->v2->y - ly;
    if (!ldx)
        return x <= lx ? ldy > 0 : ldy < 0;
    if (!ldy)
        return y <= ly ? ldx < 0 : ldx > 0;
    fixed_t dx = x - lx, dy = y - ly;
    if ((ldy ^ ldx ^ dx ^ dy) & 0x80000000)
        return ((ldy ^ dx) & 0x80000000) != 0;
    fixed_t left = fixed_mul(ldy >> FRACBITS, dx);
    fixed_t right = fixed_mul(dy, ldx >> FRACBITS);
    return right >= left;
}

/* The grate of a seg over screen columns x1..x2: hung from the lower of the
   two ceilings (a railing, a short picture, or a line pegged to the bottom,
   stands on the higher floor). */
static void draw_grate(const drawseg_t *ds, int x1, int x2)
{
    const seg_t *seg = ds->curline;
    const sector_t *front = seg->frontsector, *back = seg->backsector;
    const sprite_t *pic = r_sprite(seg->sidedef->maskedpic);
    fixed_t top = front->ceilingheight < back->ceilingheight ? front->ceilingheight : back->ceilingheight;
    fixed_t bottom = front->floorheight > back->floorheight ? front->floorheight : back->floorheight;
    const bool stands = pic->height <= 32 || (seg->linedef->flags & ML_DONTPEGBOTTOM);
    fixed_t texturemid = (stands ? bottom + pic->height * FRACUNIT : top) - viewz;
    /* A hung picture shorter than the opening repeats down to the floor
       (as r_wall_grate does for the hardware renderers). */
    int pieces = 1;
    if (!stands)
        while (pieces < 8 && top - pieces * pic->height * FRACUNIT > bottom)
            pieces++;

    int lightnum = (sector_light(front) >> LIGHTSEGSHIFT) + r_extralight;
    if (lightnum < 0)
        lightnum = 0;
    if (lightnum >= LIGHTLEVELS)
        lightnum = LIGHTLEVELS - 1;

    mfloorclip = ds->sprbottomclip;
    mceilingclip = ds->sprtopclip;
    maskedcolfunc = (seg->linedef->flags & ML_TRANSLUCENT) ? dither_column : colfunc;
    dc_mask = 255;
    fixed_t scale = ds->scale1 + (x1 - ds->x1) * ds->scalestep;
    for (int x = x1; x <= x2; x++, scale += ds->scalestep) {
        if (ds->maskedcol[x] == MASKED_DONE || scale <= 0)
            continue;
        dc_x = x;
        dc_colormap = scalelight[lightnum][r_scale_light(scale)];
        dc_iscale = (fixed_t)(0xffffffffu / (unsigned)scale);
        dc_texturemid = texturemid;
        spryscale = scale;
        sprtopscreen = centeryfrac - fixed_mul(texturemid, scale);
        int col = ds->maskedcol[x] % pic->width;
        for (int k = 0; k < pieces; k++) {
            dc_texturemid = texturemid - k * pic->height * FRACUNIT;
            sprtopscreen = centeryfrac - fixed_mul(dc_texturemid, scale);
            draw_masked_column(pic->columns[col < 0 ? col + pic->width : col]);
        }
        ds->maskedcol[x] = MASKED_DONE;
    }
}

static void draw_sprite(const vissprite_t *spr)
{
    for (int x = spr->x1; x <= spr->x2; x++)
        clipbot[x] = cliptop[x] = -2;

    /* Walk the drawn walls nearest first; those in front of the sprite
       contribute their silhouettes as clip edges. */
    for (const drawseg_t *ds = ds_p - 1; ds >= drawsegs; ds--) {
        if (ds->x1 > spr->x2 || ds->x2 < spr->x1 || !ds->silhouette)
            continue;
        int r1 = ds->x1 < spr->x1 ? spr->x1 : ds->x1;
        int r2 = ds->x2 > spr->x2 ? spr->x2 : ds->x2;

        fixed_t lowscale, scale;
        if (ds->scale1 > ds->scale2) {
            lowscale = ds->scale2;
            scale = ds->scale1;
        } else {
            lowscale = ds->scale1;
            scale = ds->scale2;
        }
        if (scale < spr->scale ||
            (lowscale < spr->scale && !point_on_seg_side(spr->gx, spr->gy, ds->curline))) {
            if (ds->maskedcol)
                draw_grate(ds, r1, r2); /* behind the sprite: drawn first */
            continue; /* wall is behind the sprite */
        }

        int silhouette = ds->silhouette;
        if (spr->gz >= ds->bsilheight)
            silhouette &= ~SIL_BOTTOM;
        if (spr->gzt <= ds->tsilheight)
            silhouette &= ~SIL_TOP;

        for (int x = r1; x <= r2; x++) {
            if ((silhouette & SIL_BOTTOM) && clipbot[x] == -2)
                clipbot[x] = ds->sprbottomclip[x];
            if ((silhouette & SIL_TOP) && cliptop[x] == -2)
                cliptop[x] = ds->sprtopclip[x];
        }
    }

    for (int x = spr->x1; x <= spr->x2; x++) {
        if (clipbot[x] == -2)
            clipbot[x] = (int16_t)viewheight;
        if (cliptop[x] == -2)
            cliptop[x] = -1;
    }
    if (spr->water != NO_WATER) { /* what is under the water isn't seen */
        int y = (centeryfrac - fixed_mul(spr->water - viewz, spr->scale)) >> FRACBITS;
        for (int x = spr->x1; x <= spr->x2; x++)
            if (clipbot[x] > y)
                clipbot[x] = (int16_t)(y < 0 ? 0 : y);
    }
    mfloorclip = clipbot;
    mceilingclip = cliptop;
    draw_vis_sprite(spr);
}

void r_draw_masked(void)
{
    /* Sort far to near (insertion sort; the list is short). */
    int count = (int)(vissprite_p - vissprites);
    for (int i = 1; i < count; i++) {
        vissprite_t v = vissprites[i];
        int j = i - 1;
        while (j >= 0 && vissprites[j].scale > v.scale) {
            vissprites[j + 1] = vissprites[j];
            j--;
        }
        vissprites[j + 1] = v;
    }
    for (int i = 0; i < count; i++)
        draw_sprite(&vissprites[i]);
    /* what is left of the grates, farthest first */
    for (const drawseg_t *ds = ds_p - 1; ds >= drawsegs; ds--)
        if (ds->maskedcol)
            draw_grate(ds, ds->x1, ds->x2);
}

/* The hardware renderer asks for the same things, chosen the same way. */
void r_for_each_sprite(void (*fn)(const r_sprite_inst_t *inst, void *user), void *user)
{
    for (int s = 0; s < numsectors; s++) {
        const sector_t *sec = &sectors[s];
        for (const mobj_t *thing = sec->thinglist; thing; thing = thing->snext) {
            if ((thing->flags & MF_NODRAW) || thing->sprite < 0 || (r_hide_clutter && far_clutter(thing)))
                continue;
            int num = thing->sprite;
            if (thing->rotations) {
                angle_t an = r_point_to_angle(thing->x, thing->y) - thing->angle + (ANG45 / 2) * 9;
                num = thing->rotations[an >> 29];
            }
            r_sprite_inst_t in = { thing->x, thing->y, thing->z, num, thing->translation,
                                   (thing->flags & MF_FULLBRIGHT) != 0, thing->info->alpha,
                                   thing->info->glow, sec };
            fn(&in, user);
        }
    }
    for (int i = 0; i < MAX_PARTICLES; i++) {
        const particle_t *p = &particles[i];
        if (!p->tics)
            continue;
        r_sprite_inst_t in = { p->x, p->y, p->z, p->sprite, 0, p->bright, 0, 0, p->sector };
        fn(&in, user);
    }
    for (int i = MAX_MARKS; i < NUM_MARK_SLOTS; i++) {
        const mark_t *m = &marks[i];
        if (!m->used || abs(m->x - viewx) > CASING_REACH || abs(m->y - viewy) > CASING_REACH)
            continue;
        r_sprite_inst_t in = { m->x, m->y, m->sector->floorheight, m->sprite, 0, false, 0, 0, m->sector };
        fn(&in, user);
    }
    for (int i = 0; i < MAX_CRITTERS; i++) {
        const critter_t *c = &critters[i];
        if (!c->alive)
            continue;
        r_sprite_inst_t in = { c->x, c->y, c->sector->floorheight, p_critter_sprite(c, viewangle), 0, false,
                               0, 0, c->sector };
        fn(&in, user);
    }
}
