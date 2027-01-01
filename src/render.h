#ifndef FJ_RENDER_H
#define FJ_RENDER_H

/*
 * Software 3D renderer in the style of Doom: BSP traversal front to back,
 * walls drawn as vertical columns, floors and ceilings as horizontal spans,
 * sprites last, clipped against the walls. Draws into the top r_view_h rows
 * of gfx_framebuffer, r_view_w wide (all of it).
 */

#include <stdbool.h>
#include <stdint.h>

#include "fixed.h"
#include "tables.h"

/* The view on the 320x200 screen, above the status bar. */
#define R_VIEW_W 320
#define R_VIEW_H 168

/* The 3D view now: r_set_view's size. */
extern int r_view_w, r_view_h;

/* Detail: columns rendered = r_view_w >> detail, each drawn 1 << detail
   pixels wide. */
enum { DETAIL_HIGH, DETAIL_LOW, DETAIL_POTATO, DETAIL_COUNT };

typedef struct {
    int width, height;
    int leftoffset, topoffset;
    const uint8_t **columns; /* posts: top, length, pixels..., 0xFF ends */
} sprite_t;

/* Loads the light tables and sets up view tables. Call once, with DATA.PAK
   open. Returns NULL on success, or an error message. */
const char *r_init(void);
void r_shutdown(void);
void r_set_detail(int detail);
/* Floors and ceilings in their flat's one colour (still lit by distance) instead of its
   picture: much less drawing, for slow machines. */
void r_set_flat_floors(bool on);
/* Walls in one colour each, faster, but for the ones that do something. */
void r_set_flat_walls(bool on);
#ifdef FJ_ASM
/* The assembly drawing loops (the default) or the C ones (-noasm). Call
   before r_set_detail. */
void r_set_asm(bool on);
/* Draws the same things with both: NULL if the pixels match, or which loop's
   don't. Leaves the renderer's tables changed, so quit afterwards. */
const char *r_draw_selftest(void);
#endif
/* The field of view, across, in degrees (90 is what the game is made for). */
void r_set_fov(int degrees);
/* Sizes the view: the top h rows of the screen, all w = gfx_width columns
   (a multiple of 4). False if out of memory (the view is then unusable
   until a size that fits is set). */
bool r_set_view(int w, int h);
int r_detail(void);

/* Resource lookup, loading from DATA.PAK on first use ("textures/<name>.tex"
   etc.). Return -1 if missing, with r_error() describing why. */
int r_texture_num(const char *name);
int r_flat_num(const char *name);
int r_flat_find(const char *name); /* a flat already loaded, or -1 */
int r_sprite_num(const char *name);
/* What happens to sprites registered from now on: R_SPRITES_KEEP keeps them
   for good (the weapons, the HUD, the effects), R_SPRITES_CHECK only checks
   that they exist and frees them (the monsters: a level reads the ones it
   has when it starts), R_SPRITES_LEVEL keeps them until the next level starts. */
enum { R_SPRITES_KEEP, R_SPRITES_CHECK, R_SPRITES_LEVEL };
void r_sprite_mode(int mode);
/* At the start of a level, before its map is loaded: frees its textures and
   flats (their numbers are given out again) and the sprites not kept for good. */
void r_purge_level(void);
/* After a change of language: reloads the sprites loaded so far that
   have a translated version (lang/<code>/sprites/), from the language now
   active. Their numbers stay the same. */
void r_reload_localized(void);
const sprite_t *r_sprite(int num);
/* Or'ed into a sprite number in a thing's rotations: drawn mirrored left to
   right, so one drawing serves for both sides. */
#define SPR_FLIP 0x8000
const char *r_error(void);
/* Is texture `num` metal (bullets strike sparks off it)? */
bool r_texture_is_metal(int num);
/* Don't draw far-off scenery that can be walked over. */
extern bool r_hide_clutter;
/* Blood is turned off: no bloodstains, pools or footprints. */
extern bool r_hide_blood;
/* How many times a frame ran out of visplanes, wall segments or sprites
   (the picture then glitches a little instead of failing): the benchmark
   reports them, and a level should keep them at 0. */
extern int r_overflow_planes, r_overflow_segs, r_overflow_sprites;
/* The most visplanes and drawsegs a frame has used (the tests look at them). */
extern int r_peak_planes, r_peak_segs;
/* Frees textures, flats and sprites (e.g. between levels). */
void r_free_resources(void);

/* Colormap for a sector light level at close range (for the weapon). */
const uint8_t *r_light_colormap(int lightlevel);
/* Light table `level`: 0 = full bright .. 31 = darkest. */
const uint8_t *r_colormap(int level);

/* For -bench: told as each part of r_render_view ends (NULL: nobody asks). */
enum { R_PHASE_SETUP, R_PHASE_WALLS, R_PHASE_PARTICLES, R_PHASE_FLATS, R_PHASE_THINGS, R_PHASE_WEATHER, R_PHASES };
extern void (*r_phase_hook)(int done);

/* Renders the current level from the given viewpoint. */
void r_render_view(fixed_t x, fixed_t y, fixed_t z, angle_t angle);
/* The hardware renderer (src/platform/gpu.c), when there is one: it draws the 3D
   view itself, and the software one only leaves the view area in GPU_KEY_COLOR
   (transparent in the picture the platform lays over it). */
#define GPU_KEY_COLOR 0xFF
extern void (*r_gpu_view)(fixed_t x, fixed_t y, fixed_t z, angle_t angle, fixed_t look);

/* Points the renderer at the framebuffer again, after gfx_window_begin or _end has moved it. */
void r_init_draw(void);

/* A screen shared by several views: where the one drawn next goes, which the hardware renderers need
   to know (they draw it straight to its place), and whether the page over them is holed all down. */
typedef struct {
    bool on;
    int index; /* 0 for the frame's first view */
    int x, y, screen_w, screen_h;
} r_split_t;
extern r_split_t r_split;
/* The rows of a page h high under which the 3D view shows through. */
int r_page_rows(int h);
/* Called when a level has been loaded (its textures and flats too). */
extern void (*r_gpu_level)(void);
/* What the hardware renderer needs to read of the loaded textures and flats. */
int r_texture_count(void);
/* Every sprite to draw this frame (things, the bits in flight, the critters), as
   the software renderer would pick them from the view point set by r_render_view:
   sprite number (SPR_FLIP when mirrored), position of its foot, colour swap
   (TR_*), full bright, and the sector whose light it is in. */
typedef struct {
    fixed_t x, y, z;
    int sprite, translation;
    bool bright;
    int alpha, glow; /* see mobjinfo_t */
    const struct sector_s *sector;
} r_sprite_inst_t;
void r_for_each_sprite(void (*fn)(const r_sprite_inst_t *inst, void *user), void *user);
int r_flat_count(void);
int r_fov_degrees(void);
/* Light levels added everywhere (a muzzle flash lighting up the room, as
   Doom's extralight); 0 normally. */
extern int r_extralight;
/* Looking up (positive) or down, as the rise per unit ahead: the horizon
   slides down or up the screen (y-shearing, as Heretic did), so walls stay
   upright and it costs next to nothing. 0 for level. */
extern fixed_t r_look;

/* Colour swaps for things drawn in other colours with the same sprites
   (mobjinfo_t.translation): one precomputed 256-byte table each (built by
   mkpak.py, loaded by r_init), read with one more lookup per pixel by a
   drawer of their own. */
enum { TR_NONE, TR_RED, TR_GREY, TR_GOBRED, TR_TURRETRED, TR_TURRETGREEN, NUMTRANSLATIONS };
/* The players' uniforms, in as many colours as there can be players: the reds of the sprite's shirt turned round the
   colour wheel (data/translations/players.shirts, built into the pak). */
#define NUM_PLAYER_COLORS 16
#define TR_PLAYER0        NUMTRANSLATIONS
#define NUM_ALL_TRANSLATIONS (NUMTRANSLATIONS + NUM_PLAYER_COLORS) /* the monsters' and the players' */
struct gfx_color_s;

int r_player_color(int color, int index);       /* a palette index as it is drawn in that colour */

#endif
