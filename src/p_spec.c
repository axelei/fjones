/* Moving sectors (doors and lifts) and the use key. */

#include "play.h"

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
                if (--m->wait <= 0)
                    m->state = MOVE_CLOSING;
                break;
            case MOVE_CLOSING:
                switch (move_plane(sec, false, sec->floorheight, -DOOR_SPEED)) {
                case MOVE_BLOCKED:
                    m->state = MOVE_OPENING;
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
                }
                break;
            case MOVE_WAITING:
                if (--m->wait <= 0)
                    m->state = MOVE_CLOSING;
                break;
            case MOVE_CLOSING: /* rising back */
                switch (move_plane(sec, true, m->top, LIFT_SPEED)) {
                case MOVE_BLOCKED:
                    m->state = MOVE_OPENING;
                    break;
                case MOVE_DONE:
                    finished = true;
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

static void activate(sector_t *sec)
{
    mover_t *m = sec->mover;
    if (m) {
        /* Using a moving door sends it the other way. */
        if (sec->type == SECTOR_DOOR) {
            if (m->state == MOVE_CLOSING)
                m->state = MOVE_OPENING;
            else if (m->state == MOVE_WAITING)
                m->state = MOVE_CLOSING;
        }
        return;
    }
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

void p_use_lines(player_t *pl)
{
    const mobj_t *mo = pl->mo;
    unsigned fine = mo->angle >> ANGLETOFINESHIFT;
    double px = mo->x / 65536.0, py = mo->y / 65536.0;
    double dx = USERANGE * finecosine[fine] / 65536.0;
    double dy = USERANGE * finesine[fine] / 65536.0;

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
                    activate(point_on_line_side(mo->x, mo->y, best) == 0 ? back : front);
                else
                    activate(front_moves ? front : back);
                return;
            }
            if (line_opening(best).range <= 0)
                return;
        } else {
            return; /* solid wall */
        }
        last = best_t;
    }
}
