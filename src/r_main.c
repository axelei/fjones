#include "r_local.h"
#include "r_scene.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gfx.h"
#include "pak.h"

static int fieldofview = FINEANGLES / 4; /* fine angles: 90 degrees */

fixed_t viewx, viewy, viewz;
angle_t viewangle;
fixed_t viewcos, viewsin;
int detailshift;
int viewwidth;
int viewheight = R_VIEW_H;
int r_view_w = R_VIEW_W, r_view_h = R_VIEW_H;
int centerx, centery;
fixed_t centerxfrac, centeryfrac;
fixed_t projection;
angle_t clipangle;
int viewangletox[FINEANGLES / 2];
VIEW_TABLE(angle_t, xtoviewangle, R_MAX_W + 1);
const uint8_t *colormaps;
const uint8_t *scalelight[LIGHTLEVELS][MAXLIGHTSCALE];
const uint8_t *zlight[LIGHTLEVELS][MAXLIGHTZ];
VIEW_TABLE(fixed_t, yslope, R_MAX_H);
VIEW_TABLE(fixed_t, distscale, R_MAX_W);
fixed_t r_lightscalemul = FRACUNIT;
static fixed_t maxscale = 64 * FRACUNIT; /* wall scales: up to 64 for 320 columns */
static bool view_ok;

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
    fixed_t num = fixed_mul(projection, sineb) * (1 << detailshift); /* (a product: shifting a negative number is not defined) */
    fixed_t den = fixed_mul(rw_distance, sinea);

    if (den > num >> FRACBITS) {
        fixed_t scale = fixed_div(num, den);
        if (scale > maxscale)
            scale = maxscale;
        else if (scale < 256)
            scale = 256;
        return scale;
    }
    return maxscale;
}


static void init_texture_mapping(void)
{
    fixed_t focallength = fixed_div(centerxfrac, finetangent[FINEANGLES / 4 + fieldofview / 2]);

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
            int scale = fixed_div(BASEWIDTH / 2 * FRACUNIT, (j + 1) << LIGHTZSHIFT);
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
            int level = startmap - j / DISTMAP; /* scales are made relative to BASEWIDTH */
            if (level < 0)
                level = 0;
            if (level >= NUMCOLORMAPS)
                level = NUMCOLORMAPS - 1;
            scalelight[i][j] = colormaps + level * 256;
        }
    }
}

fixed_t r_look;
static bool horizon_set; /* centery and yslope are right for horizon_rows */
static int horizon_rows; /* below the middle of the view */

/* Puts the horizon where r_look says, and works out how far away the
   floor or ceiling is on each row from there. */
static void set_horizon(void)
{
    fixed_t focal = projection << detailshift; /* in pixels of the full width */
    int rows = fixed_mul(r_look, focal) >> FRACBITS;
    if (horizon_set && rows == horizon_rows)
        return;
    horizon_set = true;
    horizon_rows = rows;
    centery = viewheight / 2 + rows;
    centeryfrac = centery * FRACUNIT;
    for (int i = 0; i < viewheight; i++) {
        fixed_t dy = ((i - centery) * FRACUNIT) + FRACUNIT / 2;
        yslope[i] = fixed_div(focal, abs(dy));
    }
}

void r_set_detail(int detail)
{
    if (detail < 0 || detail >= DETAIL_COUNT)
        detail = DETAIL_HIGH;
    detailshift = detail;
    if (!view_ok)
        return;
    viewwidth = r_view_w >> detailshift;
    viewheight = r_view_h;
    r_lightscalemul = (fixed_t)(((int64_t)BASEWIDTH << FRACBITS) / r_view_w);
    maxscale = (fixed_t)(((int64_t)64 * FRACUNIT * r_view_w) / BASEWIDTH);
    centerx = viewwidth / 2;
    centery = viewheight / 2;
    horizon_set = false;
    centerxfrac = centerx * FRACUNIT;
    centeryfrac = centery * FRACUNIT;
    /* How far away the screen is, in its own pixels: half its width at 90
       degrees, less for a wider view. */
    projection = fieldofview == FINEANGLES / 4
                     ? centerxfrac
                     : fixed_div(centerxfrac, finetangent[FINEANGLES / 4 + fieldofview / 2]);

    r_init_draw();
    init_texture_mapping();
    init_scale_light();

    for (int i = 0; i < viewwidth; i++) {
        fixed_t cosadj = abs(finecosine[xtoviewangle[i] >> ANGLETOFINESHIFT]);
        distscale[i] = fixed_div(FRACUNIT, cosadj);
    }
    for (int i = 0; i < r_view_w; i++) {
        screenheightarray[i] = (int16_t)viewheight;
        negonearray[i] = -1;
    }
}

void r_set_fov(int degrees)
{
    int fine = degrees * FINEANGLES / 360;
    if (fine == fieldofview)
        return;
    fieldofview = fine;
    r_set_detail(detailshift);
}

bool r_set_view(int w, int h)
{
    view_ok = TABLE_SIZE(xtoviewangle, w + 1) && TABLE_SIZE(yslope, h) && TABLE_SIZE(distscale, w) &&
              r_draw_resize(w, h) && r_plane_resize(w, h) && r_things_resize(w) && r_bsp_resize(w);
    r_view_w = w;
    r_view_h = h;
    r_set_detail(detailshift);
    return view_ok;
}

int r_detail(void)
{
    return detailshift;
}

/* Colour swaps, built by mkpak.py from data/translations/NAME.trans. */
uint8_t r_translations[NUMTRANSLATIONS + NUM_PLAYER_COLORS][256];
static const char *const translation_names[NUMTRANSLATIONS] = { NULL, "translations/red.lmp",
                                                                 "translations/grey.lmp",
                                                                 "translations/gobred.lmp",
                                                                 "translations/turretred.lmp",
                                                                 "translations/turretgreen.lmp" };

/* The shirt's colours, each as far from the others as this palette allows, and well away from the trousers and the
   skin (tools/pick_player_colors.py --min-val 0.7: a search for the largest least distance in Lab, over turning the
   hue and scaling the saturation and the brightness, on the shirt of the player sprites; none is darker than 0.7, so
   none reads as black in a dim level). The first is the sprite's own. */
static const struct {
    int shift;       /* degrees the hue turns */
    double sat, val; /* what saturation and brightness are multiplied by */
} player_colors[NUM_PLAYER_COLORS] = {
    { 0, 1, 1 },     { 270, 1, 1 },   { 150, 1, 0.7 }, { 320, 1, 1 },
    { 90, 1, 1 },    { 180, 0.3, 0.7 }, { 250, 1, 0.7 }, { 40, 1, 0.7 },
    { 100, 0.6, 1 }, { 30, 0.6, 0.7 }, { 340, 1, 1 },  { 290, 1, 0.7 },
    { 310, 0.3, 1 }, { 120, 1, 0.7 }, { 330, 1, 0.7 }, { 30, 1, 1 },
};

void r_make_player_colors(const void *palette)
{
    const gfx_color *pal = palette;
    for (int k = 0; k < NUM_PLAYER_COLORS; k++) {
        double shift = player_colors[k].shift;
        for (int c = 0; c < 256; c++) {
            double r = pal[c].r / 255.0, g = pal[c].g / 255.0, b = pal[c].b / 255.0;
            double mx = r > g ? (r > b ? r : b) : (g > b ? g : b);
            double mn = r < g ? (r < b ? r : b) : (g < b ? g : b);
            double d = mx - mn, h = 0, s = mx > 0 ? d / mx : 0;
            if (d > 0) {
                if (mx == r)
                    h = 60.0 * ((g - b) / d);
                else if (mx == g)
                    h = 60.0 * (2 + (b - r) / d);
                else
                    h = 60.0 * (4 + (r - g) / d);
                if (h < 0)
                    h += 360;
            }
            if (k == 0 || s < 0.25 || h < 170 || h > 270) { /* only the shirt's blues turn */
                r_translations[TR_PLAYER0 + k][c] = (uint8_t)c;
                continue;
            }
            h += shift;
            if (h >= 360)
                h -= 360;
            s *= player_colors[k].sat;
            if (s > 1)
                s = 1;
            mx *= player_colors[k].val;
            double hh = h / 60.0, f = hh - (int)hh, p = mx * (1 - s), q = mx * (1 - s * f), t = mx * (1 - s * (1 - f));
            double nr, ng, nb;
            switch ((int)hh % 6) {
            case 0: nr = mx; ng = t; nb = p; break;
            case 1: nr = q; ng = mx; nb = p; break;
            case 2: nr = p; ng = mx; nb = t; break;
            case 3: nr = p; ng = q; nb = mx; break;
            case 4: nr = t; ng = p; nb = mx; break;
            default: nr = mx; ng = p; nb = q; break;
            }
            int best = c, best_d = 1 << 30;
            for (int i = 0; i < 256; i++) {
                int dr = (int)(nr * 255) - pal[i].r, dg = (int)(ng * 255) - pal[i].g, db = (int)(nb * 255) - pal[i].b;
                int dist = 3 * dr * dr + 4 * dg * dg + 2 * db * db;
                if (dist < best_d) {
                    best_d = dist;
                    best = i;
                }
            }
            r_translations[TR_PLAYER0 + k][c] = (uint8_t)best;
        }
    }
}

int r_player_color(int color, int index)
{
    return r_translations[TR_PLAYER0 + (color & (NUM_PLAYER_COLORS - 1))][index & 255];
}

static const char *load_translations(void)
{
    static char error[96];
    for (int t = 0; t < NUMTRANSLATIONS; t++) {
        if (!translation_names[t]) {
            for (int c = 0; c < 256; c++)
                r_translations[t][c] = (uint8_t)c;
            continue;
        }
        uint32_t size;
        uint8_t *data = pak_load(translation_names[t], &size);
        if (!data)
            return pak_error();
        if (size != 256) {
            free(data);
            snprintf(error, sizeof error, "%s is not 256 bytes", translation_names[t]);
            return error;
        }
        memcpy(r_translations[t], data, 256);
        free(data);
    }
    return NULL;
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
    const char *err = load_translations();
    if (err) {
        free(colormap_data);
        colormap_data = NULL;
        colormaps = NULL;
        return err;
    }
    init_light_tables();
    if (!r_set_view(R_VIEW_W, R_VIEW_H))
        return "out of memory";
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

int r_extralight;



const uint8_t *r_light_colormap(int lightlevel)
{
    int light = (lightlevel >> LIGHTSEGSHIFT) + r_extralight;
    if (light < 0)
        light = 0;
    if (light >= LIGHTLEVELS)
        light = LIGHTLEVELS - 1;
    return scalelight[light][HUD_LIGHTSCALE];
}

const uint8_t *r_colormap(int level)
{
    if (level < 0)
        level = 0;
    if (level >= NUMCOLORMAPS)
        level = NUMCOLORMAPS - 1;
    return colormaps + level * 256;
}

void (*r_gpu_view)(fixed_t x, fixed_t y, fixed_t z, angle_t angle, fixed_t look);
void (*r_gpu_level)(void);

int r_fov_degrees(void)
{
    return fieldofview * 360 / FINEANGLES;
}

void r_walk_visible(void (*subsector)(int num), void (*seg)(const seg_t *seg))
{
    if (!view_ok)
        return;
    viewsin = finesine[viewangle >> ANGLETOFINESHIFT];
    viewcos = finecosine[viewangle >> ANGLETOFINESHIFT];
    validcount++;
    r_clear_clip_segs();
    r_clear_draw_segs();
    r_hw_subsector = subsector;
    r_hw_seg = seg;
    r_render_bsp_node(level_root_node());
    r_hw_subsector = NULL;
    r_hw_seg = NULL;
}

void r_walk_visible_from(fixed_t x, fixed_t y, void (*subsector)(int num), void (*seg)(const seg_t *seg))
{
    const fixed_t was_x = viewx, was_y = viewy;
    viewx = x;
    viewy = y;
    r_walk_visible(subsector, seg);
    viewx = was_x;
    viewy = was_y;
}

void r_render_view(fixed_t x, fixed_t y, fixed_t z, angle_t angle)
{
    if (r_gpu_view) {
        viewx = x;
        viewy = y;
        viewz = z;
        viewangle = angle;
        r_gpu_view(x, y, z, angle, r_look);
        gfx_key_begin(r_view_h, GPU_KEY_COLOR);
        return;
    }
    if (!view_ok)
        return;
    set_horizon();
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

    r_water_raise(viewz);
    r_render_bsp_node(level_root_node());
    r_add_particles();
    r_draw_planes();
    r_draw_masked();
    r_water_restore();
    r_draw_weather();
}
