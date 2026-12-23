/*
 * The co-op companions (see bots.h).
 */

#include "bots.h"

#include <stdio.h>
#include <string.h>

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

static const char *const names[] = { "RICO", "DUTCH", "TEX" };

typedef struct {
    fixed_t x, y;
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
} bot_t;

static bot_t bots[MAXPLAYERS];
static trail_t trails[MAXPLAYERS];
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
    for (int i = 0; i < MAXPLAYERS; i++)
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
}

void bots_level_start(void)
{
    memset(trails, 0, sizeof trails);
    for (int i = 0; i < MAXPLAYERS; i++) {
        bots[i].target = NULL;
        bots[i].next = 0;
        bots[i].stuck = bots[i].unstick = bots[i].lost_tics = bots[i].check_tics = 0;
    }
    if (bots_count() && plat_free_kb() < NEEDED_KB) {
        printf("bots: left out, %u KB free\n", (unsigned)plat_free_kb());
        bots_remove_all();
    }
}

bool bots_may_take(const player_t *pl, const mobjinfo_t *info)
{
    switch (info->pickup) {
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
        t->p[t->n % TRAIL_LEN] = (point_t){ pl->mo->x, pl->mo->y, t->n && d > TRAIL_JUMP };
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

/* Where to walk to get to the leader: false to stand still. */
static bool follow(bot_t *b, mobj_t *mo, angle_t *dir)
{
    const mobj_t *lead = players[b->leader].mo;
    const trail_t *t = &trails[b->leader];
    fixed_t d = dist_between(mo, lead);
    if (b->check_tics % 8 == 0)
        b->direct = d < 600 * FRACUNIT && walk_clear(mo, lead->x, lead->y);
    if (b->direct) {
        b->next = t->n;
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
            if (walk_clear(mo, p->x, p->y)) {
                b->next = k - 1;
                break;
            }
        }
    while (b->next < t->n) {
        const point_t *p = trail_at(t, b->next);
        /* (a point after a teleporter is never walked to: the one before it takes it through) */
        if (approx_distance(p->x - mo->x, p->y - mo->y) > 32 * FRACUNIT && !p->jump)
            break;
        if (p->jump && approx_distance(p->x - mo->x, p->y - mo->y) > TRAIL_JUMP) {
            b->lost_tics += 4;
            return false;
        }
        b->next++;
    }
    fixed_t x = lead->x, y = lead->y;
    if (b->next < t->n) {
        x = trail_at(t, b->next)->x;
        y = trail_at(t, b->next)->y;
    } else if (d < NEAR) {
        return false;
    }
    *dir = vector_to_angle(x - mo->x, y - mo->y);
    return true;
}

static void think(int i, ticcmd_t *cmd)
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
    /* It does not run short: what there is to pick up is the people's. */
    pl->stats.weaponowned[WP_SHOTGUN] = true;
    pl->stats.ammo[AM_BULLETS] = maxammo[AM_BULLETS];
    pl->stats.ammo[AM_SHELLS] = maxammo[AM_SHELLS];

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
    bool moving = follow(b, mo, &go);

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
        weapontype_t want = d < 260 * FRACUNIT ? WP_SHOTGUN : WP_PISTOL;
        if (pl->stats.readyweapon != want && pl->pendingweapon != want)
            cmd->weapon = want;
        angle_t aim = vector_to_angle(t->x - mo->x, t->y - mo->y) + ((angle_t)b->aim_off << 16);
        int off = turn_to(cmd, mo, aim, sk->turn);
        bool blocked = person_in_the_way(mo, t);
        if (b->hold > 0)
            b->hold--;
        else if (abs(off) < DEG(4) && !blocked) {
            cmd->attack = true;
            if (pl->psp.phase == PSP_FIRE)
                b->hold = sk->refire;
        }
        if (--b->strafe_tics <= 0) {
            b->strafe = rnd(2) ? 30 : -30;
            b->strafe_tics = 20 + rnd(25);
        }
        if (lead_d < LEASH) { /* near the leader: stand and fight, keeping out of reach */
            moving = false;
            cmd->side = b->strafe;
            if (!t->info->monster->ranged && d < 160 * FRACUNIT)
                cmd->forward = -40;
            if (blocked)
                cmd->side = b->strafe > 0 ? 40 : -40;
        }
    }

    if (moving) {
        if (!fighting)
            turn_to(cmd, mo, go, DEG(14));
        walk(cmd, mo, go);
    }

    /* Getting nowhere: try the door, then a step aside, then give up walking. */
    if (b->check_tics % 35 == 0) {
        if (moving && approx_distance(mo->x - b->lastx, mo->y - b->lasty) < 24 * FRACUNIT)
            b->stuck++;
        else
            b->stuck = 0;
        b->lastx = mo->x;
        b->lasty = mo->y;
        if (b->stuck) {
            cmd->use = true;
            b->unstick = 12;
            b->strafe = rnd(2) ? 40 : -40;
        }
    }
    if (b->unstick > 0) {
        b->unstick--;
        cmd->side = b->strafe;
    }
    if (lead_d > LOST || b->stuck >= 3 || (!b->direct && b->next >= trails[b->leader].n && lead_d > LEASH))
        b->lost_tics++;
    else if (b->lost_tics > 0)
        b->lost_tics--;
    if (b->lost_tics > 3 * 35 && b->lost_tics % 18 == 0)
        reappear(mo, b);
}

void bots_think(ticcmd_t *cmds)
{
    bool any = false;
    for (int i = 0; i < MAXPLAYERS; i++)
        any |= playeringame[i] && players[i].bot;
    if (!any)
        return;
    leave_trails();
    for (int i = 0; i < MAXPLAYERS; i++)
        if (playeringame[i] && players[i].bot && players[i].mo)
            think(i, &cmds[i]);
}
