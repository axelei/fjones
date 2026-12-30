#ifndef FJ_R_LOCAL_H
#define FJ_R_LOCAL_H

/* Renderer internals shared between the r_*.c files. */

#include "level.h"
#include "platform/caps.h"
#include "play.h"
#include "render.h"

/* Lighting by distance is tuned for a view this wide; wider views have
   larger scales for the same distance. */
#define BASEWIDTH 320

/* Per-column and per-row tables. DOS goes up to 800x600: there they are
   fixed arrays, quicker to reach on a 486; elsewhere the view can be any
   size and they are allocated. VIEW_TABLE declares one; TABLE_SIZE makes
   it hold n entries (false if it can't). */
#if FJ_LOW_MEMORY
#define R_MAX_W 800
#define R_MAX_H 600
#define VIEW_TABLE(type, name, n) type name[n]
#define TABLE_SIZE(name, n) ((size_t)(n) <= sizeof name / sizeof *name)
#else
#define VIEW_TABLE(type, name, n) type *name
#define TABLE_SIZE(name, n) (free(name), (name = calloc((size_t)(n), sizeof *name)) != NULL)
#endif

/* The most sprites there can be (the hardware renderers have tables of them too). */
#if FJ_LOW_MEMORY
#define MAX_SPRITES 1152 /* (the 8 MB machine counts every KB; there are some 900) */
#else
#define MAX_SPRITES 1536
#endif

/* Lighting */
#define LIGHTLEVELS     16
#define LIGHTSEGSHIFT   4
/* Walls and sprites get one step brighter for every 2 of this, up to full
   brightness for the darkest sector: 48 stopped short of it for anything close,
   where the hardware renderers go on (1280 / distance, the same). */
#define MAXLIGHTSCALE   128
#define HUD_LIGHTSCALE  47 /* the weapon's brightness */
#define LIGHTSCALESHIFT 12
#define MAXLIGHTZ       128
#define LIGHTZSHIFT     20
#define NUMCOLORMAPS    32
#define DISTMAP         2 /* one table less of darkening for every 2 steps of scale, as Doom */
/* The table a sector of light step i (0 to 15) starts from, far away. Doom has
   4 tables a step: these maps use its lower lights over big areas, which went
   black in the distance. The hardware renderers use the same (8/3). */
#define LIGHT_START(i)  ((LIGHTLEVELS - 1 - (i)) * 8 / 3)

/* Wall heights are kept with HEIGHTBITS of fraction while stepping. */
#define HEIGHTBITS 12
#define HEIGHTUNIT (1 << HEIGHTBITS)

#define MINZ (FRACUNIT * 4)

/* r_main.c: view state */
extern fixed_t viewx, viewy, viewz;
extern angle_t viewangle;
extern fixed_t viewcos, viewsin;
extern int detailshift;
extern bool r_flat_floors;               /* r_set_flat_floors */
uint8_t r_flat_colour(int flat);         /* the one colour that stands for a flat */
extern int viewwidth;   /* rendered columns */
extern int viewheight;
extern int centerx, centery;
extern fixed_t centerxfrac, centeryfrac;
extern fixed_t projection;
extern angle_t clipangle;
extern int viewangletox[FINEANGLES / 2];
extern VIEW_TABLE(angle_t, xtoviewangle, R_MAX_W + 1);
extern const uint8_t *colormaps;
extern const uint8_t *scalelight[LIGHTLEVELS][MAXLIGHTSCALE];
extern const uint8_t *zlight[LIGHTLEVELS][MAXLIGHTZ];
extern VIEW_TABLE(fixed_t, yslope, R_MAX_H);
extern VIEW_TABLE(fixed_t, distscale, R_MAX_W);
/* Light table index of a wall or sprite scale (pixels per unit, as for a
   full-width view). */
extern fixed_t r_lightscalemul; /* BASEWIDTH / r_view_w */
static inline int r_scale_light(fixed_t scale)
{
    int index = (r_lightscalemul == FRACUNIT ? scale : fixed_mul(scale, r_lightscalemul)) >>
                LIGHTSCALESHIFT;
    /* unsigned: an overflowed, negative index is out of the table too */
    return (unsigned)index >= MAXLIGHTSCALE ? MAXLIGHTSCALE - 1 : index;
}

angle_t r_point_to_angle(fixed_t x, fixed_t y);
fixed_t r_point_to_dist(fixed_t x, fixed_t y);
fixed_t r_scale_from_global_angle(angle_t visangle);

/* r_data.c */
typedef struct {
    char name[32];
    int width, height;
    const uint8_t *pixels; /* column-major */
    void *data;
    uint8_t colour;        /* the one colour that stands for it */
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
extern const uint8_t *dc_translation; /* transcolfunc: colours swapped first */
extern uint8_t r_translations[NUMTRANSLATIONS + NUM_PLAYER_COLORS][256];
extern int dc_mask;
extern int ds_y, ds_x1, ds_x2;
extern fixed_t ds_xfrac, ds_yfrac, ds_xstep, ds_ystep;
extern const uint8_t *ds_source, *ds_colormap;
extern VIEW_TABLE(uint8_t *, ylookup, R_MAX_H);
extern VIEW_TABLE(int, columnofs, R_MAX_W);
extern int r_pitch;       /* bytes from a pixel to the one below */
extern void (*colfunc)(void);
extern void (*flatfunc)(void); /* the column in one colour, *dc_source */
/* Neighbouring columns in one colour each, held to be written together: four
   pixels, a row at a time. */
typedef struct {
    int x;             /* the first of them, a multiple of the group */
    unsigned have;     /* which are in: a bit each */
    int yl[4], yh[4];
    uint8_t c[4];      /* already lit */
} flat_group_t;
void r_flat_add(flat_group_t *g);    /* the column set up for flatfunc */
void r_flat_flush(flat_group_t *g);
extern bool r_flat_walls;      /* r_set_flat_walls */
extern void (*transcolfunc)(void);
extern void (*spanfunc)(void);
void r_init_draw(void);
bool r_draw_resize(int w, int h);

/* r_bsp.c */
typedef struct {
    seg_t *curline;
    int x1, x2;
    fixed_t scale1, scale2, scalestep;
    int silhouette; /* SIL_* */
    fixed_t bsilheight, tsilheight;
    int16_t *sprtopclip, *sprbottomclip;
    /* A grate: the texture column of each screen column still to draw
       (indexed by x), or NULL. */
    int16_t *maskedcol;
} drawseg_t;
#define MASKED_DONE INT16_MIN
#define SIL_BOTTOM 1
#define SIL_TOP    2
/* Level 27 seen across its open water needs 700 at 320 wide and more at 640. DOS has
   no memory to spare and mostly runs small. */
#if FJ_LOW_MEMORY
#define MAXDRAWSEGS 768
#else
#define MAXDRAWSEGS 1280
#endif
extern drawseg_t drawsegs[MAXDRAWSEGS], *ds_p;
extern seg_t *curline;
extern sector_t *frontsector, *backsector;
void r_clear_clip_segs(void);
void r_clear_draw_segs(void);
void r_render_bsp_node(unsigned bspnum);
/* For the consoles' hardware renderer: walks the BSP as for a frame, but only
   says which subsectors and walls can be seen. */
extern void (*r_hw_subsector)(int num);
extern void (*r_hw_seg)(const seg_t *seg);
void r_walk_visible(void (*subsector)(int num), void (*seg)(const seg_t *seg));
/* The same as seen from x, y (the eyes of stereoscopic 3D): what is looked at is
   the view's. */
void r_walk_visible_from(fixed_t x, fixed_t y, void (*subsector)(int num), void (*seg)(const seg_t *seg));
bool r_bsp_resize(int w);

/* r_segs.c */
extern angle_t rw_angle1;
void r_store_wall_range(int start, int stop);

/* r_plane.c */
typedef struct {
    fixed_t height;
    int picnum, lightlevel;
    fixed_t scrollx, scrolly; /* a sliding floor: where its texture is now */
    int minx, maxx;
    /* [r_view_w + 2], indexed x + 1, so x = -1 and x = r_view_w are valid
       sentinels. */
    uint16_t *top, *bottom;
} visplane_t;
#define PL_UNUSED 0xFFFF
extern visplane_t *floorplane, *ceilingplane;
extern VIEW_TABLE(int16_t, floorclip, R_MAX_W);
extern VIEW_TABLE(int16_t, ceilingclip, R_MAX_W);
extern int16_t *openings, *lastopening;  /* [maxopenings] */
extern int maxopenings;
bool r_plane_resize(int w, int h);
void r_plane_release(void);
void r_clear_planes(void);
visplane_t *r_find_plane(fixed_t height, int picnum, int lightlevel, fixed_t scrollx, fixed_t scrolly);
/* Where a texture that slides `speed` eighths of a unit a tic has got to (wraps seamlessly). */
fixed_t r_scroll_offset(int speed);
visplane_t *r_check_plane(visplane_t *pl, int start, int stop);
void r_draw_planes(void);

/* r_marks.c: marks on floors. Finds the ones in view once a frame; then,
   for each floor, whether any is at its height, and paints them over the
   row of it just drawn (ds_*), `distance` ahead. */
void r_find_floor_marks(void);
bool r_plane_marks(fixed_t height);
void r_draw_floor_marks(fixed_t distance);

/* r_things.c */
extern VIEW_TABLE(int16_t, screenheightarray, R_MAX_W);
extern VIEW_TABLE(int16_t, negonearray, R_MAX_W);
bool r_things_resize(int w);
void r_clear_sprites(void);
void r_add_sprites(sector_t *sec);
void r_add_particles(void);
/* Rain and snow, over the finished view. */
void r_draw_weather(void);
void r_draw_masked(void);

#endif
