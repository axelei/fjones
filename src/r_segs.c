/*
 * Wall segments: projects a visible column range of a seg and draws its
 * textures column by column, marking the floor and ceiling areas around it
 * for r_plane.c and saving clip info for sprites.
 */

#include "r_local.h"
#include "r_scene.h"

#include "marks.h"

#include <string.h>

angle_t rw_angle1;
angle_t rw_normalangle;
fixed_t rw_distance;

static bool segtextured, markfloor, markceiling;
static int midtexture, toptexture, bottomtexture;
static bool midflat, topflat, bottomflat; /* drawn in one colour */
static bool segcolumns; /* something needs the texture column of each */
/* The flat parts' columns waiting to be written four pixels at a time. Not
   where something is stuck on the wall: that is drawn over each column. */
static flat_group_t midgroup, topgroup, bottomgroup;
static bool grouped;
bool r_flat_walls;

void r_set_flat_walls(bool on)
{
    r_flat_walls = on;
}

static int16_t *maskedcol; /* of the seg being drawn, if it has a grate */
static int rw_x, rw_stopx;
static angle_t rw_centerangle;
static fixed_t rw_offset, rw_scale, rw_scalestep;
static fixed_t rw_midtexturemid, rw_toptexturemid, rw_bottomtexturemid;
static fixed_t pixhigh, pixlow, pixhighstep, pixlowstep;
static fixed_t topfrac, topstep, bottomfrac, bottomstep;
static const uint8_t *const *walllights;

/* Decals of the side being drawn. */
static const decal_t *segdecals;
static int segnumdecals;
/* And its bullet holes and the like: the ones to draw, and the texture
   columns they lie between, so the others cost one test. */
static const mark_t *segmarks[MAX_MARKS];
static int segnummarks, marksleft;
static unsigned marksspan;
static fixed_t decalbase;   /* the side's floor, relative to the eye */
static int decalorigin;     /* texture column of the side's start */

static void set_texture_column(int tex, int column, fixed_t texturemid)
{
    dc_source = r_get_column(tex, column);
    dc_mask = textures[tex].height - 1;
    dc_texturemid = texturemid;
}

/* One column of a part of the wall, textured or in its one colour. */
static void draw_part(int tex, int column, fixed_t texturemid, bool flat, flat_group_t *group)
{
    if (flat) {
        dc_source = &textures[tex].colour;
        if (grouped && dc_yl <= dc_yh)
            r_flat_add(group);
        else
            flatfunc();
    } else {
        set_texture_column(tex, column, texturemid);
        colfunc();
    }
}

/* One column of a picture stuck on the wall, its top `texturemid` above
   the eye, within screen rows lo..hi: masked, lit like the wall. */
static void draw_stuck_column(const sprite_t *spr, int col, fixed_t texturemid, int lo, int hi)
{
    fixed_t top = centeryfrac - fixed_mul(texturemid, rw_scale);
    for (const uint8_t *post = spr->columns[col]; *post != 0xFF; post += post[1] + 2) {
        fixed_t topscreen = top + rw_scale * post[0];
        fixed_t bottomscreen = topscreen + rw_scale * post[1];
        dc_yl = (topscreen + FRACUNIT - 1) >> FRACBITS;
        dc_yh = (bottomscreen - 1) >> FRACBITS;
        if (dc_yl < lo)
            dc_yl = lo;
        if (dc_yh > hi)
            dc_yh = hi;
        dc_texturemid = texturemid - post[0] * FRACUNIT;
        /* The scale and its inverse are both rounded, so the rows at either
           end can fall just outside the post's pixels: leave those out. */
        while (dc_yl <= dc_yh && dc_texturemid + (dc_yl - centery) * dc_iscale < 0)
            dc_yl++;
        while (dc_yl <= dc_yh &&
               dc_texturemid + (dc_yh - centery) * dc_iscale >= post[1] * FRACUNIT)
            dc_yh--;
        if (dc_yl <= dc_yh) {
            dc_source = post + 2;
            dc_mask = 255;
            colfunc();
        }
    }
}

/* Draws the decals and marks over this column of a wall part that covers
   screen rows lo..hi. */
static void draw_decals(int column, int lo, int hi)
{
    int u = column - decalorigin;
    for (int i = 0; i < segnumdecals; i++) {
        const decal_t *d = &segdecals[i];
        int pic = r_decal_pic(d);
        if (pic < 0)
            continue;
        const sprite_t *spr = r_sprite(pic);
        int col = u - ((d->x >> FRACBITS) - spr->width / 2);
        if (col < 0 || col >= spr->width)
            continue;
        draw_stuck_column(spr, col, r_decal_z(d, frontsector) - viewz + spr->height / 2 * FRACUNIT, lo, hi);
    }
    if ((unsigned)(u - marksleft) >= marksspan)
        return;
    for (int i = 0; i < segnummarks; i++) {
        const mark_t *m = segmarks[i];
        int col = u - m->left;
        if ((unsigned)col >= (unsigned)m->width)
            continue;
        const sprite_t *spr = r_sprite(m->sprite);
        draw_stuck_column(spr, col, decalbase + m->y + spr->height / 2 * FRACUNIT, lo, hi);
    }
}

/* Gathers the marks of a side that are where they were made. */
static void find_marks(const mark_t *m)
{
    int left = 0, right = 0;
    segnummarks = 0;
    for (; m; m = m->next) {
        if (!r_mark_shown(m))
            continue;
        if (!segnummarks || m->left < left)
            left = m->left;
        if (!segnummarks || m->left + m->width > right)
            right = m->left + m->width;
        segmarks[segnummarks++] = m;
    }
    marksleft = left;
    marksspan = (unsigned)(right - left);
}

static void render_seg_loop(void)
{
    int texturecolumn = 0;

    for (; rw_x < rw_stopx; rw_x++) {
        /* Top and bottom of the wall in this column, clipped to what is
           still open. */
        int yl = (topfrac + HEIGHTUNIT - 1) >> HEIGHTBITS;
        if (yl < ceilingclip[rw_x] + 1)
            yl = ceilingclip[rw_x] + 1;
        /* A wall that is wholly off the screen can be thousands of rows
           away: kept at its edge, or what is stored in the clip arrays wraps
           and a floor is drawn far past the screen. */
        if (yl > viewheight)
            yl = viewheight;

        if (markceiling) {
            int top = ceilingclip[rw_x] + 1;
            int bottom = yl - 1;
            if (bottom >= floorclip[rw_x])
                bottom = floorclip[rw_x] - 1;
            if (top <= bottom) {
                ceilingplane->top[rw_x + 1] = (uint16_t)top;
                ceilingplane->bottom[rw_x + 1] = (uint16_t)bottom;
            }
        }

        int yh = bottomfrac >> HEIGHTBITS;
        if (yh >= floorclip[rw_x])
            yh = floorclip[rw_x] - 1;
        if (yh < -1)
            yh = -1;

        if (markfloor) {
            int top = yh + 1;
            int bottom = floorclip[rw_x] - 1;
            if (top <= ceilingclip[rw_x])
                top = ceilingclip[rw_x] + 1;
            if (top <= bottom) {
                floorplane->top[rw_x + 1] = (uint16_t)top;
                floorplane->bottom[rw_x + 1] = (uint16_t)bottom;
            }
        }

        if (segtextured) {
            dc_colormap = walllights[r_scale_light(rw_scale)];
            dc_x = rw_x;
        }
        if (segcolumns) {
            angle_t angle = (rw_centerangle + xtoviewangle[rw_x]) >> ANGLETOFINESHIFT;
            if (angle >= FINEANGLES / 2)
                angle = FINEANGLES / 2 - 1; /* (the table ends at the wall's edge on one side; past it was another table) */
            texturecolumn = (rw_offset - fixed_mul(finetangent[angle], rw_distance)) >> FRACBITS;
            dc_iscale = (fixed_t)(0xffffffffu / (unsigned)rw_scale);
            if (maskedcol)
                maskedcol[rw_x] = (int16_t)texturecolumn;
        }

        if (midtexture >= 0) {
            /* Solid wall: fills the column, nothing behind it shows. */
            dc_yl = yl;
            dc_yh = yh;
            draw_part(midtexture, texturecolumn, rw_midtexturemid, midflat, &midgroup);
            if (segnumdecals || segnummarks)
                draw_decals(texturecolumn, yl, yh);
            ceilingclip[rw_x] = (int16_t)viewheight;
            floorclip[rw_x] = -1;
        } else {
            if (toptexture >= 0) {
                int mid = pixhigh >> HEIGHTBITS;
                pixhigh += pixhighstep;
                if (mid >= floorclip[rw_x])
                    mid = floorclip[rw_x] - 1;
                if (mid >= yl) {
                    dc_yl = yl;
                    dc_yh = mid;
                    draw_part(toptexture, texturecolumn, rw_toptexturemid, topflat, &topgroup);
                    if (segnumdecals || segnummarks)
                        draw_decals(texturecolumn, yl, mid);
                    ceilingclip[rw_x] = (int16_t)mid;
                } else {
                    ceilingclip[rw_x] = (int16_t)(yl - 1);
                }
            } else if (markceiling) {
                ceilingclip[rw_x] = (int16_t)(yl - 1);
            }

            if (bottomtexture >= 0) {
                int mid = (pixlow + HEIGHTUNIT - 1) >> HEIGHTBITS;
                pixlow += pixlowstep;
                if (mid <= ceilingclip[rw_x])
                    mid = ceilingclip[rw_x] + 1;
                if (mid <= yh) {
                    dc_yl = mid;
                    dc_yh = yh;
                    draw_part(bottomtexture, texturecolumn, rw_bottomtexturemid, bottomflat, &bottomgroup);
                    if (segnumdecals || segnummarks)
                        draw_decals(texturecolumn, mid, yh);
                    floorclip[rw_x] = (int16_t)mid;
                } else {
                    floorclip[rw_x] = (int16_t)(yh + 1);
                }
            } else if (markfloor) {
                floorclip[rw_x] = (int16_t)(yh + 1);
            }
        }

        rw_scale += rw_scalestep;
        topfrac += topstep;
        bottomfrac += bottomstep;
    }
}

void r_store_wall_range(int start, int stop)
{
    curline->linedef->flags |= ML_MAPPED; /* on screen: now on the map */

    if (r_hw_seg) { /* drawn elsewhere: it only wants to know */
        r_hw_seg(curline);
        return;
    }

    if (ds_p == &drawsegs[MAXDRAWSEGS]) {
        r_overflow_segs++;
        return;
    }

    if (ds_p - drawsegs + 1 > r_peak_segs)
        r_peak_segs = (int)(ds_p - drawsegs + 1);
    const side_t *sidedef = curline->sidedef;
    const line_t *linedef = curline->linedef;

    /* Perpendicular distance from the view to the wall's line. */
    rw_normalangle = curline->angle + ANG90;
    angle_t offsetangle = rw_normalangle - rw_angle1;
    if (offsetangle > ANG180)
        offsetangle = 0u - offsetangle;
    if (offsetangle > ANG90)
        offsetangle = ANG90;
    angle_t distangle = ANG90 - offsetangle;
    fixed_t hyp = r_point_to_dist(curline->v1->x, curline->v1->y);
    rw_distance = fixed_mul(hyp, finesine[distangle >> ANGLETOFINESHIFT]);

    ds_p->x1 = rw_x = start;
    ds_p->x2 = stop;
    ds_p->curline = curline;
    rw_stopx = stop + 1;

    rw_scale = ds_p->scale1 = r_scale_from_global_angle(viewangle + xtoviewangle[start]);
    if (stop > start) {
        ds_p->scale2 = r_scale_from_global_angle(viewangle + xtoviewangle[stop]);
        ds_p->scalestep = rw_scalestep = (ds_p->scale2 - rw_scale) / (stop - start);
    } else {
        ds_p->scale2 = ds_p->scale1;
        ds_p->scalestep = rw_scalestep = 0;
    }

    fixed_t worldtop = frontsector->ceilingheight - viewz;
    fixed_t worldbottom = frontsector->floorheight - viewz;
    fixed_t worldhigh = 0, worldlow = 0;

    midtexture = toptexture = bottomtexture = -1;

    if (!backsector) {
        midtexture = sidedef->midtexture;
        markfloor = markceiling = true;
        if (linedef->flags & ML_DONTPEGBOTTOM) {
            fixed_t vtop = frontsector->floorheight + textures[midtexture].height * FRACUNIT;
            rw_midtexturemid = vtop - viewz;
        } else {
            rw_midtexturemid = worldtop;
        }
        rw_midtexturemid += sidedef->rowoffset + r_scroll_offset(sidedef->scrolly);

        ds_p->silhouette = SIL_TOP | SIL_BOTTOM;
        ds_p->sprtopclip = screenheightarray;
        ds_p->sprbottomclip = negonearray;
        ds_p->bsilheight = FIXED_MAX;
        ds_p->tsilheight = FIXED_MIN;
    } else {
        ds_p->sprtopclip = ds_p->sprbottomclip = NULL;
        ds_p->silhouette = 0;

        if (frontsector->floorheight > backsector->floorheight) {
            ds_p->silhouette = SIL_BOTTOM;
            ds_p->bsilheight = frontsector->floorheight;
        } else if (backsector->floorheight > viewz) {
            ds_p->silhouette = SIL_BOTTOM;
            ds_p->bsilheight = FIXED_MAX;
        }
        if (frontsector->ceilingheight < backsector->ceilingheight) {
            ds_p->silhouette |= SIL_TOP;
            ds_p->tsilheight = frontsector->ceilingheight;
        } else if (backsector->ceilingheight < viewz) {
            ds_p->silhouette |= SIL_TOP;
            ds_p->tsilheight = FIXED_MIN;
        }
        if (backsector->ceilingheight <= frontsector->floorheight) {
            ds_p->sprbottomclip = negonearray;
            ds_p->bsilheight = FIXED_MAX;
            ds_p->silhouette |= SIL_BOTTOM;
        }
        if (backsector->floorheight >= frontsector->ceilingheight) {
            ds_p->sprtopclip = screenheightarray;
            ds_p->tsilheight = FIXED_MIN;
            ds_p->silhouette |= SIL_TOP;
        }

        worldhigh = backsector->ceilingheight - viewz;
        worldlow = backsector->floorheight - viewz;

        /* Two sky ceilings side by side: no upper wall between them. */
        if (frontsector->ceilingpic == FLAT_SKY && backsector->ceilingpic == FLAT_SKY)
            worldtop = worldhigh;

        markfloor = worldlow != worldbottom ||
                    backsector->floorpic != frontsector->floorpic ||
                    sector_light(backsector) != sector_light(frontsector);
        markceiling = worldhigh != worldtop ||
                      backsector->ceilingpic != frontsector->ceilingpic ||
                      sector_light(backsector) != sector_light(frontsector);
        if (backsector->ceilingheight <= frontsector->floorheight ||
            backsector->floorheight >= frontsector->ceilingheight)
            markceiling = markfloor = true; /* closed door */

        if (worldhigh < worldtop && sidedef->toptexture >= 0) {
            toptexture = sidedef->toptexture;
            if (linedef->flags & ML_DONTPEGTOP) {
                rw_toptexturemid = worldtop;
            } else {
                /* Anchored to the lower ceiling, so a door face moves with
                   the door. */
                fixed_t vtop = backsector->ceilingheight + textures[toptexture].height * FRACUNIT;
                rw_toptexturemid = vtop - viewz;
            }
        }
        if (worldlow > worldbottom && sidedef->bottomtexture >= 0) {
            bottomtexture = sidedef->bottomtexture;
            rw_bottomtexturemid = (linedef->flags & ML_DONTPEGBOTTOM) ? worldtop : worldlow;
        }
        /* (added as unsigned: a level a damaged packet has put absurd heights in must not overflow) */
        rw_toptexturemid = (fixed_t)((uint32_t)rw_toptexturemid + (uint32_t)(sidedef->rowoffset + r_scroll_offset(sidedef->scrolly)));
        rw_bottomtexturemid = (fixed_t)((uint32_t)rw_bottomtexturemid + (uint32_t)(sidedef->rowoffset + r_scroll_offset(sidedef->scrolly)));
    }

    /* A grate is drawn later, with the sprites: keep its columns, and the
       clip edges on both sides. */
    maskedcol = NULL;
    if (backsector && sidedef->maskedpic >= 0 && lastopening + (stop + 1 - start) <= openings + maxopenings) {
        maskedcol = lastopening - start;
        lastopening += stop + 1 - start;
        if (!(ds_p->silhouette & SIL_TOP)) {
            ds_p->silhouette |= SIL_TOP;
            ds_p->tsilheight = FIXED_MIN;
        }
        if (!(ds_p->silhouette & SIL_BOTTOM)) {
            ds_p->silhouette |= SIL_BOTTOM;
            ds_p->bsilheight = FIXED_MAX;
        }
    }
    ds_p->maskedcol = maskedcol;

    segtextured = midtexture >= 0 || toptexture >= 0 || bottomtexture >= 0 || maskedcol;
    segdecals = sidedef->decals;
    segnumdecals = segtextured ? sidedef->numdecals : 0;
    find_marks(segtextured ? sidedef->marks : NULL);
    /* Walls in one colour, but for what the player can work: doors, lifts and
       what has a switch. A door that passes for a wall stays one. */
    midflat = topflat = bottomflat = false;
    if (r_flat_walls && !LINE_IS_SWITCH(linedef) && linedef->special != SPECIAL_SHOOT) {
        midflat = topflat = bottomflat = true;
        if (backsector && !(backsector->flags & (SF_HIDDEN | SF_BREAKABLE))) {
            topflat = backsector->type != SECTOR_DOOR;
            bottomflat = backsector->type != SECTOR_LIFT;
        }
    }
    segcolumns = maskedcol || segnumdecals || segnummarks ||
                 (midtexture >= 0 && !midflat) || (toptexture >= 0 && !topflat) ||
                 (bottomtexture >= 0 && !bottomflat);
    decalbase = r_real_floor(frontsector) - viewz;
    decalorigin = sidedef->textureoffset >> FRACBITS;
    if (segtextured) {
        offsetangle = rw_normalangle - rw_angle1;
        if (offsetangle > ANG180)
            offsetangle = 0u - offsetangle;
        if (offsetangle > ANG90)
            offsetangle = ANG90;
        rw_offset = fixed_mul(hyp, finesine[offsetangle >> ANGLETOFINESHIFT]);
        if (rw_normalangle - rw_angle1 < ANG180)
            rw_offset = -rw_offset;
        rw_offset += sidedef->textureoffset + curline->offset + r_scroll_offset(sidedef->scrollx);
        rw_centerangle = ANG90 + viewangle - rw_normalangle;

        /* Fake contrast: east-west walls lighter, north-south darker. */
        int lightnum = (sector_light(frontsector) >> LIGHTSEGSHIFT) + r_extralight;
        if (curline->v1->y == curline->v2->y)
            lightnum--;
        else if (curline->v1->x == curline->v2->x)
            lightnum++;
        if (lightnum < 0)
            lightnum = 0;
        if (lightnum >= LIGHTLEVELS)
            lightnum = LIGHTLEVELS - 1;
        walllights = scalelight[lightnum];
    }

    /* Planes that can't be seen from this height. */
    if (frontsector->floorheight >= viewz)
        markfloor = false;
    if (frontsector->ceilingheight <= viewz && frontsector->ceilingpic != FLAT_SKY)
        markceiling = false;
    if (!floorplane)
        markfloor = false;
    if (!ceilingplane)
        markceiling = false;

    worldtop >>= 4;
    worldbottom >>= 4;
    topstep = -fixed_mul(rw_scalestep, worldtop);
    topfrac = (centeryfrac >> 4) - fixed_mul(worldtop, rw_scale);
    bottomstep = -fixed_mul(rw_scalestep, worldbottom);
    bottomfrac = (centeryfrac >> 4) - fixed_mul(worldbottom, rw_scale);

    if (backsector) {
        worldhigh >>= 4;
        worldlow >>= 4;
        if (worldhigh < worldtop) {
            pixhigh = (centeryfrac >> 4) - fixed_mul(worldhigh, rw_scale);
            pixhighstep = -fixed_mul(rw_scalestep, worldhigh);
        }
        if (worldlow > worldbottom) {
            pixlow = (centeryfrac >> 4) - fixed_mul(worldlow, rw_scale);
            pixlowstep = -fixed_mul(rw_scalestep, worldlow);
        }
    }

    if (markceiling)
        ceilingplane = r_check_plane(ceilingplane, rw_x, rw_stopx - 1);
    if (markfloor)
        floorplane = r_check_plane(floorplane, rw_x, rw_stopx - 1);

    grouped = !segnumdecals && !segnummarks;
    render_seg_loop();
    r_flat_flush(&midgroup);
    r_flat_flush(&topgroup);
    r_flat_flush(&bottomgroup);

    /* Save the clip edges for sprites drawn behind this wall later. */
    int width = rw_stopx - start;
    if ((ds_p->silhouette & SIL_TOP) && !ds_p->sprtopclip) {
        if (lastopening + width <= openings + maxopenings) {
            memcpy(lastopening, ceilingclip + start, sizeof(int16_t) * (size_t)width);
            ds_p->sprtopclip = lastopening - start;
            lastopening += width;
        } else {
            ds_p->silhouette &= ~SIL_TOP;
        }
    }
    if ((ds_p->silhouette & SIL_BOTTOM) && !ds_p->sprbottomclip) {
        if (lastopening + width <= openings + maxopenings) {
            memcpy(lastopening, floorclip + start, sizeof(int16_t) * (size_t)width);
            ds_p->sprbottomclip = lastopening - start;
            lastopening += width;
        } else {
            ds_p->silhouette &= ~SIL_BOTTOM;
        }
    }
    ds_p++;
}
