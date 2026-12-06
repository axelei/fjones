#ifndef FJ_R_LOCAL_H
#define FJ_R_LOCAL_H

/* Renderer internals shared between the r_*.c files. */

#include "level.h"
#include "play.h"
#include "render.h"

#define SCREENWIDTH 320 /* framebuffer pitch */

/* Lighting */
#define LIGHTLEVELS     16
#define LIGHTSEGSHIFT   4
#define MAXLIGHTSCALE   48
#define LIGHTSCALESHIFT 12
#define MAXLIGHTZ       128
#define LIGHTZSHIFT     20
#define NUMCOLORMAPS    32
#define DISTMAP         2

/* Wall heights are kept with HEIGHTBITS of fraction while stepping. */
#define HEIGHTBITS 12
#define HEIGHTUNIT (1 << HEIGHTBITS)

#define MINZ (FRACUNIT * 4)

/* r_main.c: view state */
extern fixed_t viewx, viewy, viewz;
extern angle_t viewangle;
extern fixed_t viewcos, viewsin;
extern int detailshift;
extern int viewwidth;   /* rendered columns */
extern int viewheight;
extern int centerx, centery;
extern fixed_t centerxfrac, centeryfrac;
extern fixed_t projection;
extern angle_t clipangle;
extern int viewangletox[FINEANGLES / 2];
extern angle_t xtoviewangle[R_VIEW_W + 1];
extern const uint8_t *colormaps;
extern const uint8_t *scalelight[LIGHTLEVELS][MAXLIGHTSCALE];
extern const uint8_t *zlight[LIGHTLEVELS][MAXLIGHTZ];
extern fixed_t yslope[R_VIEW_H];
extern fixed_t distscale[R_VIEW_W];

angle_t r_point_to_angle(fixed_t x, fixed_t y);
fixed_t r_point_to_dist(fixed_t x, fixed_t y);
fixed_t r_scale_from_global_angle(angle_t visangle);

/* r_data.c */
typedef struct {
    char name[32];
    int width, height;
    const uint8_t *pixels; /* column-major */
    void *data;
} texture_t;
extern texture_t *textures;
static inline const uint8_t *r_get_column(int tex, int col)
{
    const texture_t *t = &textures[tex];
    return t->pixels + (col & (t->width - 1)) * t->height;
}
const uint8_t *r_flat_pixels(int flat);

/* r_draw.c: column and span drawers, parameters passed in globals */
extern int dc_x, dc_yl, dc_yh;
extern fixed_t dc_iscale, dc_texturemid;
extern const uint8_t *dc_source, *dc_colormap;
extern int dc_mask;
extern int ds_y, ds_x1, ds_x2;
extern fixed_t ds_xfrac, ds_yfrac, ds_xstep, ds_ystep;
extern const uint8_t *ds_source, *ds_colormap;
extern uint8_t *ylookup[R_VIEW_H];
extern int columnofs[R_VIEW_W];
extern void (*colfunc)(void);
extern void (*spanfunc)(void);
void r_init_draw(void);

/* r_bsp.c */
typedef struct {
    seg_t *curline;
    int x1, x2;
    fixed_t scale1, scale2, scalestep;
    int silhouette; /* SIL_* */
    fixed_t bsilheight, tsilheight;
    int16_t *sprtopclip, *sprbottomclip;
} drawseg_t;
#define SIL_BOTTOM 1
#define SIL_TOP    2
#define MAXDRAWSEGS 256
extern drawseg_t drawsegs[MAXDRAWSEGS], *ds_p;
extern seg_t *curline;
extern sector_t *frontsector, *backsector;
void r_clear_clip_segs(void);
void r_clear_draw_segs(void);
void r_render_bsp_node(unsigned bspnum);

/* r_segs.c */
extern angle_t rw_angle1;
void r_store_wall_range(int start, int stop);

/* r_plane.c */
typedef struct {
    fixed_t height;
    int picnum, lightlevel;
    int minx, maxx;
    /* Indexed x + 1, so x = -1 and x = R_VIEW_W are valid sentinels. */
    uint8_t top[R_VIEW_W + 2], bottom[R_VIEW_W + 2];
} visplane_t;
#define PL_UNUSED 0xFF
extern visplane_t *floorplane, *ceilingplane;
extern int16_t floorclip[R_VIEW_W], ceilingclip[R_VIEW_W];
#define MAXOPENINGS (R_VIEW_W * 64)
extern int16_t openings[MAXOPENINGS], *lastopening;
void r_clear_planes(void);
visplane_t *r_find_plane(fixed_t height, int picnum, int lightlevel);
visplane_t *r_check_plane(visplane_t *pl, int start, int stop);
void r_draw_planes(void);

/* r_things.c */
extern int16_t screenheightarray[R_VIEW_W], negonearray[R_VIEW_W];
void r_clear_sprites(void);
void r_add_sprites(sector_t *sec);
void r_draw_masked(void);

#endif
