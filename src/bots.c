/*
 * The computer players (see bots.h).
 */

#include "bots.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "game.h"
#include "lang.h"
#include "level.h"
#include "net_server.h"
#include "platform.h"
#include "render.h"
#include "tables.h"

#define TRAIL_LEN     64                /* points kept of where each person has been */
#define TRAIL_STEP    (48 * FRACUNIT)   /* one every so far */
#define TRAIL_JUMP    (200 * FRACUNIT)  /* further than a tic's walk: a teleporter */
#define NEAR          (96 * FRACUNIT)   /* close enough to the leader: stand */
#define PERSONAL      (56 * FRACUNIT)   /* closer than this: step out of the way */
#define LEASH         (420 * FRACUNIT)  /* further than this: following comes before fighting */
#define LOST          (1400 * FRACUNIT) /* further than this for a while: reappear */
#define SIGHT_RANGE   (1000 * FRACUNIT)
#define HEAR_RANGE    (384 * FRACUNIT)  /* a monster not yet awake is left alone beyond this */
#define NEEDED_KB     192               /* free memory to keep a bot in a level */
#define MAX_PATH      96                /* waypoints of a way kept ahead */

typedef struct {
    int reaction;    /* tics from seeing to turning to it */
    int turn;        /* the most it turns in a tic, in 1/65536 of a circle */
    int error;       /* how far off it aims, the same units */
    int refire;      /* tics it holds off after firing */
} skill_info_t;

#define DEG(d) ((int)((d) * 65536 / 360))

static const skill_info_t skills[NUM_BOT_SKILLS] = {
    { 18, DEG(6), DEG(8), 14 },
    { 10, DEG(11), DEG(4), 6 },
    { 4, DEG(20), DEG(2), 0 },
};

static const char *const names[] = { "RICO", "DUTCH", "TEX", "MAVERICK", "SLY", "BUCK", "NITRO", "HAWK",
                                     "DIESEL", "VIPER", "ACE", "BRICK", "COBRA", "DUKE", "ROCKY" };

typedef struct {
    fixed_t x, y, z; /* z: the floor they stood on */
    bool jump; /* got here by a teleporter */
} point_t;

typedef struct {
    point_t p[TRAIL_LEN];
    unsigned n; /* points ever made: the newest is p[(n - 1) % TRAIL_LEN] */
} trail_t;

typedef struct {
    int leader;
    unsigned next;       /* the leader's trail point it is heading for */
    bool direct;         /* it can walk straight to the leader */
    mobj_t *target;
    int react, hold;
    int aim_off, aim_tics;
    int strafe, strafe_tics;
    int stuck, unstick;
    fixed_t lastx, lasty;
    int check_tics, lost_tics, dead_tics;
    /* deathmatch */
    uint16_t path[MAX_PATH];
    uint8_t kind[MAX_PATH];   /* how each is got to */
    int path_len, path_at, step_tics;
    int goal_tics;
    fixed_t goal_x, goal_y;   /* what it is after, and the last bit of the way to it */
    bool has_goal;
    int avoid_from, avoid_to, avoid_tics; /* a link that did not work out */
    int wait_tics;            /* co-op: waiting at a door or a lift */
    fixed_t seen_x, seen_y;   /* where an opponent was last */
    int seen_tics;
    /* chatter */
    uint8_t say_what, say_line; /* a remark to make when say_tics runs out (say_line 0: none) */
    int say_tics, quiet_tics;
} bot_t;

/* All the bots remember and work with: only there while there are bots (memory is short). */
typedef struct {
    bot_t bot[MAXPLAYERS];
    trail_t trail[MAXPLAYERS];
    uint32_t left[MAX_ROUTE_POINTS]; /* (find_path's) */
    uint16_t next[MAX_ROUTE_POINTS];
    uint8_t by[MAX_ROUTE_POINTS];
    uint8_t said[5];                 /* the line last used of each kind of remark */
} work_t;
static work_t *work;
#define bots   (work->bot)
#define trails (work->trail)
static int wanted_count;
static bot_skill_t wanted_skill = BOT_NORMAL;
static uint32_t rng = 1; /* its own: the game's numbers are not disturbed */

static int rnd(int n)
{
    rng = rng * 1664525u + 1013904223u;
    return (int)((rng >> 16) % (unsigned)n);
}

void bots_configure(int count, bot_skill_t skill)
{
    wanted_count = count < 0 ? 0 : count;
    wanted_skill = skill >= 0 && skill < NUM_BOT_SKILLS ? skill : BOT_NORMAL;
}

int bots_configured(void)
{
    return wanted_count;
}

bot_skill_t bots_configured_skill(void)
{
    return wanted_skill;
}

/* The remarks: lang/<code>.ini has <key>.1 to <key>.<lines>. They are unaccented, as all chat is. */
typedef enum { SAY_TAUNT, SAY_DYING, SAY_HEY, SAY_OOPS, SAY_FALLEN } say_t;
static const struct { const char *key; int lines; } remarks[] = {
    { "bot.taunt", 8 },  /* it killed a person (deathmatch) */
    { "bot.dying", 8 },  /* a person killed it (deathmatch) */
    { "bot.hey", 4 },    /* co-op: a person shot it */
    { "bot.oops", 4 },   /* co-op: it shot a person */
    { "bot.fallen", 4 }, /* co-op: a monster killed it */
};
static bool chatter = true;

void bots_set_chatter(bool on)
{
    chatter = on;
}

/* Bot `i` makes such a remark about a second from now, half of the times; then it keeps quiet for a while. */
static void remark(int i, say_t what)
{
    bot_t *b = &bots[i];
    if (!chatter || b->quiet_tics > 0)
        return;
    b->quiet_tics = 6 * GAME_TICK_HZ;
    if (rnd(2))
        return;
    int lines = remarks[what].lines;
    int n = 1 + rnd(lines);
    if (n == work->said[what])
        n = 1 + n % lines;
    work->said[what] = (uint8_t)n;
    b->say_what = (uint8_t)what;
    b->say_line = (uint8_t)n;
    b->say_tics = GAME_TICK_HZ;
}

void bots_hurt(const player_t *victim, const mobj_t *source, bool died)
{
    const player_t *by = source ? source->player : NULL;
    if (!work || victim == by)
        return;
    int v = (int)(victim - players), s = by ? (int)(by - players) : -1;
    if (p_rules.deathmatch) {
        if (!died || !by || by->bot == victim->bot) /* (bots say nothing to each other) */
            return;
        if (by->bot)
            remark(s, SAY_TAUNT);
        else
            remark(v, SAY_DYING);
    } else if (victim->bot) {
        if (by && !by->bot)
            remark(v, SAY_HEY);
        else if (!by && source && died)
            remark(v, SAY_FALLEN);
    } else if (by && by->bot) {
        remark(s, SAY_OOPS);
    }
}

static void chatter_tic(void)
{
    for (int i = 0; i < MAXPLAYERS; i++) {
        bot_t *b = &bots[i];
        if (!playeringame[i] || !players[i].bot)
            continue;
        if (b->quiet_tics > 0)
            b->quiet_tics--;
        if (b->say_line && --b->say_tics <= 0) {
            char key[24];
            snprintf(key, sizeof key, "%s.%d", remarks[b->say_what].key, b->say_line);
            const char *text = lang_get(key);
            if (text)
                sv_say(i, text);
            b->say_line = 0;
        }
    }
}

static int free_colour(int slot)
{
    for (int k = 1; k < NUM_PLAYER_COLORS; k++) {
        int c = (slot * 5 + k) % NUM_PLAYER_COLORS;
        bool used = false;
        for (int i = 0; i < MAXPLAYERS; i++)
            used |= i != slot && playeringame[i] && players[i].color == c;
        if (!used)
            return c;
    }
    return slot % NUM_PLAYER_COLORS;
}

void bots_add(int max_players)
{
    int added = 0;
    if (!wanted_count || (!work && !(work = calloc(1, sizeof *work))))
        return;
    for (int i = 1; i < max_players && i < MAXPLAYERS && added < wanted_count; i++) {
        if (playeringame[i])
            continue;
        player_t *pl = &players[i];
        memset(pl, 0, sizeof *pl);
        pl->bot = true;
        snprintf(pl->name, sizeof pl->name, "%s", names[added % (int)(sizeof names / sizeof names[0])]);
        pl->color = free_colour(i);
        playeringame[i] = true;
        memset(&bots[i], 0, sizeof bots[i]);
        added++;
    }
}

int bots_count(void)
{
    int n = 0;
    for (int i = 0; i < MAXPLAYERS && work; i++) /* (a guest is told of bots, and runs none) */
        n += playeringame[i] && players[i].bot;
    return n;
}

static void take_out(int i)
{
    if (players[i].mo)
        p_leave_player(i);
    playeringame[i] = false;
    players[i].bot = false;
}

int bots_give_way(int max_players)
{
    for (int i = (max_players < MAXPLAYERS ? max_players : MAXPLAYERS) - 1; i > 0; i--)
        if (playeringame[i] && players[i].bot) {
            take_out(i);
            return i;
        }
    return -1;
}

void bots_remove_all(void)
{
    for (int i = 0; i < MAXPLAYERS; i++)
        if (players[i].bot)
            take_out(i);
    free(work);
    work = NULL;
}

void bots_level_start(void)
{
    if (!work)
        return;
    memset(trails, 0, sizeof trails);
    for (int i = 0; i < MAXPLAYERS; i++) {
        bots[i].target = NULL;
        bots[i].next = 0;
        bots[i].stuck = bots[i].unstick = bots[i].lost_tics = bots[i].check_tics = 0;
        bots[i].path_len = bots[i].goal_tics = bots[i].seen_tics = bots[i].avoid_tics = 0;
        bots[i].has_goal = false;
        bots[i].say_line = 0;
        bots[i].quiet_tics = 0;
    }
    if (bots_count() && plat_free_kb() < NEEDED_KB) {
        printf("bots: left out, %u KB free\n", (unsigned)plat_free_kb());
        bots_remove_all();
    }
}

/* Ammunition is a bot's to take when no person misses out: each either has no gun for it, or has more of
   it than the bot. */
static bool spare_ammo(const player_t *pl, ammotype_t a)
{
    for (int i = 0; i < MAXPLAYERS; i++) {
        const player_t *p = &players[i];
        if (!playeringame[i] || p->bot || p->dead)
            continue;
        bool uses = false;
        for (int w = 0; w < NUMWEAPONS; w++)
            uses |= p->stats.weaponowned[w] && weaponinfo[w].ammo == a;
        if (uses && p->stats.ammo[a] <= pl->stats.ammo[a])
            return false;
    }
    return true;
}

/* A gun lying about is a bot's only once every person has one; a second one is ammunition. */
static bool spare_gun(const player_t *pl, weapontype_t w)
{
    for (int i = 0; i < MAXPLAYERS; i++)
        if (playeringame[i] && !players[i].bot && !players[i].stats.weaponowned[w])
            return false;
    return !pl->stats.weaponowned[w] || spare_ammo(pl, weaponinfo[w].ammo);
}

bool bots_may_take(const player_t *pl, const mobjinfo_t *info)
{
    if (p_rules.deathmatch)
        return true;
    switch (info->pickup) {
    case PICKUP_SHOTGUN: return spare_gun(pl, WP_SHOTGUN);
    case PICKUP_SMG: return spare_gun(pl, WP_SMG);
    case PICKUP_LAUNCHER: return spare_gun(pl, WP_LAUNCHER);
    case PICKUP_PLASMAGUN: return spare_gun(pl, WP_PLASMA);
    case PICKUP_BULLETS: return spare_ammo(pl, AM_BULLETS);
    case PICKUP_SHELLS: return spare_ammo(pl, AM_SHELLS);
    case PICKUP_GRENADES: return spare_ammo(pl, AM_GRENADES);
    case PICKUP_PLASMA: return spare_ammo(pl, AM_PLASMA);
    case PICKUP_REDCARD:
    case PICKUP_YELLOWCARD:
    case PICKUP_BLUECARD:
        return true; /* (the team's) */
    case PICKUP_HEALTH:
        if (pl->stats.health >= 60)
            return false;
        for (int i = 0; i < MAXPLAYERS; i++) /* not while a person needs it more */
            if (playeringame[i] && !players[i].bot && !players[i].dead && players[i].stats.health <= pl->stats.health)
                return false;
        return true;
    default:
        return false;
    }
}

/* For the tests, which hold a bot in place: it has not been getting nowhere. */
void bots_forget_trouble(int i)
{
    if (work)
        bots[i].stuck = bots[i].unstick = bots[i].lost_tics = bots[i].wait_tics = 0;
}

/* --- where people have been ------------------------------------------------------------------ */

static const point_t *trail_at(const trail_t *t, unsigned k)
{
    return &t->p[k % TRAIL_LEN];
}

static void leave_trails(void)
{
    for (int i = 0; i < MAXPLAYERS; i++) {
        const player_t *pl = &players[i];
        if (!playeringame[i] || pl->bot || pl->dead || !pl->mo || pl->mo->z > pl->mo->floorz)
            continue;
        trail_t *t = &trails[i];
        fixed_t d = TRAIL_STEP;
        if (t->n)
            d = approx_distance(pl->mo->x - trail_at(t, t->n - 1)->x, pl->mo->y - trail_at(t, t->n - 1)->y);
        if (d < TRAIL_STEP)
            continue;
        t->p[t->n % TRAIL_LEN] = (point_t){ pl->mo->x, pl->mo->y, pl->mo->floorz, t->n && d > TRAIL_JUMP };
        t->n++;
    }
}

static fixed_t dist_between(const mobj_t *a, const mobj_t *b)
{
    return approx_distance(a->x - b->x, a->y - b->y);
}

/* Could it walk straight there: nothing in the way, no step too high, no long drop. */
static bool walk_clear(mobj_t *mo, fixed_t x, fixed_t y)
{
    fixed_t dx = x - mo->x, dy = y - mo->y;
    fixed_t d = approx_distance(dx, dy);
    int steps = d / (20 * FRACUNIT) + 1;
    if (steps > 32)
        return false;
    fixed_t floor = mo->floorz;
    for (int k = 1; k <= steps; k++) {
        if (!p_check_position(mo, mo->x + dx / steps * k, mo->y + dy / steps * k))
            return false;
        if (tmfloorz - floor > 24 * FRACUNIT || floor - tmfloorz > 64 * FRACUNIT ||
            tmceilingz - tmfloorz < mo->height)
            return false;
        floor = tmfloorz;
    }
    return true;
}

/* A person's eyes are on the spot the bot stands at. */
static bool seen_by_people(const mobj_t *mo)
{
    for (int i = 0; i < MAXPLAYERS; i++) {
        const player_t *pl = &players[i];
        if (!playeringame[i] || pl->bot || pl->dead || !pl->mo)
            continue;
        int off = (int16_t)((vector_to_angle(mo->x - pl->mo->x, mo->y - pl->mo->y) - pl->mo->angle) >> 16);
        if (off > -DEG(60) && off < DEG(60) && p_check_sight(pl->mo, mo))
            return true;
    }
    return false;
}

/* Puts it back on the leader's trail where nobody is looking: the newest such place. */
static bool reappear(mobj_t *mo, bot_t *b)
{
    const trail_t *t = &trails[b->leader];
    const mobj_t *lead = players[b->leader].mo;
    fixed_t oldx = mo->x, oldy = mo->y;
    for (unsigned back = 0; back < TRAIL_LEN && back < t->n; back++) {
        unsigned k = t->n - 1 - back;
        const point_t *p = trail_at(t, k);
        if (approx_distance(p->x - lead->x, p->y - lead->y) < 128 * FRACUNIT || !p_check_position(mo, p->x, p->y) ||
            tmceilingz - tmfloorz < mo->height)
            continue;
        p_unset_thing_position(mo);
        mo->x = p->x;
        mo->y = p->y;
        p_set_thing_position(mo);
        p_stand(mo);
        if (!seen_by_people(mo)) {
            mo->momx = mo->momy = mo->momz = 0;
            b->next = k + 1;
            b->stuck = b->unstick = b->lost_tics = 0;
            return true;
        }
        p_unset_thing_position(mo);
        mo->x = oldx;
        mo->y = oldy;
        p_set_thing_position(mo);
        p_stand(mo);
    }
    return false;
}

/* --- fighting -------------------------------------------------------------------------------- */

static bool foe(const mobj_t *m)
{
    return m->info->monster && !m->player && m->health > 0 && (m->flags & MF_SHOOTABLE);
}

/* The nearest monster it can see that is after somebody, or is close enough to hear it. */
static mobj_t *look_for_foe(const mobj_t *mo)
{
    mobj_t *best = NULL;
    fixed_t best_d = SIGHT_RANGE;
    for (mobj_t *m = mobjs; m; m = m->next) {
        if (!foe(m))
            continue;
        fixed_t d = dist_between(mo, m);
        if (d >= best_d || (!m->target && d > HEAR_RANGE) || !p_check_sight(mo, m))
            continue;
        best = m;
        best_d = d;
    }
    return best;
}

/* Is a person between it and what it wants to shoot? */
static bool person_in_the_way(const mobj_t *mo, const mobj_t *target)
{
    angle_t aim = vector_to_angle(target->x - mo->x, target->y - mo->y);
    fixed_t reach = dist_between(mo, target);
    for (int i = 0; i < MAXPLAYERS; i++) {
        const player_t *pl = &players[i];
        if (!playeringame[i] || pl->bot || pl->dead || !pl->mo)
            continue;
        fixed_t d = dist_between(mo, pl->mo);
        if (d >= reach)
            continue;
        unsigned off = (vector_to_angle(pl->mo->x - mo->x, pl->mo->y - mo->y) - aim) >> ANGLETOFINESHIFT;
        fixed_t along = fixed_mul(d, finecosine[off]), across = fixed_mul(d, finesine[off]);
        if (along > 0 && abs(across) < 36 * FRACUNIT)
            return true;
    }
    return false;
}

static weapontype_t pick_weapon(const player_t *pl, fixed_t d, bool rockets)
{
    const player_stats_t *s = &pl->stats;
    bool launcher = rockets && s->weaponowned[WP_LAUNCHER] && s->ammo[AM_GRENADES] > 0;
    if (launcher && d > 320 * FRACUNIT)
        return WP_LAUNCHER;
    if (s->weaponowned[WP_SHOTGUN] && s->ammo[AM_SHELLS] > 0 && d < 300 * FRACUNIT)
        return WP_SHOTGUN;
    if (s->weaponowned[WP_PLASMA] && s->ammo[AM_PLASMA] > 0)
        return WP_PLASMA;
    if (s->weaponowned[WP_SMG] && s->ammo[AM_BULLETS] > 0)
        return WP_SMG;
    if (s->ammo[AM_BULLETS] > 0)
        return WP_PISTOL;
    return s->weaponowned[WP_SHOTGUN] && s->ammo[AM_SHELLS] > 0 ? WP_SHOTGUN : WP_MELEE;
}

/* --- a tic ------------------------------------------------------------------------------------ */

/* Turns it towards `want`; how far off it still is. */
static int turn_to(ticcmd_t *cmd, const mobj_t *mo, angle_t want, int most)
{
    int diff = (int16_t)((want - mo->angle) >> 16);
    cmd->turn = diff > most ? most : diff < -most ? -most : diff;
    return diff - cmd->turn;
}

/* Walks in a direction of the level, whichever way it is facing. */
static void walk(ticcmd_t *cmd, const mobj_t *mo, angle_t dir)
{
    unsigned rel = (dir - mo->angle - ((angle_t)cmd->turn << 16)) >> ANGLETOFINESHIFT;
    cmd->forward = fixed_mul(50 * FRACUNIT, finecosine[rel]) / FRACUNIT;
    cmd->side = -fixed_mul(40 * FRACUNIT, finesine[rel]) / FRACUNIT;
}

/* The person to follow: the one it has, unless another is much nearer. */
static int choose_leader(int self, int have)
{
    int best = -1;
    fixed_t best_d = 0;
    for (int i = 0; i < MAXPLAYERS; i++) {
        const player_t *pl = &players[i];
        if (!playeringame[i] || pl->bot || pl->dead || !pl->mo)
            continue;
        fixed_t d = dist_between(players[self].mo, pl->mo);
        if (i == have)
            d /= 2;
        if (best < 0 || d < best_d) {
            best = i;
            best_d = d;
        }
    }
    return best;
}

/* --- doors and lifts on the way -------------------------------------------------------------- */

static bool by_hand(const sector_t *sec)
{
    return (sec->type == SECTOR_DOOR || sec->type == SECTOR_LIFT) && !(sec->flags & SF_REMOTE);
}

static bool person_in(const sector_t *sec)
{
    for (int i = 0; i < MAXPLAYERS; i++) {
        const player_t *pl = &players[i];
        if (playeringame[i] && !pl->bot && !pl->dead && pl->mo && pl->mo->subsector->sector == sec)
            return true;
    }
    return false;
}

/* The door or lift that stops it walking towards (x, y), looking a little way ahead: NULL, none.
   `near`: it is close enough to be used. */
static const sector_t *in_the_way(const mobj_t *mo, fixed_t x, fixed_t y, bool *near)
{
    unsigned fine = vector_to_angle(x - mo->x, y - mo->y) >> ANGLETOFINESHIFT;
    fixed_t reach = approx_distance(x - mo->x, y - mo->y) + 24 * FRACUNIT;
    for (fixed_t d = 8 * FRACUNIT; d <= reach && d <= 160 * FRACUNIT; d += 8 * FRACUNIT) {
        const sector_t *sec = point_in_subsector(mo->x + fixed_mul(d, finecosine[fine]),
                                                 mo->y + fixed_mul(d, finesine[fine]))->sector;
        if ((sec->type == SECTOR_DOOR && sec->ceilingheight - sec->floorheight < mo->height) ||
            (sec->type == SECTOR_LIFT && sec->floorheight - mo->floorz > 24 * FRACUNIT)) {
            *near = d <= 56 * FRACUNIT;
            return sec;
        }
    }
    return NULL;
}

/* Walking to (x, y), on a floor at z: what a door or a lift on the way asks of it. False to stand. */
static bool pass_through(bot_t *b, mobj_t *mo, ticcmd_t *cmd, fixed_t x, fixed_t y, fixed_t z, angle_t *dir)
{
    const sector_t *here = mo->subsector->sector;
    *dir = vector_to_angle(x - mo->x, y - mo->y);
    if (here->type == SECTOR_LIFT && z - mo->floorz > 24 * FRACUNIT) { /* on it: it goes up by itself */
        b->wait_tics++;
        return false;
    }
    bool near = false;
    const sector_t *sec = in_the_way(mo, x, y, &near);
    if (!sec || !by_hand(sec)) {
        b->wait_tics = 0;
        return true;
    }
    b->wait_tics++;
    if (!near)
        return true;
    /* (face it and use it: p_open_door does nothing to one that is open or on its way; a lift someone
       is standing on is theirs) */
    turn_to(cmd, mo, *dir, DEG(30));
    if (b->check_tics % 12 == 0 && !(sec->type == SECTOR_LIFT && person_in(sec)))
        cmd->use = true;
    return false;
}

/* Where to walk to get to the leader: false to stand still. */
static bool follow(bot_t *b, mobj_t *mo, ticcmd_t *cmd, angle_t *dir)
{
    const mobj_t *lead = players[b->leader].mo;
    const trail_t *t = &trails[b->leader];
    fixed_t d = dist_between(mo, lead);
    if (b->check_tics % 8 == 0)
        b->direct = d < 600 * FRACUNIT && walk_clear(mo, lead->x, lead->y);
    if (b->direct) {
        b->next = t->n;
        b->wait_tics = 0;
        if (d < PERSONAL) { /* out of their way */
            *dir = vector_to_angle(mo->x - lead->x, mo->y - lead->y);
            return true;
        }
        if (d < NEAR)
            return false;
        *dir = vector_to_angle(lead->x - mo->x, lead->y - mo->y);
        return true;
    }
    if (t->n > TRAIL_LEN && b->next < t->n - TRAIL_LEN)
        b->next = t->n - TRAIL_LEN; /* what it was after is forgotten */
    if (b->check_tics % 8 == 4) /* a short cut: the newest point it can walk straight to */
        for (unsigned k = t->n; k > b->next + 1 && k + 8 > b->next; k--) {
            const point_t *p = trail_at(t, k - 1);
            /* (not one upstairs that it could only walk to the foot of: a lift that has gone up) */
            if (p->z - point_in_subsector(p->x, p->y)->sector->floorheight <= 24 * FRACUNIT &&
                walk_clear(mo, p->x, p->y)) {
                b->next = k - 1;
                break;
            }
        }
    while (b->next < t->n) {
        const point_t *p = trail_at(t, b->next);
        /* (a point after a teleporter is never walked to: the one before it takes it through) */
        if (!p->jump && (approx_distance(p->x - mo->x, p->y - mo->y) > 32 * FRACUNIT ||
                         p->z - mo->floorz > 24 * FRACUNIT)) /* (under it is not there) */
            break;
        if (p->jump && approx_distance(p->x - mo->x, p->y - mo->y) > TRAIL_JUMP) {
            b->lost_tics += 4;
            return false;
        }
        b->next++;
    }
    fixed_t x = lead->x, y = lead->y, z = lead->floorz;
    if (b->next < t->n) {
        x = trail_at(t, b->next)->x;
        y = trail_at(t, b->next)->y;
        z = trail_at(t, b->next)->z;
    } else if (d < NEAR && abs(z - mo->floorz) <= 24 * FRACUNIT) {
        return false;
    }
    return pass_through(b, mo, cmd, x, y, z, dir);
}

static const mobj_t *ammo_near(mobj_t *mo, const player_t *pl)
{
    for (const mobj_t *m = mobjs; m; m = m->next)
        if ((m->flags & MF_SPECIAL) && (m->info->pickup == PICKUP_BULLETS || m->info->pickup == PICKUP_SHELLS) &&
            dist_between(mo, m) < 240 * FRACUNIT && dist_between(mo, m) > 16 * FRACUNIT && bots_may_take(pl, m->info) &&
            walk_clear(mo, m->x, m->y))
            return m;
    return NULL;
}

static void think_coop(int i, ticcmd_t *cmd)
{
    player_t *pl = &players[i];
    bot_t *b = &bots[i];
    mobj_t *mo = pl->mo;
    const skill_info_t *sk = &skills[wanted_skill];

    if (pl->dead) { /* up again after a moment, where the game asks for a key */
        b->target = NULL;
        cmd->use = ++b->dead_tics > 3 * 35;
        return;
    }
    b->dead_tics = 0;
    b->leader = choose_leader(i, b->leader);
    if (b->leader < 0) {
        b->leader = 0;
        return;
    }
    b->check_tics++;
    const mobj_t *lead = players[b->leader].mo;
    fixed_t lead_d = dist_between(mo, lead);

    if (b->target && (!foe(b->target) || b->check_tics % 12 == 0))
        if (!foe(b->target) || !p_check_sight(mo, b->target))
            b->target = NULL;
    if (b->check_tics % 6 == i % 6) {
        mobj_t *seen = look_for_foe(mo);
        if (seen != b->target && seen) {
            b->target = seen;
            b->react = sk->reaction + rnd(4);
        } else if (!seen) {
            b->target = NULL;
        }
    }

    angle_t go = 0;
    bool moving = follow(b, mo, cmd, &go);
    bool waiting = b->wait_tics > 0 && b->wait_tics < 12 * 35; /* (for so long: then it is lost) */

    /* Fight. */
    bool fighting = false;
    if (b->react > 0) {
        b->react--;
    } else if (b->target) {
        mobj_t *t = b->target;
        fixed_t d = dist_between(mo, t);
        fighting = true;
        if (--b->aim_tics <= 0) {
            b->aim_tics = 12;
            b->aim_off = rnd(2 * sk->error + 1) - sk->error;
        }
        weapontype_t want = pick_weapon(pl, d, false); /* (no rockets beside the people) */
        if (pl->stats.readyweapon != want && pl->pendingweapon != want)
            cmd->weapon = want;
        angle_t aim = vector_to_angle(t->x - mo->x, t->y - mo->y) + ((angle_t)b->aim_off << 16);
        int off = turn_to(cmd, mo, aim, sk->turn);
        bool blocked = person_in_the_way(mo, t);
        if (b->hold > 0)
            b->hold--;
        else if (abs(off) < DEG(4) && !blocked && (pl->stats.readyweapon != WP_MELEE || d < 80 * FRACUNIT)) {
            cmd->attack = true;
            if (pl->psp.phase == PSP_FIRE)
                b->hold = sk->refire;
        }
        if (--b->strafe_tics <= 0) {
            b->strafe = rnd(2) ? 30 : -30;
            b->strafe_tics = 20 + rnd(25);
        }
        if (lead_d < LEASH && want != WP_MELEE) { /* near the leader: stand and fight, keeping out of reach */
            moving = false;
            cmd->side = b->strafe;
            if (!t->info->monster->ranged && d < 160 * FRACUNIT)
                cmd->forward = -40;
            if (blocked)
                cmd->side = b->strafe > 0 ? 40 : -40;
        }
    }

    /* Running low and nothing to shoot at: fetch some it may have, if it is close by. */
    if (!fighting && pl->stats.ammo[AM_BULLETS] < 20 && lead_d < LEASH) {
        const mobj_t *box = ammo_near(mo, pl);
        if (box) {
            go = vector_to_angle(box->x - mo->x, box->y - mo->y);
            moving = true;
        }
    }

    if (moving) {
        if (!fighting)
            turn_to(cmd, mo, go, DEG(14));
        walk(cmd, mo, go);
    }

    /* Out of a doorway or off a lift that the leader is not using: it would hold them up. */
    const sector_t *here = mo->subsector->sector;
    if (!moving && !waiting && by_hand(here) && lead->subsector->sector != here) {
        go = vector_to_angle(lead->x - mo->x, lead->y - mo->y);
        walk(cmd, mo, go);
    }

    /* Getting nowhere: a step aside, then give up walking. (It uses nothing here: a door or a lift is
       only worked on the way the leader went, or it would send lifts away from them.) */
    if (b->check_tics % 35 == 0) {
        if (moving && approx_distance(mo->x - b->lastx, mo->y - b->lasty) < 24 * FRACUNIT)
            b->stuck++;
        else
            b->stuck = 0;
        b->lastx = mo->x;
        b->lasty = mo->y;
        if (b->stuck) {
            b->unstick = 12;
            b->strafe = rnd(2) ? 40 : -40;
        }
    }
    if (b->unstick > 0) {
        b->unstick--;
        cmd->side = b->strafe;
    }
    if (waiting)
        b->lost_tics = 0;
    else if (lead_d > LOST || b->stuck >= 3 || (!b->direct && b->next >= trails[b->leader].n && lead_d > LEASH))
        b->lost_tics++;
    else if (b->lost_tics > 0)
        b->lost_tics--;
    if (b->lost_tics > 3 * 35 && b->lost_tics % 18 == 0)
        reappear(mo, b);
}

/* --- deathmatch ------------------------------------------------------------------------------ */

static fixed_t point_dist(const mobj_t *mo, int p)
{
    return approx_distance(route_points[p].x * FRACUNIT - mo->x, route_points[p].y * FRACUNIT - mo->y);
}

/* The waypoint to start from: the nearest few, the first of them it can walk straight to. */
static int nearest_point(mobj_t *mo, fixed_t x, fixed_t y, bool walk_there)
{
    int near[6], n = 0;
    fixed_t d[6];
    for (int p = 0; p < numroutepoints; p++) {
        fixed_t k = approx_distance(route_points[p].x * FRACUNIT - x, route_points[p].y * FRACUNIT - y);
        int at = n < 6 ? n++ : 5;
        if (at == 5 && n == 6 && k >= d[5] && p >= 6)
            continue;
        while (at > 0 && d[at - 1] > k) {
            d[at] = d[at - 1];
            near[at] = near[at - 1];
            at--;
        }
        d[at] = k;
        near[at] = p;
    }
    if (walk_there)
        for (int i = 0; i < n; i++)
            if (walk_clear(mo, route_points[near[i]].x * FRACUNIT, route_points[near[i]].y * FRACUNIT))
                return near[i];
    return n ? near[0] : -1;
}

/* A way from one waypoint to another over the links: the lengths are spread back from the goal
   until nothing shortens, then followed from the start. False if there is none. */
static bool find_path(bot_t *b, int from, int to)
{
    uint32_t *left = work->left;
    uint16_t *next = work->next;
    uint8_t *by = work->by;
    for (int p = 0; p < numroutepoints; p++)
        left[p] = UINT32_MAX;
    left[to] = 0;
    for (bool changed = true; changed;) {
        changed = false;
        for (int k = numroutelinks - 1; k >= 0; k--) {
            const route_link_t *l = &route_links[k];
            if (left[l->to] == UINT32_MAX || (b->avoid_tics && l->from == b->avoid_from && l->to == b->avoid_to))
                continue;
            int dx = route_points[l->to].x - route_points[l->from].x, dy = route_points[l->to].y - route_points[l->from].y;
            uint32_t cost = l->kind == ROUTE_TELE ? 32 : (uint32_t)(abs(dx) > abs(dy) ? abs(dx) + abs(dy) / 2 : abs(dy) + abs(dx) / 2);
            cost += l->kind == ROUTE_LIFT ? 160 : 1;
            if (left[l->to] + cost < left[l->from]) {
                left[l->from] = left[l->to] + cost;
                next[l->from] = l->to;
                by[l->from] = l->kind;
                changed = true;
            }
        }
    }
    b->path_len = b->path_at = b->step_tics = 0;
    if (left[from] == UINT32_MAX)
        return false;
    b->path[0] = (uint16_t)from;
    b->kind[0] = ROUTE_WALK;
    b->path_len = 1;
    for (int p = from; p != to && b->path_len < MAX_PATH; p = next[p]) {
        b->path[b->path_len] = next[p];
        b->kind[b->path_len] = by[p];
        b->path_len++;
    }
    return true;
}

/* How much a thing lying there is worth going for. */
static int want_of(const player_t *pl, const mobjinfo_t *info)
{
    const player_stats_t *s = &pl->stats;
    static const struct {
        pickup_t pickup;
        weapontype_t weapon;
    } guns[] = { { PICKUP_SHOTGUN, WP_SHOTGUN }, { PICKUP_SMG, WP_SMG }, { PICKUP_LAUNCHER, WP_LAUNCHER },
                 { PICKUP_PLASMAGUN, WP_PLASMA } };
    static const struct {
        pickup_t pickup;
        ammotype_t ammo;
        weapontype_t weapon;
    } boxes[] = { { PICKUP_BULLETS, AM_BULLETS, WP_PISTOL }, { PICKUP_SHELLS, AM_SHELLS, WP_SHOTGUN },
                  { PICKUP_GRENADES, AM_GRENADES, WP_LAUNCHER }, { PICKUP_PLASMA, AM_PLASMA, WP_PLASMA } };
    for (int k = 0; k < 4; k++) {
        if (info->pickup == guns[k].pickup)
            return s->weaponowned[guns[k].weapon] ? 10 : 90;
        if (info->pickup == boxes[k].pickup)
            return s->weaponowned[boxes[k].weapon] && s->ammo[boxes[k].ammo] < maxammo[boxes[k].ammo] / 3 ? 45 : 0;
    }
    switch (info->pickup) {
    case PICKUP_HEALTH: return s->health < 100 ? 100 - s->health + (s->health < 40 ? 60 : 0) : 0;
    case PICKUP_LIFEFORCE: return s->health < 160 ? 90 : 0;
    case PICKUP_ARMOR: return s->armor < 50 ? 60 : 0;
    case PICKUP_BERSERK: return 40;
    case PICKUP_BACKPACK: return 40;
    default: return 0;
    }
}

static bool armed(const player_t *pl)
{
    const player_stats_t *s = &pl->stats;
    return (s->weaponowned[WP_SHOTGUN] && s->ammo[AM_SHELLS] > 4) || (s->weaponowned[WP_SMG] && s->ammo[AM_BULLETS] > 30) ||
           (s->weaponowned[WP_PLASMA] && s->ammo[AM_PLASMA] > 20) ||
           (s->weaponowned[WP_LAUNCHER] && s->ammo[AM_GRENADES] > 1);
}

/* Something to go for: what lies about, an opponent, or anywhere at all. */
static void choose_goal(int i, mobj_t *mo, bot_t *b)
{
    const player_t *pl = &players[i];
    int best = 0;
    fixed_t gx = 0, gy = 0;
    for (const mobj_t *m = mobjs; m; m = m->next) {
        if (!(m->flags & MF_SPECIAL))
            continue;
        int want = want_of(pl, m->info);
        if (!want || dist_between(mo, m) < 24 * FRACUNIT) /* (standing on it and it was not taken) */
            continue;
        if (b->has_goal && m->x == b->goal_x && m->y == b->goal_y && b->stuck >= 2)
            continue; /* it could not get to that one */
        int score = want * 1000 / (300 + (dist_between(mo, m) >> FRACBITS)) + rnd(20);
        if (score > best) {
            best = score;
            gx = m->x;
            gy = m->y;
        }
    }
    if (armed(pl) && pl->stats.health > 40) { /* go and look for someone */
        int score = 60 + rnd(30);
        if (b->seen_tics > 0 && score > best) {
            best = score;
            gx = b->seen_x;
            gy = b->seen_y;
        } else if (wanted_skill == BOT_HARD && score > best) {
            for (int tries = 0; tries < 8; tries++) {
                int k = rnd(MAXPLAYERS);
                if (k != i && playeringame[k] && players[k].mo && !players[k].dead) {
                    best = score;
                    gx = players[k].mo->x;
                    gy = players[k].mo->y;
                    break;
                }
            }
        }
    }
    if (!best && numroutepoints) {
        int p = rnd(numroutepoints);
        gx = route_points[p].x * FRACUNIT;
        gy = route_points[p].y * FRACUNIT;
    } else if (!best) {
        unsigned a = (unsigned)rnd(FINEANGLES);
        gx = mo->x + 256 * finecosine[a];
        gy = mo->y + 256 * finesine[a];
    }
    b->goal_x = gx;
    b->goal_y = gy;
    b->has_goal = true;
    b->goal_tics = 3 * 35;
    b->stuck = 0;
    b->path_len = 0;
    int from = numroutepoints ? nearest_point(mo, mo->x, mo->y, true) : -1;
    int to = numroutepoints ? nearest_point(mo, gx, gy, false) : -1;
    if (from >= 0 && to >= 0)
        find_path(b, from, to);
}

/* Where to walk now, and how this stretch is got over. */
static bool go_on(mobj_t *mo, bot_t *b, angle_t *dir, int *kind)
{
    *kind = ROUTE_WALK;
    while (b->path_at < b->path_len) {
        int p = b->path[b->path_at];
        *kind = b->kind[b->path_at];
        fixed_t d = point_dist(mo, p);
        if (d >= (*kind == ROUTE_TELE ? 96 : 24) * FRACUNIT)
            break;
        b->path_at++;
        b->step_tics = 0;
    }
    fixed_t x = b->goal_x, y = b->goal_y;
    if (b->path_at < b->path_len) {
        int p = b->path[b->path_at];
        x = route_points[p].x * FRACUNIT;
        y = route_points[p].y * FRACUNIT;
        /* too long on one stretch: not that way again for a while */
        if (++b->step_tics > (*kind == ROUTE_LIFT ? 10 : 4) * 35 && b->path_at > 0) {
            b->avoid_from = b->path[b->path_at - 1];
            b->avoid_to = p;
            b->avoid_tics = 20 * 35;
            b->goal_tics = 0;
        }
    } else if (approx_distance(x - mo->x, y - mo->y) < 20 * FRACUNIT) {
        b->goal_tics = 0; /* there */
        b->has_goal = false;
        return false;
    }
    *dir = vector_to_angle(x - mo->x, y - mo->y);
    return true;
}

/* May it step that way without falling or getting hurt? */
static bool safe_step(mobj_t *mo, angle_t dir)
{
    unsigned fine = dir >> ANGLETOFINESHIFT;
    fixed_t x = mo->x + 48 * finecosine[fine], y = mo->y + 48 * finesine[fine];
    return p_check_position(mo, x, y) && tmfloorz - mo->floorz <= 24 * FRACUNIT && mo->floorz - tmfloorz <= 24 * FRACUNIT &&
           tmceilingz - tmfloorz >= mo->height;
}

static mobj_t *look_for_opponent(int self, const mobj_t *mo)
{
    mobj_t *best = NULL;
    fixed_t best_d = SIGHT_RANGE * 2;
    for (int i = 0; i < MAXPLAYERS; i++) {
        const player_t *pl = &players[i];
        if (i == self || !playeringame[i] || pl->dead || !pl->mo)
            continue;
        fixed_t d = dist_between(mo, pl->mo);
        if (d < best_d && p_check_sight(mo, pl->mo)) {
            best = pl->mo;
            best_d = d;
        }
    }
    return best;
}

/* Down a pit that only its switches get one out of: goes to the nearest not yet flipped,
   flips it, waits for the floor, and on to the next. */
static bool climb_out(mobj_t *mo, bot_t *b, ticcmd_t *cmd)
{
    const sector_t *sec = p_switch_pit(mo);
    if (!sec)
        return false;
    b->goal_tics = b->path_len = b->stuck = b->unstick = 0; /* (and a new goal once out) */
    const line_t *best = NULL;
    fixed_t best_d = 0, x = 0, y = 0;
    for (int i = 0; i < sec->linecount; i++) {
        const line_t *ld = sec->lines[i];
        if (!LINE_IS_SWITCH(ld) || ld->switchtics != 0 || ld->frontsector != sec)
            continue;
        fixed_t mx = ld->v1->x + ld->dx / 2, my = ld->v1->y + ld->dy / 2;
        fixed_t d = approx_distance(mx - mo->x, my - mo->y);
        if (!best || d < best_d) {
            best = ld;
            best_d = d;
            x = mx;
            y = my;
        }
    }
    if (!best)
        return false;
    angle_t to = vector_to_angle(x - mo->x, y - mo->y);
    int off = turn_to(cmd, mo, to, DEG(16));
    if (best_d > 40 * FRACUNIT)
        walk(cmd, mo, to);
    else if (!sec->mover && abs(off) < DEG(5) && b->check_tics % 8 == 0)
        cmd->use = true;
    return true;
}

static void think_dm(int i, ticcmd_t *cmd)
{
    player_t *pl = &players[i];
    bot_t *b = &bots[i];
    mobj_t *mo = pl->mo;
    const skill_info_t *sk = &skills[wanted_skill];

    if (pl->dead) {
        b->target = NULL;
        b->has_goal = false;
        b->path_len = b->seen_tics = 0;
        cmd->use = cmd->attack = ++b->dead_tics > 2 * 35;
        return;
    }
    b->dead_tics = 0;
    b->check_tics++;
    if (b->seen_tics > 0)
        b->seen_tics--;
    if (b->avoid_tics > 0)
        b->avoid_tics--;

    if (b->target && (!b->target->player || b->target->player->dead || (b->check_tics % 12 == 0 && !p_check_sight(mo, b->target))))
        b->target = NULL;
    if (b->check_tics % 6 == i % 6) {
        mobj_t *seen = look_for_opponent(i, mo);
        if (seen && seen != b->target) {
            b->react = sk->reaction + rnd(4);
            b->aim_tics = 0;
        }
        b->target = seen;
    }
    if (b->target) {
        b->seen_x = b->target->x;
        b->seen_y = b->target->y;
        b->seen_tics = 8 * 35;
    }

    if (climb_out(mo, b, cmd))
        return;

    if (--b->goal_tics <= 0 || !b->has_goal)
        choose_goal(i, mo, b);
    angle_t go = 0;
    int kind = ROUTE_WALK;
    bool moving = b->has_goal && go_on(mo, b, &go, &kind);

    bool fighting = false;
    if (b->react > 0) {
        b->react--;
    } else if (b->target) {
        mobj_t *t = b->target;
        fixed_t d = dist_between(mo, t);
        fighting = true;
        if (--b->aim_tics <= 0) {
            b->aim_tics = 12;
            b->aim_off = rnd(2 * sk->error + 1) - sk->error;
        }
        weapontype_t want = pick_weapon(pl, d, true);
        if (pl->stats.readyweapon != want && pl->pendingweapon != want)
            cmd->weapon = want;
        angle_t aim = vector_to_angle(t->x - mo->x, t->y - mo->y) + ((angle_t)b->aim_off << 16);
        int off = turn_to(cmd, mo, aim, sk->turn);
        if (b->hold > 0)
            b->hold--;
        else if (abs(off) < DEG(5) && (pl->stats.readyweapon != WP_LAUNCHER || d > 160 * FRACUNIT) &&
                 (pl->stats.readyweapon != WP_MELEE || d < 80 * FRACUNIT)) {
            cmd->attack = true;
            if (pl->psp.phase == PSP_FIRE)
                b->hold = sk->refire;
        }
        /* Well enough and armed: dance round them. Else keep on to what it was after. */
        if ((pl->stats.health > 35 && armed(pl)) || !moving) {
            if (--b->strafe_tics <= 0) {
                b->strafe = rnd(2) ? 40 : -40;
                b->strafe_tics = 12 + rnd(24);
            }
            angle_t side = mo->angle + (b->strafe > 0 ? 0u - ANG90 : ANG90);
            if (!safe_step(mo, side)) {
                b->strafe = -b->strafe;
                side += ANG180;
            }
            cmd->side = safe_step(mo, side) ? b->strafe : 0;
            fixed_t keep = want == WP_SHOTGUN ? 140 * FRACUNIT : want == WP_MELEE ? 0 : 320 * FRACUNIT;
            if (d > keep + 80 * FRACUNIT && safe_step(mo, mo->angle))
                cmd->forward = 40;
            else if (d < keep - 80 * FRACUNIT && safe_step(mo, mo->angle + ANG180))
                cmd->forward = -40;
            moving = false;
            b->step_tics = 0;
            b->path_len = 0;
        }
    }

    if (moving) {
        if (!fighting)
            turn_to(cmd, mo, go, DEG(16));
        walk(cmd, mo, go);
        /* a door or a lift: face it and use it, now and then */
        if ((kind == ROUTE_LIFT || kind == ROUTE_DOOR) && !fighting && b->check_tics % 20 == 0)
            cmd->use = true;
    }

    if (b->check_tics % 35 == 0) {
        if (moving && approx_distance(mo->x - b->lastx, mo->y - b->lasty) < 24 * FRACUNIT)
            b->stuck++;
        else
            b->stuck = 0;
        b->lastx = mo->x;
        b->lasty = mo->y;
        if (b->stuck) {
            cmd->use = true;
            b->unstick = 10;
            b->strafe = rnd(2) ? 40 : -40;
            if (b->stuck >= 3 && kind != ROUTE_LIFT)
                b->goal_tics = 0;
        }
    }
    if (b->unstick > 0 && kind != ROUTE_LIFT) {
        b->unstick--;
        cmd->side = b->strafe;
    }
}

void bots_think(ticcmd_t *cmds)
{
    if (!bots_count())
        return;
    chatter_tic();
    if (!p_rules.deathmatch)
        leave_trails();
    for (int i = 0; i < MAXPLAYERS; i++)
        if (playeringame[i] && players[i].bot && players[i].mo) {
            if (p_rules.deathmatch)
                think_dm(i, &cmds[i]);
            else
                think_coop(i, &cmds[i]);
        }
}
