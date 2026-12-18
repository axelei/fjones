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

#include "game.h"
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
} profile_t;

static const profile_t profiles[] = {
    { "novice", 24, 900, 7.0, 35, 25 },
    { "average", 12, 1800, 4.0, 60, 40 },
    { "expert", 5, 3200, 2.5, 70, 40 },
};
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

static double dist_to(const mobj_t *m);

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
    static char selfname[24];
    if (source == player.mo) { /* its own blast: with what in hand, and a barrel near or not */
        int barrels = 0;
        for (const mobj_t *m = mobjs; m; m = m->next)
            if ((m->flags & MF_EXPLODES) && dist_to(m) < 200)
                barrels++;
        snprintf(selfname, sizeof selfname, "self-w%d%s", (int)player.stats.readyweapon, barrels ? "-barrel" : "");
        name = selfname;
    }
    tally.hurt += damage;
    tally.hits++;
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
    double dx = (m->x - player.mo->x) / 65536.0, dy = (m->y - player.mo->y) / 65536.0;
    return sqrt(dx * dx + dy * dy);
}

static angle_t angle_to_xy(double x, double y)
{
    double dx = x - player.mo->x / 65536.0, dy = y - player.mo->y / 65536.0;
    double a = atan2(dy, dx) / (2.0 * PB_PI);
    a -= floor(a);
    return (angle_t)(unsigned long long)(a * 4294967296.0);
}

/* How far round, signed (positive: to the left), is `want` from where the player faces. */
static int angle_diff(angle_t want)
{
    return (int)(want - player.mo->angle);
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
    return player.stats.weaponowned[w] && (wi->ammo == AM_NONE || player.stats.ammo[wi->ammo] >= wi->per_shot);
}

/* The weapon to use on `m` from `dist` away. */
static weapontype_t choose_weapon(const mobj_t *m, double dist)
{
    bool plasma_ok = dist > 120; /* its bolts burst with a splash that hurts whoever is near the burst */
    int hp = m->info->monster->health;
    bool boss = m->info->monster->boss;
    if (hp >= 150 || boss) {
        if (plasma_ok && has_ammo_for(WP_PLASMA) && player.stats.ammo[AM_PLASMA] >= 3)
            return WP_PLASMA;
        if (dist < 450 && has_ammo_for(WP_SHOTGUN))
            return WP_SHOTGUN;
        if (has_ammo_for(WP_SMG))
            return WP_SMG;
    } else if (dist < 380 && has_ammo_for(WP_SHOTGUN)) {
        return WP_SHOTGUN;
    } else if (has_ammo_for(WP_SMG) && player.stats.ammo[AM_BULLETS] > 40) {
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
    const player_stats_t *s = &player.stats;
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
    p_unset_thing_position(player.mo);
    player.mo->x = x * 65536;
    player.mo->y = y * 65536;
    p_set_thing_position(player.mo);
    player.mo->z = player.mo->subsector->sector->floorheight;
    player.mo->momx = player.mo->momy = 0;
    tally.warps++;
}

static void think(ticcmd_t *cmd, int tic)
{
    memset(cmd, 0, sizeof *cmd);
    cmd->weapon = WP_NONE;
    if (player.dead)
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
            if (d < best && p_check_sight(player.mo, m)) {
                best = d;
                target = m;
            }
        } else if ((m->flags & MF_SPECIAL) && m->info && m != b->bad_pickup && wanted(m)) {
            double d = dist_to(m);
            if (d < pbest && p_check_sight(player.mo, m)) {
                pbest = d;
                pickup = m;
            }
        }
    }
    (void)near_count;

    /* Not the grenade launcher in hand when nothing is going on: it is never fired here. */
    if (!target && player.stats.readyweapon == WP_LAUNCHER && player.pendingweapon != WP_PISTOL)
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
    int px = player.mo->x >> 16, py = player.mo->y >> 16;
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
            if (want != player.stats.readyweapon && player.pendingweapon != want)
                cmd->weapon = want;
            int diff = turn_to(cmd, angle_to_xy(target->x / 65536.0, target->y / 65536.0));
            int tol = DEG(prof->aim_deg);
            bool weapon_ready = player.stats.readyweapon == want || want == WP_MELEE;
            if (abs(diff) < tol && weapon_ready && (player.stats.readyweapon != WP_MELEE || d < 90))
                cmd->attack = true;
            /* Not with a barrel beside it: that goes up in its face. */
            for (const mobj_t *bm = mobjs; bm && cmd->attack; bm = bm->next)
                if ((bm->flags & MF_EXPLODES) && bm->health > 0 && dist_to(bm) < 170)
                    cmd->attack = false;
            if (cmd->attack)
                tally.shots++;
            if (player.stats.health < 30 && player.stats.readyweapon != WP_MELEE) { /* hurt: back away, firing */
                cmd->forward = -50;
                cmd->side = b->strafe_dir * prof->strafe;
            } else if (player.stats.readyweapon == WP_MELEE) { /* the knife: close in */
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
    if (fighting)
        return;

    /* Walk: a pickup it wants and can see (more eagerly when hurt), or the waypoint. */
    bool to_pickup = false;
    b->chasing = NULL;
    if (pickup && !fighting) {
        bool urgent = pickup->info->pickup == PICKUP_HEALTH || pickup->info->pickup == PICKUP_LIFEFORCE;
        if (!urgent || player.stats.health < prof->heal_below + 30 || dist_to(pickup) < 250) {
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
            cmd->attack = player.stats.readyweapon == WP_PISTOL || player.stats.readyweapon == WP_SMG;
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

/* --- a level ----------------------------------------------------------------------------- */

typedef enum { OUT_EXIT, OUT_DEAD, OUT_TIME, OUT_LOAD } outcome_t;
static const char *outcome_names[] = { "EXIT", "DEAD", "TIMEOUT", "LOADFAIL" };

typedef struct {
    outcome_t outcome;
    int tics;
    int kills, total_kills;
    int health, armor;
    int wps_done, wps;
} result_t;

static int trace;
static const char *trace_path;

static result_t play_level(int n, const player_stats_t *entry, unsigned seed, int maxtics, player_stats_t *out)
{
    result_t res = { 0 };
    char map[32];
    snprintf(map, sizeof map, "maps/level%02d.map", n);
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
    bot.route = &routes[n];
    bot.strafe_dir = 1;
    bot.pxl = player.mo->x >> 16;
    bot.pyl = player.mo->y >> 16;
    tallying = true;
    ticcmd_t cmd;
    res.outcome = OUT_TIME;
    int dead_for = 0;
    for (int t = 0; t < maxtics; t++) {
        int health = player.stats.health, armor = player.stats.armor;
        int ammo[NUMAMMO];
        memcpy(ammo, player.stats.ammo, sizeof ammo);
        think(&cmd, t);
        if (trace && t % trace == 0) {
            const wp_t *tw = bot.wp < bot.route->n ? &bot.route->w[bot.wp] : NULL;
            bot_log(trace_path, "  t=%d at %d,%d wp %d/%d %c %d,%d health %d stuck %d target %s\n", t, player.mo->x >> 16,
                    player.mo->y >> 16, bot.wp, bot.route->n, tw ? tw->kind : '-', tw ? tw->x : 0, tw ? tw->y : 0,
                    player.stats.health, bot.stuck, bot.target ? bot.target->info->name : "-");
        }
        p_ticker(&cmd);
        res.tics = t + 1;
        if (player.stats.health > health)
            tally.healed += player.stats.health - health;
        if (player.stats.armor > armor)
            tally.healed += 0;
        for (int a = 0; a < NUMAMMO; a++) {
            if (player.stats.ammo[a] < ammo[a])
                tally.spent[a] += ammo[a] - player.stats.ammo[a];
            else if (player.stats.ammo[a] > ammo[a])
                tally.found[a] += player.stats.ammo[a] - ammo[a];
        }
        if (level_exited) {
            res.outcome = OUT_EXIT;
            break;
        }
        if (player.dead && ++dead_for > 35) {
            res.outcome = OUT_DEAD;
            break;
        }
    }
    tallying = false;
    p_level_counts(&res.kills, &res.total_kills, &(int){ 0 }, &(int){ 0 });
    res.health = player.stats.health;
    res.armor = player.stats.armor;
    res.wps_done = bot.wp;
    res.wps = bot.route->n;
    if (out)
        *out = player.stats;
    p_free_level();
    r_purge_level();
    return res;
}

int playbot_run(int res, int detail, int skill, const char *routes_path, unsigned seed, int maxtics, const char *path)
{
    const char *want = getenv("FJ_BOT_PROFILE");
    if (want && atoi(want) >= 0 && atoi(want) < 3)
        prof = &profiles[atoi(want)];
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

    if (!load_routes(routes_path)) {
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
        if (!routes[n].n) {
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
            result_t r = play_level(n, fresh && n == 1 ? NULL : &entry, s, maxtics, &after);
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
                entry = after;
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
