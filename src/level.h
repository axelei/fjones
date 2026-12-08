#ifndef FJ_LEVEL_H
#define FJ_LEVEL_H

/*
 * Level geometry loaded from a .map entry (built by tools/mapbuild.py, which
 * documents the format). Front side = right side of a line's direction.
 */

#include <stdbool.h>
#include <stdint.h>

#include "fixed.h"
#include "tables.h"

/* Line flags */
#define ML_TWOSIDED      4
#define ML_DONTPEGTOP    8
#define ML_DONTPEGBOTTOM 16
#define ML_MAPPED        256 /* seen by the player: drawn on the map */

/* Sector types */
enum { SECTOR_NORMAL, SECTOR_DOOR, SECTOR_LIFT };

/* Door locks: the keycard needed. */
enum { LOCK_NONE, LOCK_RED, LOCK_YELLOW };

/* Flat number used for sky ceilings. */
#define FLAT_SKY (-1)

/* Bounding box indices */
enum { BOXTOP, BOXBOTTOM, BOXLEFT, BOXRIGHT };

#define NF_SUBSECTOR 0x8000

struct mobj_s;
struct mover_s;

typedef struct {
    fixed_t x, y;
} vertex_t;

typedef struct sector_s {
    fixed_t floorheight, ceilingheight;
    fixed_t altheight;      /* door: open ceiling; lift: low floor */
    int floorpic, ceilingpic;
    int lightlevel;
    int type;
    int lock;               /* LOCK_*: keycard needed to open (doors) */
    int validcount;
    struct mobj_s *thinglist;
    struct mover_s *mover;  /* active door/lift, if any */
    int linecount;
    struct line_s **lines;
} sector_t;

typedef struct {
    fixed_t textureoffset, rowoffset;
    int toptexture, bottomtexture, midtexture; /* -1 = none */
    sector_t *sector;
} side_t;

typedef enum { ST_HORIZONTAL, ST_VERTICAL, ST_POSITIVE, ST_NEGATIVE } slopetype_t;

typedef struct line_s {
    vertex_t *v1, *v2;
    fixed_t dx, dy;
    int flags;
    int sidenum[2]; /* -1 = none */
    fixed_t bbox[4];
    slopetype_t slopetype;
    sector_t *frontsector, *backsector;
    int validcount;
} line_t;

typedef struct {
    vertex_t *v1, *v2;
    fixed_t offset;
    angle_t angle;
    side_t *sidedef;
    line_t *linedef;
    sector_t *frontsector, *backsector;
} seg_t;

typedef struct {
    sector_t *sector;
    int numlines, firstline;
} subsector_t;

typedef struct {
    fixed_t x, y, dx, dy;
    fixed_t bbox[2][4];
    unsigned children[2];
} node_t;

typedef struct {
    fixed_t x, y;
    angle_t angle;
    char type[32];
} mapthing_t;

extern int numvertices, numsectors, numsides, numlines, numsegs, numsubsectors, numnodes;
extern vertex_t *vertices;
extern sector_t *sectors;
extern side_t *sides;
extern line_t *lines;
extern seg_t *segs;
extern subsector_t *subsectors;
extern node_t *nodes;
extern int nummapthings;
extern mapthing_t *mapthings;
extern int skytexture;
extern char level_name[32];

/* Incremented to mark sectors/lines as visited in the current pass. */
extern int validcount;

/* Loads a map (e.g. "maps/e1m1.map") and its textures. Returns NULL on
   success, or an error message. */
const char *level_load(const char *name);
void level_free(void);

unsigned level_root_node(void);
subsector_t *point_in_subsector(fixed_t x, fixed_t y);
/* 0 = front (right) side, 1 = back side */
int point_on_node_side(fixed_t x, fixed_t y, const node_t *node);
int point_on_line_side(fixed_t x, fixed_t y, const line_t *line);
/* 0 or 1 if the box is entirely on that side of the line, -1 if it crosses */
int box_on_line_side(const fixed_t box[4], const line_t *line);

typedef struct {
    fixed_t top, bottom, range, lowfloor;
} opening_t;
/* Vertical gap through a two-sided line (range 0 for one-sided lines). */
opening_t line_opening(const line_t *line);

#endif
