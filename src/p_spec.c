/* Moving sectors (doors, lifts, floors and ceilings), switches and buttons,
   and the use key. */

#include "play.h"
#include "zone.h"
#include "sound.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define USERANGE   64
#define DOOR_SPEED (2 * FRACUNIT)
#define DOOR_WAIT  150 /* tics */
#define LIFT_SPEED (4 * FRACUNIT)
#define LIFT_WAIT  105
#define FLOOR_SPEED FRACUNIT
#define BUTTON_TICS 35 /* a button springs back after a second */
#define DOOR_DAMAGE   5 /* a door closing on someone: a pinch, and it opens again */
#define CRUSH_DAMAGE  10 /* a floor or ceiling moving onto someone: this every... */
#define CRUSH_TICS    8  /* ...this many tics, for as long as it is held up */
#define CYCLE_WAIT    70 /* a self-moving floor or ceiling rests this long at each end... */
#define CYCLE_FAST    (3 * FRACUNIT) /* ...and moves this fast (units a tic) in the way that squeezes: a
                            ceiling coming down, a floor coming up; the other way is FLOOR_SPEED */

typedef enum { MOVE_OPENING, MOVE_WAITING, MOVE_CLOSING } move_state_t;
typedef enum { MOVE_OK, MOVE_DONE, MOVE_BLOCKED } move_result_t;

typedef struct mover_s {
    sector_t *sector;
    move_state_t state;
    int wait;             /* door opening with -1: it stays open */
    fixed_t top;          /* lift: floor height to return to; floor and
                             ceiling: the height they move to */
    struct mover_s *next;
} mover_t;

static mover_t *movers;
static int pressed_buttons; /* buttons waiting to spring back */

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
    p_crush(0); /* (nothing left over from before) */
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
    z_free(m);
}

/* The first tic of a level: self-moving floors and ceilings not already
   moving (a saved game brings back the ones that are) start resting,
   each a little out of step with the next. */
static bool cyclers_started;
static mover_t *new_mover(sector_t *sec, int wait, fixed_t top);

static void start_cyclers(void)
{
    cyclers_started = true;
    for (int i = 0; i < numsectors; i++) {
        sector_t *sec = &sectors[i];
        if ((sec->flags & SF_CYCLE) && !(sec->flags & SF_REMOTE) && !sec->mover) {
            mover_t *m = new_mover(sec, 35 + (i * 23) % CYCLE_WAIT, 0);
            if (m)
                m->state = MOVE_WAITING;
        }
    }
}

static void p_effect_at(fixed_t x, fixed_t y, fixed_t z)
{
    p_spawn_effect(x, y, z + 28 * FRACUNIT, p_find_mobjinfo("zap"));
}

static void conveyors(void)
{
    for (mobj_t *mo = mobjs; mo; mo = mo->next) {
        if (!mo->subsector || mo->z > mo->floorz)
            continue;
        if (!(mo == player.mo || (mo->info->monster && mo->mstate != MS_DEAD) ||
              ((mo->flags & MF_SHOOTABLE) && !(mo->flags & MF_BREAKABLE))))
            continue;
        const sector_t *sec = mo->subsector->sector;
        if (!sec->scrollx && !sec->scrolly)
            continue;
        if (mo->info->monster && mo->info->monster->floats)
            continue;
        /* the floor's picture moves as the texture does: east is +x, north +y */
        p_try_move(mo, mo->x + sec->scrollx * FRACUNIT / 8, mo->y + sec->scrolly * FRACUNIT / 8);
    }
}

/* Did a move from (x1, y1) to (x2, y2) cross the line itself (not just
   the infinite line through it)? */
static bool crosses_line(const line_t *ld, fixed_t x1, fixed_t y1, fixed_t x2, fixed_t y2)
{
    if (point_on_line_side(x1, y1, ld) == point_on_line_side(x2, y2, ld))
        return false;
    int64_t dx = (int64_t)x2 - x1, dy = (int64_t)y2 - y1;
    int64_t den = dx * ld->dy - dy * ld->dx;
    if (!den)
        return false;
    int64_t qx = (int64_t)ld->v1->x - x1, qy = (int64_t)ld->v1->y - y1;
    double u = (double)(qx * dy - qy * dx) / (double)den;
    return u >= 0 && u <= 1;
}

bool p_cross_teleporter(mobj_t *mo, fixed_t oldx, fixed_t oldy)
{
    lineiter_t it;
    lineiter_segment(&it, oldx, oldy, mo->x, mo->y);
    for (line_t *ld; (ld = lineiter_next(&it));) {
        /* Only from the front, as in Doom: whoever arrives on a pad can step
           off it without being sent away again. */
        if (ld->special != SPECIAL_TELEPORT || point_on_line_side(oldx, oldy, ld) != 0 ||
            !crosses_line(ld, oldx, oldy, mo->x, mo->y))
            continue;
        const mobj_t *dest = NULL;
        for (const mobj_t *t = mobjs; t; t = t->next)
            if (strcmp(t->info->name, "teleportdest") == 0 && t->subsector &&
                t->subsector->sector->tag == ld->tag) {
                dest = t;
                break;
            }
        if (!dest)
            continue;
        p_effect_at(mo->x, mo->y, mo->z);
        p_unset_thing_position(mo);
        mo->x = dest->x;
        mo->y = dest->y;
        mo->angle = dest->angle;
        mo->momx = mo->momy = 0;
        p_set_thing_position(mo);
        p_stand(mo); /* the floor here, not the one left behind */
        if (mo == player.mo) {
            player.viewz = mo->z + player.viewheight;
            player.deltaviewheight = 0;
        }
        p_effect_at(mo->x, mo->y, mo->z);
        sound_start(mo, SFX_TELEPORT);
        return true;
    }
    return false;
}

void p_run_movers(void)
{
    conveyors();
    if (!cyclers_started)
        start_cyclers();
    mover_t **link = &movers;
    while (*link) {
        mover_t *m = *link;
        sector_t *sec = m->sector;
        bool finished = false;

        if (sec->type == SECTOR_DOOR) {
            switch (m->state) {
            case MOVE_OPENING:
                if (move_plane(sec, false, sec->altheight, DOOR_SPEED) == MOVE_DONE) {
                    if (m->wait < 0) { /* opened by a switch: stays open */
                        finished = true;
                        break;
                    }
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
                    p_crush(DOOR_DAMAGE);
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
        } else if (sec->type == SECTOR_FLOOR || sec->type == SECTOR_CEILING) {
            /* Straight to the height, waiting while something is in the
               way. */
            bool floor = sec->type == SECTOR_FLOOR;
            bool cycle = (sec->flags & SF_CYCLE) != 0;
            fixed_t h = floor ? sec->floorheight : sec->ceilingheight;
            if (cycle && m->state == MOVE_WAITING) { /* resting: then off to the other end */
                if (--m->wait <= 0) {
                    m->top = h == sec->altheight ? sec->baseheight : sec->altheight;
                    m->state = MOVE_OPENING;
                    sector_sound(sec, SFX_FLOOR_MOVE);
                }
            } else {
                fixed_t speed = cycle && (floor ? m->top > h : m->top < h) ? CYCLE_FAST : FLOOR_SPEED;
                move_result_t r = move_plane(sec, floor, m->top, m->top > h ? speed : -speed);
                if (r == MOVE_DONE) {
                    sector_sound(sec, SFX_FLOOR_STOP);
                    if (cycle) {
                        m->state = MOVE_WAITING;
                        m->wait = CYCLE_WAIT;
                    } else {
                        finished = true;
                    }
                } else if (r == MOVE_BLOCKED) { /* it presses on: whatever is in the way is crushed */
                    p_crush(leveltime % CRUSH_TICS == 0 ? CRUSH_DAMAGE : 0);
                }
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

    if (pressed_buttons > 0) {
        pressed_buttons = 0;
        for (int i = 0; i < numlines; i++) {
            line_t *ld = &lines[i];
            if (ld->switchtics <= 0)
                continue;
            if (--ld->switchtics == 0)
                sides[ld->sidenum[0]].midtexture = ld->offtexture;
            else
                pressed_buttons++;
        }
    }
}

void p_free_movers(void)
{
    cyclers_started = false;
    pressed_buttons = 0;
    while (movers) {
        mover_t *next = movers->next;
        movers->sector->mover = NULL;
        z_free(movers);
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
    mover_t *m = z_calloc(1, sizeof *m);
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

static mover_t *new_mover(sector_t *sec, int wait, fixed_t top)
{
    mover_t *m = z_calloc(1, sizeof *m);
    if (!m)
        return NULL;
    m->sector = sec;
    m->state = MOVE_OPENING;
    m->wait = wait;
    m->top = top;
    m->next = movers;
    movers = m;
    sec->mover = m;
    return m;
}

/* A switch, button or trigger moving a sector of its tag. stay: a door
   stays open. one_way: a floor or ceiling goes to its target, never back. */
static void trigger(sector_t *sec, bool stay, bool one_way)
{
    mover_t *m = sec->mover;
    if (sec->flags & SF_CYCLE) { /* a crusher set off: from now on it runs by itself */
        if (!m && (m = new_mover(sec, 1, 0)) != NULL)
            m->state = MOVE_WAITING;
        return;
    }
    switch (sec->type) {
    case SECTOR_DOOR:
        if (m) {
            if (m->state != MOVE_OPENING)
                sector_sound(sec, SFX_DOOR_OPEN);
            m->state = MOVE_OPENING;
            m->wait = stay ? -1 : 0;
        } else if (sec->ceilingheight < sec->altheight || !stay) {
            sector_sound(sec, SFX_DOOR_OPEN);
            new_mover(sec, stay ? -1 : 0, 0);
        }
        break;
    case SECTOR_LIFT:
        if (!m) {
            sector_sound(sec, SFX_LIFT_START);
            new_mover(sec, 0, sec->floorheight);
        }
        break;
    case SECTOR_FLOOR:
    case SECTOR_CEILING:
        if (!m) { /* to the other height: there, or back */
            fixed_t h = sec->type == SECTOR_FLOOR ? sec->floorheight : sec->ceilingheight;
            if (one_way && h == sec->altheight)
                break; /* there already */
            sector_sound(sec, SFX_FLOOR_MOVE);
            new_mover(sec, 0, h == sec->altheight ? sec->baseheight : sec->altheight);
        }
        break;
    default:
        break;
    }
}

static void fire_tag(int tag, bool stay, bool one_way)
{
    for (int i = 0; i < numsectors; i++)
        if (sectors[i].tag == tag)
            trigger(&sectors[i], stay, one_way);
}

/* The death tag of the monster that started the level at (x, y), or 0. */
static int death_tag(fixed_t x, fixed_t y)
{
    for (int i = 0; i < nummapthings; i++)
        if (mapthings[i].tag && mapthings[i].x == x && mapthings[i].y == y)
            return mapthings[i].tag;
    return 0;
}

void p_monster_died(const mobj_t *dead)
{
    int tag = death_tag(dead->spawnx, dead->spawny);
    if (!tag)
        return;
    for (const mobj_t *mo = mobjs; mo; mo = mo->next)
        if (mo != dead && mo->info->monster && mo->health > 0 && death_tag(mo->spawnx, mo->spawny) == tag)
            return; /* one of them still stands */
    fire_tag(tag, true, true);
}

#define MAX_CROSSED 8 /* trigger lines one step can cross */

/* Fires the walk-over (or, with `shot`, the shootable) lines between two points. */
static void fire_lines(fixed_t x1, fixed_t y1, fixed_t x2, fixed_t y2, bool shot)
{
    line_t *crossed[MAX_CROSSED];
    int n = 0;
    lineiter_t it;
    lineiter_segment(&it, x1, y1, x2, y2);
    for (line_t *ld; (ld = lineiter_next(&it)) && n < MAX_CROSSED;) {
        bool kind = shot ? ld->special == SPECIAL_SHOOT
                         : ld->special == SPECIAL_WALK || ld->special == SPECIAL_REWALK;
        if (kind && crosses_line(ld, x1, y1, x2, y2))
            crossed[n++] = ld;
    }
    /* after the iteration: moving sectors uses iterators of its own */
    for (int i = 0; i < n; i++) {
        line_t *ld = crossed[i];
        bool once = ld->special != SPECIAL_REWALK;
        if (once) {
            if (ld->switchtics != 0)
                continue;
            ld->switchtics = -1;
        }
        fire_tag(ld->tag, once, true);
    }
}

void p_cross_triggers(const mobj_t *mo, fixed_t oldx, fixed_t oldy)
{
    fire_lines(oldx, oldy, mo->x, mo->y, false);
}

void p_shoot_triggers(fixed_t x1, fixed_t y1, fixed_t x2, fixed_t y2)
{
    fire_lines(x1, y1, x2, y2, true);
}

/* Flips a switch or presses a button: it shows its "on" texture and moves
   every sector of its tag. */
static void use_switch(line_t *ld)
{
    if (ld->switchtics != 0)
        return; /* already on, or a button not yet back */
    bool button = ld->special == SPECIAL_BUTTON;
    sides[ld->sidenum[0]].midtexture = ld->ontexture;
    ld->switchtics = button ? BUTTON_TICS : -1;
    if (button)
        pressed_buttons++;
    sound_start_at(ld, ld->v1->x + ld->dx / 2, ld->v1->y + ld->dy / 2, button ? SFX_BUTTON : SFX_SWITCH);
    fire_tag(ld->tag, !button, false);
}

void p_set_switch(line_t *ld, int tics)
{
    ld->switchtics = tics;
    if (LINE_IS_SWITCH(ld))
        sides[ld->sidenum[0]].midtexture = tics ? ld->ontexture : ld->offtexture;
    if (tics > 0)
        pressed_buttons++;
}

static void activate(player_t *pl, sector_t *sec)
{
    if (sec->lock != LOCK_NONE && !pl->cards[sec->lock - 1]) {
        pl->message = sec->lock == LOCK_RED ? T(TXT_DOOR_NEED_RED)
                    : sec->lock == LOCK_YELLOW ? T(TXT_DOOR_NEED_YELLOW)
                                               : T(TXT_DOOR_NEED_BLUE);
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
    new_mover(sec, 0, sec->floorheight);
}

/* Doors and lifts open when used, unless only switches move them. */
static bool usable(const sector_t *sec)
{
    return (sec->type == SECTOR_DOOR || sec->type == SECTOR_LIFT) && !(sec->flags & SF_REMOTE);
}

/* Is there a solid wall or closed door between the two points? */
static bool sight_blocked(double x1, double y1, double x2, double y2)
{
    double dx = x2 - x1, dy = y2 - y1;
    lineiter_t li;
    lineiter_segment(&li, (fixed_t)(x1 * 65536.0), (fixed_t)(y1 * 65536.0),
                     (fixed_t)(x2 * 65536.0), (fixed_t)(y2 * 65536.0));
    for (const line_t *ld; (ld = lineiter_next(&li));) {
        double ex = ld->dx / 65536.0, ey = ld->dy / 65536.0;
        double den = dx * ey - dy * ex;
        if (den == 0)
            continue;
        double qx = ld->v1->x / 65536.0 - x1, qy = ld->v1->y / 65536.0 - y1;
        double t = (qx * ey - qy * ex) / den;
        double u = (qx * dy - qy * dx) / den;
        if (t > 0 && t < 1 && u >= 0 && u <= 1 &&
            (!ld->backsector || ld->special == SPECIAL_ILLUSORY || line_opening(ld).range <= 0))
            return true;
    }
    return false;
}

static void damage_wall(sector_t *sec, int damage);

/* A breakable wall is a closed door sector that is not to be opened by hand.
   A blast brings it down at once if it reaches a point right in front of
   one of its walls and nothing solid is in between. The reach is half
   the damage at the centre, in map units (64 for a barrel). */
void p_blast_walls(fixed_t x, fixed_t y, int damage)
{
    double bx = x / 65536.0, by = y / 65536.0, reach = damage / 2.0;
    for (int i = 0; i < numsectors; i++) {
        sector_t *sec = &sectors[i];
        if (!(sec->flags & SF_BREAKABLE) || sec->ceilingheight >= sec->altheight)
            continue;
        bool hit = false;
        double best = reach;
        for (int k = 0; k < sec->linecount; k++) {
            const line_t *ld = sec->lines[k];
            double ax = ld->v1->x / 65536.0, ay = ld->v1->y / 65536.0;
            double ex = ld->dx / 65536.0, ey = ld->dy / 65536.0;
            double len2 = ex * ex + ey * ey;
            double t = len2 > 0 ? ((bx - ax) * ex + (by - ay) * ey) / len2 : 0;
            t = t < 0 ? 0 : t > 1 ? 1 : t;
            double cx = ax + t * ex, cy = ay + t * ey; /* nearest point of the wall */
            double dx = bx - cx, dy = by - cy, dist = sqrt(dx * dx + dy * dy);
            if (dist >= best)
                continue;
            /* Looked at from just in front of the wall, so the wall itself
               is not what blocks the view. */
            if (dist > 2) {
                cx += dx / dist * 2;
                cy += dy / dist * 2;
            }
            if (!sight_blocked(bx, by, cx, cy)) {
                hit = true;
                best = dist; /* the nearest part it can reach */
            }
        }
        if (hit)
            damage_wall(sec, damage - (int)best);
    }
}

/* Anything the player shoots, stabs or fires that stops at a wall: a
   breakable wall within `reach` map units of the point comes down. */
void p_hit_wall(fixed_t x, fixed_t y, int reach, int damage)
{
    double px = x / 65536.0, py = y / 65536.0;
    for (int i = 0; i < numsectors; i++) {
        sector_t *sec = &sectors[i];
        if (!(sec->flags & SF_BREAKABLE) || sec->ceilingheight >= sec->altheight)
            continue;
        for (int k = 0; k < sec->linecount; k++) {
            const line_t *ld = sec->lines[k];
            double ax = ld->v1->x / 65536.0, ay = ld->v1->y / 65536.0;
            double ex = ld->dx / 65536.0, ey = ld->dy / 65536.0;
            double len2 = ex * ex + ey * ey;
            double t = len2 > 0 ? ((px - ax) * ex + (py - ay) * ey) / len2 : 0;
            t = t < 0 ? 0 : t > 1 ? 1 : t;
            double dx = px - (ax + t * ex), dy = py - (ay + t * ey);
            if (dx * dx + dy * dy <= (double)reach * reach) {
                damage_wall(sec, damage);
                break;
            }
        }
    }
}

static void damage_wall(sector_t *sec, int damage)
{
    if (damage <= 0)
        return;
    if (damage < sec->health) {
        sec->health -= damage; /* the shot's own puff shows the hit */
        return;
    }
    sec->health = 0;
    {
        sec->ceilingheight = sec->altheight;
        p_change_sector(sec);
        if (sec->linecount > 0) {
            int64_t mx = 0, my = 0;
            for (int k = 0; k < sec->linecount; k++) {
                mx += sec->lines[k]->v1->x;
                my += sec->lines[k]->v1->y;
            }
            mx /= sec->linecount;
            my /= sec->linecount;
            const mobjinfo_t *puff = p_find_mobjinfo("puff");
            for (int k = 0; k < 6 && puff; k++)
                p_spawn_effect((fixed_t)mx + (p_random() - 128) * (FRACUNIT / 8),
                               (fixed_t)my + (p_random() - 128) * (FRACUNIT / 8),
                               (fixed_t)(8 + (p_random() & 63)) * FRACUNIT + sec->floorheight, puff);
            sound_start_at(sec, (fixed_t)mx, (fixed_t)my, SFX_WALL_BREAK);
        }
    }
}

/* Uses the nearest usable thing in front of the player, if any. */
static bool use_things(double px, double py, double cosa, double sina)
{
    const mobj_t *best = NULL;
    double best_along = 0;
    thingiter_t ti;
    thingiter_box(&ti, (fixed_t)((px - USERANGE) * 65536.0), (fixed_t)((py - USERANGE) * 65536.0),
                  (fixed_t)((px + USERANGE) * 65536.0), (fixed_t)((py + USERANGE) * 65536.0));
    for (const mobj_t *t; (t = thingiter_next(&ti));) {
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

    /* Walk the lines crossed by the use ray, nearest first. An open door
       or lowered lift on the way is only used if there is no switch past it:
       some switches sit just inside a doorway. */
    double last = 0;
    sector_t *passed = NULL;
    for (;;) {
        line_t *best = NULL;
        double best_t = 2;
        lineiter_t li;
        lineiter_segment(&li, (fixed_t)(px * 65536.0), (fixed_t)(py * 65536.0),
                         (fixed_t)((px + dx) * 65536.0), (fixed_t)((py + dy) * 65536.0));
        for (line_t *ld; (ld = lineiter_next(&li));) {
            double ex = ld->dx / 65536.0, ey = ld->dy / 65536.0;
            double den = dx * ey - dy * ex;
            if (den == 0)
                continue;
            double qx = ld->v1->x / 65536.0 - px, qy = ld->v1->y / 65536.0 - py;
            double t = (qx * ey - qy * ex) / den;
            double u = (qx * dy - qy * dx) / den;
            if (t > last && t <= 1 && u >= 0 && u <= 1 && t < best_t) {
                best_t = t;
                best = ld;
            }
        }
        if (!best)
            break;

        if (best->backsector) {
            sector_t *front = best->frontsector, *back = best->backsector;
            bool front_moves = usable(front);
            bool back_moves = usable(back);
            if (front_moves || back_moves) {
                sector_t *moving = !front_moves ? back
                                 : !back_moves  ? front
                                 : point_on_line_side(mo->x, mo->y, best) == 0 ? back : front;
                if (line_opening(best).range < mo->height) {
                    if (!passed)
                        passed = moving;
                    break;
                }
                if (!passed)
                    passed = moving;
            } else if (line_opening(best).range <= 0) {
                if (!passed)
                    sound_start(mo, SFX_OOF); /* nothing to use */
                break;
            }
        } else {
            if (LINE_IS_SWITCH(best) && point_on_line_side(mo->x, mo->y, best) == 0) {
                use_switch(best);
                return;
            }
            if (!passed)
                sound_start(mo, SFX_OOF); /* solid wall */
            break;
        }
        last = best_t;
    }
    if (passed)
        activate(pl, passed);
}
