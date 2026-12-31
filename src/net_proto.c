#include "mods.h"
#include "net_proto.h"

#include <stdio.h>
#include <string.h>

#ifndef FJ_VERSION
#define FJ_VERSION "dev"
#endif

static const char *version(void)
{
    static char v[NET_VERSION_LEN];
    snprintf(v, sizeof v, "%s", FJ_VERSION); /* (a longer one is cut, the same on both sides) */
    return v;
}

void net_write_version(netmsg_t *m)
{
    msg_write_u8(m, NET_PROTOCOL);
    msg_write_string(m, version());
    msg_write_u32(m, mods_hash());
}

bool net_read_same_version(netmsg_t *m, bool *same_mods)
{
    char theirs[NET_VERSION_LEN];
    unsigned protocol = msg_read_u8(m);
    msg_read_string(m, theirs, sizeof theirs);
    if (m->badread || protocol != NET_PROTOCOL || strcmp(theirs, version()) != 0)
        return false;
    uint32_t mods = msg_read_u32(m);
    if (same_mods)
        *same_mods = mods == mods_hash();
    return !m->badread;
}

void net_write_info(netmsg_t *m, const sv_info_t *i)
{
    msg_write_u8(m, (unsigned)i->protocol);
    msg_write_u8(m, (unsigned)i->mode);
    msg_write_u8(m, (unsigned)i->skill);
    msg_write_u8(m, (unsigned)i->max_players);
    msg_write_u8(m, (unsigned)i->slot);
    msg_write_u8(m, (unsigned)i->update_tics);
    msg_write_u8(m, (unsigned)i->friendly_fire);
    msg_write_u8(m, (unsigned)i->respawn);
    msg_write_u16(m, (unsigned)i->time_limit);
    msg_write_u16(m, (unsigned)i->frag_limit);
}

void net_read_info(netmsg_t *m, sv_info_t *i)
{
    i->protocol = (int)msg_read_u8(m);
    i->mode = (int)msg_read_u8(m);
    i->skill = (int)msg_read_u8(m);
    i->max_players = (int)msg_read_u8(m);
    i->slot = (int)msg_read_u8(m);
    i->update_tics = (int)msg_read_u8(m);
    i->friendly_fire = (int)msg_read_u8(m);
    i->respawn = (int)msg_read_u8(m);
    i->time_limit = (int)msg_read_u16(m);
    i->frag_limit = (int)msg_read_u16(m);
}

/* --- moves --------------------------------------------------------------------------------- */

enum { CMD_USE = 1, CMD_ATTACK = 2, CMD_CENTER = 4, CMD_TURN = 8, CMD_LOOK = 16, CMD_WEAPON = 32 };

void net_write_cmd(netmsg_t *m, const ticcmd_t *c)
{
    unsigned flags = (c->use ? CMD_USE : 0) | (c->attack ? CMD_ATTACK : 0) |
                     (c->center_view ? CMD_CENTER : 0) | (c->turn ? CMD_TURN : 0) |
                     (c->look ? CMD_LOOK : 0) | (c->weapon != WP_NONE ? CMD_WEAPON : 0);
    msg_write_u8(m, flags);
    msg_write_s8(m, c->forward);
    msg_write_s8(m, c->side);
    if (flags & CMD_TURN)
        msg_write_s16(m, c->turn);
    if (flags & CMD_LOOK)
        msg_write_svar(m, c->look);
    if (flags & CMD_WEAPON)
        msg_write_u8(m, (unsigned)c->weapon);
}

void net_read_cmd(netmsg_t *m, ticcmd_t *c)
{
    memset(c, 0, sizeof *c);
    c->weapon = WP_NONE;
    unsigned flags = msg_read_u8(m);
    c->use = (flags & CMD_USE) != 0;
    c->attack = (flags & CMD_ATTACK) != 0;
    c->center_view = (flags & CMD_CENTER) != 0;
    c->forward = msg_read_s8(m);
    c->side = msg_read_s8(m);
    /* No controls give more (game.c: forwardmove, sidemove): a modified guest must not run faster than the rest. */
    if (c->forward > NET_MOVE_FORWARD || c->forward < -NET_MOVE_FORWARD)
        c->forward = c->forward > 0 ? NET_MOVE_FORWARD : -NET_MOVE_FORWARD;
    if (c->side > NET_MOVE_SIDE || c->side < -NET_MOVE_SIDE)
        c->side = c->side > 0 ? NET_MOVE_SIDE : -NET_MOVE_SIDE;
    if (flags & CMD_TURN)
        c->turn = msg_read_s16(m);
    if (flags & CMD_LOOK) {
        c->look = msg_read_svar(m);
        if (c->look > 2 * MAXPITCH) /* (a move can look no farther than the whole way: a hostile one must not overflow the pitch) */
            c->look = 2 * MAXPITCH;
        else if (c->look < -2 * MAXPITCH)
            c->look = -2 * MAXPITCH;
    }
    if (flags & CMD_WEAPON) {
        unsigned w = msg_read_u8(m);
        c->weapon = w < NUMWEAPONS ? (weapontype_t)w : WP_NONE;
    }
}

/* --- things ---------------------------------------------------------------------------------- */

void net_ent_from_mobj(netent_t *e, const mobj_t *mo)
{
    memset(e, 0, sizeof *e);
    e->player = -1;
    int index = p_mobjinfo_index(mo->info);
    if (index < 0)
        return;
    e->type = (uint16_t)(index + 1);
    e->x8 = mo->x >> 15;
    e->y8 = mo->y >> 15;
    e->z8 = mo->z >> 15;
    e->angle = (uint8_t)(mo->angle >> 24);
    e->flags = (uint16_t)mo->flags;
    e->health = (int16_t)(mo->health < -32768 ? -32768 : mo->health > 32767 ? 32767 : mo->health);
    e->translation = (uint8_t)mo->translation;
    if (mo->player)
        e->player = (int8_t)(mo->player - players);
    if (mo->info->monster || p_player_shaped(mo)) {
        e->mstate = (uint8_t)mo->mstate;
        e->anim = (uint8_t)(mo->info->monster ? p_monster_anim(mo) : p_player_anim(mo));
        e->frame = (uint8_t)mo->frame;
    }
}

bool net_ent_alike(const netent_t *a, const netent_t *b)
{
    return a->x8 == b->x8 && a->y8 == b->y8 && a->z8 == b->z8 && a->angle == b->angle &&
           a->type == b->type && a->flags == b->flags && a->health == b->health &&
           a->mstate == b->mstate && a->anim == b->anim && a->translation == b->translation &&
           a->player == b->player;
}

bool net_ent_equal(const netent_t *a, const netent_t *b)
{
    return net_ent_alike(a, b) && a->frame == b->frame;
}

bool net_ent_write(netmsg_t *m, const netent_t *from, const netent_t *to, bool sync)
{
    static const netent_t nothing = { .player = -1 };
    if (!from)
        from = &nothing;
    unsigned mask = 0;
    bool fresh = to->type != from->type || to->translation != from->translation || to->player != from->player;
    if (fresh) {
        mask = NE_TYPE; /* new: all of it that is not nothing follows */
        from = &nothing;
    }
    mask |= (to->x8 != from->x8 ? NE_X : 0) | (to->y8 != from->y8 ? NE_Y : 0) |
            (to->z8 != from->z8 ? NE_Z : 0) | (to->angle != from->angle ? NE_ANGLE : 0) |
            (to->flags != from->flags ? NE_FLAGS : 0) |
            (to->mstate != from->mstate || to->anim != from->anim || (sync && to->frame != from->frame)
                 ? NE_STATE : 0) |
            (to->health != from->health ? NE_HEALTH : 0);
    if (fresh && to->frame != from->frame)
        mask |= NE_STATE;
    if (!mask)
        return false;
    msg_write_u8(m, mask);
    if (mask & NE_TYPE) {
        msg_write_uvar(m, to->type);
        msg_write_u8(m, to->translation);
        msg_write_s8(m, to->player);
    }
    if (mask & NE_X)
        msg_write_svar(m, to->x8 - from->x8);
    if (mask & NE_Y)
        msg_write_svar(m, to->y8 - from->y8);
    if (mask & NE_Z)
        msg_write_svar(m, to->z8 - from->z8);
    if (mask & NE_ANGLE)
        msg_write_u8(m, to->angle);
    if (mask & NE_FLAGS)
        msg_write_uvar(m, to->flags);
    if (mask & NE_STATE) {
        msg_write_u8(m, to->mstate);
        msg_write_u8(m, to->anim);
        msg_write_u8(m, to->frame);
    }
    if (mask & NE_HEALTH)
        msg_write_svar(m, to->health);
    return true;
}

void net_ent_read(netmsg_t *m, netent_t *e)
{
    unsigned mask = msg_read_u8(m);
    if (mask & NE_TYPE) {
        memset(e, 0, sizeof *e);
        e->type = (uint16_t)msg_read_uvar(m);
        e->translation = (uint8_t)msg_read_u8(m);
        e->player = (int8_t)msg_read_s8(m);
    }
    if (mask & NE_X)
        e->x8 += msg_read_svar(m);
    if (mask & NE_Y)
        e->y8 += msg_read_svar(m);
    if (mask & NE_Z)
        e->z8 += msg_read_svar(m);
    if (mask & NE_ANGLE)
        e->angle = (uint8_t)msg_read_u8(m);
    if (mask & NE_FLAGS)
        e->flags = (uint16_t)msg_read_uvar(m);
    if (mask & NE_STATE) {
        e->mstate = (uint8_t)msg_read_u8(m);
        e->anim = (uint8_t)msg_read_u8(m);
        e->frame = (uint8_t)msg_read_u8(m);
    }
    if (mask & NE_HEALTH)
        e->health = (int16_t)msg_read_svar(m);
}

/* --- a guest's own player ------------------------------------------------------------------------ */

enum {
    NPG_POS = 1, NPG_MOM = 2, NPG_VIEW = 4, NPG_HEALTH = 8, NPG_AMMO = 16, NPG_WEAPONS = 32,
    NPG_SCORE = 64, NPG_CARDS = 128, NPG_PSP = 256, NPG_TIMERS = 512, NPG_COUNTS = 1024,
    NPG_FLOORS = 2048, NPG_ANGLE = 4096
};

static int16_t clamp16(int v)
{
    return (int16_t)(v < -32768 ? -32768 : v > 32767 ? 32767 : v);
}

static uint16_t clampu16(int v)
{
    return (uint16_t)(v < 0 ? 0 : v > 65535 ? 65535 : v);
}

void net_player_from(netplayer_t *n, const player_t *pl)
{
    memset(n, 0, sizeof *n);
    const mobj_t *mo = pl->mo;
    if (mo) {
        n->x = mo->x;
        n->y = mo->y;
        n->z = mo->z;
        n->momx = mo->momx;
        n->momy = mo->momy;
        n->momz = mo->momz;
        n->angle = mo->angle;
        n->floorz = mo->floorz;
        n->ceilingz = mo->ceilingz;
    }
    n->pitch = pl->pitch;
    n->viewheight = pl->viewheight;
    n->deltaviewheight = pl->deltaviewheight;
    n->score = (int32_t)pl->stats.score;
    n->health = clamp16(pl->stats.health);
    n->armor = clamp16(pl->stats.armor);
    for (int a = 0; a < NUMAMMO; a++)
        n->ammo[a] = clamp16(pl->stats.ammo[a]);
    for (int w = 0; w < NUMWEAPONS; w++)
        n->weapons |= (uint16_t)(pl->stats.weaponowned[w] ? 1u << w : 0);
    n->ready = (uint8_t)pl->stats.readyweapon;
    n->pending = (uint8_t)pl->pendingweapon;
    for (int k = 0; k < NUMCARDS; k++)
        n->cards |= (uint8_t)(pl->cards[k] ? 1u << k : 0);
    n->flags = (uint8_t)((pl->stats.armorheavy ? NP_ARMORHEAVY : 0) | (pl->dead ? NP_DEAD : 0) |
                         (pl->stats.cheated ? NP_CHEATED : 0));
    n->phase = (uint8_t)pl->psp.phase;
    n->flashtics = (uint8_t)(pl->psp.flashtics < 0 ? 0 : pl->psp.flashtics > 255 ? 255 : pl->psp.flashtics);
    n->psp_step = clampu16(pl->psp.step);
    n->psp_tics = clampu16(pl->psp.tics);
    n->psp_sy = pl->psp.sy;
    n->damagecount = clampu16(pl->damagecount);
    n->bonustics = clampu16(pl->bonustics);
    n->bootstics = clampu16(pl->bootstics);
    n->invulntics = clampu16(pl->invulntics);
    n->berserktics = clampu16(pl->berserktics);
    n->attacktics = clampu16(pl->attacktics);
    n->deadtics = clampu16(pl->deadtics);
    n->frags = clamp16(pl->frags);
    n->deaths = clamp16(pl->deaths);
    n->kills = clamp16(pl->kills);
    n->ping = (uint8_t)(pl->ping / 20 > 255 ? 255 : pl->ping / 20);
}

static unsigned player_groups(const netplayer_t *a, const netplayer_t *b, bool rule)
{
    unsigned g = 0;
    if (a->x != b->x || a->y != b->y || a->z != b->z)
        g |= NPG_POS;
    if (a->momx != b->momx || a->momy != b->momy || a->momz != b->momz)
        g |= NPG_MOM;
    if (a->angle != b->angle || a->pitch != b->pitch)
        g |= NPG_ANGLE;
    if (a->viewheight != b->viewheight || a->deltaviewheight != b->deltaviewheight)
        g |= NPG_VIEW;
    if (a->health != b->health || a->armor != b->armor || a->flags != b->flags)
        g |= NPG_HEALTH;
    if (memcmp(a->ammo, b->ammo, sizeof a->ammo))
        g |= NPG_AMMO;
    if (a->weapons != b->weapons || a->ready != b->ready || a->pending != b->pending)
        g |= NPG_WEAPONS;
    if (a->score != b->score)
        g |= NPG_SCORE;
    if (a->cards != b->cards)
        g |= NPG_CARDS;
    if (a->phase != b->phase || a->flashtics != b->flashtics || a->psp_step != b->psp_step ||
        a->psp_tics != b->psp_tics || a->psp_sy != b->psp_sy)
        g |= NPG_PSP;
    if (rule) { /* the timers run down by themselves: told when they are set, or run out */
#define TIMER(f) (b->f > a->f || (b->f == 0) != (a->f == 0))
        if (TIMER(damagecount) || TIMER(bonustics) || TIMER(bootstics) || TIMER(invulntics) ||
            TIMER(berserktics) || TIMER(attacktics) || TIMER(deadtics))
            g |= NPG_TIMERS;
#undef TIMER
    } else if (a->damagecount != b->damagecount || a->bonustics != b->bonustics || a->bootstics != b->bootstics ||
        a->invulntics != b->invulntics || a->berserktics != b->berserktics ||
        a->attacktics != b->attacktics || a->deadtics != b->deadtics) {
        g |= NPG_TIMERS;
    }
    if (a->frags != b->frags || a->deaths != b->deaths || a->kills != b->kills || a->ping != b->ping)
        g |= NPG_COUNTS;
    if (a->floorz != b->floorz || a->ceilingz != b->ceilingz)
        g |= NPG_FLOORS;
    return g;
}

bool net_player_equal(const netplayer_t *a, const netplayer_t *b)
{
    return player_groups(a, b, false) == 0;
}

bool net_player_alike(const netplayer_t *a, const netplayer_t *b)
{
    return (player_groups(a, b, false) & ~(unsigned)NPG_TIMERS) == 0;
}

void net_player_write(netmsg_t *m, const netplayer_t *from, const netplayer_t *to, netplayer_t *have)
{
    static const netplayer_t zero;
    if (!from)
        from = &zero;
    unsigned g = player_groups(from, to, true);
    *have = *to;
    if (!(g & NPG_TIMERS)) {
        have->damagecount = from->damagecount;
        have->bonustics = from->bonustics;
        have->bootstics = from->bootstics;
        have->invulntics = from->invulntics;
        have->berserktics = from->berserktics;
        have->attacktics = from->attacktics;
        have->deadtics = from->deadtics;
    }
    msg_write_uvar(m, g);
    if (g & NPG_POS) {
        msg_write_svar(m, to->x - from->x);
        msg_write_svar(m, to->y - from->y);
        msg_write_svar(m, to->z - from->z);
    }
    if (g & NPG_MOM) {
        msg_write_svar(m, to->momx - from->momx);
        msg_write_svar(m, to->momy - from->momy);
        msg_write_svar(m, to->momz - from->momz);
    }
    if (g & NPG_ANGLE) {
        msg_write_svar(m, (int32_t)(to->angle - from->angle));
        msg_write_svar(m, to->pitch - from->pitch);
    }
    if (g & NPG_VIEW) {
        msg_write_svar(m, to->viewheight);
        msg_write_svar(m, to->deltaviewheight);
    }
    if (g & NPG_HEALTH) {
        msg_write_svar(m, to->health);
        msg_write_svar(m, to->armor);
        msg_write_u8(m, to->flags);
    }
    if (g & NPG_AMMO)
        for (int a = 0; a < NUMAMMO; a++)
            msg_write_svar(m, to->ammo[a]);
    if (g & NPG_WEAPONS) {
        msg_write_u16(m, to->weapons);
        msg_write_u8(m, to->ready);
        msg_write_u8(m, to->pending);
    }
    if (g & NPG_SCORE)
        msg_write_svar(m, to->score);
    if (g & NPG_CARDS)
        msg_write_u8(m, to->cards);
    if (g & NPG_PSP) {
        msg_write_u8(m, to->phase);
        msg_write_u8(m, to->flashtics);
        msg_write_uvar(m, to->psp_step);
        msg_write_uvar(m, to->psp_tics);
        msg_write_svar(m, to->psp_sy);
    }
    if (g & NPG_TIMERS) {
        msg_write_uvar(m, to->damagecount);
        msg_write_uvar(m, to->bonustics);
        msg_write_uvar(m, to->bootstics);
        msg_write_uvar(m, to->invulntics);
        msg_write_uvar(m, to->berserktics);
        msg_write_uvar(m, to->attacktics);
        msg_write_uvar(m, to->deadtics);
    }
    if (g & NPG_COUNTS) {
        msg_write_svar(m, to->frags);
        msg_write_svar(m, to->deaths);
        msg_write_svar(m, to->kills);
        msg_write_u8(m, to->ping);
    }
    if (g & NPG_FLOORS) {
        msg_write_svar(m, to->floorz);
        msg_write_svar(m, to->ceilingz);
    }
}

void net_player_read(netmsg_t *m, netplayer_t *p)
{
    unsigned g = msg_read_uvar(m);
    if (g & NPG_POS) {
        p->x += msg_read_svar(m);
        p->y += msg_read_svar(m);
        p->z += msg_read_svar(m);
    }
    if (g & NPG_MOM) {
        p->momx += msg_read_svar(m);
        p->momy += msg_read_svar(m);
        p->momz += msg_read_svar(m);
    }
    if (g & NPG_ANGLE) {
        p->angle += (uint32_t)msg_read_svar(m);
        p->pitch += msg_read_svar(m);
    }
    if (g & NPG_VIEW) {
        p->viewheight = msg_read_svar(m);
        p->deltaviewheight = msg_read_svar(m);
    }
    if (g & NPG_HEALTH) {
        p->health = (int16_t)msg_read_svar(m);
        p->armor = (int16_t)msg_read_svar(m);
        p->flags = (uint8_t)msg_read_u8(m);
    }
    if (g & NPG_AMMO)
        for (int a = 0; a < NUMAMMO; a++)
            p->ammo[a] = (int16_t)msg_read_svar(m);
    if (g & NPG_WEAPONS) {
        p->weapons = (uint16_t)msg_read_u16(m);
        p->ready = (uint8_t)msg_read_u8(m);
        p->pending = (uint8_t)msg_read_u8(m);
    }
    if (g & NPG_SCORE)
        p->score = msg_read_svar(m);
    if (g & NPG_CARDS)
        p->cards = (uint8_t)msg_read_u8(m);
    if (g & NPG_PSP) {
        p->phase = (uint8_t)msg_read_u8(m);
        p->flashtics = (uint8_t)msg_read_u8(m);
        p->psp_step = (uint16_t)msg_read_uvar(m);
        p->psp_tics = (uint16_t)msg_read_uvar(m);
        p->psp_sy = msg_read_svar(m);
    }
    if (g & NPG_TIMERS) {
        p->damagecount = (uint16_t)msg_read_uvar(m);
        p->bonustics = (uint16_t)msg_read_uvar(m);
        p->bootstics = (uint16_t)msg_read_uvar(m);
        p->invulntics = (uint16_t)msg_read_uvar(m);
        p->berserktics = (uint16_t)msg_read_uvar(m);
        p->attacktics = (uint16_t)msg_read_uvar(m);
        p->deadtics = (uint16_t)msg_read_uvar(m);
    }
    if (g & NPG_COUNTS) {
        p->frags = (int16_t)msg_read_svar(m);
        p->deaths = (int16_t)msg_read_svar(m);
        p->kills = (int16_t)msg_read_svar(m);
        p->ping = (uint8_t)msg_read_u8(m);
    }
    if (g & NPG_FLOORS) {
        p->floorz = msg_read_svar(m);
        p->ceilingz = msg_read_svar(m);
    }
}
