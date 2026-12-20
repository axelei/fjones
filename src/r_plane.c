/*
 * Floors and ceilings. While walls are drawn, the screen area above and
 * below them is recorded per column into "visplanes" (one per height, flat
 * and light level). Afterwards each visplane is turned into horizontal
 * spans, which have constant depth and so can be texture-mapped cheaply.
 */

#include "r_local.h"

extern unsigned leveltime;

#include <stdlib.h>
#include <string.h>

/* The planes' column arrays (a plane's top and bottom for each screen column) are
   made when a view first needs that many planes, so a level that never sees a
   view with a lot of them doesn't pay for them (on DOS the 320 planes would
   take 500 KB). If memory runs out, the extra planes overflow as above. */
#define MAXVISPLANES 384

visplane_t *floorplane, *ceilingplane;
VIEW_TABLE(int16_t, floorclip, R_MAX_W);
VIEW_TABLE(int16_t, ceilingclip, R_MAX_W);
int16_t *openings, *lastopening;
int maxopenings;

int r_overflow_planes, r_overflow_segs, r_overflow_sprites;
int r_peak_planes, r_peak_segs;
static visplane_t visplanes[MAXVISPLANES], *lastvisplane;
static VIEW_TABLE(int, spanstart, R_MAX_H);

/* Per-row cache: rows at the same plane height share distance and steps. */
static VIEW_TABLE(fixed_t, cachedheight, R_MAX_H);
static VIEW_TABLE(fixed_t, cacheddistance, R_MAX_H);
static VIEW_TABLE(fixed_t, cachedxstep, R_MAX_H);
static VIEW_TABLE(fixed_t, cachedystep, R_MAX_H);
static int planewidth; /* columns + 2 in each visplane array */

/* Gives back the planes' column arrays (they are made again as views need them):
   the next level loads into that memory, which on DOS is the difference. */
void r_plane_release(void)
{
    for (int i = 0; i < MAXVISPLANES; i++) {
        free(visplanes[i].top); /* top and bottom are one block */
        visplanes[i].top = visplanes[i].bottom = NULL;
    }
    lastvisplane = visplanes;
}

bool r_plane_resize(int w, int h)
{
    /* The big ones (planes, openings) are allocated everywhere: 800 wide
       they would take over 500 KB that 320x200 doesn't need. */
    free(openings);
    for (int i = 0; i < MAXVISPLANES; i++) {
        free(visplanes[i].top); /* top and bottom are one block */
        visplanes[i].top = visplanes[i].bottom = NULL;
    }
    planewidth = w + 2;
    maxopenings = w * 64;
    openings = calloc((size_t)maxopenings, sizeof *openings);
    if (!openings || !TABLE_SIZE(floorclip, w) || !TABLE_SIZE(ceilingclip, w) ||
        !TABLE_SIZE(spanstart, h) || !TABLE_SIZE(cachedheight, h) ||
        !TABLE_SIZE(cacheddistance, h) || !TABLE_SIZE(cachedxstep, h) || !TABLE_SIZE(cachedystep, h))
        return false;
    return true;
}

static fixed_t planeheight;
static fixed_t planescrollx, planescrolly;
static const uint8_t *const *planezlight;
static bool planemarked; /* some mark may be on this floor */
static fixed_t basexscale, baseyscale;

void r_clear_planes(void)
{
    for (int i = 0; i < viewwidth; i++) {
        floorclip[i] = (int16_t)viewheight;
        ceilingclip[i] = -1;
    }
    lastvisplane = visplanes;
    lastopening = openings;
    memset(cachedheight, 0, sizeof *cachedheight * (size_t)viewheight);

    angle_t angle = (viewangle - ANG90) >> ANGLETOFINESHIFT;
    basexscale = fixed_div(finecosine[angle], projection);
    baseyscale = -fixed_div(finesine[angle], projection);
}

static visplane_t *new_plane(fixed_t height, int picnum, int lightlevel, fixed_t sx, fixed_t sy)
{
    if (lastvisplane == visplanes + MAXVISPLANES) {
        r_overflow_planes++;
        return lastvisplane - 1; /* out of planes: reuse the last (glitches, no crash) */
    }
    visplane_t *pl = lastvisplane;
    if (!pl->top) {
        pl->top = calloc((size_t)2 * planewidth, sizeof *pl->top); /* zeros, as before */
        if (!pl->top) {
            r_overflow_planes++;
            return lastvisplane - 1;
        }
        pl->bottom = pl->top + planewidth;
    }
    lastvisplane++;
    if (lastvisplane - visplanes > r_peak_planes)
        r_peak_planes = (int)(lastvisplane - visplanes);
    pl->height = height;
    pl->picnum = picnum;
    pl->lightlevel = lightlevel;
    pl->scrollx = sx;
    pl->scrolly = sy;
    pl->minx = viewwidth;
    pl->maxx = -1;
    memset(pl->top, 0xFF, sizeof *pl->top * (size_t)planewidth); /* all PL_UNUSED */
    return pl;
}

fixed_t r_scroll_offset(int speed)
{
    if (!speed)
        return 0;
    /* a multiple of 4096 units comes back to the same picture whatever the texture's size */
    int64_t v = (int64_t)speed * (int64_t)(leveltime % 32768u) * FRACUNIT / 8;
    return (fixed_t)(v % ((int64_t)4096 * FRACUNIT));
}

visplane_t *r_find_plane(fixed_t height, int picnum, int lightlevel, fixed_t scrollx, fixed_t scrolly)
{
    if (picnum == FLAT_SKY) {
        height = 0; /* skies of one picture merge; lightlevel says which */
        scrollx = scrolly = 0;
    }
    for (visplane_t *pl = visplanes; pl < lastvisplane; pl++)
        if (pl->height == height && pl->picnum == picnum && pl->lightlevel == lightlevel &&
            pl->scrollx == scrollx && pl->scrolly == scrolly)
            return pl;
    return new_plane(height, picnum, lightlevel, scrollx, scrolly);
}

/* Returns a plane that can take columns start..stop: pl itself if those
   columns are still free in it, otherwise a fresh copy. */
visplane_t *r_check_plane(visplane_t *pl, int start, int stop)
{
    int intrl, intrh, unionl, unionh;
    if (start < pl->minx) {
        intrl = pl->minx;
        unionl = start;
    } else {
        unionl = pl->minx;
        intrl = start;
    }
    if (stop > pl->maxx) {
        intrh = pl->maxx;
        unionh = stop;
    } else {
        unionh = pl->maxx;
        intrh = stop;
    }

    int x;
    for (x = intrl; x <= intrh; x++)
        if (pl->top[x + 1] != PL_UNUSED)
            break;
    if (x > intrh) {
        pl->minx = unionl;
        pl->maxx = unionh;
        return pl;
    }

    visplane_t *copy = new_plane(pl->height, pl->picnum, pl->lightlevel, pl->scrollx, pl->scrolly);
    copy->minx = start;
    copy->maxx = stop;
    return copy;
}

bool r_flat_floors;
static uint8_t plane_colour; /* the plane being drawn, when floors are flat */

void r_set_flat_floors(bool on)
{
    r_flat_floors = on;
}

static void map_plane(int y, int x1, int x2)
{
    fixed_t distance;
    if (planeheight != cachedheight[y]) {
        cachedheight[y] = planeheight;
        distance = cacheddistance[y] = fixed_mul(planeheight, yslope[y]);
        ds_xstep = cachedxstep[y] = fixed_mul(distance, basexscale);
        ds_ystep = cachedystep[y] = fixed_mul(distance, baseyscale);
    } else {
        distance = cacheddistance[y];
        ds_xstep = cachedxstep[y];
        ds_ystep = cachedystep[y];
    }

    fixed_t length = fixed_mul(distance, distscale[x1]);
    angle_t angle = (viewangle + xtoviewangle[x1]) >> ANGLETOFINESHIFT;
    ds_xfrac = viewx + fixed_mul(finecosine[angle], length) - planescrollx;
    ds_yfrac = -viewy - fixed_mul(finesine[angle], length) + planescrolly;

    /* Next to the horizon the distance can overflow and come out negative:
       that is very far away too. */
    int index = distance >> LIGHTZSHIFT;
    if (index < 0 || index >= MAXLIGHTZ)
        index = MAXLIGHTZ - 1;
    ds_colormap = planezlight[index];
    ds_y = y;
    ds_x1 = x1;
    ds_x2 = x2;
    if (r_flat_floors)
        memset(ylookup[y] + columnofs[x1], ds_colormap[plane_colour], (size_t)(x2 - x1 + 1) << detailshift);
    else
        spanfunc();
    if (planemarked)
        r_draw_floor_marks(distance);
}

/* Converts the column extents of two neighbouring columns into spans:
   rows that end at column x - 1 are drawn, rows that start at x begin. */
static void make_spans(int x, int t1, int b1, int t2, int b2)
{
    while (t1 < t2 && t1 <= b1) {
        map_plane(t1, spanstart[t1], x - 1);
        t1++;
    }
    while (b1 > b2 && b1 >= t1) {
        map_plane(b1, spanstart[b1], x - 1);
        b1--;
    }
    while (t2 < t1 && t2 <= b2) {
        spanstart[t2] = x;
        t2++;
    }
    while (b2 > b1 && b2 >= t2) {
        spanstart[b2] = x;
        b2--;
    }
}

static void draw_sky(const visplane_t *pl)
{
    int sky = pl->lightlevel ? pl->lightlevel - 1 : skytexture;
    if (sky < 0 || sky >= r_texture_count())
        return;
    /* The sky is a cylinder: column by view angle, fixed vertical position,
       always full bright. 256 texels cover 90 degrees. */
    /* As tall on screen as in a 320 wide view: one texel a pixel there. */
    dc_iscale = r_lightscalemul; /* the same ratio: BASEWIDTH / r_view_w */
    dc_colormap = colormaps;
    fixed_t texturemid = 100 * FRACUNIT, iscale = dc_iscale; /* at the horizon */
    dc_mask = textures[sky].height - 1;
    /* Looking up shows rows above the top of the picture: there it is
       drawn again upside down, rather than wrapping to its bottom. Folded a
       few rows down: the first ones are dithered unlike the rest. */
    const fixed_t fold = 4 * FRACUNIT;
    int split = centery - (texturemid - fold) / iscale;
    for (int x = pl->minx; x <= pl->maxx; x++) {
        int yl = pl->top[x + 1], yh = pl->bottom[x + 1];
        if (yl == PL_UNUSED || yl > yh)
            continue;
        angle_t angle = (viewangle + xtoviewangle[x]) >> 22;
        dc_x = x;
        dc_source = r_get_column(sky, (int)angle);
        if (yl < split) {
            dc_yl = yl;
            dc_yh = yh < split ? yh : split - 1;
            dc_texturemid = 2 * fold - texturemid;
            dc_iscale = -iscale;
            colfunc();
        }
        if (yh >= split) {
            dc_yl = yl > split ? yl : split;
            dc_yh = yh;
            dc_texturemid = texturemid;
            dc_iscale = iscale;
            colfunc();
        }
    }
}

void r_draw_planes(void)
{
    r_find_floor_marks();
    for (visplane_t *pl = visplanes; pl < lastvisplane; pl++) {
        if (pl->minx > pl->maxx)
            continue;
        if (pl->picnum == FLAT_SKY) {
            draw_sky(pl);
            continue;
        }

        if (pl->picnum < 0 || pl->picnum >= r_flat_count() || !r_flat_pixels(pl->picnum)) {
            continue; /* (a picture that is not there: only a damaged level state gives one) */
        }
        ds_source = r_flat_pixels(pl->picnum);
        plane_colour = r_flat_colour(pl->picnum);
        planeheight = abs(pl->height - viewz);
        planescrollx = pl->scrollx;
        planescrolly = pl->scrolly;
        int light = (pl->lightlevel >> LIGHTSEGSHIFT) + r_extralight;
        if (light >= LIGHTLEVELS)
            light = LIGHTLEVELS - 1;
        if (light < 0)
            light = 0;
        planezlight = zlight[light];
        planemarked = pl->height < viewz && !pl->scrollx && !pl->scrolly &&
                      r_plane_marks(pl->height);

        pl->top[pl->maxx + 2] = PL_UNUSED;
        pl->top[pl->minx] = PL_UNUSED;
        for (int x = pl->minx; x <= pl->maxx + 1; x++)
            make_spans(x, pl->top[x], pl->bottom[x], pl->top[x + 1], pl->bottom[x + 1]);
    }
}
