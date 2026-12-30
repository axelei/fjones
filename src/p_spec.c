/* Moving sectors (doors, lifts, floors and ceilings), switches and buttons,
   and the use key. */

#include "fx.h"
#include "play.h"
#include "zone.h"
#include "sound.h"

#include <stdlib.h>
#include <string.h>
#include "net_hooks.h"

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
#define DOOR_AWHILE   (30 * 35) /* a door shut "for a while" opens again after this */
#define STAYS         (-1)      /* door wait: opens (or closes) and stays */
#define REOPENS       (-2)      /* door wait: closes, and opens again later */

typedef enum { MOVE_OPENING, MOVE_WAITING, MOVE_CLOSING, MOVE_SHUT } move_state_t;
typedef enum { MOVE_OK, MOVE_DONE, MOVE_BLOCKED } move_result_t;
/* What is moving: a door (its ceiling), a lift (its floor, down and back), a
   floor or ceiling on its way somewhere, or one going to and fro. */
enum { MV_DOOR, MV_LIFT, MV_FLOOR, MV_CEILING, MV_CYCLE_FLOOR, MV_CYCLE_CEILING, NUM_MOVER_KINDS };

typedef struct mover_s {
    sector_t *sector;
    int kind;             /* MV_* */
    move_state_t state;
    int wait;             /* tics left resting; a door: STAYS, REOPENS or 0 */
    fixed_t top;          /* door: open ceiling; lift: where it returns to; floor
                             and ceiling: where they go; to and fro: the upper end */
    fixed_t bottom;       /* lift: low floor; to and fro: the lower end */
    fixed_t speed;        /* units a tic */
    struct mover_s *next;
} mover_t;

static mover_t *movers;
static int pressed_buttons; /* buttons waiting to spring back */
int level_exit_to;
static int death_tag(fixed_t x, fixed_t y);
static const mobj_t *pad_of(int tag);
static angle_t turned_by(const line_t *ld, const mobj_t *dest);
static void arrive(mobj_t *mo, fixed_t x, fixed_t y, angle_t angle, angle_t turn, bool silent);
static void open_door(sector_t *sec, bool stay, fixed_t speed);
static void close_door(sector_t *sec, bool reopens, fixed_t speed);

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
static mover_t *new_mover(sector_t *sec, int kind, fixed_t speed);
static mover_t *new_cycler(sector_t *sec, int kind, fixed_t a, fixed_t b, int wait);

/* A sector the map makes go to and fro, between where it starts and its target. */
static void start_own_cycle(sector_t *sec, int wait)
{
    new_cycler(sec, sec->type == SECTOR_CEILING ? MV_CYCLE_CEILING : MV_CYCLE_FLOOR,
               sec->baseheight, sec->altheight, wait);
}

static void start_cyclers(void)
{
    cyclers_started = true;
    for (int i = 0; i < numsectors; i++) {
        sector_t *sec = &sectors[i];
        if ((sec->flags & SF_CYCLE) && !(sec->flags & SF_REMOTE) && !sec->mover)
            start_own_cycle(sec, 35 + (i * 23) % CYCLE_WAIT);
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
        if (!(mo->player || (mo->info->monster && mo->mstate != MS_DEAD) ||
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
    int64_t num = qx * dy - qy * dx; /* u = num / den, from 0 to 1 along the line */
    return den > 0 ? num >= 0 && num <= den : num <= 0 && num >= den;
}

/* Is something solid and alive standing where `mo` would arrive? */
static bool occupied(const mobj_t *mo, fixed_t x, fixed_t y)
{
    thingiter_t ti;
    thingiter_box(&ti, x - mo->radius, y - mo->radius, x + mo->radius, y + mo->radius);
    for (const mobj_t *t; (t = thingiter_next(&ti));) {
        fixed_t apart = t->radius + mo->radius;
        if (t != mo && (t->flags & MF_SOLID) && abs(t->x - x) < apart && abs(t->y - y) < apart)
            return true;
    }
    return false;
}

/* Whatever is alive where the player arrives by teleporter dies of it, as in Doom. */
static void telefrag(mobj_t *who, fixed_t x, fixed_t y)
{
    mobj_t *hit[8];
    int n = 0;
    thingiter_t ti;
    thingiter_box(&ti, x - who->radius, y - who->radius, x + who->radius, y + who->radius);
    for (mobj_t *t; (t = thingiter_next(&ti)) && n < 8;) {
        fixed_t apart = t->radius + who->radius;
        if (t != who && (t->flags & MF_SHOOTABLE) && abs(t->x - x) < apart && abs(t->y - y) < apart)
            hit[n++] = t;
    }
    p_telefragging = true;
    for (int i = 0; i < n; i++)
        p_damage_mobj(hit[i], who, 10000);
    p_telefragging = false;
}

static const mobj_t *pad_of(int tag)
{
    for (const mobj_t *t = mobjs; t; t = t->next)
        if (strcmp(t->info->name, "teleportdest") == 0 && t->subsector && t->subsector->sector->tag == tag)
            return t;
    return NULL;
}

/* How far a silent teleport turns you: from the way into the line to the way the pad faces. */
static angle_t turned_by(const line_t *ld, const mobj_t *dest)
{
    return dest->angle - (vector_to_angle(ld->dx, ld->dy) + ANG90);
}

/* Puts `mo` down at (x, y). A silent arrival keeps its speed, turned by `turn`, with no
   flash or sound. The player kills whatever stands there. */
static void arrive(mobj_t *mo, fixed_t x, fixed_t y, angle_t angle, angle_t turn, bool silent)
{
    if (mo->player)
        telefrag(mo, x, y);
    if (!silent)
        p_effect_at(mo->x, mo->y, mo->z);
    fixed_t momx = mo->momx, momy = mo->momy;
    p_unset_thing_position(mo);
    mo->x = x;
    mo->y = y;
    mo->angle = angle;
    mo->momx = mo->momy = 0;
    if (silent) {
        unsigned f = turn >> ANGLETOFINESHIFT;
        mo->momx = fixed_mul(momx, finecosine[f]) - fixed_mul(momy, finesine[f]);
        mo->momy = fixed_mul(momx, finesine[f]) + fixed_mul(momy, finecosine[f]);
    }
    p_set_thing_position(mo);
    p_stand(mo); /* the floor here, not the one left behind */
    if (mo->player) {
        mo->player->viewz = mo->z + mo->player->viewheight;
        mo->player->deltaviewheight = 0;
    }
    if (!silent) {
        p_effect_at(mo->x, mo->y, mo->z);
        sound_start(mo, SFX_TELEPORT);
    }
}

bool p_cross_teleporter(mobj_t *mo, fixed_t oldx, fixed_t oldy)
{
    /* Only monsters that are after someone use the monsters' teleporters. */
    bool hunting = !mo->player && mo->mstate != MS_IDLE && mo->mstate != MS_WANDER;
    lineiter_t it;
    lineiter_segment(&it, oldx, oldy, mo->x, mo->y);
    for (line_t *ld; (ld = lineiter_next(&it));) {
        bool theirs = ld->special == SPECIAL_MTELE ||
                      (ld->special == SPECIAL_MTELE_ONCE && ld->switchtics == 0);
        if (theirs ? !hunting : ld->special != SPECIAL_TELEPORT)
            continue;
        /* Only from the front, as in Doom: whoever arrives on a pad can step
           off it without being sent away again. */
        if (point_on_line_side(oldx, oldy, ld) != 0 || !crosses_line(ld, oldx, oldy, mo->x, mo->y))
            continue;
        const mobj_t *dest = NULL;
        const line_t *to = NULL;
        bool silent = false;
        fixed_t x, y;
        angle_t angle, turn = 0;
        if (ld->action & TEL_TO_LINE) {
            for (int i = 0; i < numlines; i++)
                if (&lines[i] != ld && lines[i].special == SPECIAL_NONE && lines[i].tag == ld->tag) {
                    to = &lines[i];
                    break;
                }
            if (!to)
                continue;
            /* The same spot along the other line, turned as the lines are. */
            int64_t len2 = (int64_t)ld->dx * ld->dx + (int64_t)ld->dy * ld->dy;
            fixed_t u = len2 > 0 ? fixed_ratio((int64_t)(mo->x - ld->v1->x) * ld->dx +
                                               (int64_t)(mo->y - ld->v1->y) * ld->dy, len2)
                                 : FRACUNIT / 2;
            u = u < 0 ? 0 : u > FRACUNIT ? FRACUNIT : u;
            bool reversed = ld->action & TEL_REVERSED;
            if (!reversed)
                u = FRACUNIT - u;
            turn = vector_to_angle(to->dx, to->dy) - vector_to_angle(ld->dx, ld->dy) + (reversed ? 0 : ANG180);
            angle = mo->angle + turn;
            /* just off the line, on the side one comes out of */
            angle_t out = vector_to_angle(to->dx, to->dy) + (reversed ? ANG90 : 0u - ANG90);
            fixed_t off = mo->radius + FRACUNIT;
            x = to->v1->x + fixed_mul(to->dx, u) + fixed_mul(off, finecosine[out >> ANGLETOFINESHIFT]);
            y = to->v1->y + fixed_mul(to->dy, u) + fixed_mul(off, finesine[out >> ANGLETOFINESHIFT]);
            silent = true;
        } else {
            dest = pad_of(ld->tag);
            if (!dest)
                continue;
            x = dest->x;
            y = dest->y;
            angle = dest->angle;
            silent = ld->action & TEL_SILENT;
            if (silent) { /* you go on the way you were going, turned as the pad is */
                turn = turned_by(ld, dest);
                angle = mo->angle + turn;
            }
        }
        if (!mo->player && occupied(mo, x, y))
            return false; /* it waits its turn */
        if (ld->special == SPECIAL_MTELE_ONCE)
            ld->switchtics = -1;
        p_telefrag(mo, x, y);
        arrive(mo, x, y, angle, turn, silent);
        return true;
    }
    return false;
}

/* Doors the level's own clock works (Doom's sector types 10 and 14). */
static void timed_doors(void)
{
    bool shut = leveltime == 30 * 35, open = leveltime == 300 * 35;
    if (!shut && !open)
        return;
    for (int i = 0; i < numsectors; i++) {
        if (shut && (sectors[i].flags2 & SF2_CLOSE30))
            close_door(&sectors[i], false, DOOR_SPEED);
        if (open && (sectors[i].flags2 & SF2_OPEN300))
            open_door(&sectors[i], false, DOOR_SPEED);
    }
}

/* Whether wind, current, or a push or pull moves it. */
static bool blown(const mobj_t *mo)
{
    return mo->player || (mo->info->monster && mo->mstate != MS_DEAD) ||
           ((mo->flags & MF_SHOOTABLE) && !(mo->flags & MF_BREAKABLE));
}

/* Wind (half as strong on the ground), currents (only on the ground) and the
   point sources that push or pull. */
static void winds(void)
{
    for (mobj_t *mo = mobjs; mo; mo = mo->next) {
        if (!mo->subsector || !blown(mo))
            continue;
        const sector_t *sec = mo->subsector->sector;
        if (!sec->windx && !sec->windy)
            continue;
        bool floor = mo->z <= mo->floorz;
        if ((sec->flags2 & SF2_CURRENT) && !floor)
            continue;
        fixed_t unit = floor && !(sec->flags2 & SF2_CURRENT) ? FRACUNIT / 32 : FRACUNIT / 16;
        mo->momx += sec->windx * unit;
        mo->momy += sec->windy * unit;
    }
    for (int i = 0; i < nummapthings; i++) {
        const mapthing_t *mt = &mapthings[i];
        bool push = strcmp(mt->type, "pusher") == 0;
        if (!push && strcmp(mt->type, "puller") != 0)
            continue;
        thingiter_t ti;
        fixed_t reach = 2 * mt->tag * FRACUNIT;
        thingiter_box(&ti, mt->x - reach, mt->y - reach, mt->x + reach, mt->y + reach);
        for (mobj_t *mo; (mo = thingiter_next(&ti));) {
            if (!blown(mo))
                continue;
            int64_t dist = approx_distance(mo->x - mt->x, mo->y - mt->y);
            int force = mt->tag - (int)(dist >> FRACBITS) / 2;
            if (force <= 0)
                continue;
            angle_t an = vector_to_angle(mo->x - mt->x, mo->y - mt->y) + (push ? 0 : ANG180);
            mo->momx += fixed_mul(force << (FRACBITS - 7), finecosine[an >> ANGLETOFINESHIFT]);
            mo->momy += fixed_mul(force << (FRACBITS - 7), finesine[an >> ANGLETOFINESHIFT]);
        }
    }
}

bool p_monster_open(mobj_t *mo, fixed_t x, fixed_t y)
{
    lineiter_t it;
    lineiter_box(&it, x - mo->radius, y - mo->radius, x + mo->radius, y + mo->radius);
    sector_t *door = NULL;
    for (line_t *ld; (ld = lineiter_next(&it));) {
        if (!ld->backsector || (ld->flags & ML_SECRET) || line_opening(ld).range >= mo->height)
            continue;
        for (int side = 0; side < 2; side++) {
            sector_t *s = side ? ld->backsector : ld->frontsector;
            if (s->type == SECTOR_DOOR && !(s->flags & (SF_REMOTE | SF_HIDDEN | SF_BREAKABLE)) && !s->lock)
                door = s;
        }
    }
    if (!door || (door->mover && door->mover->state == MOVE_WAITING))
        return false; /* none, or open as far as it goes */
    if (!door->mover || door->mover->state == MOVE_CLOSING) /* (one already opening: it waits) */
        open_door(door, false, DOOR_SPEED); /* after the iteration: it uses iterators too */
    return true;
}

void p_run_movers(void)
{
    conveyors();
    winds();
    timed_doors();
    if (!cyclers_started)
        start_cyclers();
    mover_t **link = &movers;
    while (*link) {
        mover_t *m = *link;
        sector_t *sec = m->sector;
        bool finished = false;

        switch (m->kind) {
        case MV_DOOR:
            switch (m->state) {
            case MOVE_OPENING:
                if (move_plane(sec, false, m->top, m->speed) == MOVE_DONE) {
                    if (m->wait == STAYS) {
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
                    m->wait = 0;
                    sector_sound(sec, SFX_DOOR_CLOSE);
                }
                break;
            case MOVE_CLOSING:
                switch (move_plane(sec, false, sec->floorheight, -m->speed)) {
                case MOVE_BLOCKED:
                    p_crush(DOOR_DAMAGE);
                    m->state = MOVE_OPENING;
                    sector_sound(sec, SFX_DOOR_OPEN);
                    break;
                case MOVE_DONE:
                    if (m->wait == REOPENS) {
                        m->state = MOVE_SHUT;
                        m->wait = DOOR_AWHILE;
                    } else {
                        finished = true;
                    }
                    break;
                default:
                    break;
                }
                break;
            case MOVE_SHUT:
                if (--m->wait <= 0) {
                    m->state = MOVE_OPENING;
                    m->wait = STAYS;
                    sector_sound(sec, SFX_DOOR_OPEN);
                }
                break;
            }
            break;

        case MV_LIFT:
            switch (m->state) {
            case MOVE_OPENING: /* lowering */
                if (move_plane(sec, true, m->bottom, -m->speed) == MOVE_DONE) {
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
            default: /* rising back */
                switch (move_plane(sec, true, m->top, m->speed)) {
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
            break;

        case MV_FLOOR:
        case MV_CEILING: {
            /* Straight to the height, waiting while something is in the way;
               a crushing one (wait set) hurts it meanwhile. */
            bool floor = m->kind == MV_FLOOR;
            fixed_t h = floor ? sec->floorheight : sec->ceilingheight;
            move_result_t r = move_plane(sec, floor, m->top, m->top > h ? m->speed : -m->speed);
            if (r == MOVE_DONE) {
                sector_sound(sec, SFX_FLOOR_STOP);
                finished = true;
                if (floor && sec->newpic >= 0) {
                    sec->floorpic = sec->newpic;
                    sec->damage = 0;
                    sec->newpic = -1;
                }
            } else if (r == MOVE_BLOCKED && m->wait) {
                p_crush(leveltime % CRUSH_TICS == 0 ? CRUSH_DAMAGE : 0);
            }
            break;
        }

        default: { /* to and fro */
            bool floor = m->kind == MV_CYCLE_FLOOR;
            fixed_t h = floor ? sec->floorheight : sec->ceilingheight;
            if (m->state == MOVE_WAITING) { /* resting: then off to the other end */
                if (--m->wait <= 0) {
                    m->state = h >= m->top ? MOVE_CLOSING : MOVE_OPENING;
                    sector_sound(sec, SFX_FLOOR_MOVE);
                }
                break;
            }
            bool up = m->state == MOVE_OPENING;
            fixed_t speed = (floor ? up : !up) ? CYCLE_FAST : m->speed;
            move_result_t r = move_plane(sec, floor, up ? m->top : m->bottom, up ? speed : -speed);
            if (r == MOVE_DONE) {
                sector_sound(sec, SFX_FLOOR_STOP);
                m->state = MOVE_WAITING;
                m->wait = CYCLE_WAIT;
            } else if (r == MOVE_BLOCKED) {
                p_crush(leveltime % CRUSH_TICS == 0 ? CRUSH_DAMAGE : 0);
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

void p_get_mover(int i, movestate_t *out)
{
    const mover_t *m = movers;
    while (i-- > 0)
        m = m->next;
    *out = (movestate_t){ (int)(m->sector - sectors), m->kind, m->state, m->wait,
                          m->top, m->bottom, m->speed };
}

bool p_add_mover(const movestate_t *in)
{
    if (in->sector < 0 || in->sector >= numsectors || in->kind < 0 || in->kind >= NUM_MOVER_KINDS ||
        in->state < MOVE_OPENING || in->state > MOVE_SHUT || in->speed <= 0)
        return false;
    sector_t *sec = &sectors[in->sector];
    if (sec->mover)
        return false;
    mover_t *m = z_calloc(1, sizeof *m);
    if (!m)
        return false;
    *m = (mover_t){ sec, in->kind, (move_state_t)in->state, in->wait, in->top, in->bottom, in->speed, NULL };
    /* Saved head first: appending keeps the order. */
    mover_t **link = &movers;
    while (*link)
        link = &(*link)->next;
    *link = m;
    sec->mover = m;
    return true;
}

static mover_t *new_mover(sector_t *sec, int kind, fixed_t speed)
{
    mover_t *m = z_calloc(1, sizeof *m);
    if (!m)
        return NULL;
    m->sector = sec;
    m->kind = kind;
    m->state = MOVE_OPENING;
    m->speed = speed;
    m->next = movers;
    movers = m;
    sec->mover = m;
    return m;
}

static mover_t *new_cycler(sector_t *sec, int kind, fixed_t a, fixed_t b, int wait)
{
    if (a == b)
        return NULL;
    mover_t *m = new_mover(sec, kind, FLOOR_SPEED);
    if (!m)
        return NULL;
    m->top = a > b ? a : b;
    m->bottom = a > b ? b : a;
    m->state = MOVE_WAITING;
    m->wait = wait;
    return m;
}

/* The sector across a line of `sec`, or NULL. */
static const sector_t *neighbour(const line_t *ld, const sector_t *sec)
{
    if (!ld->backsector)
        return NULL;
    const sector_t *other = ld->frontsector == sec ? ld->backsector : ld->frontsector;
    return other == sec ? NULL : other;
}

/* The lowest (or highest) floor (or ceiling) around a sector; `none` if it
   has no neighbours. */
static fixed_t around(const sector_t *sec, bool floor, bool highest, fixed_t none)
{
    bool found = false;
    fixed_t best = none;
    for (int i = 0; i < sec->linecount; i++) {
        const sector_t *other = neighbour(sec->lines[i], sec);
        if (!other)
            continue;
        fixed_t h = floor ? other->floorheight : other->ceilingheight;
        if (!found || (highest ? h > best : h < best))
            best = h;
        found = true;
    }
    return best;
}

/* The next floor above its own, around it; its own if there is none. */
static fixed_t next_floor(const sector_t *sec)
{
    fixed_t best = sec->floorheight;
    for (int i = 0; i < sec->linecount; i++) {
        const sector_t *other = neighbour(sec->lines[i], sec);
        if (other && other->floorheight > sec->floorheight &&
            (best == sec->floorheight || other->floorheight < best))
            best = other->floorheight;
    }
    return best;
}

/* How high a sector opens as a door: as the map says, if it is one, else to
   the lowest ceiling around it. */
static fixed_t door_top(const sector_t *sec)
{
    if (sec->type == SECTOR_DOOR)
        return sec->altheight;
    fixed_t best = sec->ceilingheight;
    bool found = false;
    for (int i = 0; i < sec->linecount; i++) {
        const sector_t *other = neighbour(sec->lines[i], sec);
        if (other && other->ceilingheight > sec->floorheight && (!found || other->ceilingheight < best)) {
            best = other->ceilingheight;
            found = true;
        }
    }
    return best;
}

/* stay: it opens and stays open. */
static void open_door(sector_t *sec, bool stay, fixed_t speed)
{
    mover_t *m = sec->mover;
    if (m) {
        if (m->kind != MV_DOOR)
            return;
        if (m->state != MOVE_OPENING)
            sector_sound(sec, SFX_DOOR_OPEN);
        m->state = MOVE_OPENING;
        m->wait = stay ? STAYS : 0;
        return;
    }
    fixed_t top = door_top(sec);
    if (top <= sec->floorheight || (stay && sec->ceilingheight >= top))
        return;
    if (!(m = new_mover(sec, MV_DOOR, speed)))
        return;
    m->top = top;
    m->wait = stay ? STAYS : 0;
    sector_sound(sec, SFX_DOOR_OPEN);
}

/* reopens: it opens again after a while. */
static void close_door(sector_t *sec, bool reopens, fixed_t speed)
{
    mover_t *m = sec->mover;
    if (m && m->kind != MV_DOOR)
        return;
    if (!m) {
        if (sec->ceilingheight <= sec->floorheight || !(m = new_mover(sec, MV_DOOR, speed)))
            return;
        m->top = sec->ceilingheight;
    }
    m->state = MOVE_CLOSING;
    m->wait = reopens ? REOPENS : STAYS;
    sector_sound(sec, SFX_DOOR_CLOSE);
}

static void start_lift(sector_t *sec, fixed_t speed)
{
    fixed_t low = around(sec, true, false, sec->floorheight);
    if (sec->type == SECTOR_LIFT && sec->altheight < low)
        low = sec->altheight;
    mover_t *m;
    if (sec->mover || low >= sec->floorheight || !(m = new_mover(sec, MV_LIFT, speed)))
        return;
    m->top = sec->floorheight;
    m->bottom = low;
    sector_sound(sec, SFX_LIFT_START);
}

/* Sends a floor or ceiling to a height, if it isn't moving already. */
static void move_to(sector_t *sec, bool floor, fixed_t h, fixed_t speed, bool crushes)
{
    if (floor && h > sec->ceilingheight)
        h = sec->ceilingheight;
    if (!floor && h < sec->floorheight)
        h = sec->floorheight;
    mover_t *m;
    if (sec->mover || h == (floor ? sec->floorheight : sec->ceilingheight) ||
        !(m = new_mover(sec, floor ? MV_FLOOR : MV_CEILING, speed)))
        return;
    m->top = h;
    m->wait = crushes;
    sector_sound(sec, SFX_FLOOR_MOVE);
}

static void stop_cycle(sector_t *sec)
{
    for (mover_t **link = &movers; *link; link = &(*link)->next) {
        mover_t *m = *link;
        if (m->sector == sec && (m->kind == MV_CYCLE_FLOOR || m->kind == MV_CYCLE_CEILING)) {
            remove_mover(m, link);
            sector_sound(sec, SFX_FLOOR_STOP);
            return;
        }
    }
}

/* What a line's action (ACT_*) does to one sector of its tag. */
static void apply(sector_t *sec, int action)
{
    bool fast = action & ACT_FAST;
    fixed_t floor = sec->floorheight, ceiling = sec->ceilingheight;
    fixed_t door = fast ? 4 * DOOR_SPEED : DOOR_SPEED;
    fixed_t plane = fast ? 4 * FLOOR_SPEED : FLOOR_SPEED;
    fixed_t h;
    switch (action & ~ACT_FAST) {
    case ACT_DOOR:
    case ACT_DOOR_OPEN:
        open_door(sec, (action & ~ACT_FAST) == ACT_DOOR_OPEN, door);
        break;
    case ACT_DOOR_CLOSE:
    case ACT_DOOR_AWHILE:
        close_door(sec, (action & ~ACT_FAST) == ACT_DOOR_AWHILE, door);
        break;
    case ACT_LIFT:
        start_lift(sec, fast ? 2 * LIFT_SPEED : LIFT_SPEED);
        break;
    case ACT_FLOOR_LOWEST:
        h = around(sec, true, false, floor);
        if (h < floor)
            move_to(sec, true, h, plane, false);
        break;
    case ACT_FLOOR_HIGHEST:
    case ACT_FLOOR_TURBO:
        h = around(sec, true, true, floor);
        if ((action & ~ACT_FAST) == ACT_FLOOR_TURBO && h != floor)
            h += 8 * FRACUNIT;
        move_to(sec, true, h, plane, false);
        break;
    case ACT_FLOOR_NEXT:
        move_to(sec, true, next_floor(sec), plane, false);
        break;
    case ACT_FLOOR_PREV: { /* down to the highest floor that is lower */
        h = 0;
        bool found = false;
        for (int i = 0; i < sec->linecount; i++) {
            const sector_t *other = neighbour(sec->lines[i], sec);
            if (other && other->floorheight < floor && (!found || other->floorheight > h)) {
                h = other->floorheight;
                found = true;
            }
        }
        if (found)
            move_to(sec, true, h, plane, false);
        break;
    }
    case ACT_DONUT: { /* a pillar sinks and the ring round it rises, both to the floor outside */
        sector_t *ring = NULL, *out = NULL;
        for (int i = 0; i < sec->linecount && !ring; i++)
            ring = (sector_t *)neighbour(sec->lines[i], sec);
        for (int i = 0; ring && i < ring->linecount && !out; i++) {
            const sector_t *other = neighbour(ring->lines[i], ring);
            if (other && other != sec)
                out = (sector_t *)other;
        }
        if (!out)
            break;
        move_to(ring, true, out->floorheight, plane / 2, false);
        if (ring->mover) /* when it gets there, it is floor like the one outside */
            ring->newpic = out->floorpic;
        move_to(sec, true, out->floorheight, plane / 2, false);
        break;
    }
    case ACT_FLOOR_CEILING:
    case ACT_FLOOR_CRUSH:
        h = around(sec, false, false, ceiling);
        if (h > ceiling)
            h = ceiling;
        if ((action & ~ACT_FAST) == ACT_FLOOR_CRUSH)
            h -= 8 * FRACUNIT;
        if (h > floor)
            move_to(sec, true, h, plane, (action & ~ACT_FAST) == ACT_FLOOR_CRUSH);
        break;
    case ACT_FLOOR_UP24:
        move_to(sec, true, floor + 24 * FRACUNIT, plane, false);
        break;
    case ACT_FLOOR_UP32:
        move_to(sec, true, floor + 32 * FRACUNIT, plane, false);
        break;
    case ACT_FLOOR_UP512:
        move_to(sec, true, floor + 512 * FRACUNIT, plane, false);
        break;
    case ACT_FLOOR_TO:
        if (sec->altheight > floor)
            move_to(sec, true, sec->altheight, plane, false);
        break;
    case ACT_CEILING_HIGHEST:
        h = around(sec, false, true, ceiling);
        if (h > ceiling)
            move_to(sec, false, h, plane, false);
        break;
    case ACT_CEILING_FLOOR:
        move_to(sec, false, floor, plane, false);
        break;
    case ACT_CEILING_CRUSH:
        move_to(sec, false, floor + 8 * FRACUNIT, plane, true);
        break;
    case ACT_CRUSHER_START:
        if (!sec->mover && ceiling - floor > 8 * FRACUNIT)
            new_cycler(sec, MV_CYCLE_CEILING, ceiling, floor + 8 * FRACUNIT, 1);
        break;
    case ACT_PLATFORM_START:
        if (!sec->mover) {
            fixed_t low = around(sec, true, false, floor), high = around(sec, true, true, floor);
            if (low > floor)
                low = floor;
            if (high < floor)
                high = floor;
            if (high > ceiling)
                high = ceiling;
            new_cycler(sec, MV_CYCLE_FLOOR, high, low, 1);
        }
        break;
    case ACT_CRUSHER_STOP:
    case ACT_PLATFORM_STOP:
        stop_cycle(sec);
        break;
    case ACT_LIGHT_OFF:
        sec->lightlevel = 35;
        break;
    case ACT_LIGHT_ON:
        sec->lightlevel = 255;
        break;
    case ACT_LIGHT_BRIGHTEST:
    case ACT_LIGHT_DARKEST: {
        bool brightest = (action & ~ACT_FAST) == ACT_LIGHT_BRIGHTEST;
        int light = brightest ? 0 : sec->lightlevel;
        for (int i = 0; i < sec->linecount; i++) {
            const sector_t *other = neighbour(sec->lines[i], sec);
            if (other && (brightest ? other->lightlevel > light : other->lightlevel < light))
                light = other->lightlevel;
        }
        sec->lightlevel = light;
        break;
    }
    default:
        break;
    }
}

/* A switch, button or trigger moving a sector of its tag. With no action of
   its own it goes by the sector's type. stay: a door stays open. one_way: a
   floor or ceiling goes to its target, never back. */
static void trigger(sector_t *sec, int action, bool stay, bool one_way)
{
    if (action != ACT_DEFAULT) {
        apply(sec, action);
        return;
    }
    if (sec->flags & SF_CYCLE) { /* a crusher set off: from now on it runs by itself */
        if (!sec->mover)
            start_own_cycle(sec, 1);
        return;
    }
    switch (sec->type) {
    case SECTOR_DOOR:
        open_door(sec, stay, DOOR_SPEED);
        break;
    case SECTOR_LIFT:
        start_lift(sec, LIFT_SPEED);
        break;
    case SECTOR_FLOOR:
    case SECTOR_CEILING: {
        bool floor = sec->type == SECTOR_FLOOR; /* to the other height: there, or back */
        fixed_t h = floor ? sec->floorheight : sec->ceilingheight;
        if (!one_way || h != sec->altheight)
            move_to(sec, floor, h == sec->altheight ? sec->baseheight : sec->altheight, FLOOR_SPEED, true);
        break;
    }
    default:
        break;
    }
}

static void fire_tag(int tag, int action, bool stay, bool one_way)
{
    for (int i = 0; i < numsectors; i++)
        if (sectors[i].tag == tag)
            trigger(&sectors[i], action, stay, one_way);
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
        if (mo != dead && mo->info->monster && mo->health > 0 && !(mo->flags & MF_SUMMONED) && death_tag(mo->spawnx, mo->spawny) == tag)
            return; /* one of them still stands */
    fire_tag(tag, ACT_DEFAULT, true, true);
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
        fire_tag(ld->tag, ld->action, once, true);
    }
}

void p_cross_triggers(const mobj_t *mo, fixed_t oldx, fixed_t oldy)
{
    fire_lines(oldx, oldy, mo->x, mo->y, false);
}

void p_monster_triggers(const mobj_t *mo, fixed_t oldx, fixed_t oldy)
{
    lineiter_t it;
    lineiter_segment(&it, oldx, oldy, mo->x, mo->y);
    line_t *found = NULL;
    for (line_t *ld; (ld = lineiter_next(&it)) && !found;)
        if ((ld->special == SPECIAL_WALK || ld->special == SPECIAL_REWALK) &&
            (ld->action == ACT_DOOR || ld->action == ACT_LIFT) &&
            (ld->special == SPECIAL_REWALK || ld->switchtics == 0) && crosses_line(ld, oldx, oldy, mo->x, mo->y))
            found = ld;
    if (!found)
        return;
    if (found->special == SPECIAL_WALK)
        found->switchtics = -1;
    fire_tag(found->tag, found->action, found->special == SPECIAL_WALK, true);
}

void p_shoot_triggers(fixed_t x1, fixed_t y1, fixed_t x2, fixed_t y2)
{
    fire_lines(x1, y1, x2, y2, true);
}

/* Whether the player has the card for a lock; says which one is needed if not. */
static bool has_card(player_t *pl, int lock)
{
    if (lock == LOCK_NONE || pl->cards[lock - 1])
        return true;
    pl->message = lock == LOCK_RED ? T(TXT_DOOR_NEED_RED)
                : lock == LOCK_YELLOW ? T(TXT_DOOR_NEED_YELLOW)
                                      : T(TXT_DOOR_NEED_BLUE);
    pl->message_tics = 2 * 35;
    sound_start(pl->mo, SFX_LOCKED);
    return false;
}

/* Is a floor or ceiling of this tag still on its way? Told to move again, it would
   not (move_to). */
static bool tag_moving(int tag)
{
    for (int i = 0; i < numsectors; i++)
        if (sectors[i].tag == tag && sectors[i].mover &&
            (sectors[i].mover->kind == MV_FLOOR || sectors[i].mover->kind == MV_CEILING))
            return true;
    return false;
}

/* Flips a switch or presses a button: it shows its "on" texture and moves
   every sector of its tag. */
static void use_switch(player_t *pl, line_t *ld)
{
    if (ld->switchtics != 0 || !has_card(pl, ld->lock))
        return; /* already on, or a button not yet back; or locked */
    if (ld->special == SPECIAL_SWITCH && ld->action != ACT_TELEPORT && tag_moving(ld->tag))
        return; /* works once: not spent while it can't do anything (a pit climbed by steps) */
    bool button = ld->special == SPECIAL_BUTTON;
    sides[ld->sidenum[0]].midtexture = ld->ontexture;
    ld->switchtics = button ? BUTTON_TICS : -1;
    if (button)
        pressed_buttons++;
    sound_start_at(ld, ld->v1->x + ld->dx / 2, ld->v1->y + ld->dy / 2, button ? SFX_BUTTON : SFX_SWITCH);
    if (ld->action == ACT_TELEPORT) {
        const mobj_t *dest = pad_of(ld->tag);
        if (dest)
            arrive(pl->mo, dest->x, dest->y, pl->mo->angle + turned_by(ld, dest), turned_by(ld, dest), true);
        return;
    }
    fire_tag(ld->tag, ld->action, !button, false);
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
    if (!has_card(pl, sec->lock))
        return;
    mover_t *m = sec->mover;
    if (m) {
        /* Using a moving door sends it the other way. */
        if (m->kind == MV_DOOR) {
            if (m->state == MOVE_CLOSING) {
                m->state = MOVE_OPENING;
                m->wait = 0;
                sector_sound(sec, SFX_DOOR_OPEN);
            } else if (m->state == MOVE_WAITING) {
                m->state = MOVE_CLOSING;
                sector_sound(sec, SFX_DOOR_CLOSE);
            }
        }
        return;
    }
    if (sec->type == SECTOR_DOOR)
        open_door(sec, false, DOOR_SPEED);
    else
        start_lift(sec, LIFT_SPEED);
}

/* Doors and lifts open when used, unless only switches move them. */
static bool usable(const sector_t *sec)
{
    return (sec->type == SECTOR_DOOR || sec->type == SECTOR_LIFT) && !(sec->flags & SF_REMOTE);
}

/* Is there a solid wall or closed door between the two points? */
static bool sight_blocked(fixed_t x1, fixed_t y1, fixed_t x2, fixed_t y2)
{
    fixed_t dx = x2 - x1, dy = y2 - y1;
    lineiter_t li;
    lineiter_segment(&li, x1, y1, x2, y2);
    for (const line_t *ld; (ld = lineiter_next(&li));) {
        fixed_t t, u;
        if (!fixed_ray_line(dx, dy, ld->v1->x - x1, ld->v1->y - y1, ld->dx, ld->dy, &t, &u))
            continue;
        if (t > 0 && t < FRACUNIT && u >= 0 && u <= FRACUNIT &&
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
    fixed_t bx = x, by = y, reach = damage * (FRACUNIT / 2);
    for (int i = 0; i < numsectors; i++) {
        sector_t *sec = &sectors[i];
        if (!(sec->flags & SF_BREAKABLE) || sec->ceilingheight >= sec->altheight)
            continue;
        bool hit = false;
        fixed_t best = reach;
        for (int k = 0; k < sec->linecount; k++) {
            const line_t *ld = sec->lines[k];
            int64_t len2 = (int64_t)ld->dx * ld->dx + (int64_t)ld->dy * ld->dy;
            fixed_t t = len2 > 0 ? fixed_ratio((int64_t)(bx - ld->v1->x) * ld->dx +
                                               (int64_t)(by - ld->v1->y) * ld->dy, len2) : 0;
            t = t < 0 ? 0 : t > FRACUNIT ? FRACUNIT : t;
            fixed_t cx = ld->v1->x + fixed_mul(ld->dx, t), cy = ld->v1->y + fixed_mul(ld->dy, t); /* nearest point of the wall */
            fixed_t dx = bx - cx, dy = by - cy, dist = fixed_hypot(dx, dy);
            if (dist >= best)
                continue;
            /* Looked at from just in front of the wall, so the wall itself
               is not what blocks the view. */
            if (dist > 2 * FRACUNIT) {
                cx += (fixed_t)((int64_t)dx * 2 * FRACUNIT / dist);
                cy += (fixed_t)((int64_t)dy * 2 * FRACUNIT / dist);
            }
            if (!sight_blocked(bx, by, cx, cy)) {
                hit = true;
                best = dist; /* the nearest part it can reach */
            }
        }
        if (hit)
            damage_wall(sec, damage - (int)(best >> FRACBITS));
    }
}

/* Anything the player shoots, stabs or fires that stops at a wall: a
   breakable wall within `reach` map units of the point comes down. */
void p_hit_wall(fixed_t x, fixed_t y, int reach, int damage)
{
    const int64_t reach2 = (int64_t)reach * FRACUNIT * ((int64_t)reach * FRACUNIT);
    for (int i = 0; i < numsectors; i++) {
        sector_t *sec = &sectors[i];
        if (!(sec->flags & SF_BREAKABLE) || sec->ceilingheight >= sec->altheight)
            continue;
        for (int k = 0; k < sec->linecount; k++) {
            const line_t *ld = sec->lines[k];
            int64_t len2 = (int64_t)ld->dx * ld->dx + (int64_t)ld->dy * ld->dy;
            fixed_t t = len2 > 0 ? fixed_ratio((int64_t)(x - ld->v1->x) * ld->dx +
                                               (int64_t)(y - ld->v1->y) * ld->dy, len2) : 0;
            t = t < 0 ? 0 : t > FRACUNIT ? FRACUNIT : t;
            int64_t dx = x - (ld->v1->x + fixed_mul(ld->dx, t)), dy = y - (ld->v1->y + fixed_mul(ld->dy, t));
            if (dx * dx + dy * dy <= reach2) {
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
            p_fx_debris((fixed_t)mx, (fixed_t)my, sec->floorheight + 40 * FRACUNIT, true);
            sound_start_at(sec, (fixed_t)mx, (fixed_t)my, SFX_WALL_BREAK);
        }
    }
}

sector_t *p_switch_pit(const mobj_t *mo)
{
    sector_t *sec = point_in_subsector(mo->x, mo->y)->sector;
    if (mo->floorz != sec->floorheight) /* (up on its rim) */
        return NULL;
    bool fresh = false;
    for (int i = 0; i < sec->linecount; i++) {
        const line_t *ld = sec->lines[i];
        const sector_t *other = neighbour(ld, sec);
        if (other && other->floorheight - sec->floorheight <= 24 * FRACUNIT)
            return NULL;
        if (LINE_IS_SWITCH(ld) && ld->switchtics == 0 && ld->frontsector == sec)
            fresh = true;
    }
    return fresh ? sec : NULL;
}

/* A bot's use: a door or a lift just ahead, never to shut it again; in a pit, a switch. */
void p_open_door(player_t *pl)
{
    const mobj_t *mo = pl->mo;
    if (p_switch_pit(mo)) {
        p_use_lines(pl);
        return;
    }
    unsigned fine = mo->angle >> ANGLETOFINESHIFT;
    fixed_t dx = USERANGE * finecosine[fine], dy = USERANGE * finesine[fine];
    sector_t *door = NULL;
    lineiter_t li;
    lineiter_segment(&li, mo->x, mo->y, mo->x + dx, mo->y + dy);
    for (line_t *ld; !door && (ld = lineiter_next(&li));) {
        fixed_t t, u;
        if (!ld->backsector || !fixed_ray_line(dx, dy, ld->v1->x - mo->x, ld->v1->y - mo->y, ld->dx, ld->dy, &t, &u) ||
            t < 0 || t > FRACUNIT || u < 0 || u > FRACUNIT)
            continue;
        sector_t *next = point_on_line_side(mo->x, mo->y, ld) == 0 ? ld->backsector : ld->frontsector;
        /* (one already open or opening is passed: there may be a shut one behind) */
        if (usable(next) && (!next->mover || (next->mover->kind == MV_DOOR && next->mover->state == MOVE_CLOSING)))
            door = next;
    }
    if (door)
        activate(pl, door);
}

/* Whether something would open a shut way through `sec` (its floor too high
   to step on, if `high`) from somewhere else: a switch, button, walk-over or
   shot line not yet spent, or the death of a monster. */
static bool can_open(const sector_t *sec, int action, bool high)
{
    switch (action & ~ACT_FAST) {
    case ACT_DEFAULT:
        if (sec->type == SECTOR_FLOOR)
            return (sec->floorheight == sec->altheight ? sec->baseheight : sec->altheight) < sec->floorheight;
        return sec->type == SECTOR_DOOR || sec->type == SECTOR_LIFT || sec->type == SECTOR_CEILING;
    case ACT_DOOR:
    case ACT_DOOR_OPEN:
    case ACT_CEILING_HIGHEST:
        return !high;
    case ACT_LIFT:
    case ACT_FLOOR_LOWEST:
    case ACT_FLOOR_HIGHEST:
    case ACT_FLOOR_TURBO:
    case ACT_FLOOR_PREV:
    case ACT_FLOOR_TO:
    case ACT_PLATFORM_START:
    case ACT_DONUT:
        return high;
    default:
        return false;
    }
}

/* Whether to say that `sec`, in the way, opens from somewhere else. Never for
   what would give a secret or an ambush away: a wall in disguise, anything
   next to a secret or to a monster closet, or a wall with monsters behind. */
bool p_opens_elsewhere(const sector_t *sec, bool high)
{
    const int quiet = SF_SECRET | SF_CLOSET | SF_HIDDEN | SF_BREAKABLE;
    if (usable(sec) || sec->mover || (sec->flags & quiet) || !sec->tag)
        return false;
    for (int i = 0; i < sec->linecount; i++) {
        const sector_t *other = neighbour(sec->lines[i], sec);
        if (!other)
            continue;
        if (other->flags & (SF_SECRET | SF_CLOSET))
            return false;
        if (sec->type != SECTOR_DOOR)
            for (const mobj_t *mo = mobjs; mo; mo = mo->next)
                if (mo->info->monster && mo->health > 0 && mo->subsector->sector == other)
                    return false;
    }
    for (int i = 0; i < numlines; i++) {
        const line_t *ld = &lines[i];
        if (ld->tag != sec->tag || !can_open(sec, ld->action, high))
            continue;
        if (ld->special == SPECIAL_BUTTON || ld->special == SPECIAL_REWALK ||
            ((ld->special == SPECIAL_SWITCH || ld->special == SPECIAL_WALK || ld->special == SPECIAL_SHOOT) &&
             ld->switchtics == 0))
            return true;
    }
    for (int i = 0; i < nummapthings; i++)
        if (mapthings[i].tag == sec->tag && can_open(sec, ACT_DEFAULT, high))
            return true; /* a monster's death */
    return false;
}

/* Uses the nearest usable thing in front of the player, if any. Not one higher or
   lower than the player is tall: an exit up on a block waits for the block to come down. */
static bool use_things(const mobj_t *mo, fixed_t cosa, fixed_t sina)
{
    const fixed_t px = mo->x, py = mo->y;
    const mobj_t *best = NULL;
    fixed_t best_along = 0;
    thingiter_t ti;
    thingiter_box(&ti, px - USERANGE * FRACUNIT, py - USERANGE * FRACUNIT,
                  px + USERANGE * FRACUNIT, py + USERANGE * FRACUNIT);
    for (const mobj_t *t; (t = thingiter_next(&ti));) {
        if (!(t->flags & MF_EXIT) || abs(t->z - mo->z) > mo->height)
            continue;
        fixed_t dx = t->x - px, dy = t->y - py;
        fixed_t radius = t->radius;
        fixed_t along = fixed_mul(dx, cosa) + fixed_mul(dy, sina);
        fixed_t across = -fixed_mul(dx, sina) + fixed_mul(dy, cosa);
        if (along <= 0 || along > USERANGE * FRACUNIT + radius || across > radius || across < -radius)
            continue;
        if ((!best || along < best_along) && !sight_blocked(px, py, px + dx, py + dy)) {
            best = t;
            best_along = along;
        }
    }
    if (!best)
        return false;
    level_exit_to = death_tag(best->spawnx, best->spawny); /* an exit's tag: where it leads */
    level_exited = true;
    sound_start(NULL, SFX_EXIT_SWITCH);
    return true;
}

void p_use_lines(player_t *pl)
{
    const mobj_t *mo = pl->mo;
    unsigned fine = mo->angle >> ANGLETOFINESHIFT;
    fixed_t px = mo->x, py = mo->y;
    fixed_t cosa = finecosine[fine], sina = finesine[fine];
    if (use_things(mo, cosa, sina))
        return;
    fixed_t dx = USERANGE * cosa;
    fixed_t dy = USERANGE * sina;

    /* Walk the lines crossed by the use ray, nearest first. An open door
       or lowered lift on the way is only used if there is nothing past it: a
       switch (some sit just inside a doorway) or a shut door close behind. */
    fixed_t last = 0;
    sector_t *passed = NULL;
    bool elsewhere = false; /* something in the way is opened from somewhere else */
    for (;;) {
        line_t *best = NULL;
        fixed_t best_t = 2 * FRACUNIT;
        lineiter_t li;
        lineiter_segment(&li, px, py, px + dx, py + dy);
        for (line_t *ld; (ld = lineiter_next(&li));) {
            fixed_t t, u;
            if (!fixed_ray_line(dx, dy, ld->v1->x - px, ld->v1->y - py, ld->dx, ld->dy, &t, &u))
                continue;
            if (t > last && t <= FRACUNIT && u >= 0 && u <= FRACUNIT && t < best_t) {
                best_t = t;
                best = ld;
            }
        }
        if (!best)
            break;

        if (best->backsector) {
            /* A switch on a ledge, a window or a door's face. One already on
               is looked past. */
            if (LINE_IS_SWITCH(best) && best->switchtics == 0 && point_on_line_side(mo->x, mo->y, best) == 0) {
                use_switch(pl, best);
                return;
            }
            sector_t *front = best->frontsector, *back = best->backsector;
            bool front_moves = usable(front);
            bool back_moves = usable(back);
            if (front_moves || back_moves) {
                sector_t *moving = !front_moves ? back
                                 : !back_moves  ? front
                                 : point_on_line_side(mo->x, mo->y, best) == 0 ? back : front;
                if (line_opening(best).range < mo->height) {
                    passed = moving; /* shut: it, not an open one before it */
                    break;
                }
                if (!passed)
                    passed = moving;
            } else {
                const sector_t *far = point_on_line_side(mo->x, mo->y, best) == 0 ? back : front;
                bool high = far->floorheight - mo->floorz > MAXSTEP;
                if (!passed && (high || line_opening(best).range < mo->height) && p_opens_elsewhere(far, high))
                    elsewhere = true; /* (looked past: there may be a switch beyond) */
                if (line_opening(best).range <= 0) {
                    if (!passed)
                        sound_start(mo, SFX_OOF); /* nothing to use */
                    break;
                }
            }
        } else {
            if (LINE_IS_SWITCH(best) && point_on_line_side(mo->x, mo->y, best) == 0) {
                use_switch(pl, best);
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
    else if (elsewhere) {
        pl->message = T(TXT_DOOR_ELSEWHERE);
        pl->message_tics = 2 * 35;
    }
}
