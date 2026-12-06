#include "r_local.h"

#include <stdlib.h>
#include <string.h>

#include "pak.h"

#define FIELDOFVIEW 2048 /* fine angles: 90 degrees */

fixed_t viewx, viewy, viewz;
angle_t viewangle;
fixed_t viewcos, viewsin;
int detailshift;
int viewwidth;
int viewheight = R_VIEW_H;
int centerx, centery;
fixed_t centerxfrac, centeryfrac;
fixed_t projection;
angle_t clipangle;
int viewangletox[FINEANGLES / 2];
angle_t xtoviewangle[R_VIEW_W + 1];
const uint8_t *colormaps;
const uint8_t *scalelight[LIGHTLEVELS][MAXLIGHTSCALE];
const uint8_t *zlight[LIGHTLEVELS][MAXLIGHTZ];
fixed_t yslope[R_VIEW_H];
fixed_t distscale[R_VIEW_W];

static uint8_t *colormap_data;

angle_t r_point_to_angle(fixed_t x, fixed_t y)
{
    return vector_to_angle(x - viewx, y - viewy);
}

fixed_t r_point_to_dist(fixed_t x, fixed_t y)
{
    fixed_t dx = abs(x - viewx), dy = abs(y - viewy);
    if (dy > dx) {
        fixed_t t = dx;
        dx = dy;
        dy = t;
    }
    if (dx == 0)
        return 0;
    angle_t angle = (tantoangle[fixed_div(dy, dx) >> 5] + ANG90) >> ANGLETOFINESHIFT;
    return fixed_div(dx, finesine[angle]);
}

/* Scale (pixels per map unit) of a wall point seen at visangle; uses the
   rw_distance / rw_normalangle of the wall being set up in r_segs.c. */
extern fixed_t rw_distance;
extern angle_t rw_normalangle;

fixed_t r_scale_from_global_angle(angle_t visangle)
{
    angle_t anglea = ANG90 + (visangle - viewangle);
    angle_t angleb = ANG90 + (visangle - rw_normalangle);
    fixed_t sinea = finesine[anglea >> ANGLETOFINESHIFT];
    fixed_t sineb = finesine[angleb >> ANGLETOFINESHIFT];
    fixed_t num = fixed_mul(projection, sineb) << detailshift;
    fixed_t den = fixed_mul(rw_distance, sinea);

    if (den > num >> FRACBITS) {
        fixed_t scale = fixed_div(num, den);
        if (scale > 64 * FRACUNIT)
            scale = 64 * FRACUNIT;
        else if (scale < 256)
            scale = 256;
        return scale;
    }
    return 64 * FRACUNIT;
}

static void init_texture_mapping(void)
{
    fixed_t focallength = fixed_div(centerxfrac, finetangent[FINEANGLES / 4 + FIELDOFVIEW / 2]);

    for (int i = 0; i < FINEANGLES / 2; i++) {
        int t;
        if (finetangent[i] > FRACUNIT * 2)
            t = -1;
        else if (finetangent[i] < -FRACUNIT * 2)
            t = viewwidth + 1;
        else {
            t = fixed_mul(finetangent[i], focallength);
            t = (centerxfrac - t + FRACUNIT - 1) >> FRACBITS;
            if (t < -1)
                t = -1;
            else if (t > viewwidth + 1)
                t = viewwidth + 1;
        }
        viewangletox[i] = t;
    }

    /* xtoviewangle[x]: the smallest angle that maps to column x. */
    for (int x = 0; x <= viewwidth; x++) {
        int i = 0;
        while (viewangletox[i] > x)
            i++;
        xtoviewangle[x] = ((angle_t)i << ANGLETOFINESHIFT) - ANG90;
    }

    for (int i = 0; i < FINEANGLES / 2; i++) {
        if (viewangletox[i] == -1)
            viewangletox[i] = 0;
        else if (viewangletox[i] == viewwidth + 1)
            viewangletox[i] = viewwidth;
    }
    clipangle = xtoviewangle[0];
}

static void init_light_tables(void)
{
    /* Planes: darker with distance. */
    for (int i = 0; i < LIGHTLEVELS; i++) {
        int startmap = ((LIGHTLEVELS - 1 - i) * 2) * NUMCOLORMAPS / LIGHTLEVELS;
        for (int j = 0; j < MAXLIGHTZ; j++) {
            int scale = fixed_div(SCREENWIDTH / 2 * FRACUNIT, (j + 1) << LIGHTZSHIFT);
            scale >>= LIGHTSCALESHIFT;
            int level = startmap - scale / DISTMAP;
            if (level < 0)
                level = 0;
            if (level >= NUMCOLORMAPS)
                level = NUMCOLORMAPS - 1;
            zlight[i][j] = colormaps + level * 256;
        }
    }
}

static void init_scale_light(void)
{
    /* Walls and sprites: darker as their scale gets smaller. */
    for (int i = 0; i < LIGHTLEVELS; i++) {
        int startmap = ((LIGHTLEVELS - 1 - i) * 2) * NUMCOLORMAPS / LIGHTLEVELS;
        for (int j = 0; j < MAXLIGHTSCALE; j++) {
            int level = startmap - j * SCREENWIDTH / (viewwidth << detailshift) / DISTMAP;
            if (level < 0)
                level = 0;
            if (level >= NUMCOLORMAPS)
                level = NUMCOLORMAPS - 1;
            scalelight[i][j] = colormaps + level * 256;
        }
    }
}

void r_set_detail(int detail)
{
    if (detail < 0 || detail >= DETAIL_COUNT)
        detail = DETAIL_HIGH;
    detailshift = detail;
    viewwidth = R_VIEW_W >> detailshift;
    viewheight = R_VIEW_H;
    centerx = viewwidth / 2;
    centery = viewheight / 2;
    centerxfrac = centerx * FRACUNIT;
    centeryfrac = centery * FRACUNIT;
    projection = centerxfrac;

    r_init_draw();
    init_texture_mapping();
    init_scale_light();

    for (int i = 0; i < viewheight; i++) {
        fixed_t dy = ((i - viewheight / 2) * FRACUNIT) + FRACUNIT / 2;
        yslope[i] = fixed_div((viewwidth << detailshift) / 2 * FRACUNIT, abs(dy));
    }
    for (int i = 0; i < viewwidth; i++) {
        fixed_t cosadj = abs(finecosine[xtoviewangle[i] >> ANGLETOFINESHIFT]);
        distscale[i] = fixed_div(FRACUNIT, cosadj);
    }
    for (int i = 0; i < R_VIEW_W; i++) {
        screenheightarray[i] = (int16_t)viewheight;
        negonearray[i] = -1;
    }
}

int r_detail(void)
{
    return detailshift;
}

const char *r_init(void)
{
    uint32_t size;
    colormap_data = pak_load("colormap.lmp", &size);
    if (!colormap_data)
        return pak_error();
    if (size < NUMCOLORMAPS * 256) {
        free(colormap_data);
        colormap_data = NULL;
        return "colormap.lmp is too small";
    }
    colormaps = colormap_data;
    init_light_tables();
    r_set_detail(DETAIL_HIGH);
    return NULL;
}

void r_shutdown(void)
{
    r_free_resources();
    free(colormap_data);
    colormap_data = NULL;
    colormaps = NULL;
}

const uint8_t *r_light_colormap(int lightlevel)
{
    int light = lightlevel >> LIGHTSEGSHIFT;
    if (light < 0)
        light = 0;
    if (light >= LIGHTLEVELS)
        light = LIGHTLEVELS - 1;
    return scalelight[light][MAXLIGHTSCALE - 1];
}

const uint8_t *r_colormap(int level)
{
    if (level < 0)
        level = 0;
    if (level >= NUMCOLORMAPS)
        level = NUMCOLORMAPS - 1;
    return colormaps + level * 256;
}

void r_render_view(fixed_t x, fixed_t y, fixed_t z, angle_t angle)
{
    viewx = x;
    viewy = y;
    viewz = z;
    viewangle = angle;
    viewsin = finesine[angle >> ANGLETOFINESHIFT];
    viewcos = finecosine[angle >> ANGLETOFINESHIFT];
    validcount++;

    r_clear_clip_segs();
    r_clear_draw_segs();
    r_clear_planes();
    r_clear_sprites();

    r_render_bsp_node(level_root_node());
    r_draw_planes();
    r_draw_masked();
}
