/* Path finding for the play-test bot (see botnav.h). */

#include "botnav.h"

#include "game.h"
#include "playbot.h"
#include "level.h"
#include "play.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STEP_UP 24
#define MAXPEN 16

typedef struct {
    int flo, fhi, clo, chi;
} span_t;

typedef struct {
    int x, y, r, until;
} pen_t;

typedef struct {
    const line_t *line;
    double destx, desty;
} tele_t;

static int gw, gh, ox, oy;
static int cells_alloc;
static int margin;
static int now_tic;
static pen_t pen[MAXPEN];
static int npen;

/* memo of what a cell is (independent of locks and switches) */
static uint8_t *st; /* 0 unknown, 1 passable, 2 blocked */
static int16_t *csc;
static int16_t *cids; /* the sectors a cell's box touches: NIDS of them, -1 for none */
#define NIDS 6
static int16_t *tele_at; /* + 1: index into teles */
static tele_t *teles;
static int nteles;

/* the last flood */
static uint32_t *dist;
static int32_t *par;
static uint32_t *stamp;
static uint32_t gen;
static int settled;
static int start_cell;
static bool flood_open_all;

/* how the sectors are for the flood in hand */
static uint8_t *sgate;  /* 1: shut */
static uint8_t *sdyn;   /* a floor that only a switch moves: its height now counts */
static int16_t *sfloor; /* (dyn) the floor now */
static int16_t *sceil;  /* (dyn) the ceiling now */
static int16_t *sadd;   /* what standing on it costs on top */
static int nsec_alloc;

static inline int cell_of(int cx, int cy)
{
    return cy * gw + cx;
}

static inline int cell_x(double x)
{
    return (int)floor((x - ox) / NAV_CELL + 0.5);
}

static inline int cell_y(double y)
{
    return (int)floor((y - oy) / NAV_CELL + 0.5);
}

static inline fixed_t fx(int units)
{
    return (fixed_t)units * FRACUNIT;
}

static span_t *span_tab;
static uint8_t *trig_moved; /* a switch or trigger has this sector's tag */
static bool breakables_open; /* closure mode: a breakable wall counts as blown */
static uint8_t thrown_tags[4096]; /* closure mode: tags something has been set off for (see nav_set_thrown) */

static void span_raw(const sector_t *s, span_t *o)
{
    int f = s->floorheight >> 16, c = s->ceilingheight >> 16, a = s->altheight >> 16, b = s->baseheight >> 16;
    o->flo = o->fhi = f;
    o->clo = o->chi = c;
#define WIDEN(lo, hi, v) do { if ((v) < (lo)) (lo) = (v); if ((v) > (hi)) (hi) = (v); } while (0)
    switch (s->type) {
    case SECTOR_DOOR:
        WIDEN(o->clo, o->chi, a);
        break;
    case SECTOR_LIFT:
        WIDEN(o->flo, o->fhi, a);
        break;
    case SECTOR_FLOOR:
        WIDEN(o->flo, o->fhi, a);
        WIDEN(o->flo, o->fhi, b);
        break;
    case SECTOR_CEILING:
        WIDEN(o->clo, o->chi, a);
        WIDEN(o->clo, o->chi, b);
        break;
    default:
        break;
    }
#undef WIDEN
}

static void build_spans(void)
{
    free(span_tab);
    free(trig_moved);
    span_tab = malloc((size_t)numsectors * sizeof *span_tab);
    trig_moved = calloc((size_t)numsectors, 1);
    for (int i = 0; i < numlines; i++) {
        const line_t *ld = &lines[i];
        if (ld->tag && (LINE_IS_SWITCH(ld) || ld->special == SPECIAL_WALK || ld->special == SPECIAL_REWALK ||
                        ld->special == SPECIAL_SHOOT))
            for (int s = 0; s < numsectors; s++)
                if (sectors[s].tag == ld->tag)
                    trig_moved[s] = 1;
    }
    for (int s = 0; s < numsectors; s++)
        span_raw(&sectors[s], &span_tab[s]);
    /* What a switch moves can go to what lies round it. */
    for (int s = 0; s < numsectors; s++) {
        if (!trig_moved[s])
            continue;
        const sector_t *sec = &sectors[s];
        span_t *o = &span_tab[s];
        for (int k = 0; k < sec->linecount; k++) {
            const line_t *ld = sec->lines[k];
            const sector_t *other = ld->frontsector == sec ? ld->backsector : ld->frontsector;
            if (!other)
                continue;
            int of = other->floorheight >> 16, oc = other->ceilingheight >> 16;
            if (of < o->flo) o->flo = of;
            if (of > o->fhi) o->fhi = of;
            if (oc > o->chi) o->chi = oc;
        }
    }
}

/* Does the player's box fit at the cell's centre, walls and things apart from the heights? Which
   sectors it touches goes in ids (their heights are looked at when a search is made). */
static bool eval_cell(int cx, int cy, int16_t *ids, int *sec_o)
{
    fixed_t x = fx(ox + cx * NAV_CELL), y = fx(oy + cy * NAV_CELL);
    fixed_t r = CONPLAYER->mo->radius + fx(margin);
    fixed_t box[4];
    box[BOXTOP] = y + r;
    box[BOXBOTTOM] = y - r;
    box[BOXRIGHT] = x + r;
    box[BOXLEFT] = x - r;
    const sector_t *sec = point_in_subsector(x, y)->sector;
    *sec_o = (int)(sec - sectors);
    int n = 0;
    for (int k = 0; k < NIDS; k++)
        ids[k] = -1;
#define ADDID(s) do { int id_ = (int)((s) - sectors), k_; for (k_ = 0; k_ < n; k_++) if (ids[k_] == id_) break; \
                      if (k_ == n && n < NIDS) ids[n++] = (int16_t)id_; } while (0)
    ADDID(sec);
    lineiter_t it;
    lineiter_box(&it, box[BOXLEFT], box[BOXBOTTOM], box[BOXRIGHT], box[BOXTOP]);
    for (line_t *ld; (ld = lineiter_next(&it));) {
        if (box[BOXRIGHT] <= ld->bbox[BOXLEFT] || box[BOXLEFT] >= ld->bbox[BOXRIGHT] ||
            box[BOXTOP] <= ld->bbox[BOXBOTTOM] || box[BOXBOTTOM] >= ld->bbox[BOXTOP])
            continue;
        if (box_on_line_side(box, ld) != -1)
            continue;
        if (!ld->backsector || (ld->flags & ML_BLOCKING))
            return false;
        ADDID(ld->frontsector);
        ADDID(ld->backsector);
    }
#undef ADDID
    thingiter_t ti;
    thingiter_box(&ti, box[BOXLEFT], box[BOXBOTTOM], box[BOXRIGHT], box[BOXTOP]);
    for (const mobj_t *t; (t = thingiter_next(&ti));) {
        if (t == CONPLAYER->mo || !(t->flags & MF_SOLID) || (t->info && t->info->monster) || (t->flags & (MF_EXPLODES | MF_BREAKABLE)))
            continue; /* (a barrel or a smashable thing can be shot away) */
        fixed_t apart = t->radius + r;
        if (abs(t->x - x) < apart && abs(t->y - y) < apart)
            return false;
    }
    return true;
}

static inline void ensure(int i)
{
    if (st[i])
        return;
    int sec;
    int cx = i % gw, cy = i / gw;
    if (cx < 1 || cy < 1 || cx >= gw - 1 || cy >= gh - 1) {
        st[i] = 2;
        return;
    }
    if (eval_cell(cx, cy, &cids[(size_t)i * NIDS], &sec)) {
        st[i] = 1;
        csc[i] = (int16_t)sec;
    } else {
        st[i] = 2;
    }
}

static void free_arrays(void)
{
    free(st);
    free(cids);
    free(csc);
    free(tele_at);
    free(dist);
    free(par);
    free(stamp);
    st = NULL;
    cids = csc = tele_at = NULL;
    dist = NULL;
    par = NULL;
    stamp = NULL;
    cells_alloc = 0;
}

void nav_shutdown(void)
{
    free_arrays();
    free(teles);
    teles = NULL;
    nteles = 0;
    free(sgate);
    free(sdyn);
    free(sfloor);
    free(sceil);
    free(sadd);
    sgate = sdyn = NULL;
    sfloor = sceil = sadd = NULL;
    nsec_alloc = 0;
    npen = 0;
}

static void add_tele(const line_t *ld, double dx, double dy)
{
    teles = realloc(teles, (size_t)(nteles + 1) * sizeof *teles);
    teles[nteles++] = (tele_t){ ld, dx, dy };
}

void nav_init(void)
{
    nav_shutdown();
    int minx = 1 << 30, miny = 1 << 30, maxx = -(1 << 30), maxy = -(1 << 30);
    for (int i = 0; i < numvertices; i++) {
        int x = vertices[i].x >> 16, y = vertices[i].y >> 16;
        if (x < minx) minx = x;
        if (x > maxx) maxx = x;
        if (y < miny) miny = y;
        if (y > maxy) maxy = y;
    }
    ox = (minx / NAV_CELL - 3) * NAV_CELL;
    oy = (miny / NAV_CELL - 3) * NAV_CELL;
    gw = (maxx - ox) / NAV_CELL + 4;
    gh = (maxy - oy) / NAV_CELL + 4;
    size_t n = (size_t)gw * gh;
    st = calloc(n, 1);
    cids = calloc(n * NIDS, 2);
    csc = calloc(n, 2);
    tele_at = calloc(n, 2);
    dist = calloc(n, 4);
    par = calloc(n, 4);
    stamp = calloc(n, 4);
    gen = 0;
    cells_alloc = (int)n;
    margin = 0;
    nsec_alloc = numsectors;
    build_spans();
    sgate = calloc((size_t)numsectors, 1);
    sdyn = calloc((size_t)numsectors, 1);
    sfloor = calloc((size_t)numsectors, 2);
    sceil = calloc((size_t)numsectors, 2);
    sadd = calloc((size_t)numsectors, 2);

    /* Teleporters to a pad: the cells on the front of the line are the way in. */
    for (int i = 0; i < numlines; i++) {
        const line_t *ld = &lines[i];
        if (ld->special != SPECIAL_TELEPORT || (ld->action & TEL_TO_LINE))
            continue;
        const mobj_t *pad = NULL;
        for (const mobj_t *t = mobjs; t; t = t->next)
            if (strcmp(t->info->name, "teleportdest") == 0 && t->subsector && t->subsector->sector->tag == ld->tag) {
                pad = t;
                break;
            }
        if (!pad)
            continue;
        add_tele(ld, pad->x / 65536.0, pad->y / 65536.0);
        int ti = nteles - 1;
        double x1 = ld->v1->x / 65536.0, y1 = ld->v1->y / 65536.0, x2 = ld->v2->x / 65536.0, y2 = ld->v2->y / 65536.0;
        int c0x = cell_x((x1 < x2 ? x1 : x2) - 18), c1x = cell_x((x1 > x2 ? x1 : x2) + 18);
        int c0y = cell_y((y1 < y2 ? y1 : y2) - 18), c1y = cell_y((y1 > y2 ? y1 : y2) + 18);
        for (int cy = c0y; cy <= c1y; cy++)
            for (int cx = c0x; cx <= c1x; cx++) {
                if (cx < 1 || cy < 1 || cx >= gw - 1 || cy >= gh - 1)
                    continue;
                double px = ox + cx * NAV_CELL, py = oy + cy * NAV_CELL;
                if (point_on_line_side(fx((int)px), fx((int)py), ld) != 0)
                    continue;
                double dx = x2 - x1, dy = y2 - y1, l2 = dx * dx + dy * dy;
                double u = l2 > 0 ? ((px - x1) * dx + (py - y1) * dy) / l2 : 0;
                if (u < 0 || u > 1)
                    continue;
                double qx = x1 + u * dx, qy = y1 + u * dy;
                if (hypot(px - qx, py - qy) > 22)
                    continue;
                tele_at[cell_of(cx, cy)] = (int16_t)(ti + 1);
            }
    }
}

void nav_set_margin(int units)
{
    if (units == margin || !st)
        return;
    margin = units;
    memset(st, 0, (size_t)cells_alloc);
}

bool nav_cell_ok(double x, double y)
{
    if (!st)
        return false;
    int cx = cell_x(x), cy = cell_y(y);
    if (cx < 0 || cy < 0 || cx >= gw || cy >= gh)
        return false;
    ensure(cell_of(cx, cy));
    return st[cell_of(cx, cy)] == 1;
}

void nav_tick(int tic)
{
    now_tic = tic;
    int k = 0;
    for (int i = 0; i < npen; i++)
        if (pen[i].until > tic)
            pen[k++] = pen[i];
    npen = k;
}

void nav_clear_penalties(void)
{
    npen = 0;
}

void nav_penalize(double x, double y, double radius, int until_tic)
{
    if (npen == MAXPEN) {
        memmove(pen, pen + 1, (MAXPEN - 1) * sizeof pen[0]);
        npen--;
    }
    pen[npen++] = (pen_t){ (int)x, (int)y, (int)radius, until_tic };
}

static bool penalized(int x, int y)
{
    for (int i = 0; i < npen; i++) {
        int dx = x - pen[i].x, dy = y - pen[i].y;
        if (dx * dx + dy * dy < pen[i].r * pen[i].r)
            return true;
    }
    return false;
}

/* --- the sectors, as they are now ------------------------------------------------------- */

static void gates(bool open_all)
{
    int height = CONPLAYER->mo->height >> 16;
    bool boots = CONPLAYER->stats.readyweapon < 0; /* (boots are a timed effect: not looked at) */
    (void)boots;
    for (int s = 0; s < numsectors; s++) {
        const sector_t *sec = &sectors[s];
        int f = sec->floorheight >> 16, c = sec->ceilingheight >> 16;
        bool curopen = c - f >= height;
        bool dyn = !open_all && ((sec->flags & SF_REMOTE) || sec->type == SECTOR_FLOOR || sec->type == SECTOR_CEILING ||
                                 (trig_moved[s] && sec->type == SECTOR_NORMAL));
        /* a floor or ceiling that goes up and down by itself will be open before long */
        if (dyn && (sec->flags & SF_CYCLE) && (!(sec->flags & SF_REMOTE) || sec->mover))
            dyn = false;
        /* what has been set off (in a closure) is as good as open */
        if (dyn && sec->tag > 0 && sec->tag < 4096 && thrown_tags[sec->tag])
            dyn = false;
        bool shut = false;
        if (!open_all) {
            if (sec->type == SECTOR_DOOR && sec->lock && !CONPLAYER->cards[sec->lock - 1] && !curopen)
                shut = true;
            if ((sec->flags & SF_BREAKABLE) && !curopen && !breakables_open)
                shut = true;
        }
        sgate[s] = shut;
        sdyn[s] = dyn;
        sfloor[s] = (int16_t)f;
        sceil[s] = (int16_t)c;
        int add = 0;
        if (sec->damage > 0)
            add += 24 + sec->damage * 6;
        if (sec->flags & SF_CYCLE)
            add += 60;
        sadd[s] = (int16_t)add;
    }
}

/* --- the flood --------------------------------------------------------------------------- */

typedef struct {
    uint32_t c;
    int32_t i;
} hn_t;

static hn_t *heap;
static int hn, hcap;

static void hpush(uint32_t c, int i)
{
    if (hn == hcap) {
        hcap = hcap ? hcap * 2 : 4096;
        heap = realloc(heap, (size_t)hcap * sizeof *heap);
    }
    int k = hn++;
    while (k > 0) {
        int p = (k - 1) / 2;
        if (heap[p].c <= c)
            break;
        heap[k] = heap[p];
        k = p;
    }
    heap[k] = (hn_t){ c, i };
}

static hn_t hpop(void)
{
    hn_t top = heap[0], last = heap[--hn];
    int k = 0;
    for (;;) {
        int l = 2 * k + 1;
        if (l >= hn)
            break;
        if (l + 1 < hn && heap[l + 1].c < heap[l].c)
            l++;
        if (heap[l].c >= last.c)
            break;
        heap[k] = heap[l];
        k = l;
    }
    if (hn)
        heap[k] = last;
    return top;
}

/* The floor the box stands on (lowest and highest it could be) and the ceiling over it, now. */
static inline void vert(int i, int *lo, int *hi, int *top)
{
    int l = -32768, h = -32768, t = 32767;
    const int16_t *ids = &cids[(size_t)i * NIDS];
    for (int k = 0; k < NIDS && ids[k] >= 0; k++) {
        int s = ids[k];
        if (sdyn[s]) {
            int f = sfloor[s], c = sceil[s];
            if (f > l) l = f;
            if (f > h) h = f;
            if (c < t) t = c;
        } else {
            const span_t *sp = &span_tab[s];
            if (sp->flo > l) l = sp->flo;
            if (sp->fhi > h) h = sp->fhi;
            if (sp->chi < t) t = sp->chi;
        }
    }
    *lo = l;
    *hi = h;
    *top = t;
}

static inline bool walkable(int i)
{
    ensure(i);
    if (st[i] != 1 || sgate[csc[i]])
        return false;
    int lo, hi, top;
    vert(i, &lo, &hi, &top);
    return top - lo >= (CONPLAYER->mo->height >> 16);
}

static inline int floor_hi(int i)
{
    int lo, hi, top;
    vert(i, &lo, &hi, &top);
    return hi;
}

static inline int floor_lo(int i)
{
    int lo, hi, top;
    vert(i, &lo, &hi, &top);
    return lo;
}

static inline bool stepok(int a, int b)
{
    return floor_lo(b) - floor_hi(a) <= STEP_UP;
}

static void relax(int from, int to, uint32_t base, uint32_t step)
{
    uint32_t nc = base + step + (uint32_t)sadd[csc[to]];
    int drop = floor_hi(from) - floor_lo(to);
    if (drop > 56)
        nc += 120;
    if (stamp[to] == gen && dist[to] <= nc)
        return;
    stamp[to] = gen;
    dist[to] = nc;
    par[to] = from;
    hpush(nc, to);
}

void nav_flood(double sx, double sy, unsigned maxcost, bool open_all)
{
    if (!st)
        return;
    gates(open_all);
    flood_open_all = open_all;
    gen++;
    hn = 0;
    settled = 0;
    start_cell = -1;
    int scx = cell_x(sx), scy = cell_y(sy);
    for (int r = 0; r <= 4 && start_cell < 0; r++)
        for (int dy = -r; dy <= r && start_cell < 0; dy++)
            for (int dx = -r; dx <= r; dx++) {
                if (abs(dx) != r && abs(dy) != r)
                    continue;
                int cx = scx + dx, cy = scy + dy;
                if (cx < 1 || cy < 1 || cx >= gw - 1 || cy >= gh - 1)
                    continue;
                int i = cell_of(cx, cy);
                ensure(i);
                if (st[i] == 1) {
                    start_cell = i;
                    break;
                }
            }
    if (start_cell < 0)
        return;
    stamp[start_cell] = gen;
    dist[start_cell] = 0;
    par[start_cell] = -1;
    hpush(0, start_cell);
    static const int dxs[8] = { 1, -1, 0, 0, 1, 1, -1, -1 };
    static const int dys[8] = { 0, 0, 1, -1, 1, -1, 1, -1 };
    uint8_t *done = NULL;
    (void)done;
    while (hn) {
        hn_t t = hpop();
        int i = t.i;
        if (t.c != dist[i] || stamp[i] != gen)
            continue;
        if (t.c > maxcost)
            break;
        settled++;
        int cx = i % gw, cy = i / gw;
        if (tele_at[i] && !open_all) {
            const tele_t *te = &teles[tele_at[i] - 1];
            int di = cell_of(cell_x(te->destx), cell_y(te->desty));
            if (di >= 0 && di < cells_alloc) {
                ensure(di);
                if (st[di] == 1 && !sgate[csc[di]]) {
                    uint32_t nc = t.c + 60;
                    if (stamp[di] != gen || dist[di] > nc) {
                        stamp[di] = gen;
                        dist[di] = nc;
                        par[di] = i;
                        hpush(nc, di);
                    }
                }
            }
        } else if (tele_at[i]) { /* (connected at all: the same way) */
            const tele_t *te = &teles[tele_at[i] - 1];
            int di = cell_of(cell_x(te->destx), cell_y(te->desty));
            if (di >= 0 && di < cells_alloc) {
                ensure(di);
                if (st[di] == 1 && (stamp[di] != gen || dist[di] > t.c + 60)) {
                    stamp[di] = gen;
                    dist[di] = t.c + 60;
                    par[di] = i;
                    hpush(t.c + 60, di);
                }
            }
        }
        for (int k = 0; k < 8; k++) {
            int nx = cx + dxs[k], ny = cy + dys[k];
            if (nx < 1 || ny < 1 || nx >= gw - 1 || ny >= gh - 1)
                continue;
            int j = cell_of(nx, ny);
            if (!walkable(j) || !stepok(i, j))
                continue;
            if (npen && penalized(ox + nx * NAV_CELL, oy + ny * NAV_CELL))
                continue;
            uint32_t step = NAV_COST_UNIT;
            if (k >= 4) {
                int a = cell_of(cx + dxs[k], cy), b = cell_of(cx, cy + dys[k]);
                if (!walkable(a) || !walkable(b) || !stepok(i, a) || !stepok(i, b))
                    continue;
                step = 11;
            }
            relax(i, j, t.c, step);
        }
    }
}

int nav_settled(void)
{
    return settled;
}

int nav_cells(void)
{
    return cells_alloc;
}

bool nav_reach(double x, double y, double radius, unsigned *cost, int *cell)
{
    if (!st || start_cell < 0)
        return false;
    int cr = (int)(radius / NAV_CELL) + 1;
    int cx0 = cell_x(x), cy0 = cell_y(y);
    uint32_t best = 0xffffffffu;
    int bi = -1;
    for (int dy = -cr; dy <= cr; dy++)
        for (int dx = -cr; dx <= cr; dx++) {
            int cx = cx0 + dx, cy = cy0 + dy;
            if (cx < 1 || cy < 1 || cx >= gw - 1 || cy >= gh - 1)
                continue;
            if (hypot(dx * NAV_CELL, dy * NAV_CELL) > radius)
                continue;
            int i = cell_of(cx, cy);
            if (stamp[i] == gen && dist[i] < best) {
                best = dist[i];
                bi = i;
            }
        }
    if (bi < 0)
        return false;
    if (cost)
        *cost = best;
    if (cell)
        *cell = bi;
    return true;
}

bool nav_clear_line(double x0, double y0, double x1, double y1)
{
    double len = hypot(x1 - x0, y1 - y0);
    int n = (int)(len / 4) + 1;
    int prev = -1;
    for (int k = 0; k <= n; k++) {
        double x = x0 + (x1 - x0) * k / n, y = y0 + (y1 - y0) * k / n;
        int cx = cell_x(x), cy = cell_y(y);
        if (cx < 1 || cy < 1 || cx >= gw - 1 || cy >= gh - 1)
            return false;
        int i = cell_of(cx, cy);
        if (i == prev)
            continue;
        if (!walkable(i) || (prev >= 0 && !stepok(prev, i)))
            return false;
        if (npen && penalized((int)x, (int)y))
            return false;
        if (sadd[csc[i]] > 0)
            return false; /* walk round it by the planned way, not straight through */
        prev = i;
    }
    return true;
}

int nav_path(int cell, double *px, double *py, int max, bool *hop)
{
    if (hop)
        *hop = false;
    if (cell < 0 || stamp[cell] != gen)
        return 0;
    static int *chain;
    static int chain_cap;
    int n = 0;
    for (int i = cell; i >= 0; i = par[i]) {
        if (n == chain_cap) {
            chain_cap = chain_cap ? chain_cap * 2 : 1024;
            chain = realloc(chain, (size_t)chain_cap * sizeof *chain);
        }
        chain[n++] = i;
        if (n > 200000)
            break;
    }
    if (getenv("FJ_BOT_NAVLOG")) {
        FILE *f = fopen(getenv("FJ_BOT_NAVLOG"), "a");
        if (f) {
            for (int k = n - 1; k > 0; k--) {
                int a = chain[k], c = chain[k - 1];
                if (getenv("FJ_BOT_NAVALL"))
                    fprintf(f, "  cell %d,%d sec %d fl %d..%d\n", ox + (a % gw) * NAV_CELL, oy + (a / gw) * NAV_CELL, csc[a], floor_lo(a), floor_hi(a));
                if (floor_lo(c) - floor_hi(a) > 8 || abs(a % gw - c % gw) > 1 || abs(a / gw - c / gw) > 1)
                    fprintf(f, "  chain step %d,%d (sec %d fl %d..%d dyn %d) -> %d,%d (sec %d fl %d..%d dyn %d)\n", ox + (a % gw) * NAV_CELL,
                            oy + (a / gw) * NAV_CELL, csc[a], floor_lo(a), floor_hi(a), sdyn[csc[a]], ox + (c % gw) * NAV_CELL,
                            oy + (c / gw) * NAV_CELL, csc[c], floor_lo(c), floor_hi(c), sdyn[csc[c]]);
            }
            fclose(f);
        }
    }
    /* chain[n-1] is the start; walk forward, stopping at a teleporter hop */
    int total = 0;
    int last_i = chain[n - 1];
    double lx = ox + (last_i % gw) * NAV_CELL, ly = oy + (last_i / gw) * NAV_CELL;
    int idx = n - 1;
    while (idx > 0 && total < max) {
        int limit = idx - 28 < 0 ? 0 : idx - 28;
        int far = limit;
        /* a hop ends the stretch */
        int hop_at = -1;
        for (int k = idx; k > limit; k--) {
            int a = chain[k], b = chain[k - 1];
            if (abs(a % gw - b % gw) > 1 || abs(a / gw - b / gw) > 1) {
                hop_at = k;
                break;
            }
        }
        if (hop_at >= 0) {
            int a = chain[hop_at];
            const tele_t *te = tele_at[a] ? &teles[tele_at[a] - 1] : NULL;
            if (hop_at == idx) {
                if (te && total < max) {
                    const line_t *ld = te->line;
                    double x1 = ld->v1->x / 65536.0, y1 = ld->v1->y / 65536.0;
                    double dx = ld->dx / 65536.0, dy = ld->dy / 65536.0, l2 = dx * dx + dy * dy;
                    double ax = ox + (a % gw) * NAV_CELL, ay = oy + (a / gw) * NAV_CELL;
                    double u = l2 > 0 ? ((ax - x1) * dx + (ay - y1) * dy) / l2 : 0;
                    u = u < 0 ? 0 : u > 1 ? 1 : u;
                    double qx = x1 + u * dx, qy = y1 + u * dy, nl = sqrt(l2);
                    double nx = nl > 0 ? -dy / nl : 0, ny = nl > 0 ? dx / nl : 0;
                    if (point_on_line_side(fx((int)ax), fx((int)ay), ld) == 0) { /* push through to the back */
                        double s = (ax - qx) * nx + (ay - qy) * ny;
                        if (s > 0) { nx = -nx; ny = -ny; }
                    }
                    px[total] = qx + nx * 14;
                    py[total] = qy + ny * 14;
                    total++;
                    if (hop)
                        *hop = true;
                }
                return total;
            }
            far = hop_at;
        }
        int pick = idx - 1;
        for (int k = far; k < idx; k++) {
            double bx = ox + (chain[k] % gw) * NAV_CELL, by = oy + (chain[k] / gw) * NAV_CELL;
            if (nav_clear_line(lx, ly, bx, by)) {
                pick = k;
                break;
            }
        }
        if (pick >= idx)
            pick = idx - 1;
        lx = ox + (chain[pick] % gw) * NAV_CELL;
        ly = oy + (chain[pick] / gw) * NAV_CELL;
        px[total] = lx;
        py[total] = ly;
        total++;
        idx = pick;
    }
    return total;
}

/* For debugging: which sectors the last flood touched. */
void nav_touched(uint8_t *out, int nsec)
{
    memset(out, 0, (size_t)nsec);
    for (int i = 0; i < cells_alloc; i++)
        if (stamp[i] == gen && csc[i] < nsec)
            out[csc[i]] = 1;
}

/* For debugging: how the cells of a sector fared in the last flood. */
void nav_debug_sector(int sector, const char *path)
{
    FILE *f = fopen(path, "a");
    if (!f)
        return;
    int minx = 1 << 30, maxx = -(1 << 30), miny = 1 << 30, maxy = -(1 << 30);
    const sector_t *sec = &sectors[sector];
    for (int k = 0; k < sec->linecount; k++) {
        const line_t *ld = sec->lines[k];
        int xs[2] = { ld->v1->x >> 16, ld->v2->x >> 16 }, ys[2] = { ld->v1->y >> 16, ld->v2->y >> 16 };
        for (int q = 0; q < 2; q++) {
            if (xs[q] < minx) minx = xs[q];
            if (xs[q] > maxx) maxx = xs[q];
            if (ys[q] < miny) miny = ys[q];
            if (ys[q] > maxy) maxy = ys[q];
        }
    }
    fprintf(f, " sector %d bbox %d,%d..%d,%d type %d lock %d flags %x dyn %d gate %d floor %d ceil %d alt %d\n", sector, minx, miny, maxx, maxy,
            sec->type, sec->lock, sec->flags, sdyn[sector], sgate[sector], sec->floorheight >> 16, sec->ceilingheight >> 16,
            sec->altheight >> 16);
    {
        int i = cell_of(cell_x((minx + maxx) / 2), cell_y((miny + maxy) / 2));
        ensure(i);
        int lo, hi, top;
        vert(i, &lo, &hi, &top);
        fprintf(f, " middle cell: st %d lo %d hi %d top %d ids:", st[i], lo, hi, top);
        for (int k = 0; k < NIDS; k++)
            fprintf(f, " %d", cids[(size_t)i * NIDS + k]);
        fprintf(f, "\n");
    }
    for (int y = maxy; y >= miny; y -= NAV_CELL) {
        fprintf(f, " %5d ", y);
        for (int x = minx; x <= maxx; x += NAV_CELL) {
            int cx = cell_x(x), cy = cell_y(y);
            int i = cell_of(cx, cy);
            ensure(i);
            char c = '#';
            if (st[i] == 1) {
                bool w = walkable(i);
                c = stamp[i] == gen ? 'o' : w ? '.' : 'x';
                if (csc[i] != sector) c = c == 'o' ? 'O' : c == '.' ? ',' : 'X';
            }
            fputc(c, f);
        }
        fputc('\n', f);
    }
    fclose(f);
}

/* For debugging: the grid as a picture (reached 255, walkable but not reached 120, a wall 0,
   not looked at 60), one pixel a cell, from the player's cell outwards. */
void nav_dump_pgm(const char *path)
{
    FILE *f = fopen(path, "wb");
    if (!f)
        return;
    fprintf(f, "P5\n%d %d\n255\n", gw, gh);
    for (int y = gh - 1; y >= 0; y--)
        for (int x = 0; x < gw; x++) {
            int i = cell_of(x, y);
            unsigned char c = 60;
            if (st[i] == 2)
                c = 0;
            else if (st[i] == 1)
                c = stamp[i] == gen ? 255 : 120;
            fputc(c, f);
        }
    fclose(f);
}

/* For debugging: why the player's box does not fit at (x, y). */
void nav_why(double x, double y, const char *path)
{
    FILE *f = fopen(path, "a");
    if (!f)
        return;
    int cx = cell_x(x), cy = cell_y(y);
    fixed_t fxp = fx(ox + cx * NAV_CELL), fyp = fx(oy + cy * NAV_CELL);
    fixed_t r = CONPLAYER->mo->radius + fx(margin);
    fixed_t box[4] = { fyp + r, fyp - r, fxp - r, fxp + r };
    fprintf(f, " why %d,%d (cell %d,%d): origin %d,%d\n", ox + cx * NAV_CELL, oy + cy * NAV_CELL, cx, cy, ox, oy);
    lineiter_t it;
    lineiter_box(&it, box[BOXLEFT], box[BOXBOTTOM], box[BOXRIGHT], box[BOXTOP]);
    for (line_t *ld; (ld = lineiter_next(&it));) {
        if (box[BOXRIGHT] <= ld->bbox[BOXLEFT] || box[BOXLEFT] >= ld->bbox[BOXRIGHT] || box[BOXTOP] <= ld->bbox[BOXBOTTOM] ||
            box[BOXBOTTOM] >= ld->bbox[BOXTOP])
            continue;
        if (box_on_line_side(box, ld) != -1)
            continue;
        fprintf(f, "   line %d (%d,%d)-(%d,%d) flags %x %s special %d%s\n", (int)(ld - lines), ld->v1->x >> 16, ld->v1->y >> 16, ld->v2->x >> 16,
                ld->v2->y >> 16, ld->flags, ld->backsector ? "two-sided" : "ONE-SIDED", ld->special,
                (ld->flags & ML_BLOCKING) ? " BLOCKING" : "");
    }
    thingiter_t ti;
    thingiter_box(&ti, box[BOXLEFT], box[BOXBOTTOM], box[BOXRIGHT], box[BOXTOP]);
    for (const mobj_t *t; (t = thingiter_next(&ti));) {
        fixed_t apart = t->radius + r;
        if (t != CONPLAYER->mo && (t->flags & MF_SOLID) && abs(t->x - fxp) < apart && abs(t->y - fyp) < apart)
            fprintf(f, "   thing %s at %d,%d solid%s\n", t->info ? t->info->name : "?", t->x >> 16, t->y >> 16,
                    (t->info && t->info->monster) ? " (monster: ignored)" : "");
    }
    fclose(f);
}

/* For debugging: along the way to a cell (found with a smaller box), where the real box does not fit. */
int nav_choke_points(int cell, int real_margin, double *xs, double *ys, int max)
{
    int n = 0, saved = margin;
    margin = real_margin;
    int16_t ids[NIDS];
    int sec;
    for (int i = cell; i >= 0 && n < max; i = par[i]) {
        if (!eval_cell(i % gw, i / gw, ids, &sec)) {
            xs[n] = ox + (i % gw) * NAV_CELL;
            ys[n] = oy + (i / gw) * NAV_CELL;
            n++;
        }
        if (stamp[i] != gen)
            break;
    }
    margin = saved;
    return n;
}

/* For debugging: where the flood from the last nav_flood() stops. Sectors next to the reached
   cells that were not reached, how many cells, and what is in the way (a gate, a step, head room). */
void nav_frontier(const char *path)
{
    FILE *f = fopen(path, "a");
    if (!f)
        return;
    int *count = calloc((size_t)numsectors, sizeof *count);
    int *why[3];
    for (int k = 0; k < 3; k++)
        why[k] = calloc((size_t)numsectors, sizeof **why);
    for (int y = 0; y < gh; y++)
        for (int x = 0; x < gw; x++) {
            int i = cell_of(x, y);
            if (st[i] != 1 || stamp[i] != gen)
                continue;
            static const int dx[4] = { 1, -1, 0, 0 }, dy[4] = { 0, 0, 1, -1 };
            for (int d = 0; d < 4; d++) {
                int nx = x + dx[d], ny = y + dy[d];
                if (nx < 0 || ny < 0 || nx >= gw || ny >= gh)
                    continue;
                int n = cell_of(nx, ny);
                ensure(n);
                if (st[n] != 1 || stamp[n] == gen)
                    continue;
                int s = csc[n];
                count[s]++;
                if (sgate[s])
                    why[0][s]++;
                else {
                    int lo, hi, top;
                    vert(n, &lo, &hi, &top);
                    if (top - lo < 56) why[1][s]++;   /* head room */
                    else why[2][s]++;                  /* a step or a drop */
                }
            }
        }
    for (int s = 0; s < numsectors; s++)
        if (count[s]) {
            const sector_t *sec = &sectors[s];
            fprintf(f, "F sector %d cells %d gate %d headroom %d step %d type %d lock %d flags %x dyn %d floor %d ceil %d alt %d\n", s, count[s],
                    why[0][s], why[1][s], why[2][s], sec->type, sec->lock, sec->flags, sdyn[s], sec->floorheight >> 16, sec->ceilingheight >> 16,
                    sec->altheight >> 16);
        }
    for (int k = 0; k < 3; k++)
        free(why[k]);
    free(count);
    fclose(f);
}

/* For debugging: the way to (tx, ty) with everything open, and the first place on it that is shut
   to the bot as things stand (a key, a switch it hasn't thrown, a step too high). */
bool nav_block_report(double sx, double sy, double tx, double ty, const char *path, bool say)
{
    FILE *f = fopen(path, "a");
    if (!f)
        return false;
    nav_flood(sx, sy, 0xffffffffu, true);
    int t = cell_of(cell_x(tx), cell_y(ty));
    ensure(t);
    if (st[t] != 1 || stamp[t] != gen) {
        if (say)
            fprintf(f, "B %d,%d: not reachable even with everything open\n", (int)tx, (int)ty);
        fclose(f);
        return false;
    }
    int n = 0, *chain = malloc((size_t)gw * gh * sizeof *chain);
    for (int i = t; i >= 0; i = par[i])
        chain[n++] = i;
    fprintf(f, "B route:");
    for (int k = n - 1, last = -1; k >= 0; k--)
        if (csc[chain[k]] != last) {
            last = csc[chain[k]];
            int lo_, hi_, top_;
            vert(chain[k], &lo_, &hi_, &top_);
            fprintf(f, " %d@%d,%d[%d..%d]", last, ox + (chain[k] % gw) * NAV_CELL, oy + (chain[k] / gw) * NAV_CELL, lo_, hi_);
        }
    fprintf(f, "\n");
    nav_flood(sx, sy, 0xffffffffu, false);
    int prev = -1;
    for (int k = n - 1; k >= 0; k--) {
        int i = chain[k];
        if (stamp[i] != gen) {
            int s = csc[i];
            const sector_t *sec = &sectors[s];
            int lo, hi, top;
            vert(i, &lo, &hi, &top);
            fprintf(f, "B %d,%d: first shut cell %d,%d sector %d (type %d lock %d dyn %d gate %d floor %d ceil %d alt %d lo %d hi %d top %d) after sector %d",
                    (int)tx, (int)ty, ox + (i % gw) * NAV_CELL, oy + (i / gw) * NAV_CELL, s, sec->type, sec->lock, sdyn[s], sgate[s],
                    sec->floorheight >> 16, sec->ceilingheight >> 16, sec->altheight >> 16, lo, hi, top, prev >= 0 ? csc[prev] : -1);
            if (prev >= 0) {
                vert(prev, &lo, &hi, &top);
                fprintf(f, " (lo %d hi %d top %d)", lo, hi, top);
            }
            fprintf(f, " ids:");
            for (int q = 0; q < NIDS; q++)
                fprintf(f, " %d", cids[(size_t)i * NIDS + q]);
            fprintf(f, "\n");
            free(chain);
            fclose(f);
            return true;
        }
        prev = i;
    }
    fprintf(f, "B %d,%d: reachable as things stand\n", (int)tx, (int)ty);
    free(chain);
    fclose(f);
    return true;
}

/* Closure mode: tell the navigator which tags have been set off, so the sectors they move count as open
   (flag false for all with tag < 0). */
void nav_set_thrown(int tag, bool on)
{
    if (tag < 0)
        memset(thrown_tags, 0, sizeof thrown_tags);
    else if (tag > 0 && tag < 4096)
        thrown_tags[tag] = on;
}

void nav_set_breakables_open(bool on)
{
    breakables_open = on;
}

bool nav_is_thrown(int tag)
{
    return tag > 0 && tag < 4096 && thrown_tags[tag];
}

/* For debugging: remember what the last flood reached, and later list where a flood that reaches less
   (a wider box) stops short of it: the narrow gaps. */
static uint8_t *snap;

void nav_snapshot(void)
{
    free(snap);
    snap = calloc((size_t)gw * gh, 1);
    for (int i = 0; i < gw * gh; i++)
        snap[i] = (st[i] == 1 && stamp[i] == gen);
}

void nav_gap_report(const char *path)
{
    FILE *f = fopen(path, "a");
    if (!f || !snap) {
        if (f)
            fclose(f);
        return;
    }
    int shown = 0;
    for (int y = 1; y < gh - 1 && shown < 30; y++)
        for (int x = 1; x < gw - 1 && shown < 30; x++) {
            int i = cell_of(x, y);
            if (!snap[i] || (st[i] == 1 && stamp[i] == gen))
                continue;
            static const int dx[4] = { 1, -1, 0, 0 }, dy[4] = { 0, 0, 1, -1 };
            bool edge = false;
            for (int d = 0; d < 4; d++) {
                int n = cell_of(x + dx[d], y + dy[d]);
                if (st[n] == 1 && stamp[n] == gen)
                    edge = true;
            }
            if (edge) {
                fprintf(f, "G gap cell %d,%d sector %d\n", ox + x * NAV_CELL, oy + y * NAV_CELL, csc[i]);
                shown++;
            }
        }
    fclose(f);
}
