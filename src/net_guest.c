#include "achievements.h"
#include "net_guest.h"
#include "lang.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fx.h"
#include "marks.h"
#include "render.h"
#include "frankie.h"
#include "sound.h"

typedef struct {
    uint16_t id;
    mobj_t *mo;
    fixed_t tx, ty, tz;   /* where the host last said it was */
    int rem;              /* tics left to get there */
    fixed_t vx, vy, vz;   /* how far it went a tic, between the last two pictures: it goes on so while the next is awaited */
    uint32_t last_tic;    /* the host tic of the last picture of it */
    int extra;            /* tics gone on so without a new picture */
} gent_t;

static struct {
    net_client_t *cl;
    guest_loader_t loader;
    guest_loader_t loader_for_now; /* for guest_load_pending */
    gent_t *ents, *spare;
    int n, cap;
    uint32_t applied_frame;
    uint32_t frame_at; /* when that came (net_now) */
    uint32_t frame_leveltime;
    bool loaded;
    netplayer_t last_np;
    bool have_np;
    fixed_t worst_error;
    unsigned corrections, frames;
} g;

void guest_set_loader(guest_loader_t loader)
{
    g.loader_for_now = loader;
}

bool guest_active(void)
{
    return g.cl != NULL;
}

const net_client_t *guest_client(void)
{
    return g.cl;
}

void guest_level_gone(void)
{
    g.loaded = false;
    g.n = 0;
    g.have_np = false;
}

bool guest_waiting(void)
{
    return guest_playing() && g.frame_at && net_now() - g.frame_at > 1500;
}

bool guest_playing(void)
{
    /* (the player's own thing comes with the first frame) */
    return g.cl && g.loaded && g.cl->state == CL_ACTIVE && players[g.cl->slot].mo != NULL;
}

void guest_prediction_stats(fixed_t *worst, unsigned *corrections, unsigned *frames)
{
    *worst = g.worst_error;
    *corrections = g.corrections;
    *frames = g.frames;
}

static const gent_t *find_id(unsigned id)
{
    int lo = 0, hi = g.n - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (g.ents[mid].id == id)
            return &g.ents[mid];
        if (g.ents[mid].id < id)
            lo = mid + 1;
        else
            hi = mid - 1;
    }
    return NULL;
}

bool guest_thing(unsigned id, fixed_t *x, fixed_t *y, fixed_t *z, const mobj_t **mo)
{
    const gent_t *e = find_id(id);
    if (!e)
        return false;
    *x = e->tx;
    *y = e->ty;
    *z = e->tz;
    *mo = e->mo;
    return true;
}

int guest_thing_count(void)
{
    return g.n;
}

static mobj_t *mobj_of(unsigned id)
{
    const gent_t *e = id ? find_id(id) : NULL;
    return e ? e->mo : NULL;
}

/* --- events ----------------------------------------------------------------------------------- */

static int match_over_tics;

/* Sounds played ahead (our own weapon), waiting for the host's event of the same, to be left out. */
static struct { int sfx, tics; } pred_sfx[4];

static void predicted_sound(int sfx)
{
    int slot = 0;
    for (int i = 0; i < 4; i++)
        if (pred_sfx[i].tics <= 0 || pred_sfx[i].tics < pred_sfx[slot].tics)
            slot = i;
    pred_sfx[slot].sfx = sfx;
    pred_sfx[slot].tics = 3 * 35; /* (tics a second) */
}

bool guest_say(const char *text)
{
    return g.cl && cl_say(g.cl, text);
}

bool guest_take_say(int *slot, char *text, size_t size)
{
    return g.cl && cl_take_say(g.cl, slot, text, size);
}

bool guest_match_over(void)
{
    return match_over_tics > 0;
}

static void on_event(const net_event_t *ev, void *user)
{
    (void)user;
    const int32_t *a = ev->a;
#define P(i) net_ev_unpos(a[i])
    switch (ev->type) {
    case EV_SOUND: {
        if (a[4] == consoleplayer + 1) /* our own weapon was played here when it was fired */
            for (int i = 0; i < 4; i++)
                if (pred_sfx[i].tics > 0 && pred_sfx[i].sfx == a[0]) {
                    pred_sfx[i].tics = 0;
                    return;
                }
        if (!a[1] && a[4] == consoleplayer + 1) { /* ours alone (net_ev_own_sound) */
            sound_start(NULL, (sfx_id)a[0]);
            break;
        }
        mobj_t *mo = mobj_of((unsigned)a[1]);
        if (mo)
            sound_start(mo, (sfx_id)a[0]);
        else
            sound_start_at(NULL, P(2), P(3), (sfx_id)a[0]);
        break;
    }
    case EV_EFFECT: {
        const mobjinfo_t *info = p_mobjinfo_at(a[0]);
        if (info)
            p_spawn_effect(P(1), P(2), P(3), info);
        break;
    }
    case EV_FX_CASING: {
        mobj_t *mo = mobj_of((unsigned)a[0]);
        if (mo) /* (never more than a few at once: a number from elsewhere must not keep the game busy) */
            p_fx_casing(mo, (a[1] & 1) != 0, a[1] >> 1 > 8 ? 8 : a[1] >> 1);
        break;
    }
    case EV_FX_WALL_HIT:
        if (a[0] >= 0 && a[0] < numlines && (a[1] == 0 || a[1] == 1))
            p_fx_wall_hit(&lines[a[0]], a[1], P(2), P(3), P(4));
        break;
    case EV_FX_DEBRIS:
        p_fx_debris(P(0), P(1), P(2), a[3] != 0);
        break;
    case EV_FX_EXPLOSION:
        p_fx_explosion(P(0), P(1), P(2));
        break;
    case EV_FX_GLOW:
        p_fx_glow(P(0), P(1), a[2] != 0);
        break;
    case EV_FX_BLOOD:
        p_fx_blood(P(0), P(1), P(2), (angle_t)a[3] << 16, a[4] != 0);
        break;
    case EV_FX_LIFEFORCE:
        p_fx_lifeforce(P(0), P(1), P(2));
        break;
    case EV_VOICE:
        if (guest_playing())
            frankie_told(a[0]);
        break;
    case EV_MESSAGE:
        if (a[0] >= 0 && a[0] < NUM_TEXTS && guest_playing()) {
            players[consoleplayer].message = T((text_id)a[0]);
            players[consoleplayer].message_tics = a[1];
            if (a[0] == TXT_LEVEL_DONE && !p_rules.deathmatch)
                ach_unlock(ACH_COOP);
            if (a[0] == TXT_LEVEL_DONE && !p_rules.deathmatch)
                frankie_level_done();
        }
        break;
    case EV_MATCH:
        if (guest_playing()) {
            static char won[96];
            int w = a[0] - 1;
            snprintf(won, sizeof won, T(TXT_MATCH_WINNER), w >= 0 && w < MAXPLAYERS && playeringame[w] ? players[w].name : "-");
            players[consoleplayer].message = won;
            players[consoleplayer].message_tics = 7 * 35;
            if (w == consoleplayer)
                ach_unlock(ACH_DEATHMATCH);
            match_over_tics = 3 * 35; /* (said again every 10 tics) */
        }
        break;
    case EV_FX_HURT:
        if (a[0] >= 0 && a[0] < MAXPLAYERS && playeringame[a[0]]) {
            mobj_t from;
            memset(&from, 0, sizeof from);
            from.x = P(1);
            from.y = P(2);
            p_fx_hurt(&players[a[0]], &from);
        }
        break;
    case EV_MARK_FLOOR:
        if (a[2] >= 0 && a[2] < NUM_MARK_PICS)
            p_mark_floor(P(0), P(1), a[2]);
        break;
    case EV_MARK_BLAST:
        p_mark_blast(P(0), P(1), P(2), a[3] != 0);
        break;
    case EV_MARK_BLOOD:
        p_mark_blood(P(0), P(1), P(2), (angle_t)a[3] << 16);
        break;
    case EV_MARK_WALL:
        if (a[0] >= 0 && a[0] < numlines && (a[1] == 0 || a[1] == 1))
            p_mark_wall_hit(&lines[a[0]], a[1], P(2), P(3), P(4));
        break;
    default:
        break;
    }
#undef P
}

/* --- things ---------------------------------------------------------------------------------------- */

static void put_mobj(mobj_t *mo, fixed_t x, fixed_t y, fixed_t z)
{
    p_unset_thing_position(mo);
    mo->x = x;
    mo->y = y;
    mo->z = z;
    p_set_thing_position(mo);
    mo->floorz = mo->subsector->sector->floorheight;
    mo->ceilingz = mo->subsector->sector->ceilingheight;
}

static void forget(gent_t *e)
{
    mobj_t *mo = e->mo;
    if (!mo)
        return;
    if (mo->player) {
        if (mo->player->mo == mo) /* (not if the player has a newer body already) */
            mo->player->mo = NULL;
        mo->player = NULL;
    }
    p_remove_mobj(mo);
    e->mo = NULL;
}

static mobj_t *make(const netent_t *e, const mobjinfo_t *info)
{
    mobj_t *mo = p_spawn_mobj(e->x8 * 0x8000, e->y8 * 0x8000, info);
    if (!mo)
        return NULL;
    mo->z = e->z8 * 0x8000;
    if (info->anim && (info->flags & (MF_MISSILE | MF_GRENADE))) {
        mo->sprite = r_sprite_num(info->anim[0]);
        mo->tics = info->anim_tics;
    }
    if (e->player >= 0 && e->player < MAXPLAYERS) {
        mo->player = &players[e->player];
        players[e->player].mo = mo;
    }
    return mo;
}

static void update(gent_t *ge, const netent_t *e, bool created, bool own, uint32_t tic)
{
    mobj_t *mo = ge->mo;
    const mobjinfo_t *info = mo->info;
    mo->flags = (e->flags & ~MF_NODRAW) | (mo->flags & MF_NODRAW);
    mo->health = e->health;
    mo->translation = e->translation < NUM_ALL_TRANSLATIONS ? e->translation : 0; /* (a damaged packet) */
    if (!own) {
        mo->angle = (angle_t)e->angle << 24;
        fixed_t ntx = (fixed_t)((uint32_t)e->x8 * 0x8000u), nty = (fixed_t)((uint32_t)e->y8 * 0x8000u), ntz = (fixed_t)((uint32_t)e->z8 * 0x8000u); /* (a damaged number may wrap) */
        uint32_t dt = tic - ge->last_tic;
        ge->vx = ge->vy = ge->vz = 0;
        if (!created && dt >= 1 && dt <= 8) { /* its speed, from where it was last said to be */
            fixed_t vx = (ntx - ge->tx) / (fixed_t)dt, vy = (nty - ge->ty) / (fixed_t)dt, vz = (ntz - ge->tz) / (fixed_t)dt;
            if (abs(vx) < 40 * FRACUNIT && abs(vy) < 40 * FRACUNIT && abs(vz) < 40 * FRACUNIT) {
                ge->vx = vx;
                ge->vy = vy;
                ge->vz = vz;
            }
        }
        ge->last_tic = tic;
        ge->extra = 0;
        ge->tx = ntx;
        ge->ty = nty;
        ge->tz = ntz;
        fixed_t dx = ge->tx - mo->x, dy = ge->ty - mo->y;
        if (created || abs(dx) > 400 * FRACUNIT || abs(dy) > 400 * FRACUNIT) {
            put_mobj(mo, ge->tx, ge->ty, ge->tz);
            ge->rem = 0;
            ge->vx = ge->vy = ge->vz = 0;
        } else {
            ge->rem = g.cl->info.update_tics > 0 ? g.cl->info.update_tics : 2;
        }
    }
    if (info->monster || p_player_shaped(mo)) {
        mo->mstate = e->mstate <= MS_STUN ? (monstate_t)e->mstate : MS_IDLE;
        int have = info->monster ? p_monster_anim(mo) : p_player_anim(mo);
        /* The guest steps the animation itself between pictures (the tics of each frame are the same here and on the
           host), and a picture shows where the host was a few tics ago: so the frame is only taken from it when the
           animation is another one. Setting it at every picture made it jump back and forth. */
        if (!own && (have != e->anim || !mo->anim)) {
            int tics = mo->anim && have == e->anim && mo->tics > 0 ? mo->tics : 1;
            bool ok = info->monster ? p_set_monster_anim(mo, e->anim, e->frame, tics)
                                    : p_set_player_anim(mo, e->anim, e->frame, tics);
            if (ok) {
                mo->tics = mo->anim->tics > 0 ? mo->anim->tics : 1;
                if (mo->mstate == MS_DEAD && mo->frame + 1 >= mo->anim->frames)
                    mo->tics = -1; /* lies there */
            }
        }
    }
}

static void apply_entities(const frame_t *f)
{
    if (g.cap < f->count + g.n) {
        int cap = f->count + g.n + 64;
        gent_t *a = realloc(g.ents, (size_t)cap * sizeof *a);
        gent_t *b = realloc(g.spare, (size_t)cap * sizeof *b);
        if (a)
            g.ents = a;
        if (b)
            g.spare = b;
        if (!a || !b)
            return;
        g.cap = cap;
    }
    int ki = 0, nn = 0;
    bool new_player = false;
    for (int k = 0; k < f->count; k++) {
        const fent_t *fe = &f->ents[k];
        while (ki < g.n && g.ents[ki].id < fe->id)
            forget(&g.ents[ki++]);
        gent_t cur;
        memset(&cur, 0, sizeof cur);
        const mobjinfo_t *info = p_mobjinfo_at(fe->e.type - 1);
        if (!info)
            continue;
        if (ki < g.n && g.ents[ki].id == fe->id) {
            cur = g.ents[ki++];
            bool same_player = cur.mo->player ? (cur.mo->player - players) == fe->e.player : fe->e.player < 0;
            if (cur.mo->info != info || !same_player)
                forget(&cur);
        }
        bool created = false;
        if (!cur.mo) {
            cur.id = fe->id;
            cur.mo = make(&fe->e, info);
            if (!cur.mo)
                continue;
            cur.mo->netid = fe->id;
            created = true;
            new_player |= fe->e.player >= 0;
        }
        update(&cur, &fe->e, created, cur.mo->player && cur.mo->player == &players[consoleplayer], f->tic);
        g.spare[nn++] = cur;
    }
    while (ki < g.n)
        forget(&g.ents[ki++]);
    gent_t *t = g.ents;
    g.ents = g.spare;
    g.spare = t;
    g.n = nn;
    if (new_player)
        p_set_display_player(displayplayer);
}

/* Moves what the host moves a step nearer to where it said it was, and steps their animation. */
static void move_things(void)
{
    for (int i = 0; i < g.n; i++) {
        gent_t *e = &g.ents[i];
        mobj_t *mo = e->mo;
        if (mo->player == &players[consoleplayer])
            continue; /* ours: predicted */
        if (e->rem > 0) {
            put_mobj(mo, mo->x + (e->tx - mo->x) / e->rem, mo->y + (e->ty - mo->y) / e->rem,
                     mo->z + (e->tz - mo->z) / e->rem);
            e->rem--;
        } else if (e->extra < 3 && (e->vx || e->vy || e->vz)) { /* the next picture is late: it goes on as it was going */
            put_mobj(mo, mo->x + e->vx, mo->y + e->vy, mo->z + e->vz);
            e->extra++;
        }
        p_animate_remote(mo);
    }
}

/* --- the guest's own player ---------------------------------------------------------------------------- */

#define NP_TIMER(f) \
    if (np->f != g.last_np.f || !g.have_np) \
        pl->f = np->f

static bool within(int32_t v, fixed_t most) /* (not abs: the lowest number stays negative) */
{
    return v >= -most && v <= most;
}

/* Whether what the host says of our player could be true: a damaged packet must not put us where no level is,
   or in a weapon state that does not exist. */
static bool own_plausible(const netplayer_t *np)
{
    const fixed_t far = 16000 * FRACUNIT, fast = 256 * FRACUNIT;
    return np->ready < NUMWEAPONS && np->phase <= PSP_FIRE && np->psp_step < weaponinfo[np->ready].numframes &&
           within(np->x, far) && within(np->y, far) && within(np->z, far) && within(np->floorz, far) &&
           within(np->ceilingz, far) && within(np->momx, fast) && within(np->momy, fast) && within(np->momz, fast) &&
           within(np->pitch, 64 * FRACUNIT) && within(np->viewheight, fast) && within(np->deltaviewheight, fast) &&
           within(np->psp_sy, 1000 * FRACUNIT);
}

static void apply_own(const frame_t *f)
{
    player_t *pl = &players[consoleplayer];
    mobj_t *mo = pl->mo;
    if (!f->has_player || !mo || !own_plausible(&f->player))
        return;
    const netplayer_t *np = &f->player;
    pl->stats.health = np->health;
    pl->stats.armor = np->armor;
    pl->stats.armorheavy = (np->flags & NP_ARMORHEAVY) != 0;
    pl->stats.cheated = (np->flags & NP_CHEATED) != 0;
    for (int a = 0; a < NUMAMMO; a++)
        pl->stats.ammo[a] = np->ammo[a];
    for (int w = 0; w < NUMWEAPONS; w++)
        pl->stats.weaponowned[w] = (np->weapons >> w) & 1;
    pl->stats.readyweapon = (weapontype_t)np->ready;
    pl->pendingweapon = np->pending < NUMWEAPONS ? (weapontype_t)np->pending : WP_NONE; /* (none went as 255) */
    pl->stats.score = np->score;
    for (int k = 0; k < NUMCARDS; k++)
        pl->cards[k] = (np->cards >> k) & 1;
    pl->dead = (np->flags & NP_DEAD) != 0;
    pl->frags = np->frags;
    pl->deaths = np->deaths;
    pl->ping = np->ping * 20;
    pl->kills = np->kills;
    pl->psp.phase = (psp_phase_t)np->phase;
    pl->psp.flashtics = np->flashtics;
    pl->psp.step = np->psp_step;
    pl->psp.tics = np->psp_tics;
    pl->psp.sy = np->psp_sy;
    NP_TIMER(damagecount);
    NP_TIMER(bonustics);
    NP_TIMER(bootstics);
    NP_TIMER(invulntics);
    NP_TIMER(berserktics);
    NP_TIMER(attacktics);
    NP_TIMER(deadtics);
    g.last_np = *np;
    g.have_np = true;

    /* Where the host says it was, then the moves it has not played yet on top. */
    fixed_t ex = mo->x, ey = mo->y, ez = mo->z;
    p_unset_thing_position(mo);
    mo->x = np->x;
    mo->y = np->y;
    mo->z = np->z;
    mo->momx = np->momx;
    mo->momy = np->momy;
    mo->momz = np->momz;
    mo->angle = np->angle;
    mo->floorz = np->floorz;
    mo->ceilingz = np->ceilingz;
    p_set_thing_position(mo);
    /* Standing on the ground (here and on the host): the height is the floor as it is drawn here (a lift goes
       smoothly), not where the host has it, a few tics ahead: the camera would jump with each picture. */
    if (np->z <= np->floorz && np->momz == 0 && abs(np->z - ez) <= 40 * FRACUNIT) {
        mo->floorz = mo->subsector->sector->floorheight;
        mo->ceilingz = mo->subsector->sector->ceilingheight;
        mo->z = mo->floorz;
    }
    pl->pitch = np->pitch;
    pl->viewheight = np->viewheight;
    pl->deltaviewheight = np->deltaviewheight;
    uint32_t applied = g.cl->cmd_applied;
    p_replaying = true;
    for (uint32_t s = applied + 1; s <= g.cl->cmd_seq && s - applied < 64; s++)
        p_predict_move(pl, &g.cl->cmds[s & 63]);
    p_replaying = false;
    fixed_t err = approx_distance(mo->x - ex, mo->y - ey);
    g.frames++;
    if (err > 2 * FRACUNIT) {
        g.corrections++;
        if (getenv("FJ_PREDDBG"))
            fprintf(stderr, "ERR tic %u err %d.%02d replay %u mom %d,%d\n", (unsigned)f->tic, (int)(err >> 16), (int)((err & 0xFFFF) * 100 >> 16),
                    (unsigned)(g.cl->cmd_seq - applied), (int)(mo->momx >> 12), (int)(mo->momy >> 12));
    }
    if (err > g.worst_error)
        g.worst_error = err;
}

/* --- the tic ----------------------------------------------------------------------------------------------- */

static void roster_to_game(void)
{
    for (int i = 0; i < MAXPLAYERS; i++) {
        const cl_player_t *r = &g.cl->roster[i];
        playeringame[i] = r->present;
        players[i].bot = r->bot;
        if (r->present) {
            snprintf(players[i].name, sizeof players[i].name, "%s", r->name);
            players[i].color = r->color;
        }
    }
}

static void load_level(void)
{
    consoleplayer = displayplayer = g.cl->slot;
    p_skill = g.cl->info.skill;
    g.n = 0;
    g.have_np = false;
    g.applied_frame = 0;
    world_smooth_reset();
    roster_to_game();
    playeringame[consoleplayer] = true;
    p_guest_level = true;
    const char *err = (g.loader ? g.loader : g.loader_for_now)(g.cl->map);
    p_guest_level = false;
    if (err) {
        snprintf(g.cl->reject, sizeof g.cl->reject, "%s", err);
        cl_disconnect(g.cl);
        return;
    }
    g.cl->on_event = on_event;
    cl_level_ready(g.cl); /* (takes the level as loaded for what the host tells of it) */
    g.loaded = true;
    frankie_say(VOICE_START);
}

static char guest_password[NET_PASSWORD_LEN + 1];

void guest_set_password(const char *password)
{
    snprintf(guest_password, sizeof guest_password, "%s", password ? password : "");
}

bool guest_start(net_transport_t *tr, const net_addr_t *host, const char *name, int color,
                 guest_loader_t loader)
{
    guest_stop();
    memset(&g, 0, sizeof g);
    memset(pred_sfx, 0, sizeof pred_sfx);
    p_predicted_sound_hook = predicted_sound;
    g.cl = cl_create(tr, host, name, color, 1 + (net_now() & 0x7FFF));
    g.loader = loader;
    if (g.cl)
        snprintf(g.cl->password, sizeof g.cl->password, "%s", guest_password);
    return g.cl != NULL;
}

void guest_stop(void)
{
    p_predicted_sound_hook = NULL;
    if (!g.cl)
        return;
    cl_disconnect(g.cl);
    cl_destroy(g.cl);
    free(g.ents);
    free(g.spare);
    memset(&g, 0, sizeof g);
    p_guest_level = false;
}

bool guest_level_pending(void)
{
    return g.cl && g.cl->level_pending && g.cl->state == CL_LOADING;
}

const char *guest_load_pending(void)
{
    if (!guest_level_pending())
        return NULL;
    g.loaded = false;
    load_level();
    return g.cl->state == CL_DISCONNECTED ? g.cl->reject : NULL;
}

bool guest_tick(const ticcmd_t *cmd)
{
    if (match_over_tics > 0)
        match_over_tics--;
    if (!g.cl)
        return false;
    cl_poll(g.cl);
    if (g.cl->state == CL_DISCONNECTED)
        return false;
    if (g.cl->state >= CL_CONNECTED)
        roster_to_game();
    if (g.cl->level_pending && g.cl->state == CL_LOADING) {
        g.loaded = false;
        if (g.loader) { /* (else the game loads it when it is ready: guest_load_pending) */
            load_level();
            if (g.cl->state == CL_DISCONNECTED)
                return false;
        }
    }
    if (!g.loaded) {
        /* (still connecting, or waiting for the level) */
        if (g.cl->state >= CL_CONNECTED) {
            ticcmd_t none = { .weapon = WP_NONE };
            cl_send_move(g.cl, &none);
        }
        return true;
    }
    /* A new picture of the world. */
    if (g.cl->current && g.cl->frame_no != g.applied_frame) {
        g.applied_frame = g.cl->frame_no;
        g.frame_at = net_now();
        const frame_t *f = g.cl->current;
        apply_entities(f);
        if (g.cl->world.sec)
            world_apply(&g.cl->world, f->tic);
        apply_own(f);
        g.frame_leveltime = f->tic;
        /* The clock here goes on a tic a tic, and is only set to the host's when it has strayed far: the picture is
           a few tics old and they do not come evenly, so setting it each time moved it back and forth, and with it
           the bob of the weapon and of the view (they follow it). */
        int off = (int)(leveltime + 1 - f->tic);
        if (off > 12 || off < -12)
            leveltime = f->tic;
        else
            leveltime++;
    } else {
        leveltime++;
    }
    for (int i = 0; i < 4; i++)
        if (pred_sfx[i].tics > 0)
            pred_sfx[i].tics--;
    /* What the player does: sent, and played here at once. */
    cl_send_move(g.cl, cmd);
    player_t *pl = &players[consoleplayer];
    if (pl->mo) {
        p_predict_move(pl, cmd);
        if (pl->damagecount > 0)
            pl->damagecount--;
        if (pl->bonustics > 0)
            pl->bonustics--;
        if (pl->berserktics > 0 && pl->berserktics < BERSERK_TICS)
            pl->berserktics--;
        if (pl->bootstics > 0 && pl->bootstics < BOOTS_TICS)
            pl->bootstics--;
        if (pl->invulntics > 0)
            pl->invulntics--;
        if (pl->dead)
            pl->deadtics++;
    }
    move_things();
    if (pl->mo && !pl->dead) {
        frankie_tick(); /* (the host's game does this for its own player) */
        for (int i = 0; i < g.n; i++)
            if (g.ents[i].mo)
                p_notice_boss(g.ents[i].mo);
    }
    world_smooth_step();
    p_run_effects();
    sound_update();
    return true;
}
