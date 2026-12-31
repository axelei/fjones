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

#define MAP_VERSION 10 /* of the .map files (tools/mapbuild.py) */

/* Line flags */
#define ML_BLOCKING      1   /* neither the player nor monsters cross it (shots do) */
#define ML_BLOCKMONSTERS 2   /* monsters don't cross it */
#define ML_TWOSIDED      4
#define ML_DONTPEGTOP    8
#define ML_DONTPEGBOTTOM 16
#define ML_DONTDRAW      32  /* an unseen line inside a room: not on the map */
#define ML_SOUNDBLOCK    64  /* a noise crosses one such line, not two */
#define ML_SECRET        128 /* on the map it looks like a solid wall; monsters don't open it */
#define ML_MAPPED        256 /* seen by the player: drawn on the map */
#define ML_TRANSLUCENT   512 /* its grate picture is see-through */
#define ML_PREMAPPED     1024 /* on the map from the start */
#define ML_TELEUSED      2048 /* a teleporter the player has taken: the map shows where to */

/* Sector types. Floors and ceilings move only from a switch or button. */
enum { SECTOR_NORMAL, SECTOR_DOOR, SECTOR_LIFT, SECTOR_FLOOR, SECTOR_CEILING };

/* Sector flags */
#define SF_REMOTE 1 /* moved only by switches and buttons, not by using it */
#define SF_SECRET 2 /* a secret area: found by stepping into it */
#define SF_BREAKABLE 4 /* a closed "door" that is really a wall a blast brings down */
#define SF_HIDDEN 8 /* a door that looks like a wall, also on the map, until it opens */
#define WALL_HEALTH 50 /* a breakable wall: about five pistol shots */
#define SF_CYCLE 32 /* a floor or ceiling that moves back and forth by itself (with
                       SF_REMOTE: only once a switch or trigger has set it off) */
#define SF_FOUND  16 /* runtime: the secret has been found (not in the map file) */
#define SF_CLOSET 64 /* monsters waiting here to be teleported in: they stay put
                        until they hear the player, however far off */

/* Sector flags2 */
#define SF2_ENDHURT   1 /* a damaging floor that ends the level when the player is nearly dead */
#define SF2_CLOSE30   2 /* closes like a door 30 seconds into the level */
#define SF2_OPEN300   4 /* opens like a door 5 minutes into the level */
#define SF2_CURRENT   8 /* its "wind" is a current: it carries what stands on the floor */

/* How a sector's light moves (effect). A plain glow is the "pulse" field. */
enum { FX_NONE, FX_BLINK, FX_STROBE_FAST, FX_STROBE_SLOW, FX_SYNC_SLOW, FX_SYNC_FAST, FX_FIRE, NUM_LIGHT_FX };

/* A teleport line's action bits (special SPECIAL_TELEPORT). */
#define TEL_SILENT   1 /* no flash or sound, and the way you face turns with you */
#define TEL_TO_LINE  2 /* to the other line with the same tag, not to a pad */
#define TEL_REVERSED 4 /* ...coming out turned round */

#define NO_WATER (-32768 * FRACUNIT)

/* Line specials: used, they move the sectors of the line's tag. A switch
   works once and stays on; a button springs back and works again. */
/* SPECIAL_ILLUSORY: a two-sided line, passable as any, that looks like a solid wall
   (drawn, shot at and mapped as one) but anyone can walk through. */
/* Triggers move their tag's sectors without being used: SPECIAL_WALK the
   first time the player crosses the line, SPECIAL_REWALK every time,
   SPECIAL_SHOOT the first time the player shoots it. A floor or ceiling a
   trigger moves goes to its target and stays (a switch moves it there and back). */
/* SPECIAL_MTELE: a teleporter for monsters only (every time, or just once). */
enum { SPECIAL_NONE, SPECIAL_SWITCH, SPECIAL_BUTTON, SPECIAL_TELEPORT, SPECIAL_ILLUSORY,
       SPECIAL_WALK, SPECIAL_REWALK, SPECIAL_SHOOT, SPECIAL_MTELE, SPECIAL_MTELE_ONCE };

/* What a switch, button or trigger does to the sectors of its tag
   (tools/mapbuild.py has the same list). ACT_DEFAULT goes by the sector's
   own type: a door opens, a lift lowers, a floor or ceiling moves. The
   others work on any sector, whatever its type. ACT_FAST on top: the quick
   kind. */
enum {
    ACT_DEFAULT,
    ACT_DOOR,           /* opens, waits, closes */
    ACT_DOOR_OPEN,      /* opens and stays */
    ACT_DOOR_CLOSE,     /* closes and stays */
    ACT_DOOR_AWHILE,    /* closes, and opens again half a minute later */
    ACT_LIFT,           /* lowers to the lowest floor around, waits, rises */
    ACT_FLOOR_LOWEST,   /* floor to the lowest floor around */
    ACT_FLOOR_HIGHEST,  /* to the highest floor around */
    ACT_FLOOR_TURBO,    /* to 8 above that */
    ACT_FLOOR_NEXT,     /* up to the next higher floor around */
    ACT_FLOOR_CEILING,  /* up to the lowest ceiling around */
    ACT_FLOOR_CRUSH,    /* to 8 under that */
    ACT_FLOOR_UP24,
    ACT_FLOOR_UP32,
    ACT_FLOOR_UP512,
    ACT_FLOOR_TO,       /* to the sector's own target height (stairs) */
    ACT_CEILING_HIGHEST,/* ceiling up to the highest ceiling around */
    ACT_CEILING_FLOOR,  /* ceiling down to the floor */
    ACT_CEILING_CRUSH,  /* to 8 above the floor */
    ACT_CRUSHER_START,  /* the ceiling goes down and up until stopped */
    ACT_CRUSHER_STOP,
    ACT_PLATFORM_START, /* the floor goes between the floors around until stopped */
    ACT_PLATFORM_STOP,
    ACT_LIGHT_OFF,      /* the light: dim, */
    ACT_LIGHT_ON,       /* full, */
    ACT_LIGHT_BRIGHTEST,/* as the brightest room around, */
    ACT_LIGHT_DARKEST,  /* as the darkest */
    ACT_FLOOR_PREV,     /* floor down to the next lower floor around */
    ACT_DONUT,          /* a pillar and the ring round it go to the floor outside */
    ACT_TELEPORT,       /* (a switch) sends whoever throws it to the tag's pad */
    NUM_LINE_ACTIONS
};
#define ACT_FAST 0x80

#define LINE_IS_SWITCH(l) ((l)->special == SPECIAL_SWITCH || (l)->special == SPECIAL_BUTTON)
/* Lines that remember having been used (switchtics), so saved games keep it. */
#define LINE_HAS_STATE(l) (LINE_IS_SWITCH(l) || (l)->special == SPECIAL_WALK || (l)->special == SPECIAL_SHOOT || \
                           (l)->special == SPECIAL_MTELE_ONCE)

/* Door locks: the keycard needed. */
enum { LOCK_NONE, LOCK_RED, LOCK_YELLOW, LOCK_BLUE };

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
    int scrollx, scrolly;   /* the floor slides and carries things: eighths of a unit a tic */
    fixed_t altheight;      /* door: open ceiling; lift: low floor; floor
                               and ceiling: where they move to */
    fixed_t baseheight;     /* floor and ceiling: where they start */
    int floorpic, ceilingpic;
    int lightlevel;
    uint8_t flash;          /* lit up by a blast for a moment: this much more */
    int type;
    int lock;               /* LOCK_*: keycard needed to open (doors) */
    int tag;                /* moved by switches and buttons of this tag */
    int flags;              /* SF_* */
    int health;             /* breakable wall: damage it can still take */
    int damage;             /* hurts what stands on its floor: health lost a second (0: harmless) */
    uint8_t flags2;         /* SF2_*  (these small: there are up to a thousand sectors in 8 MB) */
    int16_t newpic;         /* the floor picture it takes when it stops moving (a donut's ring); -1 */
    uint8_t effect;         /* FX_* */
    uint8_t darklight;      /* the dimmest room around: where a flickering light drops to */
    fixed_t water;          /* shallow water: the height of its surface, or NO_WATER */
    fixed_t bed;            /* (while drawing) the real floor under that water */
    int16_t bedpic;         /* what that floor looks like through the water */
    uint16_t friction;      /* how much speed is kept each tic (16.16); 0: as everywhere */
    int8_t windx, windy;    /* pushes what is in it (a current: what stands on its floor) */
    int16_t skypic;         /* the sky over it, when not the level's; -1 */
    int pulse;              /* its light swings this far (light levels, 0-255) up and down, 2 s a cycle; 0: steady */
    int soundlink;          /* the next of a ring of sectors that hear each other without
                               touching; -1 none */
    int validcount;
    struct mobj_s *thinglist;
    struct mover_s *mover;  /* active door/lift, if any */
    int linecount;
    struct line_s **lines;
} sector_t;

/* Lightning: this much more light on whatever is under the sky. */
extern int sky_flash;

/* The height a floor is seen at: the surface of its water while the eye is above it. */
static inline fixed_t sector_seen_floor(const sector_t *s, fixed_t eye)
{
    return s->water > s->floorheight && eye > s->water && s->water < s->ceilingheight ? s->water
                                                                                  : s->floorheight;
}

/* The light a sector is seen in now. */
/* Under the open sky it is day: never darker than this. */
#define SKY_LIGHT 208

static inline int sector_light(const sector_t *s)
{
    int base = s->ceilingpic == FLAT_SKY && s->lightlevel < SKY_LIGHT ? SKY_LIGHT : s->lightlevel;
    int light = base + s->flash + (s->ceilingpic == FLAT_SKY ? sky_flash : 0);
    return light > 255 ? 255 : light;
}

/* A picture drawn over a wall: a sprite (dc_<name>), cut off where the wall
   ends. A switch's decal shows its "on" picture while the switch is on. */
typedef struct decal_s {
    struct line_s *line;    /* the line it is on */
    int pic, onpic;         /* sprite numbers; onpic -1 if none */
    bool blood;             /* a bloodstain: not drawn with blood off */
    fixed_t x, z;           /* centre: along the side, above its floor */
    /* On a wall below or above the opening, it goes where that wall goes: the
       sector beyond whose floor (or ceiling) the wall ends at, NULL if neither,
       where that was as the level was loaded, and the decal's height then. */
    const sector_t *rides;
    fixed_t ride_from, ride_at;
    bool on_ceiling;
} decal_t;

typedef struct {
    fixed_t textureoffset, rowoffset;
    int scrollx, scrolly;   /* the texture slides: eighths of a unit a tic */
    int toptexture, bottomtexture, midtexture; /* -1 = none */
    int maskedpic;          /* a see-through grate across the opening: sprite number, or -1 */
    sector_t *sector;
    decal_t *decals;        /* its decals, numdecals of them in a row */
    int numdecals;
    struct mark_s *marks;   /* bullet holes and the like on it (marks.h) */
} side_t;

typedef enum { ST_HORIZONTAL, ST_VERTICAL, ST_POSITIVE, ST_NEGATIVE } slopetype_t;

/* The biggest maps have thousands of these, so the small things are kept small. */
typedef struct line_s {
    vertex_t *v1, *v2;
    fixed_t dx, dy;
    fixed_t bbox[4];
    sector_t *frontsector, *backsector;
    int validcount;
    int16_t sidenum[2];     /* -1 = none */
    int16_t flags;          /* ML_* */
    uint16_t tag;           /* the sectors it moves */
    int16_t offtexture, ontexture; /* a switch's front wall texture, off and on */
    int16_t switchtics;     /* 0 off, -1 on for good, else tics until a
                               button springs back */
    uint8_t slopetype;      /* slopetype_t */
    uint8_t special;        /* SPECIAL_* */
    uint8_t action;         /* ACT_*: what a switch or trigger does */
    uint8_t lock;           /* LOCK_*: keycard a switch needs */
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
    int tag;                /* when every monster with this tag is dead, its sectors move */
    bool deaf;              /* a monster that only hearing doesn't move */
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
extern int numdecals;
extern decal_t *decals;
extern int skytexture;

/* The waypoints and links the deathmatch bots go by, where the map has them (tools/botroutes.py). */
#define MAX_ROUTE_POINTS 1024
enum { ROUTE_WALK, ROUTE_LIFT, ROUTE_DOOR, ROUTE_TELE };
typedef struct {
    int16_t x, y;
} route_point_t;
typedef struct {
    uint16_t from, to;
    uint8_t kind;
} route_link_t;
extern int numroutepoints, numroutelinks;
extern route_point_t *route_points;
extern route_link_t *route_links;
extern char level_name[32];

/* Incremented to mark sectors/lines as visited in the current pass. */
extern int validcount;

/* Loads a map (e.g. "maps/e1m1.map") and its textures. Returns NULL on
   success, or an error message. */
const char *level_load(const char *name);

/* The blockmap: the level cut into squares of BLOCKSIZE, each with the lines
   that touch it, so that collision, sight and shots look at the lines
   near them instead of all of them. A line iterator gives every line whose
   squares overlap a box once, in no particular order (do not run two at a
   time). Things are kept in squares too (see p_set_thing_position). */
#define BLOCKBITS 7
#define BLOCKSIZE (1 << BLOCKBITS) /* map units */
#define MAX_RADIUS 40             /* the widest thing, in map units */

typedef struct {
    int x0, x1, y1, cx, cy;
    const uint16_t *p, *end;
} lineiter_t;

void lineiter_box(lineiter_t *it, fixed_t left, fixed_t bottom, fixed_t right, fixed_t top);
/* The lines a segment may cross: those near its bounding box. */
void lineiter_segment(lineiter_t *it, fixed_t x1, fixed_t y1, fixed_t x2, fixed_t y2);
struct line_s *lineiter_next(lineiter_t *it);

/* Things: the square a point is in, and the squares of a box. */
extern int blockwidth, blockheight;
extern struct mobj_s **blockthings; /* heads of the lists, blockwidth * blockheight */
int block_index(fixed_t x, fixed_t y);
/* Box of squares (inclusive) covering a box of map coordinates grown by `grow`. */
void block_range(fixed_t left, fixed_t bottom, fixed_t right, fixed_t top, fixed_t grow,
                 int *x0, int *y0, int *x1, int *y1);
void level_free(void);
/* Reads only a map's header: its name into name[32]. NULL on success, or an error. */
const char *level_peek_name(const char *map, char name[32]);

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
