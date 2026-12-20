/* Lag compensation (host only), as in QuakeWorld: a guest sees the world as it was a little while ago (its ping,
   and the time it shows things behind), so a shot fired at what it saw is judged against where the monsters and
   players were then, not where they have run since. The host keeps the last positions of the things that can be
   shot at, and a guest's weapon is fired with them put back for the moment of the shot. */

#include <stdlib.h>
#include <string.h>

#include "play.h"

#define AL_FRAMES 10    /* tics kept: a shot can be judged up to AL_FRAMES - 2 tics back (230 ms) */
#define AL_MAX 768      /* things followed */

typedef struct {
    mobj_t *mo;
    fixed_t x[AL_FRAMES], y[AL_FRAMES], z[AL_FRAMES];
    unsigned stamp[AL_FRAMES]; /* the tic each was written at (+1: 0 is never written) */
} history_t;

static history_t *hist;
static int nhist;

typedef struct {
    mobj_t *mo;
    fixed_t x, y, z;
} saved_t;
static saved_t *saved;
static int nsaved;

int al_max_tics(void)
{
    return AL_FRAMES - 2;
}

void al_reset(void)
{
    nhist = nsaved = 0;
    if (hist)
        memset(hist, 0, AL_MAX * sizeof *hist);
}

static bool follows(const mobj_t *mo)
{
    return (mo->info->monster || mo->player) && (mo->flags & MF_SHOOTABLE);
}

void al_forget(mobj_t *mo)
{
    if (mo->hist) {
        if (mo->hist - 1 < AL_MAX && hist && hist[mo->hist - 1].mo == mo)
            hist[mo->hist - 1].mo = NULL;
        mo->hist = 0;
    }
    for (int i = 0; i < nsaved; i++)
        if (saved[i].mo == mo)
            saved[i].mo = NULL;
}

/* After a tic: where everything that can be shot at is. */
void al_record(void)
{
    if (!hist) {
        hist = calloc(AL_MAX, sizeof *hist);
        saved = calloc(AL_MAX, sizeof *saved);
        if (!hist || !saved) { /* (both or none: al_rewind uses both) */
            free(hist);
            free(saved);
            hist = NULL;
            saved = NULL;
            return;
        }
    }
    unsigned slot = leveltime % AL_FRAMES;
    for (mobj_t *mo = mobjs; mo; mo = mo->next) {
        if (!follows(mo))
            continue;
        history_t *h = mo->hist ? &hist[mo->hist - 1] : NULL;
        if (!h || h->mo != mo) {
            /* a place: one that is free, or one whose thing has gone */
            int k = -1;
            for (int j = 0; j < nhist && k < 0; j++)
                if (!hist[j].mo)
                    k = j;
            if (k < 0) {
                if (nhist >= AL_MAX)
                    continue;
                k = nhist++;
            }
            h = &hist[k];
            memset(h, 0, sizeof *h);
            h->mo = mo;
            mo->hist = (uint16_t)(k + 1);
            for (int f = 0; f < AL_FRAMES; f++) { /* (it has been here all along, as far as is known) */
                h->x[f] = mo->x;
                h->y[f] = mo->y;
                h->z[f] = mo->z;
                h->stamp[f] = leveltime + 1;
            }
        }
        h->x[slot] = mo->x;
        h->y[slot] = mo->y;
        h->z[slot] = mo->z;
        h->stamp[slot] = leveltime + 1;
    }
}

static void put(mobj_t *mo, fixed_t x, fixed_t y, fixed_t z)
{
    p_unset_thing_position(mo);
    mo->x = x;
    mo->y = y;
    mo->z = z;
    p_set_thing_position(mo);
}

/* Things back where they were `tics` tics ago (what the shooter's picture showed), except the shooter. */
void al_rewind(const mobj_t *shooter, int tics)
{
    nsaved = 0;
    if (!hist || tics <= 0)
        return;
    if (tics > AL_FRAMES - 2)
        tics = AL_FRAMES - 2;
    /* (the state now is the one recorded at the end of the last tic) */
    unsigned want = leveltime - 1 - (unsigned)tics;
    unsigned slot = want % AL_FRAMES;
    for (mobj_t *mo = mobjs; mo; mo = mo->next) {
        if (mo == shooter || !mo->hist || mo->hist - 1 >= AL_MAX)
            continue;
        const history_t *h = &hist[mo->hist - 1];
        if (h->mo != mo || h->stamp[slot] != want + 1)
            continue; /* no record of that moment: it stays */
        if (h->x[slot] == mo->x && h->y[slot] == mo->y && h->z[slot] == mo->z)
            continue;
        saved[nsaved].mo = mo;
        saved[nsaved].x = mo->x;
        saved[nsaved].y = mo->y;
        saved[nsaved].z = mo->z;
        nsaved++;
        put(mo, h->x[slot], h->y[slot], h->z[slot]);
    }
}

void al_restore(void)
{
    for (int i = nsaved - 1; i >= 0; i--)
        if (saved[i].mo) /* (one removed in the meantime is not touched) */
            put(saved[i].mo, saved[i].x, saved[i].y, saved[i].z);
    nsaved = 0;
}
