/* Moving sectors (doors and lifts) and the use key. */

#include "play.h"
#include "sound.h"

#include <stdlib.h>

#define USERANGE   64
#define DOOR_SPEED (2 * FRACUNIT)
#define DOOR_WAIT  150 /* tics */
#define LIFT_SPEED (4 * FRACUNIT)
#define LIFT_WAIT  105

typedef enum { MOVE_OPENING, MOVE_WAITING, MOVE_CLOSING } move_state_t;
typedef enum { MOVE_OK, MOVE_DONE, MOVE_BLOCKED } move_result_t;

typedef struct mover_s {
    sector_t *sector;
    move_state_t state;
    int wait;
    fixed_t top;          /* lift: floor height to return to */
    struct mover_s *next;
} mover_t;

static mover_t *movers;

/* A sound from the middle of a moving sector. */
static void sector_sound(const sector_t *sec, sfx_id id)
{
    if (sec->linecount <= 0)
        return;
    int64_t x = 0, y = 0;
    for (int i = 0; i < sec->linecount; i++) {
        x += sec->lines[i]->v1->x;
        y += sec->lines[i]->v1->y;
    }
    sound_start_at(sec, (fixed_t)(x / sec->linecount), (fixed_t)(y / sec->linecount), id);
}

/* Moves a floor or ceiling towards dest by speed; undoes the step if a
   thing would no longer fit. */
static move_result_t move_plane(sector_t *sec, bool floor, fixed_t dest, fixed_t speed)
{
    fixed_t *h = floor ? &sec->floorheight : &sec->ceilingheight;
    fixed_t old = *h;
    fixed_t next = old + speed;
    bool done = speed > 0 ? next >= dest : next <= dest;
    *h = done ? dest : next;
    if (!p_change_sector(sec)) {
        *h = old;
        p_change_sector(sec);
        return MOVE_BLOCKED;
    }
    return done ? MOVE_DONE : MOVE_OK;
}

static void remove_mover(mover_t *m, mover_t **link)
{
    *link = m->next;
    m->sector->mover = NULL;
    free(m);
}

void p_run_movers(void)
{
    mover_t **link = &movers;
    while (*link) {
        mover_t *m = *link;
        sector_t *sec = m->sector;
        bool finished = false;

        if (sec->type == SECTOR_DOOR) {
            switch (m->state) {
            case MOVE_OPENING:
                if (move_plane(sec, false, sec->altheight, DOOR_SPEED) == MOVE_DONE) {
                    m->state = MOVE_WAITING;
                    m->wait = DOOR_WAIT;
                }
                break;
            case MOVE_WAITING:
                if (--m->wait <= 0) {
                    m->state = MOVE_CLOSING;
                    sector_sound(sec, SFX_DOOR_CLOSE);
                }
                break;
            case MOVE_CLOSING:
                switch (move_plane(sec, false, sec->floorheight, -DOOR_SPEED)) {
                case MOVE_BLOCKED:
                    m->state = MOVE_OPENING;
                    sector_sound(sec, SFX_DOOR_OPEN);
                    break;
                case MOVE_DONE:
                    finished = true;
                    break;
                default:
                    break;
                }
                break;
            }
        } else {
            switch (m->state) {
            case MOVE_OPENING: /* lowering */
                if (move_plane(sec, true, sec->altheight, -LIFT_SPEED) == MOVE_DONE) {
                    m->state = MOVE_WAITING;
                    m->wait = LIFT_WAIT;
                    sector_sound(sec, SFX_LIFT_STOP);
                }
                break;
            case MOVE_WAITING:
                if (--m->wait <= 0) {
                    m->state = MOVE_CLOSING;
                    sector_sound(sec, SFX_LIFT_START);
                }
                break;
            case MOVE_CLOSING: /* rising back */
                switch (move_plane(sec, true, m->top, LIFT_SPEED)) {
                case MOVE_BLOCKED:
                    m->state = MOVE_OPENING;
                    sector_sound(sec, SFX_LIFT_START);
                    break;
                case MOVE_DONE:
                    finished = true;
                    sector_sound(sec, SFX_LIFT_STOP);
                    break;
                default:
                    break;
                }
                break;
            }
        }

        if (finished)
            remove_mover(m, link);
        else
            link = &m->next;
    }
}

void p_free_movers(void)
{
    while (movers) {
        mover_t *next = movers->next;
        movers->sector->mover = NULL;
        free(movers);
        movers = next;
    }
}

int p_num_movers(void)
{
    int n = 0;
    for (const mover_t *m = movers; m; m = m->next)
        n++;
    return n;
}

void p_get_mover(int i, int *sector, int *state, int *wait, fixed_t *top)
{
    const mover_t *m = movers;
    while (i-- > 0)
        m = m->next;
    *sector = (int)(m->sector - sectors);
    *state = m->state;
    *wait = m->wait;
    *top = m->top;
}

bool p_add_mover(int sector, int state, int wait, fixed_t top)
{
    sector_t *sec = &sectors[sector];
    if (sec->mover || state < MOVE_OPENING || state > MOVE_CLOSING)
        return false;
    mover_t *m = calloc(1, sizeof *m);
    if (!m)
        return false;
    *m = (mover_t){ sec, (move_state_t)state, wait, top, NULL };
    /* Saved head first: appending keeps the order. */
    mover_t **link = &movers;
    while (*link)
        link = &(*link)->next;
    *link = m;
    sec->mover = m;
    return true;
}

static void activate(player_t *pl, sector_t *sec)
{
    if (sec->lock != LOCK_NONE && !pl->cards[sec->lock - 1]) {
        pl->message = sec->lock == LOCK_RED ? T(TXT_DOOR_NEED_RED)
                                            : T(TXT_DOOR_NEED_YELLOW);
        pl->message_tics = 2 * 35;
        sound_start(pl->mo, SFX_LOCKED);
        return;
    }
    mover_t *m = sec->mover;
    if (m) {
        /* Using a moving door sends it the other way. */
        if (sec->type == SECTOR_DOOR) {
            if (m->state == MOVE_CLOSING) {
                m->state = MOVE_OPENING;
                sector_sound(sec, SFX_DOOR_OPEN);
            } else if (m->state == MOVE_WAITING) {
                m->state = MOVE_CLOSING;
                sector_sound(sec, SFX_DOOR_CLOSE);
            }
        }
        return;
    }
    sector_sound(sec, sec->type == SECTOR_DOOR ? SFX_DOOR_OPEN : SFX_LIFT_START);
    m = calloc(1, sizeof *m);
    if (!m)
        return;
    m->sector = sec;
    m->state = MOVE_OPENING;
    m->top = sec->floorheight;
    m->next = movers;
    movers = m;
    sec->mover = m;
}

/* Is there a solid wall or closed door between the two points? */
static bool sight_blocked(double x1, double y1, double x2, double y2)
{
    double dx = x2 - x1, dy = y2 - y1;
    for (int i = 0; i < numlines; i++) {
        const line_t *ld = &lines[i];
        double ex = ld->dx / 65536.0, ey = ld->dy / 65536.0;
        double den = dx * ey - dy * ex;
        if (den == 0)
            continue;
        double qx = ld->v1->x / 65536.0 - x1, qy = ld->v1->y / 65536.0 - y1;
        double t = (qx * ey - qy * ex) / den;
        double u = (qx * dy - qy * dx) / den;
        if (t > 0 && t < 1 && u >= 0 && u <= 1 &&
            (!ld->backsector || line_opening(ld).range <= 0))
            return true;
    }
    return false;
}

/* Uses the nearest usable thing in front of the player, if any. */
static bool use_things(double px, double py, double cosa, double sina)
{
    const mobj_t *best = NULL;
    double best_along = 0;
    for (const mobj_t *t = mobjs; t; t = t->next) {
        if (!(t->flags & MF_EXIT))
            continue;
        double dx = t->x / 65536.0 - px, dy = t->y / 65536.0 - py;
        double radius = t->radius / 65536.0;
        double along = dx * cosa + dy * sina;
        double across = -dx * sina + dy * cosa;
        if (along <= 0 || along > USERANGE + radius || across > radius || across < -radius)
            continue;
        if ((!best || along < best_along) && !sight_blocked(px, py, px + dx, py + dy)) {
            best = t;
            best_along = along;
        }
    }
    if (!best)
        return false;
    level_exited = true;
    sound_start(NULL, SFX_EXIT_SWITCH);
    return true;
}

void p_use_lines(player_t *pl)
{
    const mobj_t *mo = pl->mo;
    unsigned fine = mo->angle >> ANGLETOFINESHIFT;
    double px = mo->x / 65536.0, py = mo->y / 65536.0;
    double cosa = finecosine[fine] / 65536.0, sina = finesine[fine] / 65536.0;
    if (use_things(px, py, cosa, sina))
        return;
    double dx = USERANGE * cosa;
    double dy = USERANGE * sina;

    /* Walk the lines crossed by the use ray, nearest first. */
    double last = 0;
    for (;;) {
        line_t *best = NULL;
        double best_t = 2;
        for (int i = 0; i < numlines; i++) {
            const line_t *ld = &lines[i];
            double ex = ld->dx / 65536.0, ey = ld->dy / 65536.0;
            double den = dx * ey - dy * ex;
            if (den == 0)
                continue;
            double qx = ld->v1->x / 65536.0 - px, qy = ld->v1->y / 65536.0 - py;
            double t = (qx * ey - qy * ex) / den;
            double u = (qx * dy - qy * dx) / den;
            if (t > last && t <= 1 && u >= 0 && u <= 1 && t < best_t) {
                best_t = t;
                best = &lines[i];
            }
        }
        if (!best)
            return;

        if (best->backsector) {
            sector_t *front = best->frontsector, *back = best->backsector;
            bool front_moves = front->type != SECTOR_NORMAL;
            bool back_moves = back->type != SECTOR_NORMAL;
            if (front_moves || back_moves) {
                if (front_moves && back_moves)
                    activate(pl, point_on_line_side(mo->x, mo->y, best) == 0 ? back : front);
                else
                    activate(pl, front_moves ? front : back);
                return;
            }
            if (line_opening(best).range <= 0) {
                sound_start(mo, SFX_OOF); /* nothing to use */
                return;
            }
        } else {
            sound_start(mo, SFX_OOF); /* solid wall */
            return;
        }
        last = best_t;
    }
}
