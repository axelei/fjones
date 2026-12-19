#include "net_frame.h"

#include <stdlib.h>
#include <string.h>

bool frame_reserve(frame_t *f, int n)
{
    if (n <= f->cap)
        return true;
    int cap = f->cap ? f->cap : 32;
    while (cap < n)
        cap *= 2;
    fent_t *p = realloc(f->ents, (size_t)cap * sizeof *p);
    if (!p)
        return false;
    f->ents = p;
    f->cap = cap;
    return true;
}

void frame_free(frame_t *f)
{
    free(f->ents);
    memset(f, 0, sizeof *f);
}

frame_t *frame_find(frame_t ring[NET_FRAMES], uint32_t number)
{
    if (number == 0)
        return NULL;
    frame_t *f = &ring[number & (NET_FRAMES - 1)];
    return f->number == number ? f : NULL;
}

typedef struct {
    uint16_t id;
    uint8_t kind;   /* 0 the same, 1 changed, 2 new, 3 gone */
    uint8_t prio;
    uint8_t len;
    bool take;
    int i, j;       /* where it is in the old and the new list */
    int off;        /* its bytes, in the scratch buffer */
} item_t;

#define ENC_MAX 40

static int cmp_item(const void *a, const void *b)
{
    const item_t *x = *(const item_t *const *)a, *y = *(const item_t *const *)b;
    if (x->prio != y->prio)
        return (int)x->prio - (int)y->prio;
    return (int)x->id - (int)y->id;
}

bool frame_write_delta(netmsg_t *m, int reserve, const frame_t *old, const fent_t *cur, int ncur,
                       frame_t *out, int *skipped, uint32_t seq)
{
    int nold = old ? old->count : 0;
    const fent_t *o = old ? old->ents : NULL;
    *skipped = 0;
    if (!frame_reserve(out, nold + ncur))
        return false;
    out->count = 0;
    int maxitems = nold + ncur;
    item_t *items = malloc((size_t)(maxitems ? maxitems : 1) * sizeof *items);
    item_t **order = malloc((size_t)(maxitems ? maxitems : 1) * sizeof *order);
    uint8_t *enc = malloc((size_t)(maxitems ? maxitems : 1) * ENC_MAX);
    if (!items || !order || !enc) {
        free(items);
        free(order);
        free(enc);
        return false;
    }
    /* What each thing needs telling (nothing, if it is as they have it) ... */
    int n = 0, i = 0, j = 0, nsend = 0;
    while (i < nold || j < ncur) {
        unsigned oid = i < nold ? o[i].id : 0x10000u;
        unsigned cid = j < ncur ? cur[j].id : 0x10000u;
        item_t *it = &items[n];
        it->i = i;
        it->j = j;
        it->take = false;
        it->off = n * ENC_MAX;
        netmsg_t t;
        msg_init(&t, enc + it->off, ENC_MAX);
        if (oid == cid) {
            it->id = (uint16_t)cid;
            it->prio = cur[j].prio;
            it->kind = net_ent_write(&t, &o[i].e, &cur[j].e, ((seq + cid) & 7) == 0) ? 1 : 0;
            i++, j++;
        } else if (cid < oid) {
            it->id = (uint16_t)cid;
            it->prio = cur[j].prio;
            it->kind = 2;
            net_ent_write(&t, NULL, &cur[j].e, true);
            j++;
        } else {
            it->id = (uint16_t)oid;
            it->prio = 0; /* a thing gone is told first: it is cheap */
            it->kind = 3;
            msg_write_u8(&t, 0);
            i++;
        }
        it->len = (uint8_t)(t.overflowed ? ENC_MAX : t.cursize);
        if (it->kind)
            order[nsend++] = it;
        n++;
    }
    /* ... what goes in is the most important that fits (an id costs up to 3 bytes) ... */
    qsort(order, (size_t)nsend, sizeof *order, cmp_item);
    int room = m->maxsize - m->cursize - reserve;
    for (int k = 0; k < nsend; k++) {
        item_t *it = order[k];
        if (it->len < ENC_MAX && it->len + 3 <= room) {
            room -= it->len + 3;
            it->take = true;
        } else {
            ++*skipped;
        }
    }
    /* ... written in the order of their numbers, and what the other side then has made. */
    unsigned prev = 0;
    for (int k = 0; k < n; k++) {
        const item_t *it = &items[k];
        if (it->take) {
            msg_write_uvar(m, it->id - prev);
            msg_write_bytes(m, enc + it->off, it->len);
            prev = it->id;
        }
        switch (it->kind) {
        case 0: /* (as they have it, but for a frame of animation they step on their own) */
            out->ents[out->count++] = o[it->i];
            break;
        case 1:
            if (it->take) {
                fent_t have = cur[it->j];
                if (!(enc[it->off] & NE_STATE)) /* the frame of animation was not told */
                    have.e.frame = o[it->i].e.frame;
                out->ents[out->count++] = have;
            } else {
                out->ents[out->count++] = o[it->i];
            }
            break;
        case 2:
            if (it->take)
                out->ents[out->count++] = cur[it->j];
            break;
        default:
            if (!it->take)
                out->ents[out->count++] = o[it->i];
            break;
        }
    }
    free(items);
    free(order);
    free(enc);
    msg_write_uvar(m, 0); /* the end */
    return !m->overflowed;
}

bool frame_read_delta(netmsg_t *m, const frame_t *old, frame_t *out)
{
    int nold = old ? old->count : 0;
    const fent_t *o = old ? old->ents : NULL;
    int cap = nold;
    int i = 0;
    out->count = 0;
    unsigned prev = 0;
    for (;;) {
        unsigned step = msg_read_uvar(m);
        if (m->badread)
            return false;
        unsigned id = 0x10000u;
        if (step) {
            id = prev + step;
            if (id >= 0x10000u)
                return false;
        }
        /* The things before it are as they were. */
        while (i < nold && (unsigned)o[i].id < id) {
            if (!frame_reserve(out, out->count + 1))
                return false;
            out->ents[out->count++] = o[i++];
        }
        if (!step)
            break;
        prev = id;
        unsigned mask = msg_peek_u8(m);
        if (m->badread)
            return false;
        fent_t e;
        if (i < nold && o[i].id == id) {
            e = o[i++];
            if (mask == 0) {
                msg_read_u8(m); /* gone */
                continue;
            }
        } else {
            if (mask == 0 || !(mask & NE_TYPE))
                return false; /* a change to something not there */
            memset(&e, 0, sizeof e);
            e.id = (uint16_t)id;
        }
        net_ent_read(m, &e.e);
        if (m->badread)
            return false;
        if (out->count >= NET_MAX_ENTS * 2 || !frame_reserve(out, out->count + 1))
            return false;
        out->ents[out->count++] = e;
    }
    (void)cap;
    return true;
}

uint32_t frame_hash(const frame_t *f)
{
    uint32_t h = 2166136261u;
#define MIX(v) (h = (h ^ (uint32_t)(v)) * 16777619u)
    MIX(f->count);
    for (int i = 0; i < f->count; i++) {
        const netent_t *e = &f->ents[i].e;
        MIX(f->ents[i].id);
        MIX(e->type);
        MIX(e->x8);
        MIX(e->y8);
        MIX(e->z8);
        MIX(e->angle);
        MIX(e->flags);
        MIX(e->health);
        MIX(e->mstate);
        MIX(e->anim);
        MIX(e->frame);
        MIX(e->translation);
        MIX(e->player);
    }
    MIX(f->has_player);
    if (f->has_player) {
        MIX(f->player.x);
        MIX(f->player.y);
        MIX(f->player.z);
        MIX(f->player.health);
    }
#undef MIX
    return h;
}
