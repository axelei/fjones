/*
 * The play-test bot (see playbot.h). Developer builds only (-DFJ_PLAYBOT=ON).
 *
 * Per tic it builds a ticcmd_t the way a person at the keyboard would: look at what can be seen,
 * shoot the nearest thing that wants to hurt it (turning no faster than a hand can, and not
 * until it has had a moment to notice), keep moving while it does, take the pickups it needs,
 * and otherwise walk the waypoints of its route. When it is wedged somewhere it tries a few
 * things and in the end gives up on the waypoint (and, after that, is moved to the next one:
 * the log counts these, since such a level was not really played).
 */

#include "playbot.h"

#include "bots.h"

#include "game.h"
#include "botnav.h"
#include "menu.h"
#include "platform.h"
#include "render.h"
#include "tables.h"

#include <math.h>

#define PB_PI 3.14159265358979323846
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* --- the routes -------------------------------------------------------------------------- */

typedef struct {
    char kind; /* w(alk), p(ick), u(se), e(xit), b(oss) */
    int x, y;
} wp_t;

typedef struct {
    wp_t *w;
    int n, cap;
} route_t;

static route_t routes[NUM_LEVELS + 1];

static bool load_routes(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f)
        return false;
    char line[128];
    int level = 0;
    while (fgets(line, sizeof line, f)) {
        int n, x, y;
        char kind[16];
        if (sscanf(line, "level %d", &n) == 1) {
            level = n >= 1 && n <= NUM_LEVELS ? n : 0;
        } else if (level && sscanf(line, "w %15s %d %d", kind, &x, &y) == 3) {
            route_t *r = &routes[level];
            if (r->n == r->cap) {
                r->cap = r->cap ? r->cap * 2 : 64;
                r->w = realloc(r->w, (size_t)r->cap * sizeof *r->w);
            }
            r->w[r->n++] = (wp_t){ kind[0], x, y };
        }
    }
    fclose(f);
    return true;
}

/* --- how well it plays ------------------------------------------------------------------- */

typedef struct {
    const char *name;
    int reaction;      /* tics between seeing a thing and starting to turn to it */
    int turn;          /* the most it turns in a tic, in 1/65536 of a circle */
    double aim_deg;    /* it fires when this close to dead on */
    int heal_below;    /* it goes out of its way for health when under this */
    int strafe;        /* side speed in a fight */
    int retreat_hp;    /* it backs off from a crowd when under this */
    double optional;   /* it goes this far (path cost) for a pickup it doesn't need */
    bool direct;       /* the exit as soon as it can be reached */
    bool ghost;        /* can't die, takes everything: for coverage */
} profile_t;

static const profile_t profiles[] = {
    { "novice", 24, 900, 7.0, 35, 25, 0, 1600, false, false },
    { "average", 12, 1800, 4.0, 60, 40, 30, 3200, false, false },
    { "expert", 5, 3200, 2.5, 70, 40, 40, 5000, false, false },
    { "speedrun", 5, 3200, 2.5, 60, 40, 40, 800, true, false },
    { "ghost", 5, 3200, 2.5, 100, 40, 0, 1200, false, true },
};
#define NUM_PROFILES 5
static const profile_t *prof = &profiles[1];

/* --- what happened ----------------------------------------------------------------------- */

typedef struct {
    long hurt;
    int hits;
    long healed;
    int spent[NUMAMMO], found[NUMAMMO];
    struct {
        char name[28];
        long damage;
    } by[24];
    int nby;
    int warps, skips, shots;
} tally_t;

static tally_t tally;
static bool tallying;

static char last_by[28];
static struct {
    int bx, by;
    long dmg;
} heat[256];
static int nheat;
static double dist_to(const mobj_t *m);
static int trace;
static const char *trace_path;
static void bot_log_hurt(int damage);

void playbot_hurt(const mobj_t *source, int damage)
{
    if (!tallying || damage <= 0)
        return;
    const char *name = "the floor";
    if (source && source->info) {
        const mobj_t *who = source;
        if ((source->flags & MF_MISSILE) && source->target && source->target->info)
            who = source->target;
        name = who->info->name;
    }
    if (!source && trace_path && trace)
        bot_log_hurt(damage);
    static char selfname[24];
    if (source == CONPLAYER->mo) { /* its own blast: with what in hand, and a barrel near or not */
        int barrels = 0;
        for (const mobj_t *m = mobjs; m; m = m->next)
            if ((m->flags & MF_EXPLODES) && dist_to(m) < 200)
                barrels++;
        snprintf(selfname, sizeof selfname, "self-w%d%s", (int)CONPLAYER->stats.readyweapon, barrels ? "-barrel" : "");
        name = selfname;
    }
    tally.hurt += damage;
    tally.hits++;
    snprintf(last_by, sizeof last_by, "%s", name);
    if (CONPLAYER->mo) {
        int bx = (CONPLAYER->mo->x >> 16) >> 7, by = (CONPLAYER->mo->y >> 16) >> 7, k;
        for (k = 0; k < nheat; k++)
            if (heat[k].bx == bx && heat[k].by == by)
                break;
        if (k == nheat && nheat < 256)
            { heat[nheat].bx = bx; heat[nheat].by = by; heat[nheat].dmg = 0; nheat++; }
        if (k < nheat)
            heat[k].dmg += damage;
    }
    for (int i = 0; i < tally.nby; i++)
        if (strncmp(tally.by[i].name, name, 27) == 0) {
            tally.by[i].damage += damage;
            return;
        }
    if (tally.nby < 24) {
        snprintf(tally.by[tally.nby].name, sizeof tally.by[0].name, "%s", name);
        tally.by[tally.nby].damage = damage;
        tally.nby++;
    }
}

static const char *ammo_names[NUMAMMO] = { "bullets", "shells", "grenades", "cells" };

static void bot_log(const char *path, const char *format, ...)
{
    FILE *f = fopen(path, "a");
    if (!f)
        return;
    va_list args;
    va_start(args, format);
    vfprintf(f, format, args);
    va_end(args);
    fclose(f);
}

/* --- small things ------------------------------------------------------------------------ */

static unsigned rnd_state = 1;

static unsigned rnd(void)
{
    rnd_state ^= rnd_state << 13;
    rnd_state ^= rnd_state >> 17;
    rnd_state ^= rnd_state << 5;
    return rnd_state;
}

static double dist_to(const mobj_t *m)
{
    double dx = (m->x - CONPLAYER->mo->x) / 65536.0, dy = (m->y - CONPLAYER->mo->y) / 65536.0;
    return sqrt(dx * dx + dy * dy);
}

static angle_t angle_to_xy(double x, double y)
{
    double dx = x - CONPLAYER->mo->x / 65536.0, dy = y - CONPLAYER->mo->y / 65536.0;
    double a = atan2(dy, dx) / (2.0 * PB_PI);
    a -= floor(a);
    return (angle_t)(unsigned long long)(a * 4294967296.0);
}

/* How far round, signed (positive: to the left), is `want` from where the player faces. */
static int angle_diff(angle_t want)
{
    return (int)(want - CONPLAYER->mo->angle);
}

/* Turns towards `want`, as fast as the profile allows; returns the angle still to go. */
static int turn_to(ticcmd_t *cmd, angle_t want)
{
    int diff = angle_diff(want);
    int step = diff / 65536;
    if (step > prof->turn)
        step = prof->turn;
    if (step < -prof->turn)
        step = -prof->turn;
    cmd->turn = step;
    return diff;
}

#define DEG(d) ((int)((d) * 11930464.7))

static bool is_monster(const mobj_t *m)
{
    return m->info && m->info->monster && m->health > 0 && m->mstate != MS_DEAD && (m->flags & MF_SHOOTABLE);
}

static bool has_ammo_for(weapontype_t w)
{
    const weaponinfo_t *wi = &weaponinfo[w];
    return CONPLAYER->stats.weaponowned[w] && (wi->ammo == AM_NONE || CONPLAYER->stats.ammo[wi->ammo] >= wi->per_shot);
}

/* The weapon to use on `m` from `dist` away. */
static weapontype_t choose_weapon(const mobj_t *m, double dist)
{
    bool plasma_ok = dist > 120; /* its bolts burst with a splash that hurts whoever is near the burst */
    int hp = m->info->monster->health;
    bool boss = m->info->monster->boss;
    if (hp >= 150 || boss) {
        if (plasma_ok && has_ammo_for(WP_PLASMA) && CONPLAYER->stats.ammo[AM_PLASMA] >= 3)
            return WP_PLASMA;
        if (dist < 450 && has_ammo_for(WP_SHOTGUN))
            return WP_SHOTGUN;
        if (has_ammo_for(WP_SMG))
            return WP_SMG;
    } else if (dist < 380 && has_ammo_for(WP_SHOTGUN)) {
        return WP_SHOTGUN;
    } else if (has_ammo_for(WP_SMG) && CONPLAYER->stats.ammo[AM_BULLETS] > 40) {
        return WP_SMG;
    }
    if (has_ammo_for(WP_PISTOL))
        return WP_PISTOL;
    if (has_ammo_for(WP_SHOTGUN))
        return WP_SHOTGUN;
    if (has_ammo_for(WP_SMG))
        return WP_SMG;
    if (plasma_ok && has_ammo_for(WP_PLASMA))
        return WP_PLASMA;
    return WP_MELEE;
}

/* Does the player want this pickup (which it can see lying there)? */
static bool wanted(const mobj_t *m)
{
    const player_stats_t *s = &CONPLAYER->stats;
    switch (m->info->pickup) {
    case PICKUP_HEALTH:
        return s->health < 100 && m->info->amount > 1;
    case PICKUP_LIFEFORCE:
        return s->health < 150;
    case PICKUP_BULLETS:
        return s->ammo[AM_BULLETS] < maxammo[AM_BULLETS] * 6 / 10;
    case PICKUP_SHELLS:
        return s->weaponowned[WP_SHOTGUN] && s->ammo[AM_SHELLS] < maxammo[AM_SHELLS] * 6 / 10;
    case PICKUP_GRENADES:
        return s->weaponowned[WP_LAUNCHER] && s->ammo[AM_GRENADES] < maxammo[AM_GRENADES] * 6 / 10;
    case PICKUP_PLASMA:
        return s->weaponowned[WP_PLASMA] && s->ammo[AM_PLASMA] < maxammo[AM_PLASMA] * 6 / 10;
    case PICKUP_SHOTGUN:
        return !s->weaponowned[WP_SHOTGUN];
    case PICKUP_SMG:
        return !s->weaponowned[WP_SMG];
    case PICKUP_LAUNCHER:
        return !s->weaponowned[WP_LAUNCHER];
    case PICKUP_PLASMAGUN:
        return !s->weaponowned[WP_PLASMA];
    case PICKUP_ARMOR:
        return s->armor < m->info->amount;
    case PICKUP_BERSERK:
    case PICKUP_BOOTS:
        return true;
    default:
        return false;
    }
}

/* --- the bot ----------------------------------------------------------------------------- */

typedef struct {
    const route_t *route;
    int wp;
    int wp_tics;           /* tics spent on this waypoint */
    bool wp_checked;
    int use_tics;          /* tics spent using at a switch or exit */
    int stuck;             /* checks in a row with no progress */
    int unstick_tics, unstick_side, unstick_turn;
    int px, py, check_tics;
    int pxl, pyl;
    const mobj_t *target;
    int react;             /* tics until it starts on the target */
    int fight_tics;        /* tics on this target */
    int target_hp;
    int shut_tics;         /* tics firing without hurting it */
    const mobj_t *ignored;
    int ignored_tics;
    int strafe_dir, strafe_tics;
    int use_pulse;
    double best_d;         /* the nearest it has been to this waypoint */
    int no_gain;           /* tics since it last got nearer */
    const mobj_t *chasing; /* the pickup it was walking to last tic */
    const mobj_t *bad_pickup; /* one it couldn't reach */
    int bad_tics;
} bot_t;

static bot_t bot;

static const mobj_t *find_boss(void)
{
    for (const mobj_t *m = mobjs; m; m = m->next)
        if (is_monster(m) && m->info->monster->boss)
            return m;
    return NULL;
}

/* Is there a pickup lying at (x, y)? */
static bool pickup_at(int x, int y)
{
    for (const mobj_t *m = mobjs; m; m = m->next)
        if ((m->flags & MF_SPECIAL) && abs((m->x >> 16) - x) < 40 && abs((m->y >> 16) - y) < 40)
            return true;
    return false;
}

static void move_player_to(int x, int y)
{
    p_unset_thing_position(CONPLAYER->mo);
    CONPLAYER->mo->x = x * 65536;
    CONPLAYER->mo->y = y * 65536;
    p_set_thing_position(CONPLAYER->mo);
    CONPLAYER->mo->z = CONPLAYER->mo->subsector->sector->floorheight;
    CONPLAYER->mo->momx = CONPLAYER->mo->momy = 0;
    tally.warps++;
}

/* Fights `target` (or clears the fight when there is none): true when it is busy with it. */
static bool do_fight(ticcmd_t *cmd, const mobj_t *target)
{
    bot_t *b = &bot;
    bool fighting = false;
    if (target) {
        const monsterinfo_t *mi = target->info->monster;
        double d = dist_to(target);
        if (target != b->target) {
            b->target = target;
            b->react = prof->reaction + (int)(rnd() % 6);
            b->fight_tics = 0;
            b->target_hp = target->health;
            b->shut_tics = 0;
        }
        if (b->react > 0) {
            b->react--;
        } else {
            fighting = true;
            b->fight_tics++;
            weapontype_t want = choose_weapon(target, d);
            if (want != CONPLAYER->stats.readyweapon && CONPLAYER->pendingweapon != want)
                cmd->weapon = want;
            int diff = turn_to(cmd, angle_to_xy(target->x / 65536.0, target->y / 65536.0));
            int tol = DEG(prof->aim_deg);
            bool weapon_ready = CONPLAYER->stats.readyweapon == want || want == WP_MELEE;
            if (abs(diff) < tol && weapon_ready && (CONPLAYER->stats.readyweapon != WP_MELEE || d < 90))
                cmd->attack = true;
            /* Not with a barrel beside it: that goes up in its face. */
            for (const mobj_t *bm = mobjs; bm && cmd->attack; bm = bm->next)
                if ((bm->flags & MF_EXPLODES) && bm->health > 0 && dist_to(bm) < 170)
                    cmd->attack = false;
            if (cmd->attack)
                tally.shots++;
            if (CONPLAYER->stats.health < 30 && CONPLAYER->stats.readyweapon != WP_MELEE) { /* hurt: back away, firing */
                cmd->forward = -50;
                cmd->side = b->strafe_dir * prof->strafe;
            } else if (CONPLAYER->stats.readyweapon == WP_MELEE) { /* the knife: close in */
                cmd->forward = 50;
            } else if (!mi->ranged && d < 220 && !mi->charger) { /* it hits hard close up: back off */
                cmd->forward = -40;
                cmd->side = b->strafe_dir * prof->strafe;
            } else if (mi->ranged && d > 520 && !mi->turret) { /* close the gap on a shooter */
                cmd->forward = 30;
                cmd->side = b->strafe_dir * prof->strafe;
            } else {
                cmd->side = b->strafe_dir * prof->strafe;
                if (mi->charger)
                    cmd->side = b->strafe_dir * 50;
            }
            if (--b->strafe_tics <= 0) {
                b->strafe_dir = (rnd() & 1) ? 1 : -1;
                b->strafe_tics = 20 + (int)(rnd() % 30);
            }
            /* No headway on it (a grate, a fence, something it can't be hurt through): leave it. */
            if (target->health < b->target_hp) {
                b->target_hp = target->health;
                b->shut_tics = 0;
            } else if (cmd->attack && ++b->shut_tics > 150) {
                b->ignored = target;
                b->ignored_tics = 400;
                b->target = NULL;
            }
            if (b->fight_tics > 900) { /* it has had long enough: carry on */
                b->ignored = target;
                b->ignored_tics = 300;
                b->target = NULL;
            }
        }
    } else {
        b->target = NULL;
    }
    return fighting;
}

static void think(ticcmd_t *cmd, int tic)
{
    memset(cmd, 0, sizeof *cmd);
    cmd->weapon = WP_NONE;
    if (CONPLAYER->dead)
        return;
    bot_t *b = &bot;
    const route_t *r = b->route;
    if (b->ignored_tics > 0 && --b->ignored_tics == 0)
        b->ignored = NULL;
    if (b->bad_tics > 0 && --b->bad_tics == 0)
        b->bad_pickup = NULL;

    /* What it sees: the nearest monster it can shoot at. */
    const mobj_t *target = NULL, *pickup = NULL;
    double best = 1300, pbest = 450;
    int near_count = 0;
    for (const mobj_t *m = mobjs; m; m = m->next) {
        if (is_monster(m)) {
            if (m == b->ignored)
                continue;
            double d = dist_to(m);
            if (d < 700)
                near_count++;
            if (d < best && p_check_sight(CONPLAYER->mo, m)) {
                best = d;
                target = m;
            }
        } else if ((m->flags & MF_SPECIAL) && m->info && m != b->bad_pickup && wanted(m)) {
            double d = dist_to(m);
            if (d < pbest && p_check_sight(CONPLAYER->mo, m)) {
                pbest = d;
                pickup = m;
            }
        }
    }
    (void)near_count;

    /* Not the grenade launcher in hand when nothing is going on: it is never fired here. */
    if (!target && CONPLAYER->stats.readyweapon == WP_LAUNCHER && CONPLAYER->pendingweapon != WP_PISTOL)
        cmd->weapon = has_ammo_for(WP_PISTOL) ? WP_PISTOL : WP_MELEE;

    /* The waypoint it is heading for. */
    if (b->wp >= r->n)
        return;
    const wp_t *w = &r->w[b->wp];
    if (!b->wp_checked) {
        b->wp_checked = true;
        if (w->kind == 'p' && !pickup_at(w->x, w->y)) { /* gone already (or never lay there) */
            b->wp++;
            b->wp_tics = 0;
            b->wp_checked = false;
            return;
        }
    }
    double tx = w->x, ty = w->y;
    if (w->kind == 'b') {
        const mobj_t *boss = find_boss();
        if (boss) {
            tx = boss->x / 65536.0;
            ty = boss->y / 65536.0;
        }
    }

    /* Progress, for getting unstuck: every half second, did it get anywhere? */
    int px = CONPLAYER->mo->x >> 16, py = CONPLAYER->mo->y >> 16;
    if (++b->check_tics >= 18) {
        int moved = abs(px - b->pxl) + abs(py - b->pyl);
        b->pxl = px;
        b->pyl = py;
        b->check_tics = 0;
        bool at_switch = (w->kind == 'u' || w->kind == 'e') && hypot(w->x - px, w->y - py) < 70 && b->use_tics < 40;
        if (moved < 14 && !target && !at_switch)
            b->stuck++;
        else if (moved >= 14)
            b->stuck = 0;
        if (b->stuck >= 3 && b->unstick_tics == 0) { /* wedged: try something */
            if (b->chasing) { /* ...a pickup it can't get to: forget that one */
                b->bad_pickup = b->chasing;
                b->bad_tics = 900;
            }
            b->unstick_tics = 18 + (int)(rnd() % 20);
            b->unstick_side = (rnd() & 1) ? 40 : -40;
            b->unstick_turn = (int)(rnd() % 3) - 1;
        }
        if (b->stuck >= 14) { /* wedged at the exit or the boss */
            move_player_to(w->x, w->y);
            b->stuck = 0;
        }
    }
    /* A teleporter threw it somewhere far from where it was: that waypoint is behind it. */
    static int lastx, lasty;
    if (tic > 0 && (abs(px - lastx) > 160 || abs(py - lasty) > 160) && w->kind == 'w') {
        b->wp++;
        b->wp_tics = 0;
        b->wp_checked = false;
    }
    lastx = px;
    lasty = py;

    /* Fight. */
    bool fighting = do_fight(cmd, target);
    if (fighting)
        return;

    /* Walk: a pickup it wants and can see (more eagerly when hurt), or the waypoint. */
    bool to_pickup = false;
    b->chasing = NULL;
    if (pickup && !fighting) {
        bool urgent = pickup->info->pickup == PICKUP_HEALTH || pickup->info->pickup == PICKUP_LIFEFORCE;
        if (!urgent || CONPLAYER->stats.health < prof->heal_below + 30 || dist_to(pickup) < 250) {
            tx = pickup->x / 65536.0;
            ty = pickup->y / 65536.0;
            to_pickup = true;
            b->chasing = pickup;
        }
    }
    double d = hypot(tx - px, ty - py);
    b->wp_tics++;
    if (!to_pickup && w->kind != 'b') {
        if (b->wp_tics == 1 || d < b->best_d - 16) {
            b->best_d = d;
            b->no_gain = 0;
        } else if (++b->no_gain > 350 && !fighting) { /* ten seconds without getting nearer: this way is shut to it */
            tally.skips++;
            if (w->kind != 'p') /* the way on matters: carry on from there */
                move_player_to(w->x, w->y);
            b->wp++;
            b->wp_tics = 0;
            b->wp_checked = false;
            b->use_tics = 0;
            b->no_gain = 0;
            return;
        }
    }
    angle_t want = angle_to_xy(tx, ty);
    int diff = turn_to(cmd, want);
    if (b->unstick_tics > 0) {
        b->unstick_tics--;
        cmd->side = b->unstick_side;
        cmd->forward = b->unstick_turn == 0 ? 50 : -30;
        cmd->turn = b->unstick_turn * 700;
        if (b->unstick_tics % 5 == 0)
            cmd->use = true;
        return;
    }
    if (!to_pickup && (w->kind == 'u' || w->kind == 'e') && d < 60 && b->use_tics < 40) {
        /* At a switch or the exit: face it and use it for a moment. */
        cmd->forward = 0;
        b->use_tics++;
        if (b->use_tics % 4 == 1)
            cmd->use = true;
        if (w->kind == 'u' && b->use_tics > 14 && b->use_tics < 20)
            cmd->attack = CONPLAYER->stats.readyweapon == WP_PISTOL || CONPLAYER->stats.readyweapon == WP_SMG;
        if (w->kind == 'u' && b->use_tics > 24) {
            b->wp++;
            b->wp_tics = 0;
            b->wp_checked = false;
            b->use_tics = 0;
        }
        return;
    }
    if (!to_pickup && (w->kind == 'u' || w->kind == 'e') && d < 60 && b->use_tics >= 40 && (b->use_tics & 8))
        cmd->use = true;
    cmd->forward = abs(diff) > DEG(70) ? 0 : 50;
    if (abs(diff) > DEG(25))
        cmd->forward = 15;
    if (b->use_tics >= 40 && ++b->use_tics > 120)
        b->use_tics = 0; /* it couldn't use it from there: walk up to it a while, then try again */
    if (!to_pickup && w->kind != 'b' && w->kind != 'e' && w->kind != 'u' && d < 30) {
        b->wp++;
        b->wp_tics = 0;
        b->wp_checked = false;
        b->use_tics = 0;
    } else if (!to_pickup && w->kind == 'b' && d < 120 && !find_boss()) {
        b->wp++;
    }
    /* Doors: pressing against one, it uses it. */
    if (++b->use_pulse >= 10) {
        b->use_pulse = 0;
        if (abs(px - b->px) + abs(py - b->py) < 6)
            cmd->use = true;
        b->px = px;
        b->py = py;
    }
}

static void bot_log_hurt(int damage)
{
    const sector_t *sec = CONPLAYER->mo->subsector->sector;
    FILE *f = fopen(trace_path, "a");
    if (f) {
        fprintf(f, "  hurt %d with no source at %d,%d z %d: sector floor %d ceil %d damage %d tag %d time %u\n", damage,
                CONPLAYER->mo->x >> 16, CONPLAYER->mo->y >> 16, CONPLAYER->mo->z >> 16, sec->floorheight >> 16, sec->ceilingheight >> 16,
                sec->damage, (int)sec->tag, leveltime);
        fclose(f);
    }
}

/* --- the explorer: it finds its own way ---------------------------------------------------- */

typedef enum { G_NONE, G_PICK, G_SWITCH, G_WALK, G_EXIT, G_BOSS } gkind_t;
static const char *goal_names[] = { "none", "pickup", "switch", "trigger", "exit", "boss" };

typedef struct {
    gkind_t kind;
    const mobj_t *m;
    int line;              /* a switch's or trigger's line, or -1 */
    double x, y;           /* where to go */
    double x2, y2;         /* a trigger: the other side */
    double ax, ay;         /* what to face once there */
    double score;
    unsigned key;          /* to tell it from the others (and ban it) */
} goal_t;

typedef struct {
    goal_t goal;
    bool has_goal;
    double px[64], py[64];
    int pn, pi;
    bool hop;
    int replan_at;
    bool need_replan;
    int use_tics;
    uint8_t *lstate;       /* per line: 0 untouched, 1 done, 2 given up */
    uint8_t *lat;          /* per line: tries */
    struct {
        unsigned key;
        int until;
    } ban[96];
    int nban;
    int nav_fails, replans, goal_fails;
    bool giveup;
    const char *reason;
    int idle_tics;
    int flee_tics, flee_cool;
    bool desperate;
    int pickups0, switches0, walks0, secrets0;
    double lastx, lasty;
    int goal_tic;          /* the tic its goal was set */
    double goal_best;      /* nearest it has been to it */
    int goal_gain_tic;
    bool crossed;
    int ex_tics;
    int wait_until;
    bool exit_seen;
    int rush_until;
} ex_t;

static ex_t ex;
static bool ghost;      /* coverage: it can't die, and wants every pickup */
static bool direct;     /* straight to the exit once it can */

static bool banned(unsigned key, int tic)
{
    for (int i = 0; i < ex.nban; i++)
        if (ex.ban[i].key == key && ex.ban[i].until > tic)
            return true;
    return false;
}

static void ban(unsigned key, int tic, int tics)
{
    for (int i = 0; i < ex.nban; i++)
        if (ex.ban[i].key == key) {
            ex.ban[i].until = tic + tics;
            return;
        }
    if (ex.nban < 96)
        { ex.ban[ex.nban].key = key; ex.ban[ex.nban].until = tic + tics; ex.nban++; }
}

static unsigned pick_key(const mobj_t *m)
{
    return 0x10000000u | ((unsigned)((m->x >> 16) * 7919 + (m->y >> 16) * 104729) & 0x0fffffffu);
}

static bool closing_action(int a)
{
    a &= ~ACT_FAST;
    return a == ACT_DOOR_CLOSE || a == ACT_DOOR_AWHILE || a == ACT_CEILING_FLOOR || a == ACT_CEILING_CRUSH ||
           a == ACT_FLOOR_CRUSH || a == ACT_CRUSHER_START;
}

static bool is_card(const mobj_t *m, int *card)
{
    switch (m->info->pickup) {
    case PICKUP_REDCARD: *card = CARD_RED; return true;
    case PICKUP_YELLOWCARD: *card = CARD_YELLOW; return true;
    case PICKUP_BLUECARD: *card = CARD_BLUE; return true;
    default: return false;
    }
}

static bool want_pick(const mobj_t *m)
{
    int card;
    if (!m->info || m->info->pickup == PICKUP_NONE)
        return false;
    if (is_card(m, &card))
        return !CONPLAYER->cards[card];
    return wanted(m) || m->info->pickup == PICKUP_TREASURE;
}

static double pick_weight(const mobj_t *m, double *limit)
{
    int card;
    *limit = prof->optional;
    if (is_card(m, &card)) {
        *limit = 1e9;
        return 0.3;
    }
    switch (m->info->pickup) {
    case PICKUP_SHOTGUN: case PICKUP_SMG: case PICKUP_LAUNCHER: case PICKUP_PLASMAGUN:
        *limit = 1e9;
        return 0.4;
    case PICKUP_HEALTH: case PICKUP_LIFEFORCE:
        if (CONPLAYER->stats.health < prof->heal_below) {
            *limit = 1e9;
            return 0.25;
        }
        return 0.8;
    case PICKUP_ARMOR:
        return 0.5;
    default:
        return 1.0;
    }
}

static const mobj_t *find_exit(void)
{
    for (const mobj_t *m = mobjs; m; m = m->next)
        if (m->flags & MF_EXIT)
            return m;
    return NULL;
}

static void line_mid(const line_t *ld, double *x, double *y)
{
    *x = (ld->v1->x + ld->v2->x) / 131072.0;
    *y = (ld->v1->y + ld->v2->y) / 131072.0;
}

/* A line's front normal (the side a switch is used from), unit length. */
static void front_normal(const line_t *ld, double *nx, double *ny)
{
    double dx = ld->dx / 65536.0, dy = ld->dy / 65536.0, l = hypot(dx, dy);
    double ax = -dy / l, ay = dx / l, mx, my;
    line_mid(ld, &mx, &my);
    if (point_on_line_side((fixed_t)((mx + ax * 6) * 65536.0), (fixed_t)((my + ay * 6) * 65536.0), ld) == 0) {
        *nx = ax;
        *ny = ay;
    } else {
        *nx = -ax;
        *ny = -ay;
    }
}

/* Would the real engine let the player's box stand there (walls, things and head room)? */
static bool real_ok(double x, double y)
{
    if (!p_check_position(CONPLAYER->mo, (fixed_t)(x * 65536.0), (fixed_t)(y * 65536.0)))
        return false;
    return tmceilingz - tmfloorz >= CONPLAYER->mo->height || true;
}

/* Where to stand to use a switch, and what to face. */
/* Can a use from (sx, sy) reach the point (lx, ly) of line `ld`? The use ray goes through windows
   and rails (two-sided lines with some opening) and stops at a wall. */
static bool use_clear(double sx, double sy, double lx, double ly, const line_t *ld)
{
    lineiter_t it;
    lineiter_segment(&it, (fixed_t)(sx * 65536.0), (fixed_t)(sy * 65536.0), (fixed_t)(lx * 65536.0), (fixed_t)(ly * 65536.0));
    for (const line_t *o; (o = lineiter_next(&it));) {
        if (o == ld)
            continue;
        if (o->backsector && line_opening(o).range > 0)
            continue;
        double ax = o->v1->x / 65536.0, ay = o->v1->y / 65536.0, bx = o->v2->x / 65536.0, by = o->v2->y / 65536.0;
        double d1x = lx - sx, d1y = ly - sy, d2x = bx - ax, d2y = by - ay;
        double den = d1x * d2y - d1y * d2x;
        if (fabs(den) < 1e-9)
            continue;
        double t = ((ax - sx) * d2y - (ay - sy) * d2x) / den, u = ((ax - sx) * d1y - (ay - sy) * d1x) / den;
        if (t > 0.0 && t < 0.99 && u >= 0 && u <= 1)
            return false;
    }
    return true;
}

static bool switch_spot(const line_t *ld, goal_t *g)
{
    double dx = ld->dx / 65536.0, dy = ld->dy / 65536.0, len = hypot(dx, dy);
    double nx, ny, mx, my;
    front_normal(ld, &nx, &ny);
    line_mid(ld, &mx, &my);
    static const double ts[3] = { 0.5, 0.25, 0.75 };
    /* (farther out: a switch behind a window can only be used from across it, up to 64 away) */
    static const double stand[5] = { 30, 42, 20, 50, 58 };
    unsigned best = 0xffffffffu;
    bool found = false;
    for (int a = 0; a < (len > 80 ? 3 : 1); a++)
        for (int s = 0; s < 5; s++) {
            double lx = mx + (ts[a] - 0.5) * dx, ly = my + (ts[a] - 0.5) * dy;
            double sx = lx + nx * stand[s], sy = ly + ny * stand[s];
            unsigned c;
            if (!nav_reach(sx, sy, 6, &c, NULL))
                continue;
            if (s >= 3 && !use_clear(sx, sy, lx, ly, ld))
                continue;
            if (c < best && real_ok(sx, sy)) {
                best = c;
                g->x = sx;
                g->y = sy;
                g->ax = lx;
                g->ay = ly;
                g->score = c;
                found = true;
            }
        }
    return found;
}

static bool trigger_spot(const line_t *ld, goal_t *g)
{
    double nx, ny, mx, my;
    front_normal(ld, &nx, &ny);
    line_mid(ld, &mx, &my);
    double dx = ld->dx / 65536.0, dy = ld->dy / 65536.0, len = hypot(dx, dy);
    static const double ts[3] = { 0.5, 0.25, 0.75 };
    static const double off[3] = { 24, 14, 9 }; /* (a strip only 16 wide has to be crossed with short steps) */
    for (int a = 0; a < (len > 64 ? 3 : 1); a++)
        for (int o = 0; o < 3; o++) {
            double lx = mx + (ts[a] - 0.5) * dx, ly = my + (ts[a] - 0.5) * dy;
            unsigned ca, cb;
            bool ra = nav_reach(lx + nx * off[o], ly + ny * off[o], 8, &ca, NULL);
            bool rb = nav_reach(lx - nx * off[o], ly - ny * off[o], 8, &cb, NULL);
            if (getenv("FJ_BOT_TRIGDBG"))
                bot_log(trace_path, "  trigger line (%d,%d)-(%d,%d): front %d,%d reach %d, back reach %d\n", ld->v1->x >> 16, ld->v1->y >> 16,
                        ld->v2->x >> 16, ld->v2->y >> 16, (int)(lx + nx * off[o]), (int)(ly + ny * off[o]), ra, rb);
            if (!ra || !rb)
                continue;
            bool far_is_b = cb >= ca;
            g->x = far_is_b ? lx - nx * off[o] : lx + nx * off[o];
            g->y = far_is_b ? ly - ny * off[o] : ly + ny * off[o];
            g->x2 = far_is_b ? lx + nx * off[o] : lx - nx * off[o];
            g->y2 = far_is_b ? ly + ny * off[o] : ly - ny * off[o];
            g->ax = lx;
            g->ay = ly;
            g->score = ca > cb ? ca : cb;
            return true;
        }
    return false;
}

/* Everything it might go for, with how dear each is: fills `out`, returns the count. */
#define MAXGOALS 256
static int collect_goals(goal_t *out, int tic, bool desperate)
{
    int n = 0;
    for (const mobj_t *m = mobjs; m && n < MAXGOALS - 1; m = m->next) {
        if (!(m->flags & MF_SPECIAL) || !want_pick(m))
            continue;
        unsigned key = pick_key(m);
        if (banned(key, tic))
            continue;
        unsigned c;
        double limit, w = pick_weight(m, &limit);
        if (!nav_reach(m->x / 65536.0, m->y / 65536.0, 14, &c, NULL))
            continue;
        if (c > limit)
            continue;
        out[n++] = (goal_t){ G_PICK, m, -1, m->x / 65536.0, m->y / 65536.0, 0, 0, 0, 0, c * w + 30, key };
    }
    for (int i = 0; i < numlines && n < MAXGOALS - 1; i++) {
        const line_t *ld = &lines[i];
        if (ex.lstate[i])
            continue;
        unsigned key = 0x20000000u | (unsigned)i;
        if (banned(key, tic))
            continue;
        goal_t g = { 0 };
        g.line = i;
        g.key = key;
        g.m = NULL;
        if (LINE_IS_SWITCH(ld)) {
            if (ld->switchtics != 0 || (ld->lock && !CONPLAYER->cards[ld->lock - 1]))
                continue;
            if (closing_action(ld->action) && !desperate)
                continue;
            if (!switch_spot(ld, &g))
                continue;
            g.kind = G_SWITCH;
            g.score = g.score * 0.6 + 20;
        } else if ((ld->special == SPECIAL_WALK && ld->switchtics == 0) || ld->special == SPECIAL_REWALK) {
            if (closing_action(ld->action) && !desperate)
                continue;
            if (ld->special == SPECIAL_REWALK && !desperate)
                continue; /* (it can be crossed again: not a thing to go looking for) */
            if (!trigger_spot(ld, &g))
                continue;
            g.kind = G_WALK;
            g.score = g.score * 0.9 + 40;
        } else {
            continue;
        }
        out[n++] = g;
    }
    return n;
}

/* Is there a wall (or a blocking line) between the two points? */
static bool seg_blocked(double x0, double y0, double x1, double y1)
{
    lineiter_t it;
    lineiter_segment(&it, (fixed_t)(x0 * 65536.0), (fixed_t)(y0 * 65536.0), (fixed_t)(x1 * 65536.0), (fixed_t)(y1 * 65536.0));
    for (const line_t *ld; (ld = lineiter_next(&it));) {
        if (ld->backsector && !(ld->flags & ML_BLOCKING) && ld->special != SPECIAL_ILLUSORY && line_opening(ld).range > 0)
            continue;
        double ax = ld->v1->x / 65536.0, ay = ld->v1->y / 65536.0, bx = ld->v2->x / 65536.0, by = ld->v2->y / 65536.0;
        double d1x = x1 - x0, d1y = y1 - y0, d2x = bx - ax, d2y = by - ay;
        double den = d1x * d2y - d1y * d2x;
        if (fabs(den) < 1e-9)
            continue;
        double t = ((ax - x0) * d2y - (ay - y0) * d2x) / den, u = ((ax - x0) * d1y - (ay - y0) * d1x) / den;
        if (t > 0.02 && t < 0.98 && u >= 0 && u <= 1)
            return true;
    }
    return false;
}

/* The exit (or the boss, where there is no exit) as a goal, if it can be got to: a spot near it
   the player can stand at and see it from. */
static bool exit_goal(goal_t *g)
{
    const mobj_t *e = find_exit();
    unsigned c;
    if (e) {
        double ex_ = e->x / 65536.0, ey_ = e->y / 65536.0;
        unsigned best = 0xffffffffu;
        double bx = 0, by = 0;
        for (int ring = 0; ring < 2; ring++)
            for (int k = 0; k < 24; k++) {
                double a = k * (2 * PB_PI / 24), r = ring ? 52 : 38;
                double sx = ex_ + cos(a) * r, sy = ey_ + sin(a) * r;
                unsigned cc;
                if (!nav_reach(sx, sy, 5, &cc, NULL) || cc >= best || seg_blocked(sx, sy, ex_, ey_) || !real_ok(sx, sy))
                    continue;
                best = cc;
                bx = sx;
                by = sy;
            }
        if (best == 0xffffffffu)
            return false;
        *g = (goal_t){ G_EXIT, e, -1, bx, by, 0, 0, ex_, ey_, best, 0x30000000u };
        return true;
    }
    const mobj_t *boss = find_boss();
    if (boss && nav_reach(boss->x / 65536.0, boss->y / 65536.0, 200, &c, NULL)) {
        *g = (goal_t){ G_BOSS, boss, -1, boss->x / 65536.0, boss->y / 65536.0, 0, 0, 0, 0, c, 0x30000001u };
        return true;
    }
    return false;
}

static void plan(int tic)
{
    int px = CONPLAYER->mo->x >> 16, py = CONPLAYER->mo->y >> 16;
    ex.replans++;
    ex.need_replan = false;
    ex.replan_at = tic + 105;
    nav_tick(tic);
    nav_flood(px, py, 0xffffffffu, false);
    static goal_t goals[MAXGOALS];
    int n = collect_goals(goals, tic, ex.desperate);
    goal_t best = { 0 };
    bool have = false;
    for (int i = 0; i < n; i++) {
        double s = goals[i].score;
        if (ex.has_goal && goals[i].key == ex.goal.key)
            s *= 0.7; /* it is on its way to that one: don't change its mind for a little */
        if (!have || s < best.score) {
            best = goals[i];
            best.score = s;
            have = true;
        }
    }
    goal_t eg;
    bool can_exit = exit_goal(&eg);
    if (can_exit && !ex.exit_seen) /* it has just opened (and may close again): go now */
        ex.rush_until = tic + 900;
    ex.exit_seen = can_exit;
    if (can_exit && (direct || !have || tic < ex.rush_until))
        best = eg, have = true;
    if (!have && !can_exit && !ex.desperate) { /* nothing left to do but what it would rather not */
        ex.desperate = true;
        n = collect_goals(goals, tic, true);
        for (int i = 0; i < n; i++)
            if (!have || goals[i].score < best.score) {
                best = goals[i];
                have = true;
            }
    }
    if (!have) {
        if (trace)
            bot_log(trace_path, "  no goal at tic %d: exit reachable %d, desperate %d, from %d,%d, settled %d\n", tic, can_exit,
                    ex.desperate, px, py, nav_settled());
        nav_clear_penalties(); /* (maybe it was walled in by its own marks) */
        for (int i = 0; i < numlines; i++)
            if (ex.lstate[i] == 2 && ex.lat[i] < 40)
                ex.lat[i] += 20, ex.lstate[i] = 0; /* give those one more try each */
        { /* (what could never be picked up stays forgotten) */
            int k = 0;
            for (int i = 0; i < ex.nban; i++)
                if (ex.ban[i].until > tic + 100000)
                    ex.ban[k++] = ex.ban[i];
            ex.nban = k;
        }
        for (int i = 0; i < numlines; i++) /* a button springs back: it can be pressed again */
            if (lines[i].special == SPECIAL_BUTTON && ex.lstate[i] == 1 && lines[i].switchtics == 0 && ex.lat[i] < 12)
                ex.lstate[i] = 0, ex.lat[i] += 3, ex.idle_tics = 0;
        bool moving = false; /* something is still going up or down: give it time */
        for (int s = 0; s < numsectors && !moving; s++)
            moving = sectors[s].mover != NULL;
        if (moving && ex.idle_tics < 40)
            ex.idle_tics += 0; /* (not counted) */
        else
            ex.idle_tics++;
        if (ex.idle_tics > 3 && !(moving && ex.idle_tics < 40)) {
            ex.giveup = true;
            ex.reason = can_exit ? "exit" : "nogoal";
        }
        ex.wait_until = tic + 105;
        ex.has_goal = false;
        ex.pn = 0;
        return;
    }
    ex.idle_tics = 0;
    if (!ex.has_goal || ex.goal.key != best.key) {
        ex.goal_tic = tic;
        ex.goal_best = 1e9;
        ex.goal_gain_tic = tic;
        ex.use_tics = 0;
        ex.crossed = false;
    }
    ex.goal = best;
    ex.has_goal = true;
    unsigned c;
    int cell;
    double tx = ex.goal.x, ty = ex.goal.y;
    if (ex.goal.kind == G_WALK && ex.lat[ex.goal.line] & 1) {
        tx = ex.goal.x2;
        ty = ex.goal.y2;
    }
    if (nav_reach(tx, ty, ex.goal.kind == G_BOSS ? 200 : ex.goal.kind == G_EXIT ? 8 : 14, &c, &cell))
        ex.pn = nav_path(cell, ex.px, ex.py, 64, &ex.hop);
    else
        ex.pn = 0;
    ex.pi = 0;
}

static void goal_done(int tic, bool ok)
{
    if (trace)
        bot_log(trace_path, "  goal %s %s %d,%d at tic %d (player %d,%d)\n", ok ? "done" : "FAILED", goal_names[ex.goal.kind], (int)ex.goal.x,
                (int)ex.goal.y, tic, CONPLAYER->mo->x >> 16, CONPLAYER->mo->y >> 16);
    if (ex.goal.kind == G_SWITCH || ex.goal.kind == G_WALK) {
        ex.lstate[ex.goal.line] = ok ? 1 : 2;
        if (!ok)
            tally.skips++;
    } else if (!ok) {
        ban(ex.goal.key, tic, ex.goal.kind == G_PICK ? 1 << 28 : 3000);
        tally.skips++;
    }
    ex.has_goal = false;
    ex.need_replan = true;
}

static bool crossed_line(const line_t *ld, double x0, double y0, double x1, double y1)
{
    int a = point_on_line_side((fixed_t)(x0 * 65536.0), (fixed_t)(y0 * 65536.0), ld);
    int b = point_on_line_side((fixed_t)(x1 * 65536.0), (fixed_t)(y1 * 65536.0), ld);
    if (a == b)
        return false;
    double mx, my, dx = ld->dx / 65536.0, dy = ld->dy / 65536.0;
    line_mid(ld, &mx, &my);
    double l2 = dx * dx + dy * dy, u = ((x1 - ld->v1->x / 65536.0) * dx + (y1 - ld->v1->y / 65536.0) * dy) / l2;
    return u >= -0.05 && u <= 1.05;
}

static void flee(ticcmd_t *cmd, double cx, double cy)
{
    double px = CONPLAYER->mo->x / 65536.0, py = CONPLAYER->mo->y / 65536.0;
    double best = -1, bx = px, by = py;
    for (int k = 0; k < 16; k++) {
        double a = k * (2 * PB_PI / 16), tx = px + cos(a) * 64, ty = py + sin(a) * 64;
        if (!nav_cell_ok(tx, ty) || !nav_clear_line(px, py, tx, ty))
            continue;
        double d = hypot(tx - cx, ty - cy);
        if (d > best) {
            best = d;
            bx = tx;
            by = ty;
        }
    }
    if (best < 0)
        return;
    int diff = turn_to(cmd, angle_to_xy(bx, by));
    cmd->forward = abs(diff) > DEG(80) ? 0 : 50;
}

static void think_explore(ticcmd_t *cmd, int tic)
{
    memset(cmd, 0, sizeof *cmd);
    cmd->weapon = WP_NONE;
    if (CONPLAYER->dead || ex.giveup)
        return;
    bot_t *b = &bot;
    ex.ex_tics = tic;
    if (b->ignored_tics > 0 && --b->ignored_tics == 0)
        b->ignored = NULL;
    double px = CONPLAYER->mo->x / 65536.0, py = CONPLAYER->mo->y / 65536.0;

    /* What it sees. */
    const mobj_t *target = NULL;
    double best = 1300, cx = 0, cy = 0;
    int near_count = 0;
    for (const mobj_t *m = mobjs; m; m = m->next) {
        if (!is_monster(m))
            continue;
        double d = dist_to(m);
        if (d < 600 && m != b->ignored) {
            near_count++;
            cx += m->x / 65536.0;
            cy += m->y / 65536.0;
        }
        if (m == b->ignored)
            continue;
        if (d < best && p_check_sight(CONPLAYER->mo, m)) {
            best = d;
            target = m;
        }
    }
    if (near_count) {
        cx /= near_count;
        cy /= near_count;
    }
    if (!target && CONPLAYER->stats.readyweapon == WP_LAUNCHER && CONPLAYER->pendingweapon != WP_PISTOL)
        cmd->weapon = has_ammo_for(WP_PISTOL) ? WP_PISTOL : WP_MELEE;

    /* A floor that hurts, a ceiling coming down: not the place to stand and shoot. */
    const sector_t *here = CONPLAYER->mo->subsector->sector;
    bool hazard = (here->damage > 0 && CONPLAYER->bootstics <= 0) ||
                  ((here->flags & SF_CYCLE) && (here->ceilingheight - here->floorheight) < 80 * 65536);

    /* Hurt and outnumbered: back off. */
    if (ex.flee_cool > 0)
        ex.flee_cool--;
    if (ex.flee_tics > 0) {
        ex.flee_tics--;
        if (!ex.flee_tics)
            ex.flee_cool = 140;
    } else if (prof->retreat_hp && CONPLAYER->stats.health < prof->retreat_hp && near_count >= 2 && !ex.flee_cool && !ghost) {
        ex.flee_tics = 70;
    }
    if (ex.flee_tics > 0 && near_count) {
        flee(cmd, cx, cy);
        if (target && b->react <= 0) {
            int diff = angle_diff(angle_to_xy(target->x / 65536.0, target->y / 65536.0));
            if (abs(diff) < DEG(prof->aim_deg * 2) && has_ammo_for(CONPLAYER->stats.readyweapon))
                cmd->attack = true;
        }
        return;
    }

    if (!hazard && do_fight(cmd, target))
        return;
    if (hazard)
        b->target = NULL;

    /* A barrel in the way: shoot it from a safe way off. */
    if (ex.has_goal && ex.pi < ex.pn && !target) {
        double ax = ex.px[ex.pi], ay = ex.py[ex.pi];
        for (const mobj_t *m = mobjs; m; m = m->next) {
            if (!(m->flags & (MF_EXPLODES | MF_BREAKABLE)) || m->health <= 0)
                continue;
            double bx = m->x / 65536.0, by = m->y / 65536.0, dd = hypot(bx - px, by - py);
            if (dd > 420 || dd < ((m->flags & MF_EXPLODES) ? 120 : 24))
                continue;
            double sx = ax - px, sy = ay - py, sl = hypot(sx, sy);
            if (sl < 1)
                continue;
            double along = ((bx - px) * sx + (by - py) * sy) / sl, across = fabs(((bx - px) * sy - (by - py) * sx) / sl);
            if (along < 0 || along > sl + 40 || across > 44 || !p_check_sight(CONPLAYER->mo, m))
                continue;
            int diff = turn_to(cmd, angle_to_xy(bx, by));
            if (abs(diff) < DEG(5) && has_ammo_for(WP_PISTOL)) {
                cmd->attack = true;
                if (CONPLAYER->stats.readyweapon != WP_PISTOL && CONPLAYER->pendingweapon != WP_PISTOL)
                    cmd->weapon = WP_PISTOL;
            }
            return;
        }
    }

    /* A teleporter threw it somewhere: the way it had is gone. */
    if (tic > 0 && (fabs(px - ex.lastx) > 160 || fabs(py - ex.lasty) > 160)) {
        ex.need_replan = true;
        b->wp++;
    }
    if (ex.has_goal && ex.goal.kind == G_WALK && crossed_line(&lines[ex.goal.line], ex.lastx, ex.lasty, px, py))
        ex.crossed = true;
    ex.lastx = px;
    ex.lasty = py;

    /* A goal it was going for can go: a pickup taken by something else, a switch thrown. */
    if (ex.has_goal) {
        const goal_t *g = &ex.goal;
        bool gone = false;
        if (g->kind == G_PICK) {
            bool alive = false;
            for (const mobj_t *m = mobjs; m; m = m->next)
                if (m == g->m && (m->flags & MF_SPECIAL)) {
                    alive = true;
                    break;
                }
            gone = !alive || !want_pick(g->m);
            if (alive && !gone && hypot(g->x - px, g->y - py) < 20 && ++ex.use_tics > 10)
                goal_done(tic, false); /* stood on it and it didn't go into the pack */
        } else if (g->kind == G_SWITCH && lines[g->line].switchtics != 0) {
            goal_done(tic, true);
            return;
        } else if (g->kind == G_WALK) {
            const line_t *ld = &lines[g->line];
            if (ld->switchtics != 0 || ex.crossed) {
                goal_done(tic, true);
                return;
            }
        }
        if (gone) {
            ex.has_goal = false;
            ex.need_replan = true;
        }
    }
    if (!ex.has_goal && tic < ex.wait_until && !ex.need_replan)
        return;
    if (ex.need_replan || !ex.has_goal || tic >= ex.replan_at)
        plan(tic);
    if (ex.giveup || !ex.has_goal) {
        b->check_tics = 0;
        return;
    }
    const goal_t *g = &ex.goal;

    /* Aim: along the path, or at the goal itself once the path is walked. */
    double tx = g->x, ty = g->y;
    if (g->kind == G_WALK && (ex.lat[g->line] & 1)) {
        tx = g->x2;
        ty = g->y2;
    }
    double gd = hypot(tx - px, ty - py);
    if (g->kind == G_BOSS) {
        const mobj_t *boss = find_boss();
        if (!boss) {
            goal_done(tic, true);
            return;
        }
        tx = boss->x / 65536.0;
        ty = boss->y / 65536.0;
        gd = hypot(tx - px, ty - py);
    }
    while (ex.pi < ex.pn - 1 && hypot(ex.px[ex.pi] - px, ex.py[ex.pi] - py) < 24)
        ex.pi++;
    bool on_path = ex.pi < ex.pn;
    if (on_path) {
        tx = ex.px[ex.pi];
        ty = ex.py[ex.pi];
        if (ex.pi == ex.pn - 1 && !ex.hop && hypot(tx - px, ty - py) < 14)
            on_path = false;
    }
    double d = hypot(tx - px, ty - py);

    /* Progress: every half second, did it get anywhere? And is it getting nearer the goal? */
    if (++b->check_tics >= 18) {
        int moved = abs((int)px - b->pxl) + abs((int)py - b->pyl);
        b->pxl = (int)px;
        b->pyl = (int)py;
        b->check_tics = 0;
        bool at_goal = (g->kind == G_EXIT && gd < 30) || (g->kind == G_SWITCH && gd < 24 && (hypot(px - g->ax, py - g->ay) < 56 || gd < 5));
        if (moved < 14 && !at_goal && trace && b->stuck == 2) {
            bot_log(trace_path, "  path (goal %s %d,%d):", goal_names[g->kind], (int)g->x, (int)g->y);
            for (int k = 0; k < ex.pn; k++) {
                const sector_t *ps = point_in_subsector((fixed_t)(ex.px[k] * 65536.0), (fixed_t)(ex.py[k] * 65536.0))->sector;
                bot_log(trace_path, " [%d,%d s%d f%d c%d t%d tag%d]", (int)ex.px[k], (int)ex.py[k], (int)(ps - sectors), ps->floorheight >> 16,
                        ps->ceilingheight >> 16, ps->type, ps->tag);
            }
            bot_log(trace_path, "\n");
            double dx = tx - px, dy = ty - py, l = hypot(dx, dy);
            for (int dd = 4; dd <= 64 && l > 0; dd += 4) {
                fixed_t qx = (fixed_t)((px + dx / l * dd) * 65536.0), qy = (fixed_t)((py + dy / l * dd) * 65536.0);
                if (!p_check_position(CONPLAYER->mo, qx, qy)) {
                    bot_log(trace_path, "  blocked at %d toward %d,%d from %d,%d z=%d: floor %d ceil %d; nav says %d\n", dd, (int)tx,
                            (int)ty, (int)px, (int)py, CONPLAYER->mo->z >> 16, tmfloorz >> 16, tmceilingz >> 16,
                            (int)nav_cell_ok(px + dx / l * dd, py + dy / l * dd));
                    for (const mobj_t *m = mobjs; m; m = m->next)
                        if (m != CONPLAYER->mo && abs(m->x - qx) < (m->radius + CONPLAYER->mo->radius) && abs(m->y - qy) < (m->radius + CONPLAYER->mo->radius))
                            bot_log(trace_path, "    thing %s flags %x hp %d\n", m->info ? m->info->name : "?", m->flags, m->health);
                    fixed_t box[4] = { qy + CONPLAYER->mo->radius, qy - CONPLAYER->mo->radius, qx - CONPLAYER->mo->radius, qx + CONPLAYER->mo->radius };
                    lineiter_t li;
                    lineiter_box(&li, box[BOXLEFT], box[BOXBOTTOM], box[BOXRIGHT], box[BOXTOP]);
                    for (line_t *ld; (ld = lineiter_next(&li));)
                        if (!(box[BOXRIGHT] <= ld->bbox[BOXLEFT] || box[BOXLEFT] >= ld->bbox[BOXRIGHT] || box[BOXTOP] <= ld->bbox[BOXBOTTOM] ||
                              box[BOXBOTTOM] >= ld->bbox[BOXTOP]) && box_on_line_side(box, ld) == -1)
                            bot_log(trace_path, "    line %d flags %x %s special %d (%d,%d)-(%d,%d)%s\n", (int)(ld - lines), ld->flags,
                                    ld->backsector ? "2s" : "1s", ld->special, ld->v1->x >> 16, ld->v1->y >> 16, ld->v2->x >> 16,
                                    ld->v2->y >> 16, ld->backsector ? "" : " SOLID");
                    break;
                }
            }
        }
        if (moved < 14 && !at_goal)
            b->stuck++;
        else if (moved >= 14)
            b->stuck = 0;
        if (b->stuck >= 3 && b->unstick_tics == 0) {
            b->unstick_tics = 18 + (int)(rnd() % 20);
            b->unstick_side = (rnd() & 1) ? 40 : -40;
            b->unstick_turn = (int)(rnd() % 3) - 1;
        }
        if (b->stuck >= 6 && !at_goal) { /* this way isn't open: take that spot off the map for a while */
            double ang = CONPLAYER->mo->angle * (2 * PB_PI / 4294967296.0);
            nav_penalize(px + cos(ang) * 24, py + sin(ang) * 24, 22, tic + 1200);
            ex.nav_fails++;
            ex.goal_fails++;
            b->stuck = 0;
            ex.need_replan = true;
            if (ex.goal_fails >= 3) {
                ex.goal_fails = 0;
                goal_done(tic, false);
            }
        }
        if (gd < ex.goal_best - 12) {
            ex.goal_best = gd;
            ex.goal_gain_tic = tic;
        } else if (tic - ex.goal_gain_tic > 700) { /* 40 seconds and no nearer: not this one */
            ex.goal_gain_tic = tic;
            goal_done(tic, false);
            return;
        }
    }

    int diff = turn_to(cmd, angle_to_xy(tx, ty));
    if (b->unstick_tics > 0) {
        b->unstick_tics--;
        cmd->side = b->unstick_side;
        cmd->forward = b->unstick_turn == 0 ? 50 : -30;
        cmd->turn = b->unstick_turn * 700;
        if (b->unstick_tics % 5 == 0)
            cmd->use = true;
        return;
    }

    /* At a switch or the exit: face it and use it. */
    if ((g->kind == G_SWITCH || g->kind == G_EXIT) && gd < (g->kind == G_EXIT ? 22 : 24) &&
        (g->kind != G_SWITCH || hypot(px - g->ax, py - g->ay) < 56 || gd < 5)) { /* (a use reaches 64) */
        double ax = g->kind == G_EXIT ? g->ax : g->ax, ay = g->kind == G_EXIT ? g->ay : g->ay;
        turn_to(cmd, angle_to_xy(ax, ay));
        cmd->forward = 0;
        ex.use_tics++;
        if (ex.use_tics % 4 == 1 && abs(angle_diff(angle_to_xy(ax, ay))) < DEG(12))
            cmd->use = true;
        if (g->kind == G_SWITCH && ex.use_tics > 14 && ex.use_tics < 20)
            cmd->attack = CONPLAYER->stats.readyweapon == WP_PISTOL || CONPLAYER->stats.readyweapon == WP_SMG;
        if (ex.use_tics > 50) {
            if (g->kind == G_SWITCH)
                ex.lat[g->line]++;
            ex.use_tics = 0;
            if (g->kind == G_SWITCH && ex.lat[g->line] >= 3)
                goal_done(tic, false);
            else if (g->kind == G_EXIT) {
                ex.goal_fails++;
                ex.need_replan = true;
                if (ex.goal_fails >= 5) {
                    ex.goal_fails = 0;
                    ban(g->key, tic, 1500);
                    ex.has_goal = false;
                }
            }
        }
        return;
    }
    if (g->kind == G_WALK && !on_path && gd < 14 && !ex.crossed) { /* it got there without crossing: from the other side */
        ex.lat[g->line]++;
        ex.lat[g->line] ^= 1;
        if (ex.lat[g->line] > 6)
            goal_done(tic, false);
        else
            ex.need_replan = true;
        return;
    }
    if ((g->kind == G_PICK || g->kind == G_WALK) && gd < 12 && !on_path) {
        if (g->kind == G_WALK && ex.crossed)
            goal_done(tic, true);
        else if (g->kind == G_PICK && !ex.need_replan && ++ex.use_tics > 30)
            goal_done(tic, false);
    }

    cmd->forward = abs(diff) > DEG(70) ? 0 : 50;
    if (abs(diff) > DEG(25))
        cmd->forward = 15;
    (void)d;
    /* A door in the way: use it (a lift, too). */
    if (++b->use_pulse >= 8) {
        b->use_pulse = 0;
        double ang = CONPLAYER->mo->angle * (2 * PB_PI / 4294967296.0);
        const sector_t *ahead = point_in_subsector((fixed_t)((px + cos(ang) * 44) * 65536.0), (fixed_t)((py + sin(ang) * 44) * 65536.0))->sector;
        if ((ahead->type == SECTOR_DOOR || ahead->type == SECTOR_LIFT) && !(ahead->flags & SF_REMOTE))
            cmd->use = true;
        else if (abs((int)px - b->px) + abs((int)py - b->py) < 6)
            cmd->use = true;
        b->px = (int)px;
        b->py = (int)py;
    }
}

static void explore_begin(int n)
{
    (void)n;
    free(ex.lstate);
    free(ex.lat);
    memset(&ex, 0, sizeof ex);
    ex.lstate = calloc((size_t)numlines, 1);
    ex.lat = calloc((size_t)numlines, 1);
    for (const mobj_t *m = mobjs; m; m = m->next)
        if ((m->flags & MF_SPECIAL) && m->info && m->info->pickup != PICKUP_NONE)
            ex.pickups0++;
    for (int i = 0; i < numlines; i++) {
        if (LINE_IS_SWITCH(&lines[i]))
            ex.switches0++;
        else if (lines[i].special == SPECIAL_WALK)
            ex.walks0++;
    }
    for (int i = 0; i < numsectors; i++)
        ex.secrets0 += (sectors[i].flags & SF_SECRET) != 0;
    ex.need_replan = true;
    ex.lastx = CONPLAYER->mo->x / 65536.0;
    ex.lasty = CONPLAYER->mo->y / 65536.0;
    nav_init();
    nav_tick(0);
}


/* --- a level ----------------------------------------------------------------------------- */

typedef enum { OUT_EXIT, OUT_DEAD, OUT_TIME, OUT_LOAD } outcome_t;
static const char *outcome_names[] = { "EXIT", "DEAD", "TIMEOUT", "LOADFAIL" };

typedef struct {
    outcome_t outcome;
    int tics;
    int kills, total_kills;
    int health, armor;
    int wps_done, wps;
    const char *reason;
} result_t;

static bool explore_mode;

/* What a try covered, and what it did not get to. */
static void explore_end(const char *path, int n, int try, const result_t *r)
{
    int pick_left = 0, sw_done = 0, walk_done = 0, secrets = 0;
    for (const mobj_t *m = mobjs; m; m = m->next)
        if ((m->flags & MF_SPECIAL) && m->info && m->info->pickup != PICKUP_NONE)
            pick_left++;
    for (int i = 0; i < numlines; i++) {
        if (LINE_IS_SWITCH(&lines[i]) && lines[i].switchtics != 0)
            sw_done++;
        else if (lines[i].special == SPECIAL_WALK && lines[i].switchtics != 0)
            walk_done++;
    }
    for (int i = 0; i < numsectors; i++)
        secrets += (sectors[i].flags & SF_SECRET) && (sectors[i].flags & SF_FOUND);
    bot_log(path, "C level=%d try=%d pickups=%d/%d switches=%d/%d triggers=%d/%d secrets=%d/%d replans=%d nav_fails=%d reason=%s at=%d,%d\n",
            n, try, ex.pickups0 - pick_left, ex.pickups0, sw_done, ex.switches0, walk_done, ex.walks0, secrets, ex.secrets0,
            ex.replans, ex.nav_fails, r->reason ? r->reason : "-", CONPLAYER->mo->x >> 16, CONPLAYER->mo->y >> 16);
    if (r->outcome == OUT_DEAD)
        bot_log(path, "D level=%d try=%d x=%d y=%d secs=%d killer=%s\n", n, try, CONPLAYER->mo->x >> 16, CONPLAYER->mo->y >> 16,
                r->tics / 35, last_by);
    for (int k = 0; k < nheat; k++)
        if (heat[k].dmg >= 4)
            bot_log(path, "H level=%d try=%d bx=%d by=%d dmg=%ld\n", n, try, heat[k].bx, heat[k].by, heat[k].dmg);
    if (r->outcome == OUT_EXIT)
        return;
    /* What was left: reachable from where it ended, or not. */
    nav_flood(CONPLAYER->mo->x / 65536.0, CONPLAYER->mo->y / 65536.0, 0xffffffffu, false);
    if (getenv("FJ_BOT_PGMEND"))
        nav_dump_pgm(getenv("FJ_BOT_PGMEND"));
    if (getenv("FJ_BOT_FRONTIER"))
        nav_frontier(path);
    if (getenv("FJ_BOT_BLOCK")) /* "x,y;x,y": the first shut place on the way to each */
        for (const char *q = getenv("FJ_BOT_BLOCK"); *q;) {
            double bx, by;
            if (sscanf(q, "%lf,%lf", &bx, &by) != 2)
                break;
            nav_block_report(CONPLAYER->mo->x / 65536.0, CONPLAYER->mo->y / 65536.0, bx, by, path, true);
            while (*q && *q != ';')
                q++;
            if (*q == ';')
                q++;
        }
    if (getenv("FJ_BOT_DUMPEND")) {
        uint8_t *t = malloc((size_t)numsectors);
        nav_touched(t, numsectors);
        for (int s = 0; s < numsectors; s++)
            bot_log(path, "E level=%d sector=%d touched=%d f=%d c=%d\n", n, s, t[s], sectors[s].floorheight >> 16, sectors[s].ceilingheight >> 16);
        free(t);
        bot_log(path, "E player at %d,%d\n", CONPLAYER->mo->x >> 16, CONPLAYER->mo->y >> 16);
        if (getenv("FJ_BOT_DBGSEC"))
            for (const char *q = getenv("FJ_BOT_DBGSEC"); *q;) {
                nav_debug_sector(atoi(q), path);
                while (*q && *q != ',')
                    q++;
                if (*q == ',')
                    q++;
            }
    }
    int shown = 0;
    for (int pass = 0; pass < 2; pass++)
    for (const mobj_t *m = mobjs; m && shown < 60; m = m->next) {
        if (!(m->flags & MF_SPECIAL) || !m->info || m->info->pickup == PICKUP_NONE)
            continue;
        int card_;
        if (is_card(m, &card_) != (pass == 0))
            continue;
        unsigned c;
        bool reach = nav_reach(m->x / 65536.0, m->y / 65536.0, 14, &c, NULL);
        bool nd = want_pick(m);
        if (!nd && !ghost)
            continue; /* it wasn't needed */
        bot_log(path, "U level=%d try=%d kind=pickup what=%s x=%d y=%d why=%s\n", n, try, m->info->name, m->x >> 16, m->y >> 16,
                reach ? "left" : "unreachable");
        if (!reach && pass == 0 && getenv("FJ_BOT_BLOCKALL"))
            nav_block_report(CONPLAYER->mo->x / 65536.0, CONPLAYER->mo->y / 65536.0, m->x / 65536.0, m->y / 65536.0, path, true);
        shown++;
    }
    shown = 0;
    for (int i = 0; i < numlines && shown < 40; i++) {
        const line_t *ld = &lines[i];
        if (!LINE_IS_SWITCH(ld) || ld->switchtics != 0 || closing_action(ld->action))
            continue;
        goal_t g = { 0 };
        bool reach = switch_spot(ld, &g);
        bot_log(path, "U level=%d try=%d kind=switch what=action%d x=%d y=%d why=%s\n", n, try, ld->action & ~ACT_FAST,
                (ld->v1->x + ld->v2->x) >> 17, (ld->v1->y + ld->v2->y) >> 17,
                ex.lstate[i] == 2 ? "failed" : reach ? "left" : "unreachable");
        if (!reach && getenv("FJ_BOT_BLOCKALL") && shown < 12) {
            double mx, my, nx, ny;
            front_normal(ld, &nx, &ny);
            line_mid(ld, &mx, &my);
            nav_block_report(CONPLAYER->mo->x / 65536.0, CONPLAYER->mo->y / 65536.0, mx + nx * 30, my + ny * 30, path, true);
        }
        shown++;
    }
}


/* The flood-fill check: from the start with nothing, take every keycard that can be got to, set off
   every switch, button and trigger that can be got to (so what they move counts as open from then
   on), flood again, and go on until nothing new. What is still out of reach at the end can't be got
   to by any order of play (it assumes every trigger only ever opens things, and that a line that is
   shot can be shot from anywhere in 400 units that can be walked to). One Z line for each thing
   left, and a summary. */
static const char *pickup_class(const mobj_t *m)
{
    switch (m->info->pickup) {
    case PICKUP_REDCARD: case PICKUP_YELLOWCARD: case PICKUP_BLUECARD: return "key";
    case PICKUP_SHOTGUN: case PICKUP_SMG: case PICKUP_PLASMAGUN: case PICKUP_LAUNCHER: return "weapon";
    case PICKUP_BULLETS: case PICKUP_SHELLS: case PICKUP_GRENADES: case PICKUP_PLASMA: return "ammo";
    case PICKUP_HEALTH: case PICKUP_LIFEFORCE: return "health";
    case PICKUP_ARMOR: return "armor";
    case PICKUP_TREASURE: return "treasure";
    default: return "powerup";
    }
}

static void closure_check(const char *path, int n, int margin)
{
    double sx = CONPLAYER->mo->x / 65536.0, sy = CONPLAYER->mo->y / 65536.0;
    bool had[NUMCARDS];
    for (int c = 0; c < NUMCARDS; c++) {
        had[c] = CONPLAYER->cards[c];
        CONPLAYER->cards[c] = false;
    }
    nav_set_margin(margin);
    nav_set_thrown(-1, false);
    nav_set_breakables_open(true); /* (a wall that can be blown up is assumed blown up) */
    /* monsters can be killed: they don't stand in the way of where the player could stand */
    enum { MAXM = 1024 };
    static mobj_t *solid_mons[MAXM];
    int nsm = 0;
    for (mobj_t *m = mobjs; m && nsm < MAXM; m = m->next)
        if (is_monster(m) && (m->flags & MF_SOLID)) {
            m->flags &= ~MF_SOLID;
            solid_mons[nsm++] = m;
        }
    static uint8_t line_done[8192];
    int nl = numlines < 8192 ? numlines : 8192;
    memset(line_done, 0, sizeof line_done);
    int iter = 0, shot = 0;
    for (bool changed = true; changed && iter < 80; iter++) {
        changed = false;
        nav_flood(sx, sy, 0xffffffffu, false);
        for (const mobj_t *m = mobjs; m; m = m->next) {
            int card;
            if ((m->flags & MF_SPECIAL) && m->info && is_card(m, &card) && !CONPLAYER->cards[card] &&
                nav_reach(m->x / 65536.0, m->y / 65536.0, 36, NULL, NULL)) {
                CONPLAYER->cards[card] = true;
                changed = true;
            }
        }
        for (int i = 0; i < nl; i++) {
            const line_t *ld = &lines[i];
            if (line_done[i] || !ld->tag || closing_action(ld->action))
                continue;
            goal_t g = { 0 };
            bool got = false;
            if (LINE_IS_SWITCH(ld))
                got = switch_spot(ld, &g);
            else if (ld->special == SPECIAL_WALK || ld->special == SPECIAL_REWALK)
                got = trigger_spot(ld, &g);
            else if (ld->special == SPECIAL_SHOOT) {
                double nx, ny, mx, my;
                front_normal(ld, &nx, &ny);
                line_mid(ld, &mx, &my);
                for (int d = 40; d <= 400 && !got; d += 120)
                    got = nav_reach(mx + nx * d, my + ny * d, 6, NULL, NULL);
                shot += got;
            } else
                continue;
            if (got) {
                line_done[i] = 1;
                if (!nav_is_thrown(ld->tag)) {
                    nav_set_thrown(ld->tag, true);
                    changed = true;
                }
            }
        }
    }
    nav_flood(sx, sy, 0xffffffffu, false);
    struct { int total, left; } cls[8] = { { 0 } };
    static const char *names[8] = { "key", "weapon", "ammo", "health", "armor", "treasure", "powerup", "switch" };
    int shown = 0;
    for (const mobj_t *m = mobjs; m; m = m->next) {
        if (!(m->flags & MF_SPECIAL) || !m->info || m->info->pickup == PICKUP_NONE)
            continue;
        const char *cl = pickup_class(m);
        int ci = 0;
        while (strcmp(names[ci], cl))
            ci++;
        cls[ci].total++;
        if (!nav_reach(m->x / 65536.0, m->y / 65536.0, 36, NULL, NULL)) {
            cls[ci].left++;
            if (shown++ < 400)
                bot_log(path, "Z level=%d kind=%s what=%s x=%d y=%d%s\n", n, cl, m->info->name, m->x >> 16, m->y >> 16, margin ? " squeeze" : "");
            if (!margin && (!strcmp(cl, "key") || !strcmp(cl, "weapon") || getenv("FJ_BOT_EXPLAIN_ALL")) && getenv("FJ_BOT_EXPLAIN") && shown < 400)
                nav_block_report(sx, sy, m->x / 65536.0, m->y / 65536.0, path, true);
        }
    }
    for (int i = 0; i < nl; i++) {
        const line_t *ld = &lines[i];
        if (!LINE_IS_SWITCH(ld) || closing_action(ld->action))
            continue;
        cls[7].total++;
        goal_t g = { 0 };
        if (!ld->tag ? false : line_done[i])
            continue;
        if (!ld->tag && switch_spot(ld, &g))
            continue;
        cls[7].left++;
        bot_log(path, "Z level=%d kind=switch what=action%d x=%d y=%d%s\n", n, ld->action & ~ACT_FAST, (ld->v1->x + ld->v2->x) >> 17,
                (ld->v1->y + ld->v2->y) >> 17, margin ? " squeeze" : "");
        if (!margin && getenv("FJ_BOT_EXPLAIN_SWITCHES")) {
            double mx, my, nx, ny;
            front_normal(ld, &nx, &ny);
            line_mid(ld, &mx, &my);
            bot_log(path, "Z   (tag %d) ", ld->tag);
            nav_block_report(sx, sy, mx + nx * 30, my + ny * 30, path, true);
        }
    }
    const mobj_t *e = find_exit();
    const mobj_t *boss = find_boss();
    unsigned c;
    bool fin = e ? nav_reach(e->x / 65536.0, e->y / 65536.0, 72, &c, NULL)
                 : boss ? nav_reach(boss->x / 65536.0, boss->y / 65536.0, 200, &c, NULL) : false;
    if (!fin && !margin && getenv("FJ_BOT_EXPLAIN")) {
        const mobj_t *tg = e ? e : boss;
        for (int k = 0; k < 8 && tg; k++)
            if (nav_block_report(sx, sy, tg->x / 65536.0 + cos(k * PB_PI / 4) * 44, tg->y / 65536.0 + sin(k * PB_PI / 4) * 44, path, false))
                break;
    }
    char *probe_buf = NULL;
    if (!margin && getenv("FJ_BOT_PROBE_CLOSURE")) { /* "x,y;x,y" (or @file): can the player get there once everything possible has been done? */
        const char *src = getenv("FJ_BOT_PROBE_CLOSURE");
        if (*src == '@') {
            FILE *pf = fopen(src + 1, "rb");
            if (pf) {
                probe_buf = calloc(1, 4 << 20);
                size_t got = fread(probe_buf, 1, (4 << 20) - 1, pf);
                probe_buf[got] = 0;
                fclose(pf);
                src = probe_buf;
            } else
                src = "";
        }
        for (const char *q = src; *q;) {
            double bx, by;
            if (sscanf(q, "%lf,%lf", &bx, &by) != 2)
                break;
            bot_log(path, "Z level=%d probe %d,%d %s\n", n, (int)bx, (int)by, nav_reach(bx, by, 14, NULL, NULL) ? "reachable" : "NOT reachable");
            while (*q && *q != ';')
                q++;
            if (*q == ';')
                q++;
        }
        free(probe_buf);
    }
    int tags = 0;
    for (int t = 1; t < 4096; t++)
        tags += nav_is_thrown(t);
    char keys[8] = "";
    if (CONPLAYER->cards[CARD_RED]) strcat(keys, "r");
    if (CONPLAYER->cards[CARD_YELLOW]) strcat(keys, "y");
    if (CONPLAYER->cards[CARD_BLUE]) strcat(keys, "b");
    bot_log(path, "Z level=%d summary %s=%s mode=%s rounds=%d keys=%s tags=%d shot=%d", n, e ? "exit" : "boss", fin ? "ok" : "NO",
            margin ? "squeeze" : "strict", iter, keys[0] ? keys : "-", tags, shot);
    for (int k = 0; k < 8; k++)
        bot_log(path, " %s=%d/%d", names[k], cls[k].total - cls[k].left, cls[k].total);
    bot_log(path, "\n");
    for (int k = 0; k < NUMCARDS; k++)
        CONPLAYER->cards[k] = had[k];
    nav_set_thrown(-1, false);
    nav_set_breakables_open(false);
    nav_set_margin(0);
    for (int k = 0; k < nsm; k++)
        solid_mons[k]->flags |= MF_SOLID;
}

/* Before any play, with every door open and every switch thrown: what the player's own box can
   get to, and what only just fits (a margin of 3 units either side takes it off the map). */
static void static_coverage(const char *path, int n)
{
    double sx = CONPLAYER->mo->x / 65536.0, sy = CONPLAYER->mo->y / 65536.0;
    enum { MAXI = 800 };
    static struct {
        double x, y;
        char kind[10];
        char name[24];
        bool ok0;
        bool ok3;
    } item[MAXI];
    int ni = 0;
    for (const mobj_t *m = mobjs; m && ni < MAXI; m = m->next) {
        if (((m->flags & MF_SPECIAL) && m->info && m->info->pickup != PICKUP_NONE) || (m->flags & MF_EXIT) ||
            (is_monster(m) && m->info->monster->boss)) {
            const char *k = (m->flags & MF_EXIT) ? "exit" : (m->flags & MF_SPECIAL) ? "pickup" : "boss";
            snprintf(item[ni].kind, sizeof item[ni].kind, "%s", k);
            snprintf(item[ni].name, sizeof item[ni].name, "%s", m->info->name);
            item[ni].x = m->x / 65536.0;
            item[ni].y = m->y / 65536.0;
            ni++;
        }
    }
    for (int i = 0; i < numlines && ni < MAXI; i++)
        if (LINE_IS_SWITCH(&lines[i])) {
            double mx, my, nx, ny;
            line_mid(&lines[i], &mx, &my);
            front_normal(&lines[i], &nx, &ny);
            snprintf(item[ni].kind, sizeof item[ni].kind, "switch");
            snprintf(item[ni].name, sizeof item[ni].name, "action%d", lines[i].action & ~ACT_FAST);
            item[ni].x = mx + nx * 30;
            item[ni].y = my + ny * 30;
            ni++;
        }
    for (int pass = 0; pass < 2; pass++) {
        nav_set_margin(pass ? 3 : (getenv("FJ_BOT_MARGIN") ? atoi(getenv("FJ_BOT_MARGIN")) : 0));
        nav_flood(sx, sy, 0xffffffffu, true);
        for (int i = 0; i < ni; i++) {
            bool exitish = item[i].kind[0] == 'e' || item[i].kind[0] == 'b';
            bool ok = nav_reach(item[i].x, item[i].y, exitish ? 72 : item[i].kind[0] == 's' ? 14 : 14, NULL, NULL);
            if (pass)
                item[i].ok3 = ok;
            else
                item[i].ok0 = ok;
        }
    }
    if (getenv("FJ_BOT_PGM")) {
        nav_set_margin(0);
        nav_flood(sx, sy, 0xffffffffu, true);
        for (int s = 0; s < numsectors; s++) { /* (look at every cell of every room) */
        }
        nav_dump_pgm(getenv("FJ_BOT_PGM"));
    }
    if (getenv("FJ_BOT_CHOKE")) { /* the narrowest place on the way to the exit */
        const mobj_t *e = find_exit();
        int cell = -1, found = 99;
        for (int m = 0; m >= -16 && e; m--) {
            nav_set_margin(m);
            nav_flood(sx, sy, 0xffffffffu, true);
            if (nav_reach(e->x / 65536.0, e->y / 65536.0, 72, NULL, &cell)) {
                found = m;
                break;
            }
        }
        if (found == 99) {
            bot_log(path, "K level=%d exit not reachable even with a 16 unit box\n", n);
        } else {
            double cx[200], cy[200];
            int k = nav_choke_points(cell, 0, cx, cy, 200);
            bot_log(path, "K level=%d the exit is reachable with a box %d wider than the real one; %d cells on the way don't fit the real box\n", n, found, k);
            for (int i = 0; i < k && i < 12; i++)
                bot_log(path, "K   %d,%d\n", (int)cx[i], (int)cy[i]);
        }
        if (found != 99 && found < 0) {
            nav_set_margin(found);
            nav_flood(sx, sy, 0xffffffffu, true);
            nav_snapshot();
            nav_set_margin(0);
            nav_flood(sx, sy, 0xffffffffu, true);
            nav_gap_report(path);
        }
        nav_set_margin(0);
        if (getenv("FJ_BOT_FRONTIER")) {
            nav_flood(sx, sy, 0xffffffffu, true);
            nav_frontier(path);
        }
    }
    if (getenv("FJ_BOT_SEG")) { /* "x0,y0,x1,y1": what lines cross it */
        double a0, b0, a1, b1;
        if (sscanf(getenv("FJ_BOT_SEG"), "%lf,%lf,%lf,%lf", &a0, &b0, &a1, &b1) == 4) {
            lineiter_t it;
            lineiter_segment(&it, (fixed_t)(a0 * 65536), (fixed_t)(b0 * 65536), (fixed_t)(a1 * 65536), (fixed_t)(b1 * 65536));
            for (const line_t *ld; (ld = lineiter_next(&it));) {
                opening_t o = ld->backsector ? line_opening(ld) : (opening_t){ 0, 0, 0, 0 };
                bot_log(path, "  seg line %d (%d,%d)-(%d,%d) %s flags %x special %d range %d\n", (int)(ld - lines), ld->v1->x >> 16,
                        ld->v1->y >> 16, ld->v2->x >> 16, ld->v2->y >> 16, ld->backsector ? "2s" : "1s", ld->flags, ld->special, o.range >> 16);
            }
        }
    }
    if (getenv("FJ_BOT_PROBE")) /* "x,y;x,y": does the engine let the player stand there? */
        for (const char *q = getenv("FJ_BOT_PROBE"); *q;) {
            double bx, by;
            if (sscanf(q, "%lf,%lf", &bx, &by) != 2)
                break;
            bool ok = p_check_position(CONPLAYER->mo, (fixed_t)(bx * 65536.0), (fixed_t)(by * 65536.0));
            bot_log(path, "P %d,%d %s\n", (int)bx, (int)by, ok ? "fits" : "blocked");
            while (*q && *q != ';')
                q++;
            if (*q == ';')
                q++;
        }
    if (getenv("FJ_BOT_WHY")) /* "x,y;x,y" */
        for (const char *q = getenv("FJ_BOT_WHY"); *q;) {
            double wx, wy;
            if (sscanf(q, "%lf,%lf", &wx, &wy) != 2)
                break;
            nav_why(wx, wy, path);
            while (*q && *q != ';')
                q++;
            if (*q == ';')
                q++;
        }
    if (getenv("FJ_BOT_DUMPSEC")) {
        nav_set_margin(0);
        nav_flood(sx, sy, 0xffffffffu, true);
        uint8_t *t = malloc((size_t)numsectors);
        nav_touched(t, numsectors);
        for (int s = 0; s < numsectors; s++) {
            const sector_t *sc = &sectors[s];
            bot_log(path, "T level=%d sector=%d touched=%d f=%d c=%d type=%d flags=%x tag=%d alt=%d base=%d\n", n, s, t[s],
                    sc->floorheight >> 16, sc->ceilingheight >> 16, sc->type, sc->flags, sc->tag, sc->altheight >> 16, sc->baseheight >> 16);
            if (sc->tag)
                for (int i = 0; i < numlines; i++)
                    if (lines[i].tag == sc->tag && lines[i].special)
                        bot_log(path, "  line %d special %d action %d lock %d (%d,%d)-(%d,%d)\n", i, lines[i].special, lines[i].action,
                                lines[i].lock, lines[i].v1->x >> 16, lines[i].v1->y >> 16, lines[i].v2->x >> 16, lines[i].v2->y >> 16);
        }
        free(t);
        if (getenv("FJ_BOT_DBGSEC"))
            for (const char *q = getenv("FJ_BOT_DBGSEC"); *q;) {
                nav_debug_sector(atoi(q), path);
                while (*q && *q != ',')
                    q++;
                if (*q == ',')
                    q++;
            }
    }
    nav_set_margin(0);
    int bad = 0, tight = 0;
    for (int i = 0; i < ni; i++) {
        if (item[i].ok0 && item[i].ok3)
            continue;
        bad += !item[i].ok0;
        tight += item[i].ok0 && !item[i].ok3;
        bot_log(path, "S level=%d kind=%s what=%s x=%d y=%d status=%s\n", n, item[i].kind, item[i].name, (int)item[i].x,
                (int)item[i].y, item[i].ok0 ? "tight" : "unreachable");
    }
    bot_log(path, "S level=%d summary items=%d unreachable=%d tight=%d settled=%d\n", n, ni, bad, tight, nav_settled());
}

static result_t play_level(int n, int try_no, const player_stats_t *entry, unsigned seed, int maxtics, player_stats_t *out)
{
    result_t res = { 0 };
    char map[32];
    snprintf(map, sizeof map, "maps/level%02d.map", n);
    /* FJ_BOT_COMPANIONS=N: co-op companions (bots.h) come along, and how they keep up is logged. */
    const char *friends = getenv("FJ_BOT_COMPANIONS");
    if (friends) {
        bots_remove_all();
        memset(playeringame, 0, sizeof playeringame);
        playeringame[0] = true;
        bots_configure(atoi(friends), BOT_NORMAL);
        bots_add(4);
    }
    const char *err = p_setup_level(map, entry);
    if (err) {
        res.outcome = OUT_LOAD;
        return res;
    }
    p_set_random_seed(seed);
    rnd_state = seed * 2654435761u + 12345u;
    if (!rnd_state)
        rnd_state = 1;
    memset(&bot, 0, sizeof bot);
    memset(&tally, 0, sizeof tally);
    nheat = 0;
    last_by[0] = 0;
    if (explore_mode) {
        if (getenv("FJ_BOT_ALLKEYS")) /* (to tell a lock that can't be opened from a way that can't be found) */
            for (int k = 0; k < 8; k++)
                if (k < (int)(sizeof CONPLAYER->cards / sizeof *CONPLAYER->cards) && (atoi(getenv("FJ_BOT_ALLKEYS")) & (1 << k)))
                    CONPLAYER->cards[k] = true;
        explore_begin(n);
        if (getenv("FJ_BOT_STATIC") && try_no == 1)
            static_coverage(trace_path, n);
        if (getenv("FJ_BOT_CLOSURE") && try_no == 1) {
            closure_check(trace_path, n, 0);
            closure_check(trace_path, n, -4); /* (what a squeeze through a gap of exactly the player's width would open) */
        }
        if (ghost)
            p_cheats |= CHEAT_GOD;
        else
            p_cheats &= ~CHEAT_GOD;
    }
    bot.route = &routes[n];
    bot.strafe_dir = 1;
    bot.pxl = CONPLAYER->mo->x >> 16;
    bot.pyl = CONPLAYER->mo->y >> 16;
    tallying = true;
    ticcmd_t cmd;
    res.outcome = OUT_TIME;
    int dead_for = 0;
    if (explore_mode && getenv("FJ_BOT_STATIC_ONLY"))
        maxtics = 1;
    for (int t = 0; t < maxtics; t++) {
        int health = CONPLAYER->stats.health, armor = CONPLAYER->stats.armor;
        int ammo[NUMAMMO];
        memcpy(ammo, CONPLAYER->stats.ammo, sizeof ammo);
        if (explore_mode)
            think_explore(&cmd, t);
        else
            think(&cmd, t);
        if (friends && t % 35 == 0 && players[1].bot && players[1].mo) {
            mobj_t *f = players[1].mo;
            bot_log(trace_path, "F level=%d sec=%d dist=%d health=%d dead=%d kills=%d sees=%d\n", n, t / 35,
                    approx_distance(f->x - CONPLAYER->mo->x, f->y - CONPLAYER->mo->y) >> 16, players[1].stats.health,
                    players[1].dead, players[1].kills, (int)p_check_sight(CONPLAYER->mo, f));
        }
        if (trace && t % trace == 0) {
            const wp_t *tw = bot.wp < bot.route->n ? &bot.route->w[bot.wp] : NULL;
            bot_log(trace_path, "  t=%d at %d,%d wp %d/%d %c %d,%d health %d stuck %d target %s\n", t, CONPLAYER->mo->x >> 16,
                    CONPLAYER->mo->y >> 16, bot.wp, bot.route->n, tw ? tw->kind : '-', tw ? tw->x : 0, tw ? tw->y : 0,
                    CONPLAYER->stats.health, bot.stuck, bot.target ? bot.target->info->name : "-");
        }
        if (explore_mode && trace && t % trace == 0)
            bot_log(trace_path, "  x t=%d at %d,%d goal %s %d,%d score %.0f path %d/%d hop %d stuck %d fails %d health %d\n", t,
                    CONPLAYER->mo->x >> 16, CONPLAYER->mo->y >> 16, ex.has_goal ? goal_names[ex.goal.kind] : "-", (int)ex.goal.x,
                    (int)ex.goal.y, ex.goal.score, ex.pi, ex.pn, ex.hop, bot.stuck, ex.nav_fails, CONPLAYER->stats.health);
        p_tick_one(&cmd);
        res.tics = t + 1;
        if (CONPLAYER->stats.health > health)
            tally.healed += CONPLAYER->stats.health - health;
        if (CONPLAYER->stats.armor > armor)
            tally.healed += 0;
        for (int a = 0; a < NUMAMMO; a++) {
            if (CONPLAYER->stats.ammo[a] < ammo[a])
                tally.spent[a] += ammo[a] - CONPLAYER->stats.ammo[a];
            else if (CONPLAYER->stats.ammo[a] > ammo[a])
                tally.found[a] += CONPLAYER->stats.ammo[a] - ammo[a];
        }
        if (level_exited) {
            res.outcome = OUT_EXIT;
            break;
        }
        if (CONPLAYER->dead && ++dead_for > 35) {
            res.outcome = OUT_DEAD;
            break;
        }
        if (explore_mode && ex.giveup) {
            res.reason = ex.reason;
            break;
        }
    }
    tallying = false;
    p_level_counts(&res.kills, &res.total_kills, &(int){ 0 }, &(int){ 0 });
    res.health = CONPLAYER->stats.health;
    res.armor = CONPLAYER->stats.armor;
    res.wps_done = bot.wp;
    res.wps = bot.route->n;
    if (explore_mode) {
        if (!res.reason && res.outcome == OUT_TIME)
            res.reason = "time";
        explore_end(trace_path, n, try_no, &res);
        p_cheats &= ~CHEAT_GOD;
        nav_shutdown();
    }
    if (out)
        *out = CONPLAYER->stats;
    p_free_level();
    r_purge_level();
    return res;
}

int playbot_run(int res, int detail, int skill, const char *routes_path, unsigned seed, int maxtics, const char *path)
{
    const char *want = getenv("FJ_BOT_PROFILE");
    if (want && atoi(want) >= 0 && atoi(want) < NUM_PROFILES)
        prof = &profiles[atoi(want)];
    ghost = prof->ghost;
    direct = prof->direct || (getenv("FJ_BOT_STYLE") && strcmp(getenv("FJ_BOT_STYLE"), "direct") == 0);
    explore_mode = strcmp(routes_path, "-") == 0;
    const char *only = getenv("FJ_BOT_LEVELS"); /* "5-9": only these */
    int first = 1, last = NUM_LEVELS;
    if (only)
        sscanf(only, "%d-%d", &first, &last);
    trace_path = path;
    if (getenv("FJ_BOT_TRACE"))
        trace = atoi(getenv("FJ_BOT_TRACE"));
    const char *tries_env = getenv("FJ_BOT_TRIES");
    int max_tries = tries_env && atoi(tries_env) > 0 ? atoi(tries_env) : 3;

    if (res >= 0 && res < NUM_RES)
        settings.resolution = res;
    if (detail >= 0 && detail < DETAIL_COUNT)
        settings.detail = detail;
    r_set_detail(settings.detail);
    settings.show_fps = false;
    settings.music_volume = 0;
    settings.sound_on = false;
    game_update(); /* sets up the screen */
    p_skill = skill >= 0 && skill < NUM_SKILLS ? skill : SKILL_NORMAL;

    if (!explore_mode && !load_routes(routes_path)) {
        bot_log(path, "playbot: FAIL can't read the routes in %s\n", routes_path);
        return 1;
    }
    bot_log(path, "playbot: start, profile %s, skill %d, seed %u, at most %d tics a try, %d tries a level\n", prof->name,
            p_skill, seed, maxtics, max_tries);

    player_stats_t entry = p_new_game_stats();
    bool fresh = true;
    long total_hurt = 0;
    int cleared = 0, gave_up = 0;
    for (int n = first; n <= last; n++) {
        if (!explore_mode && !routes[n].n) {
            bot_log(path, "level %02d: no route\n", n);
            continue;
        }
        if (n > first && !fresh) {
            /* entry was set by the level before */
        }
        bool done = false;
        for (int try = 1; try <= max_tries && !done; try++) {
            player_stats_t after;
            unsigned s = seed * 7919u + (unsigned)n * 104729u + (unsigned)try * 15485863u;
            result_t r = play_level(n, try, fresh && n == 1 ? NULL : &entry, s, maxtics, &after);
            fresh = false;
            bot_log(path, "R level=%d try=%d outcome=%s tics=%d secs=%d hurt=%ld hits=%d healed=%ld kills=%d/%d "
                          "health=%d armor=%d waypoints=%d/%d skips=%d warps=%d shots=%d entry_health=%d",
                    n, try, outcome_names[r.outcome], r.tics, r.tics / 35, tally.hurt, tally.hits, tally.healed, r.kills,
                    r.total_kills, r.health, r.armor, r.wps_done, r.wps, tally.skips, tally.warps, tally.shots,
                    entry.health);
            for (int a = 0; a < NUMAMMO; a++)
                bot_log(path, " spent_%s=%d found_%s=%d", ammo_names[a], tally.spent[a], ammo_names[a], tally.found[a]);
            bot_log(path, " by=");
            for (int i = 0; i < tally.nby; i++)
                bot_log(path, "%s%s:%ld", i ? "," : "", tally.by[i].name, tally.by[i].damage);
            bot_log(path, "\n");
            total_hurt += tally.hurt;
            if (r.outcome == OUT_EXIT) {
                entry = getenv("FJ_BOT_FRESH") ? p_new_game_stats() : after;
                entry.cheated = false;
                cleared++;
                done = true;
            } else if (r.outcome == OUT_LOAD) {
                bot_log(path, "playbot: FAIL level %d did not load\n", n);
                return 1;
            }
        }
        if (!done) { /* it couldn't: the next level starts from what this one did, as a retry would */
            gave_up++;
        }
    }
    bot_log(path, "playbot: levels cleared %d, given up %d, total damage taken %ld\n", cleared, gave_up, total_hurt);
    bot_log(path, "playbot: DONE\n");
    return 0;
}
