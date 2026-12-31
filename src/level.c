#include "level.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bots.h"
#include "pak.h"
#include "zone.h"
#include "render.h"

#define NONE16      0xFFFF

int numvertices, numsectors, numsides, numlines, numsegs, numsubsectors, numnodes;
vertex_t *vertices;
sector_t *sectors;
side_t *sides;
line_t *lines;
seg_t *segs;
subsector_t *subsectors;
node_t *nodes;
int nummapthings;
int sky_flash;
mapthing_t *mapthings;
int numdecals;
decal_t *decals;
int numroutepoints, numroutelinks;
route_point_t *route_points;
route_link_t *route_links;
int skytexture;
char level_name[32];
int validcount = 1;

static line_t **sector_line_buf;

/* The blockmap. */
int blockwidth, blockheight;
struct mobj_s **blockthings;
static fixed_t block_x0, block_y0;     /* its corner, map coordinates */
static uint16_t *block_lines;          /* line numbers, cell after cell */
static uint32_t *block_start;          /* where each cell's lines start (+1 for the end) */
static char error[96];

/* A map is read from the pack a piece at a time: the biggest are over half a
   megabyte, too much to hold on top of what is built from them. */
typedef struct {
    int index;            /* in the pack */
    uint32_t next, size;  /* what is still to be read from it */
    uint32_t at, have;    /* what is in buf */
    bool bad;
    uint8_t buf[4096];
} reader;

/* The next n bytes (at most the buffer's size); good until the next call. */
static const uint8_t *take(reader *r, size_t n)
{
    if (!r->bad && n > r->have - r->at) {
        uint32_t left = r->have - r->at;
        memmove(r->buf, r->buf + r->at, left);
        uint32_t more = (uint32_t)sizeof r->buf - left;
        if (more > r->size - r->next)
            more = r->size - r->next;
        if (!pak_read_part(r->index, r->next, more, r->buf + left))
            r->bad = true;
        r->next += more;
        r->at = 0;
        r->have = left + more;
    }
    if (r->bad || n > r->have - r->at) {
        r->bad = true;
        return NULL;
    }
    const uint8_t *p = r->buf + r->at;
    r->at += (uint32_t)n;
    return p;
}

static uint32_t rd_u32(reader *r)
{
    const uint8_t *p = take(r, 4);
    return p ? (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24 : 0;
}

static unsigned rd_u16(reader *r)
{
    const uint8_t *p = take(r, 2);
    return p ? (unsigned)(p[0] | p[1] << 8) : 0;
}

static int rd_i16(reader *r) { return (int16_t)rd_u16(r); }
static int32_t rd_i32(reader *r) { return (int32_t)rd_u32(r); }
static unsigned rd_u8(reader *r)
{
    const uint8_t *p = take(r, 1);
    return p ? p[0] : 0;
}

static const char *fail(const char *fmt, const char *arg)
{
    snprintf(error, sizeof error, fmt, arg);
    level_free();
    return error;
}

/* Resolves map name indices to texture/flat numbers, loading them on first
   use. Returns false (with r_error() set) if a resource is missing. */
static bool resolve(const char (*names)[32], unsigned count, unsigned idx, bool flat, int *out)
{
    if (idx == NONE16) {
        *out = flat ? FLAT_SKY : -1;
        return true;
    }
    if (idx >= count)
        return false;
    *out = flat ? r_flat_num(names[idx]) : r_texture_num(names[idx]);
    return *out >= 0;
}

static void finish_line(line_t *ld)
{
    ld->dx = ld->v2->x - ld->v1->x;
    ld->dy = ld->v2->y - ld->v1->y;
    if (ld->dx == 0)
        ld->slopetype = ST_VERTICAL;
    else if (ld->dy == 0)
        ld->slopetype = ST_HORIZONTAL;
    else
        ld->slopetype = (fixed_div(ld->dy, ld->dx) > 0) ? ST_POSITIVE : ST_NEGATIVE;

    ld->bbox[BOXLEFT] = ld->v1->x < ld->v2->x ? ld->v1->x : ld->v2->x;
    ld->bbox[BOXRIGHT] = ld->v1->x < ld->v2->x ? ld->v2->x : ld->v1->x;
    ld->bbox[BOXBOTTOM] = ld->v1->y < ld->v2->y ? ld->v1->y : ld->v2->y;
    ld->bbox[BOXTOP] = ld->v1->y < ld->v2->y ? ld->v2->y : ld->v1->y;

    ld->frontsector = sides[ld->sidenum[0]].sector;
    ld->backsector = ld->sidenum[1] >= 0 ? sides[ld->sidenum[1]].sector : NULL;
}

/* Builds each sector's list of bordering lines. */
static bool link_sector_lines(void)
{
    int total = 0;
    for (int i = 0; i < numlines; i++) {
        lines[i].frontsector->linecount++;
        total++;
        if (lines[i].backsector && lines[i].backsector != lines[i].frontsector) {
            lines[i].backsector->linecount++;
            total++;
        }
    }
    sector_line_buf = z_malloc((size_t)(total ? total : 1) * sizeof *sector_line_buf);
    if (!sector_line_buf)
        return false;
    line_t **next = sector_line_buf;
    for (int i = 0; i < numsectors; i++) {
        sectors[i].lines = next;
        next += sectors[i].linecount;
        sectors[i].linecount = 0;
    }
    for (int i = 0; i < numlines; i++) {
        sector_t *f = lines[i].frontsector, *b = lines[i].backsector;
        f->lines[f->linecount++] = &lines[i];
        if (b && b != f)
            b->lines[b->linecount++] = &lines[i];
    }
    for (int i = 0; i < numsectors; i++) { /* what a flickering light drops to */
        sector_t *s = &sectors[i];
        int low = s->lightlevel;
        for (int k = 0; k < s->linecount; k++) {
            const line_t *ld = s->lines[k];
            const sector_t *o = ld->frontsector == s ? ld->backsector : ld->frontsector;
            if (o && o->lightlevel < low)
                low = o->lightlevel;
        }
        s->darklight = low < s->lightlevel ? low : 0;
    }
    return true;
}

/* What is under a sector's water, where it shows through (the hardware
   renderers): the floor of the dry land around it (but not a teleporter's
   pad, which covering the whole pool would look like one). */
static void find_water_beds(void)
{
    for (int i = 0; i < numsectors; i++)
        sectors[i].bedpic = -1;
    const int pad = r_flat_find("telepad");
    for (bool found = true; found;) {
        found = false;
        for (int i = 0; i < numsectors; i++) {
            sector_t *s = &sectors[i];
            for (int k = 0; s->water != NO_WATER && s->bedpic < 0 && k < s->linecount; k++) {
                const line_t *ld = s->lines[k];
                const sector_t *o = ld->frontsector == s ? ld->backsector : ld->frontsector;
                if (!o || o == s)
                    continue;
                const int pic = o->water == NO_WATER ? o->floorpic : o->bedpic;
                if (pic >= 0 && pic != s->floorpic && pic != pad) {
                    s->bedpic = (int16_t)pic;
                    found = true;
                }
            }
        }
    }
    for (int i = 0; i < numsectors; i++)
        if (sectors[i].bedpic < 0)
            sectors[i].bedpic = (int16_t)sectors[i].floorpic;
}

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

/* The cell range of a box, clamped to the map. */
void block_range(fixed_t left, fixed_t bottom, fixed_t right, fixed_t top, fixed_t grow,
                 int *x0, int *y0, int *x1, int *y1)
{
    *x0 = clampi(((left - grow - block_x0) >> FRACBITS) >> BLOCKBITS, 0, blockwidth - 1);
    *x1 = clampi(((right + grow - block_x0) >> FRACBITS) >> BLOCKBITS, 0, blockwidth - 1);
    *y0 = clampi(((bottom - grow - block_y0) >> FRACBITS) >> BLOCKBITS, 0, blockheight - 1);
    *y1 = clampi(((top + grow - block_y0) >> FRACBITS) >> BLOCKBITS, 0, blockheight - 1);
}

int block_index(fixed_t x, fixed_t y)
{
    int cx = clampi(((x - block_x0) >> FRACBITS) >> BLOCKBITS, 0, blockwidth - 1);
    int cy = clampi(((y - block_y0) >> FRACBITS) >> BLOCKBITS, 0, blockheight - 1);
    return cy * blockwidth + cx;
}

/* Every line goes into each cell its bounding box touches. Walls are mostly
   straight along an axis, so little is wasted. */
static bool build_blockmap(void)
{
    if (numvertices == 0) {
        block_x0 = block_y0 = 0;
        blockwidth = blockheight = 1;
    } else {
        fixed_t minx = vertices[0].x, maxx = minx, miny = vertices[0].y, maxy = miny;
        for (int i = 1; i < numvertices; i++) {
            if (vertices[i].x < minx) minx = vertices[i].x;
            if (vertices[i].x > maxx) maxx = vertices[i].x;
            if (vertices[i].y < miny) miny = vertices[i].y;
            if (vertices[i].y > maxy) maxy = vertices[i].y;
        }
        block_x0 = minx;
        block_y0 = miny;
        /* (unsigned: a map made by a stranger may be as wide as numbers go) */
        blockwidth = (int)((((uint32_t)maxx - (uint32_t)minx) >> FRACBITS) >> BLOCKBITS) + 1;
        blockheight = (int)((((uint32_t)maxy - (uint32_t)miny) >> FRACBITS) >> BLOCKBITS) + 1;
    }
    size_t cells = (size_t)blockwidth * blockheight;
    block_start = z_calloc(cells + 1, sizeof *block_start);
    blockthings = z_calloc(cells, sizeof *blockthings);
    if (!block_start || !blockthings)
        return false;
    for (int pass = 0; pass < 2; pass++) {
        if (pass == 1) {
            uint32_t total = 0;
            for (size_t c = 0; c <= cells; c++) {
                uint32_t n = block_start[c];
                block_start[c] = total;
                total += n;
            }
            block_lines = z_malloc((total ? total : 1) * sizeof *block_lines);
            if (!block_lines)
                return false;
            /* Fill with a running position per cell, then restore the starts. */
            uint32_t *fill = z_malloc((cells + 1) * sizeof *fill);
            if (!fill)
                return false;
            memcpy(fill, block_start, (cells + 1) * sizeof *fill);
            for (int i = 0; i < numlines; i++) {
                int x0, y0, x1, y1;
                block_range(lines[i].bbox[BOXLEFT], lines[i].bbox[BOXBOTTOM],
                            lines[i].bbox[BOXRIGHT], lines[i].bbox[BOXTOP], 0, &x0, &y0, &x1, &y1);
                for (int y = y0; y <= y1; y++)
                    for (int x = x0; x <= x1; x++)
                        block_lines[fill[y * blockwidth + x]++] = (uint16_t)i;
            }
            z_free(fill);
            break;
        }
        for (int i = 0; i < numlines; i++) {
            int x0, y0, x1, y1;
            block_range(lines[i].bbox[BOXLEFT], lines[i].bbox[BOXBOTTOM],
                        lines[i].bbox[BOXRIGHT], lines[i].bbox[BOXTOP], 0, &x0, &y0, &x1, &y1);
            for (int y = y0; y <= y1; y++)
                for (int x = x0; x <= x1; x++)
                    block_start[y * blockwidth + x]++;
        }
    }
    return true;
}

void lineiter_box(lineiter_t *it, fixed_t left, fixed_t bottom, fixed_t right, fixed_t top)
{
    int x0, y0, x1, y1;
    block_range(left, bottom, right, top, 0, &x0, &y0, &x1, &y1);
    it->x0 = x0;
    it->x1 = x1;
    it->y1 = y1;
    it->cx = x0;
    it->cy = y0;
    it->p = it->end = NULL;
    validcount++;
}

void lineiter_segment(lineiter_t *it, fixed_t x1, fixed_t y1, fixed_t x2, fixed_t y2)
{
    lineiter_box(it, x1 < x2 ? x1 : x2, y1 < y2 ? y1 : y2, x1 < x2 ? x2 : x1, y1 < y2 ? y2 : y1);
}

line_t *lineiter_next(lineiter_t *it)
{
    for (;;) {
        while (it->p == it->end) {
            if (it->cy > it->y1)
                return NULL;
            int cell = it->cy * blockwidth + it->cx;
            it->p = block_lines + block_start[cell];
            it->end = block_lines + block_start[cell + 1];
            if (++it->cx > it->x1) {
                it->cx = it->x0;
                it->cy++;
            }
        }
        line_t *ld = &lines[*it->p++];
        if (ld->validcount != validcount) {
            ld->validcount = validcount;
            return ld;
        }
    }
}

const char *level_peek_name(const char *map, char name[32])
{
    uint8_t head[52 + 32]; /* magic, version, ten counts, sky, name */
    int index = pak_find(map);
    if (index < 0 || pak_entry_size(index) < sizeof head || !pak_read_part(index, 0, sizeof head, head))
        return fail("%s is not a supported map", map);
    if (memcmp(head, "FJMP", 4) != 0 || (head[4] | head[5] << 8) != MAP_VERSION)
        return fail("%s is not a supported map", map);
    memcpy(name, head + 52, 31);
    name[31] = '\0';
    return NULL;
}

/* The optional block at a map's end. A damaged one is left out: the map is good without it. */
static void load_routes(reader *r)
{
    const uint8_t *tag = take(r, 4);
    if (!tag || memcmp(tag, "BOTS", 4) != 0)
        return;
    int points = rd_u16(r), links = rd_u16(r);
    if (r->bad || points < 2 || points > MAX_ROUTE_POINTS || links > 8192)
        return;
    route_points = z_malloc((size_t)points * sizeof *route_points);
    route_links = z_malloc((size_t)links * sizeof *route_links + 1);
    if (!route_points || !route_links)
        return;
    for (int i = 0; i < points; i++) {
        route_points[i].x = rd_i16(r);
        route_points[i].y = rd_i16(r);
    }
    int n = 0;
    for (int i = 0; i < links; i++) {
        route_link_t l = { (uint16_t)rd_u16(r), (uint16_t)rd_u16(r), 0 };
        const uint8_t *k = take(r, 2);
        if (!k)
            return;
        l.kind = k[0];
        if (l.from < points && l.to < points)
            route_links[n++] = l;
    }
    numroutepoints = points;
    numroutelinks = n;
}

static const char *load_map(const char *name)
{
    level_free();

    static reader r;
    int index = pak_find(name);
    if (index < 0)
        return fail("%s not found in DATA.PAK", name);
    r.index = index;
    r.size = pak_entry_size(index);
    r.next = r.at = r.have = 0;
    r.bad = false;
    const uint8_t *magic = take(&r, 4);
    if (!magic || memcmp(magic, "FJMP", 4) != 0 || rd_u32(&r) != MAP_VERSION) {
        return fail("%s is not a supported map", name);
    }
    unsigned numnames = rd_u32(&r);
    numvertices = (int)rd_u32(&r);
    numsectors = (int)rd_u32(&r);
    numsides = (int)rd_u32(&r);
    numlines = (int)rd_u32(&r);
    numsegs = (int)rd_u32(&r);
    numsubsectors = (int)rd_u32(&r);
    numnodes = (int)rd_u32(&r);
    nummapthings = (int)rd_u32(&r);
    numdecals = (int)rd_u32(&r);
    unsigned sky = rd_u32(&r);
    const uint8_t *name_field = take(&r, 32);
    if (name_field) {
        memcpy(level_name, name_field, 31);
        level_name[31] = '\0';
    }
    if (r.bad || numnames > 0xFFFF || numvertices > 0xFFFF || numsectors > 0xFFFF || numsides > 0x7FFF ||
        numlines > 0xFFFF || numsegs > 0xFFFF || numsubsectors < 1 || numsubsectors > 0x7FFF ||
        numnodes > 0x7FFF || nummapthings > 0xFFFF || numdecals > 0xFFFF) {
        return fail("%s is damaged", name);
    }
    char (*names)[32] = z_malloc(((size_t)numnames + 1) * 32);
    if (!names)
        return fail("out of memory loading %s", name);
    for (unsigned i = 0; i < numnames; i++) {
        const uint8_t *p = take(&r, 32);
        if (!p) {
            z_free(names);
            return fail("%s is damaged", name);
        }
        memcpy(names[i], p, 32);
        names[i][31] = '\0';
    }

    vertices = z_calloc((size_t)numvertices + 1, sizeof *vertices);
    sectors = z_calloc((size_t)numsectors + 1, sizeof *sectors);
    sides = z_calloc((size_t)numsides + 1, sizeof *sides);
    lines = z_calloc((size_t)numlines + 1, sizeof *lines);
    segs = z_calloc((size_t)numsegs + 1, sizeof *segs);
    subsectors = z_calloc((size_t)numsubsectors, sizeof *subsectors);
    nodes = z_calloc((size_t)numnodes + 1, sizeof *nodes);
    mapthings = z_calloc((size_t)nummapthings + 1, sizeof *mapthings);
    decals = z_calloc((size_t)numdecals + 1, sizeof *decals);
    if (!vertices || !sectors || !sides || !lines || !segs || !subsectors || !nodes || !mapthings || !decals) {
        z_free(names);
        return fail("out of memory loading %s", name);
    }

    bool bad = false;
    for (int i = 0; i < numvertices; i++) {
        vertices[i].x = rd_i32(&r);
        vertices[i].y = rd_i32(&r);
    }
    for (int i = 0; i < numsectors && !bad; i++) {
        sector_t *s = &sectors[i];
        s->floorheight = rd_i16(&r) * FRACUNIT;
        s->ceilingheight = rd_i16(&r) * FRACUNIT;
        s->altheight = rd_i16(&r) * FRACUNIT;
        unsigned fpic = rd_u16(&r), cpic = rd_u16(&r);
        s->lightlevel = (int)rd_u8(&r);
        unsigned type = rd_u8(&r);
        s->type = (int)(type & 15);
        s->lock = (int)(type >> 4);
        s->tag = (int)rd_u16(&r);
        s->flags = (int)rd_u8(&r) & (SF_REMOTE | SF_SECRET | SF_BREAKABLE | SF_HIDDEN | SF_CYCLE | SF_CLOSET);
        s->pulse = (int)rd_u8(&r);
        s->damage = (int)rd_u8(&r);
        s->scrollx = (int8_t)rd_u8(&r);
        s->scrolly = (int8_t)rd_u8(&r);
        unsigned sound = rd_u16(&r);
        s->soundlink = sound < (unsigned)numsectors ? (int)sound : -1;
        s->effect = rd_u8(&r);
        s->flags2 = rd_u8(&r);
        s->water = rd_i16(&r) * FRACUNIT;
        s->friction = rd_u16(&r);
        s->windx = (int8_t)rd_u8(&r);
        s->windy = (int8_t)rd_u8(&r);
        unsigned sky = rd_u16(&r);
        s->skypic = -1;
        s->newpic = -1;
        if (s->effect >= NUM_LIGHT_FX || (sky != NONE16 && sky >= numnames)) {
            bad = true;
        } else if (sky != NONE16) {
            int tex;
            if (!resolve((const char (*)[32])names, numnames, sky, false, &tex)) {
                z_free(names);
                return fail("%s", r_error());
            }
            s->skypic = (int16_t)tex;
        }
        s->health = (s->flags & SF_BREAKABLE) ? WALL_HEALTH : 0;
        if (s->lock > LOCK_BLUE || s->type > SECTOR_CEILING)
            bad = true;
        s->baseheight = s->type == SECTOR_CEILING ? s->ceilingheight : s->floorheight;
        if (!resolve((const char (*)[32])names, numnames, fpic, true, &s->floorpic) ||
            !resolve((const char (*)[32])names, numnames, cpic, true, &s->ceilingpic)) {
            z_free(names);
            return fail("%s", r_error());
        }
    }
    for (int i = 0; i < numsides && !bad; i++) {
        side_t *sd = &sides[i];
        sd->textureoffset = rd_i16(&r) * FRACUNIT;
        sd->rowoffset = rd_i16(&r) * FRACUNIT;
        unsigned top = rd_u16(&r), bottom = rd_u16(&r), mid = rd_u16(&r);
        unsigned sec = rd_u16(&r);
        sd->scrollx = (int8_t)rd_u8(&r);
        sd->scrolly = (int8_t)rd_u8(&r);
        if (sec >= (unsigned)numsectors) {
            bad = true;
            break;
        }
        sd->sector = &sectors[sec];
        sd->maskedpic = -1;
        /* a "mid..." picture is a grate: sprite columns, with holes */
        if (mid != NONE16 && mid < numnames && strncmp(names[mid], "mid", 3) == 0) {
            sd->maskedpic = r_sprite_num(names[mid]);
            if (sd->maskedpic < 0) {
                z_free(names);
                return fail("%s", r_error());
            }
            mid = NONE16;
        }
        if (!resolve((const char (*)[32])names, numnames, top, false, &sd->toptexture) ||
            !resolve((const char (*)[32])names, numnames, bottom, false, &sd->bottomtexture) ||
            !resolve((const char (*)[32])names, numnames, mid, false, &sd->midtexture)) {
            z_free(names);
            return fail("%s", r_error());
        }
    }
    for (int i = 0; i < numlines && !bad; i++) {
        line_t *ld = &lines[i];
        unsigned v1 = rd_u16(&r), v2 = rd_u16(&r);
        ld->flags = (int16_t)rd_u16(&r);
        unsigned s0 = rd_u16(&r), s1 = rd_u16(&r);
        unsigned special = rd_u16(&r);
        ld->special = (uint8_t)special;
        ld->tag = (uint16_t)rd_u16(&r);
        unsigned on = rd_u16(&r);
        ld->action = (uint8_t)rd_u8(&r);
        ld->lock = (uint8_t)rd_u8(&r);
        if (v1 >= (unsigned)numvertices || v2 >= (unsigned)numvertices ||
            s0 >= (unsigned)numsides || (s1 != NONE16 && s1 >= (unsigned)numsides) ||
            (s1 == NONE16 && sides[s0].midtexture < 0) || special > SPECIAL_MTELE_ONCE ||
            (ld->action & ~ACT_FAST) >= NUM_LINE_ACTIONS || ld->lock > LOCK_BLUE ||
            ((ld->special == SPECIAL_WALK || ld->special == SPECIAL_REWALK) && s1 == NONE16) ||
            (ld->special == SPECIAL_ILLUSORY &&
             (s1 == NONE16 || sides[s0].midtexture < 0 || sides[s1].midtexture < 0))) {
            bad = true;
            break;
        }
        ld->offtexture = (int16_t)sides[s0].midtexture;
        /* A switch drawn as a decal keeps its wall texture. */
        int ontexture = ld->offtexture;
        if (ld->special && on != NONE16 && !resolve((const char (*)[32])names, numnames, on, false, &ontexture)) {
            z_free(names);
            return fail("%s", r_error());
        }
        ld->ontexture = (int16_t)ontexture;
        ld->v1 = &vertices[v1];
        ld->v2 = &vertices[v2];
        ld->sidenum[0] = (int16_t)s0;
        ld->sidenum[1] = (int16_t)(s1 == NONE16 ? -1 : (int)s1);
        finish_line(ld);
    }
    for (int i = 0; i < numsegs && !bad; i++) {
        seg_t *sg = &segs[i];
        unsigned v1 = rd_u16(&r), v2 = rd_u16(&r), line = rd_u16(&r), side = rd_u16(&r);
        sg->angle = rd_u32(&r);
        sg->offset = rd_i32(&r);
        if (v1 >= (unsigned)numvertices || v2 >= (unsigned)numvertices ||
            line >= (unsigned)numlines || side > 1 || lines[line].sidenum[side] < 0) {
            bad = true;
            break;
        }
        sg->v1 = &vertices[v1];
        sg->v2 = &vertices[v2];
        sg->linedef = &lines[line];
        sg->sidedef = &sides[lines[line].sidenum[side]];
        sg->frontsector = sg->sidedef->sector;
        sg->backsector = (lines[line].flags & ML_TWOSIDED) && lines[line].sidenum[side ^ 1] >= 0
                       ? sides[lines[line].sidenum[side ^ 1]].sector : NULL;
    }
    for (int i = 0; i < numsubsectors && !bad; i++) {
        subsector_t *ss = &subsectors[i];
        ss->numlines = (int)rd_u16(&r);
        ss->firstline = (int)rd_u16(&r);
        if (ss->numlines < 1 || ss->firstline + ss->numlines > numsegs) {
            bad = true;
            break;
        }
        ss->sector = segs[ss->firstline].sidedef->sector;
    }
    for (int i = 0; i < numnodes && !bad; i++) {
        node_t *n = &nodes[i];
        n->x = rd_i32(&r);
        n->y = rd_i32(&r);
        n->dx = rd_i32(&r);
        n->dy = rd_i32(&r);
        for (int c = 0; c < 2; c++)
            for (int k = 0; k < 4; k++)
                n->bbox[c][k] = rd_i16(&r) * FRACUNIT;
        for (int c = 0; c < 2; c++) {
            n->children[c] = rd_u16(&r);
            unsigned child = n->children[c];
            if ((child & NF_SUBSECTOR) ? (child & ~NF_SUBSECTOR) >= (unsigned)numsubsectors
                                       : child >= (unsigned)i)
                bad = true;
        }
    }
    for (int i = 0; i < nummapthings && !bad; i++) {
        mapthing_t *t = &mapthings[i];
        t->x = rd_i16(&r) * FRACUNIT;
        t->y = rd_i16(&r) * FRACUNIT;
        unsigned deg = rd_u16(&r); /* the top bit: deaf */
        t->deaf = (deg & 0x8000) != 0;
        t->angle = (angle_t)(((uint64_t)(deg & 0x7FFF) << 32) / 360);
        unsigned type = rd_u16(&r);
        if (type >= numnames) {
            bad = true;
            break;
        }
        memcpy(t->type, names[type], 31);
        t->type[31] = '\0';
        t->tag = (int)rd_u16(&r);
    }
    /* Decals come sorted by side: each side gets a run of them. */
    unsigned prev_side = 0;
    for (int i = 0; i < numdecals && !bad; i++) {
        decal_t *d = &decals[i];
        unsigned side = rd_u16(&r), line = rd_u16(&r), pic = rd_u16(&r), on = rd_u16(&r);
        d->x = rd_i16(&r) * FRACUNIT;
        d->z = rd_i16(&r) * FRACUNIT;
        if (side >= (unsigned)numsides || line >= (unsigned)numlines || pic >= numnames ||
            (on != NONE16 && on >= numnames) || side < prev_side ||
            (lines[line].sidenum[0] != (int)side && lines[line].sidenum[1] != (int)side)) {
            bad = true;
            break;
        }
        prev_side = side;
        d->line = &lines[line];
        d->onpic = -1;
        d->blood = strstr(names[pic], "blood") != NULL;
        if ((d->pic = r_sprite_num(names[pic])) < 0 ||
            (on != NONE16 && (d->onpic = r_sprite_num(names[on])) < 0)) {
            z_free(names);
            return fail("%s", r_error());
        }
        const bool behind = d->line->sidenum[0] != (int)side;
        const sector_t *front = behind ? d->line->backsector : d->line->frontsector;
        const sector_t *back = behind ? d->line->frontsector : d->line->backsector;
        d->rides = NULL;
        if (front && back) {
            d->ride_at = front->floorheight + d->z;
            d->on_ceiling = d->ride_at > back->ceilingheight;
            if (d->on_ceiling || d->ride_at < back->floorheight) {
                d->rides = back;
                d->ride_from = d->on_ceiling ? back->ceilingheight : back->floorheight;
            }
        }
        side_t *sd = &sides[side];
        if (!sd->decals)
            sd->decals = d;
        sd->numdecals++;
    }
    if (!bad && sky != 0xFFFFFFFFu) {
        if (sky >= numnames || (skytexture = r_texture_num(names[sky])) < 0) {
            z_free(names);
            return fail("%s", r_error());
        }
    }
    z_free(names);
    if (bad || r.bad)
        return fail("%s is damaged", name);
    if (p_rules.net && p_rules.deathmatch && bots_count()) /* (only they use them) */
        load_routes(&r);
    if (!link_sector_lines() || !build_blockmap())
        return fail("out of memory loading %s", name);
    find_water_beds();
    if (r_gpu_level)
        r_gpu_level(); /* the hardware renderer builds its atlas and floors */
    return NULL;
}

void level_free(void)
{
    z_free(vertices);
    z_free(sectors);
    z_free(sides);
    z_free(lines);
    z_free(segs);
    z_free(subsectors);
    z_free(nodes);
    z_free(mapthings);
    z_free(decals);
    z_free(route_points);
    z_free(route_links);
    route_points = NULL;
    route_links = NULL;
    numroutepoints = numroutelinks = 0;
    z_free(sector_line_buf);
    z_free(block_lines);
    z_free(block_start);
    z_free(blockthings);
    block_lines = NULL;
    block_start = NULL;
    blockthings = NULL;
    blockwidth = blockheight = 0;
    vertices = NULL;
    sectors = NULL;
    sides = NULL;
    lines = NULL;
    segs = NULL;
    subsectors = NULL;
    nodes = NULL;
    mapthings = NULL;
    decals = NULL;
    sector_line_buf = NULL;
    numvertices = numsectors = numsides = numlines = numsegs = 0;
    numsubsectors = numnodes = nummapthings = numdecals = 0;
    skytexture = -1;
    level_name[0] = '\0';
}

unsigned level_root_node(void)
{
    return numnodes ? (unsigned)(numnodes - 1) : NF_SUBSECTOR;
}

int point_on_node_side(fixed_t x, fixed_t y, const node_t *node)
{
    if (!node->dx)
        return x <= node->x ? node->dy > 0 : node->dy < 0;
    if (!node->dy)
        return y <= node->y ? node->dx < 0 : node->dx > 0;

    fixed_t dx = x - node->x;
    fixed_t dy = y - node->y;
    /* Quick decision when the signs already tell. */
    if ((node->dy ^ node->dx ^ dx ^ dy) & 0x80000000)
        return ((node->dy ^ dx) & 0x80000000) != 0;

    fixed_t left = fixed_mul(node->dy >> FRACBITS, dx);
    fixed_t right = fixed_mul(dy, node->dx >> FRACBITS);
    return right >= left;
}

subsector_t *point_in_subsector(fixed_t x, fixed_t y)
{
    unsigned n = level_root_node();
    while (!(n & NF_SUBSECTOR))
        n = nodes[n].children[point_on_node_side(x, y, &nodes[n])];
    return &subsectors[n & ~NF_SUBSECTOR];
}

int point_on_line_side(fixed_t x, fixed_t y, const line_t *line)
{
    if (!line->dx)
        return x <= line->v1->x ? line->dy > 0 : line->dy < 0;
    if (!line->dy)
        return y <= line->v1->y ? line->dx < 0 : line->dx > 0;

    fixed_t dx = x - line->v1->x;
    fixed_t dy = y - line->v1->y;
    fixed_t left = fixed_mul(line->dy >> FRACBITS, dx);
    fixed_t right = fixed_mul(dy, line->dx >> FRACBITS);
    return right >= left;
}

int box_on_line_side(const fixed_t box[4], const line_t *ld)
{
    int p1, p2;
    switch (ld->slopetype) {
    case ST_HORIZONTAL:
        p1 = box[BOXTOP] > ld->v1->y;
        p2 = box[BOXBOTTOM] > ld->v1->y;
        if (ld->dx < 0) {
            p1 ^= 1;
            p2 ^= 1;
        }
        break;
    case ST_VERTICAL:
        p1 = box[BOXRIGHT] < ld->v1->x;
        p2 = box[BOXLEFT] < ld->v1->x;
        if (ld->dy < 0) {
            p1 ^= 1;
            p2 ^= 1;
        }
        break;
    case ST_POSITIVE:
        p1 = point_on_line_side(box[BOXLEFT], box[BOXTOP], ld);
        p2 = point_on_line_side(box[BOXRIGHT], box[BOXBOTTOM], ld);
        break;
    default:
        p1 = point_on_line_side(box[BOXRIGHT], box[BOXTOP], ld);
        p2 = point_on_line_side(box[BOXLEFT], box[BOXBOTTOM], ld);
        break;
    }
    return p1 == p2 ? p1 : -1;
}

opening_t line_opening(const line_t *line)
{
    opening_t o = { 0, 0, 0, 0 };
    const sector_t *front = line->frontsector, *back = line->backsector;
    if (!back)
        return o;
    o.top = front->ceilingheight < back->ceilingheight ? front->ceilingheight : back->ceilingheight;
    if (front->floorheight > back->floorheight) {
        o.bottom = front->floorheight;
        o.lowfloor = back->floorheight;
    } else {
        o.bottom = back->floorheight;
        o.lowfloor = front->floorheight;
    }
    o.range = o.top - o.bottom;
    return o;
}

const char *level_load(const char *name)
{
    const char *err = load_map(name);
    /* A player's map that will not load: ours of that number, if there is one. */
    if (err && pak_reject(pak_find(name), "damaged"))
        err = load_map(name);
    return err;
}
