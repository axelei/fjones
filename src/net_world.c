#include "net_world.h"

#include <stdlib.h>
#include <string.h>

enum {
    SF_B_FLOOR = 1, SF_B_CEIL = 2, SF_B_LIGHT = 4, SF_B_FPIC = 8, SF_B_CPIC = 16, SF_B_NEWPIC = 32,
    SF_B_DAMAGE = 64, SF_B_HEALTH = 128, SF_B_WATER = 256
};

bool world_alloc(worldstate_t *w, int nsec, int nline)
{
    w->sec = calloc((size_t)(nsec ? nsec : 1), sizeof *w->sec);
    w->line = calloc((size_t)(nline ? nline : 1), sizeof *w->line);
    w->nsec = nsec;
    w->nline = nline;
    if (!w->sec || !w->line) {
        world_free(w);
        return false;
    }
    return true;
}

void world_free(worldstate_t *w)
{
    free(w->sec);
    free(w->line);
    memset(w, 0, sizeof *w);
}

static void sector_state(secstate_t *s, const sector_t *sec)
{
    s->floor = sec->floorheight;
    s->ceil = sec->ceilingheight;
    s->water = sec->water;
    s->light = (int16_t)sec->lightlevel;
    s->floorpic = (int16_t)sec->floorpic;
    s->ceilingpic = (int16_t)sec->ceilingpic;
    s->newpic = sec->newpic;
    s->damage = (int16_t)sec->damage;
    s->health = (int16_t)sec->health;
}

bool world_capture(worldstate_t *w)
{
    if (w->nsec != numsectors || w->nline != numlines || !w->sec) {
        world_free(w);
        if (!world_alloc(w, numsectors, numlines))
            return false;
    }
    for (int i = 0; i < numsectors; i++)
        sector_state(&w->sec[i], &sectors[i]);
    for (int i = 0; i < numlines; i++)
        w->line[i] = lines[i].switchtics;
    return true;
}

bool world_equal(const worldstate_t *a, const worldstate_t *b)
{
    return a->nsec == b->nsec && a->nline == b->nline &&
           !memcmp(a->sec, b->sec, (size_t)a->nsec * sizeof *a->sec) &&
           !memcmp(a->line, b->line, (size_t)a->nline * sizeof *a->line);
}

/* Doors and lifts for a guest: the pictures come every few tics and not evenly. Each tic the heights shown are
   those of a clock (in host tics) that runs on at one tic a tic, between the last two pictures: so the motion is
   steady however the pictures come, a little behind the newest. A picture that is late makes it wait at the
   newer of the two. */
static struct {
    fixed_t *fa, *ca, *fb, *cb; /* floors and ceilings in the older (a) and newer (b) picture */
    uint32_t ta, tb;            /* the host tics they show */
    bool have_a, have_b;
    int64_t rt;                 /* the clock: host tics in 16.16 */
    int n;
} sm;
#define GLIDE_MAX (64 * FRACUNIT) /* a bigger change is not a door: it is there at once */

void world_smooth_reset(void)
{
    free(sm.fa);
    free(sm.ca);
    free(sm.fb);
    free(sm.cb);
    memset(&sm, 0, sizeof sm);
}

void world_smooth_step(void)
{
    if (!sm.have_a || sm.n != numsectors)
        return;
    int64_t lo = (int64_t)sm.ta << 16, hi = (int64_t)sm.tb << 16;
    sm.rt += 1 << 16;
    if (sm.rt > hi)
        sm.rt = hi; /* the next picture is late: wait where it is */
    if (sm.rt < lo)
        sm.rt = lo;
    int64_t span = hi - lo, k = span > 0 ? ((sm.rt - lo) << 16) / span : 65536; /* 0..65536 */
    for (int i = 0; i < numsectors; i++) {
        sector_t *s = &sectors[i];
        fixed_t df = sm.fb[i] - sm.fa[i], dc = sm.cb[i] - sm.ca[i];
        s->floorheight = abs(df) > GLIDE_MAX ? sm.fb[i] : sm.fa[i] + (fixed_t)(((int64_t)df * k) >> 16);
        s->ceilingheight = abs(dc) > GLIDE_MAX ? sm.cb[i] : sm.ca[i] + (fixed_t)(((int64_t)dc * k) >> 16);
    }
}

void world_apply(const worldstate_t *w, uint32_t tic)
{
    if (sm.n != numsectors) {
        world_smooth_reset();
        size_t n = (size_t)(numsectors ? numsectors : 1);
        sm.fa = calloc(n, sizeof *sm.fa);
        sm.ca = calloc(n, sizeof *sm.ca);
        sm.fb = calloc(n, sizeof *sm.fb);
        sm.cb = calloc(n, sizeof *sm.cb);
        if (sm.fa && sm.ca && sm.fb && sm.cb)
            sm.n = numsectors;
        else
            world_smooth_reset();
    }
    if (sm.n && (!sm.have_b || tic > sm.tb)) {
        if (sm.have_b) { /* the newer becomes the older */
            memcpy(sm.fa, sm.fb, (size_t)sm.n * sizeof *sm.fa);
            memcpy(sm.ca, sm.cb, (size_t)sm.n * sizeof *sm.ca);
            sm.ta = sm.tb;
            sm.have_a = true;
        }
        for (int i = 0; i < w->nsec && i < sm.n; i++) {
            sm.fb[i] = w->sec[i].floor;
            sm.cb[i] = w->sec[i].ceil;
        }
        sm.tb = tic;
        if (!sm.have_b) { /* the first: shown as it is */
            sm.have_b = true;
            sm.rt = (int64_t)tic << 16;
            for (int i = 0; i < sm.n && i < numsectors; i++) {
                sectors[i].floorheight = sm.fb[i];
                sectors[i].ceilingheight = sm.cb[i];
            }
        }
    }
    for (int i = 0; i < w->nsec && i < numsectors; i++) {
        sector_t *s = &sectors[i];
        if (!sm.n) {
            s->floorheight = w->sec[i].floor;
            s->ceilingheight = w->sec[i].ceil;
        }
        s->water = w->sec[i].water;
        s->lightlevel = w->sec[i].light;
        s->floorpic = w->sec[i].floorpic;
        s->ceilingpic = w->sec[i].ceilingpic;
        s->newpic = w->sec[i].newpic;
        s->damage = w->sec[i].damage;
        s->health = w->sec[i].health;
    }
    for (int i = 0; i < w->nline && i < numlines; i++) {
        line_t *l = &lines[i];
        if (!LINE_HAS_STATE(l) || l->switchtics == w->line[i])
            continue;
        l->switchtics = w->line[i];
        if (LINE_IS_SWITCH(l) && l->sidenum[0] >= 0)
            sides[l->sidenum[0]].midtexture = w->line[i] ? l->ontexture : l->offtexture;
    }
}

/* --- the host ---------------------------------------------------------------------------------- */

bool wt_start(worldtrack_t *t)
{
    wt_free(t);
    if (!world_capture(&t->init) || !world_capture(&t->cur))
        return false;
    t->sec_stamp = calloc((size_t)(numsectors ? numsectors : 1), sizeof *t->sec_stamp);
    t->line_stamp = calloc((size_t)(numlines ? numlines : 1), sizeof *t->line_stamp);
    t->order = malloc((size_t)(numsectors + numlines + 1) * sizeof *t->order);
    if (!t->sec_stamp || !t->line_stamp || !t->order) {
        wt_free(t);
        return false;
    }
    return true;
}

void wt_free(worldtrack_t *t)
{
    world_free(&t->init);
    world_free(&t->cur);
    free(t->sec_stamp);
    free(t->line_stamp);
    free(t->order);
    memset(t, 0, sizeof *t);
}

void wt_update(worldtrack_t *t, uint32_t tic)
{
    (void)tic;
    if (!t->sec_stamp || t->cur.nsec != numsectors || t->cur.nline != numlines)
        return;
    for (int i = 0; i < numsectors; i++) {
        secstate_t s;
        memset(&s, 0, sizeof s);
        sector_state(&s, &sectors[i]);
        if (memcmp(&s, &t->cur.sec[i], sizeof s)) {
            t->cur.sec[i] = s;
            t->sec_stamp[i] = ++t->counter;
        }
    }
    for (int i = 0; i < numlines; i++)
        if (lines[i].switchtics != t->cur.line[i]) {
            t->cur.line[i] = lines[i].switchtics;
            t->line_stamp[i] = ++t->counter;
        }
}

static const uint32_t *sort_stamps; /* (for by_stamp) */

static int by_stamp(const void *a, const void *b)
{
    uint32_t x = sort_stamps[*(const int *)a], y = sort_stamps[*(const int *)b];
    return x < y ? -1 : x > y;
}

static int by_index(const void *a, const void *b)
{
    return *(const int *)a - *(const int *)b;
}

static void sector_entry(netmsg_t *em, int delta, const secstate_t *c, const secstate_t *o)
{
    unsigned mask = (c->floor != o->floor ? SF_B_FLOOR : 0) | (c->ceil != o->ceil ? SF_B_CEIL : 0) |
                    (c->light != o->light ? SF_B_LIGHT : 0) | (c->floorpic != o->floorpic ? SF_B_FPIC : 0) |
                    (c->ceilingpic != o->ceilingpic ? SF_B_CPIC : 0) | (c->newpic != o->newpic ? SF_B_NEWPIC : 0) |
                    (c->damage != o->damage ? SF_B_DAMAGE : 0) | (c->health != o->health ? SF_B_HEALTH : 0) |
                    (c->water != o->water ? SF_B_WATER : 0);
    msg_write_uvar(em, (uint32_t)delta);
    msg_write_uvar(em, mask);
    if (mask & SF_B_FLOOR) msg_write_svar(em, c->floor - o->floor);
    if (mask & SF_B_CEIL) msg_write_svar(em, c->ceil - o->ceil);
    if (mask & SF_B_LIGHT) msg_write_svar(em, c->light - o->light);
    if (mask & SF_B_FPIC) msg_write_svar(em, c->floorpic);
    if (mask & SF_B_CPIC) msg_write_svar(em, c->ceilingpic);
    if (mask & SF_B_NEWPIC) msg_write_svar(em, c->newpic);
    if (mask & SF_B_DAMAGE) msg_write_svar(em, c->damage);
    if (mask & SF_B_HEALTH) msg_write_svar(em, c->health);
    if (mask & SF_B_WATER) msg_write_svar(em, (int32_t)((unsigned)c->water - (unsigned)o->water)); /* (NO_WATER is far below any height: wraps, and comes back the same) */
}

/* The changed ones among `n` (stamps after base), the oldest first as far as `room` bytes go: their indices, in
   order of index, are put in `order`; returns how many, and in *upto the stamp the guest then has everything up to. */
static int pick(const uint32_t *stamps, int n, uint32_t base, uint32_t counter, int *order, int room, bool sector,
                const worldtrack_t *t, bool *complete, uint32_t *upto)
{
    int cand = 0;
    for (int i = 0; i < n; i++)
        if (stamps[i] > base)
            order[cand++] = i;
    sort_stamps = stamps;
    if (cand > 1)
        qsort(order, (size_t)cand, sizeof *order, by_stamp);
    int used = 0, k = 0;
    *upto = counter;
    for (; k < cand; k++) {
        uint8_t e[48];
        netmsg_t em;
        msg_init(&em, e, sizeof e);
        if (sector)
            sector_entry(&em, order[k], &t->cur.sec[order[k]], &t->init.sec[order[k]]); /* (the whole index: no smaller than the real step) */
        else {
            msg_write_uvar(&em, (uint32_t)order[k]);
            msg_write_svar(&em, t->cur.line[order[k]]);
        }
        if (used + em.cursize > room) {
            *complete = false;
            *upto = stamps[order[k]] - 1; /* (those before it, and no other with a number below it, were taken) */
            break;
        }
        used += em.cursize;
    }
    if (k > 1)
        qsort(order, (size_t)k, sizeof *order, by_index);
    return k;
}

uint32_t wt_write(const worldtrack_t *t, netmsg_t *m, uint32_t base, int budget, bool *complete)
{
    *complete = true;
    if (!t->sec_stamp) {
        msg_write_uvar(m, 0);
        msg_write_uvar(m, 0);
        return t->counter;
    }
    uint8_t secbuf[400], linebuf[112];
    netmsg_t sb, lb;
    msg_init(&sb, secbuf, budget > (int)sizeof secbuf ? (int)sizeof secbuf : budget);
    msg_init(&lb, linebuf, budget / 4 < (int)sizeof linebuf ? budget / 4 : (int)sizeof linebuf);
    uint32_t upto_sec, upto_line;
    int nsec = pick(t->sec_stamp, t->cur.nsec, base, t->counter, t->order, sb.maxsize, true, t, complete, &upto_sec);
    for (int k = 0, prev = 0; k < nsec; k++) {
        int i = t->order[k];
        uint8_t e[48];
        netmsg_t em;
        msg_init(&em, e, sizeof e);
        sector_entry(&em, i - prev, &t->cur.sec[i], &t->init.sec[i]);
        msg_write_bytes(&sb, e, em.cursize);
        prev = i;
    }
    int nline = pick(t->line_stamp, t->cur.nline, base, t->counter, t->order, lb.maxsize, false, t, complete, &upto_line);
    for (int k = 0, prev = 0; k < nline; k++) {
        int i = t->order[k];
        uint8_t e[12];
        netmsg_t em;
        msg_init(&em, e, sizeof e);
        msg_write_uvar(&em, (uint32_t)(i - prev));
        msg_write_svar(&em, t->cur.line[i]);
        msg_write_bytes(&lb, e, em.cursize);
        prev = i;
    }
    msg_write_uvar(m, (uint32_t)nsec);
    msg_write_bytes(m, secbuf, sb.cursize);
    msg_write_uvar(m, (uint32_t)nline);
    msg_write_bytes(m, linebuf, lb.cursize);
    return upto_sec < upto_line ? upto_sec : upto_line;
}

/* --- a guest ------------------------------------------------------------------------------------ */

#define WORLD_LIMIT (16000 * FRACUNIT) /* no level has a height, or a place, beyond this */

/* Whether a picture told is one the level has (a damaged packet must not point the drawing at one it has not). */
static bool pic_known(const worldstate_t *init, int pic, bool ceiling)
{
    if (!ceiling && pic == -1)
        return true; /* (newpic: none) */
    for (int i = 0; i < init->nsec; i++)
        if ((ceiling ? init->sec[i].ceilingpic : init->sec[i].floorpic) == pic)
            return true;
    return false;
}

bool world_read(netmsg_t *m, worldstate_t *w, const worldstate_t *init)
{
    unsigned n = msg_read_uvar(m);
    if (m->badread || n > (unsigned)w->nsec)
        return false;
    int idx = 0;
    for (unsigned k = 0; k < n; k++) {
        idx += (int)msg_read_uvar(m);
        unsigned mask = msg_read_uvar(m);
        if (m->badread || idx < 0 || idx >= w->nsec)
            return false;
        secstate_t t = init->sec[idx], *s = &t; /* (taken only if it is all right: w keeps what it had) */
        const secstate_t *o = &init->sec[idx];
        if (mask & SF_B_FLOOR) s->floor = (int)((unsigned)o->floor + (unsigned)msg_read_svar(m)); /* (a damaged number may wrap: it is checked below) */
        if (mask & SF_B_CEIL) s->ceil = (int)((unsigned)o->ceil + (unsigned)msg_read_svar(m));
        if (mask & SF_B_LIGHT) s->light = (int16_t)(o->light + msg_read_svar(m));
        if (mask & SF_B_FPIC) s->floorpic = (int16_t)msg_read_svar(m);
        if (mask & SF_B_CPIC) s->ceilingpic = (int16_t)msg_read_svar(m);
        if (mask & SF_B_NEWPIC) s->newpic = (int16_t)msg_read_svar(m);
        if (m->badread || !pic_known(init, s->floorpic, false) || !pic_known(init, s->ceilingpic, true) ||
            !pic_known(init, s->newpic, false))
            return false;
        if (mask & SF_B_DAMAGE) s->damage = (int16_t)msg_read_svar(m);
        if (mask & SF_B_HEALTH) s->health = (int16_t)msg_read_svar(m);
        if (mask & SF_B_WATER) s->water = (int)((unsigned)o->water + (unsigned)msg_read_svar(m));
        /* (heights no level has, from a damaged packet, would break the drawing; NO_WATER is a number of its own, far below) */
        if (m->badread || s->floor > WORLD_LIMIT || s->floor < -WORLD_LIMIT || s->ceil > WORLD_LIMIT ||
            s->ceil < -WORLD_LIMIT || (s->water != NO_WATER && (s->water > WORLD_LIMIT || s->water < -WORLD_LIMIT)))
            return false;
        w->sec[idx] = t;
    }
    n = msg_read_uvar(m);
    if (m->badread || n > (unsigned)w->nline)
        return false;
    idx = 0;
    for (unsigned k = 0; k < n; k++) {
        idx += (int)msg_read_uvar(m);
        int v = msg_read_svar(m);
        if (m->badread || idx < 0 || idx >= w->nline)
            return false;
        w->line[idx] = (int16_t)v;
    }
    return !m->badread;
}
