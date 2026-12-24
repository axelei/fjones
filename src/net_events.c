#include "net_events.h"

#include <stdlib.h>
#include <string.h>

#define RING 256   /* events kept (a power of 2) */

bool net_ev_recording;

typedef struct {
    uint32_t seq;
    fixed_t x, y;
    uint8_t type, only, nargs;
    int32_t a[NET_EV_ARGS];
} rec_t;

static rec_t *ring;
static uint32_t newest;

/* How each kind is written: u = unsigned, s = signed, per argument. */
static const char *const formats[EV_COUNT] = {
    [EV_NONE] = "",
    [EV_SOUND] = "uussu",
    [EV_EFFECT] = "usss",
    [EV_FX_CASING] = "uu",
    [EV_FX_WALL_HIT] = "uusss",
    [EV_FX_DEBRIS] = "sssu",
    [EV_FX_EXPLOSION] = "sss",
    [EV_FX_GLOW] = "ssu",
    [EV_FX_BLOOD] = "sssuu",
    [EV_FX_LIFEFORCE] = "sss",
    [EV_FX_HURT] = "uss",
    [EV_MARK_FLOOR] = "ssu",
    [EV_MARK_BLAST] = "sssu",
    [EV_MARK_BLOOD] = "sssu",
    [EV_MARK_WALL] = "uusss",
    [EV_MESSAGE] = "uu",
    [EV_MATCH] = "u",
    [EV_VOICE] = "u",
};

unsigned net_ev_written[EV_COUNT], net_ev_bytes[EV_COUNT], net_ev_recorded[EV_COUNT], net_ev_skipped[EV_COUNT];

/* What is only to look at (a hit mark, a stain, a shell on the floor) goes last: it is left out, not put off, when a
   frame's events are taking the room, so that on a slow line it does not hold up what a player needs to know. */
static bool cosmetic(int type)
{
    switch (type) {
    case EV_FX_WALL_HIT:
    case EV_FX_DEBRIS:
    case EV_FX_CASING:
    case EV_MARK_FLOOR:
    case EV_MARK_BLAST:
    case EV_MARK_BLOOD:
    case EV_MARK_WALL:
        return true;
    default:
        return false;
    }
}
#define COSMETIC_SHARE 60 /* percent of a frame's room for events that the cosmetic ones may use */

const char *net_ev_name(int type)
{
    static const char *const names[EV_COUNT] = { "none", "sound", "effect", "casing", "wall_hit", "debris", "explosion",
                                                 "glow", "blood", "lifeforce", "hurt", "mark_floor", "mark_blast",
                                                 "mark_blood", "mark_wall", "message", "match", "voice" };
    return type >= 0 && type < EV_COUNT ? names[type] : "?";
}

bool net_ev_start(void)
{
    net_ev_stop();
    ring = calloc(RING, sizeof *ring);
    net_ev_recording = ring != NULL;
    newest = 0;
    return net_ev_recording;
}

void net_ev_stop(void)
{
    net_ev_recording = false;
    free(ring);
    ring = NULL;
}

uint32_t event_hash(uint32_t h, const net_event_t *ev)
{
    h = (h ^ (uint32_t)ev->type) * 16777619u;
    for (int i = 0; i < ev->nargs; i++)
        h = (h ^ (uint32_t)ev->a[i]) * 16777619u;
    return h;
}

uint32_t net_ev_newest(void)
{
    return newest;
}

void net_ev_add(int type, fixed_t x, fixed_t y, int only, int nargs, const int32_t *args)
{
    if (!ring || type <= EV_NONE || type >= EV_COUNT || nargs > NET_EV_ARGS)
        return;
    rec_t *r = &ring[(newest + 1) & (RING - 1)];
    r->seq = ++newest;
    r->x = x;
    r->y = y;
    r->type = (uint8_t)type;
    r->only = (uint8_t)only;
    r->nargs = (uint8_t)nargs;
    net_ev_recorded[type]++;
    memcpy(r->a, args, (size_t)nargs * sizeof *args);
}

int net_ev_write(netmsg_t *m, uint32_t *seq, fixed_t x, fixed_t y, fixed_t near, int slot, int budget)
{
    uint8_t buf[600];
    netmsg_t b;
    if (budget > (int)sizeof buf)
        budget = (int)sizeof buf;
    msg_init(&b, buf, budget > 4 ? budget - 4 : 0);
    int n = 0;
    uint32_t from = *seq;
    if (!ring) {
        msg_write_uvar(m, 0);
        return 0;
    }
    if (newest - from > RING - 1)
        from = newest - (RING - 1); /* the older ones are gone */
    uint32_t last = from;
    for (uint32_t s = from + 1; s <= newest; s++) {
        const rec_t *r = &ring[s & (RING - 1)];
        if (r->seq != s)
            continue;
        last = s;
        if (r->only && r->only != slot + 1)
            continue;
        if (!r->only && (r->x - x > near || x - r->x > near || r->y - y > near || y - r->y > near))
            continue;
        uint8_t e[64];
        netmsg_t em;
        msg_init(&em, e, sizeof e);
        msg_write_u8(&em, r->type);
        const char *f = formats[r->type];
        for (int i = 0; i < r->nargs && f[i]; i++) {
            if (f[i] == 'u')
                msg_write_uvar(&em, (uint32_t)r->a[i]);
            else
                msg_write_svar(&em, r->a[i]);
        }
        static int no_priority = -1;
        if (no_priority < 0)
            no_priority = getenv("FJ_NET_NOPRIO") != NULL; /* (tests: how a line does without it) */
        if (!no_priority && cosmetic(r->type) && b.cursize + em.cursize > b.maxsize * COSMETIC_SHARE / 100) {
            net_ev_skipped[r->type]++; /* (passed over, as the ones too far away are) */
            continue;
        }
        if (b.cursize + em.cursize > b.maxsize) {
            last = s - 1; /* the rest is for the next time */
            break;
        }
        msg_write_bytes(&b, e, em.cursize);
        net_ev_written[r->type]++;
        net_ev_bytes[r->type] += (unsigned)em.cursize;
        n++;
    }
    *seq = last;
    msg_write_uvar(m, (uint32_t)n);
    msg_write_bytes(m, buf, b.cursize);
    return n;
}

bool net_ev_read(netmsg_t *m, void (*fn)(const net_event_t *ev, void *user), void *user)
{
    unsigned n = msg_read_uvar(m);
    if (m->badread || n > 512)
        return false;
    for (unsigned i = 0; i < n; i++) {
        net_event_t ev;
        memset(&ev, 0, sizeof ev);
        ev.type = (int)msg_read_u8(m);
        if (ev.type <= EV_NONE || ev.type >= EV_COUNT)
            return false;
        const char *f = formats[ev.type];
        for (ev.nargs = 0; f[ev.nargs]; ev.nargs++)
            ev.a[ev.nargs] = f[ev.nargs] == 'u' ? (int32_t)msg_read_uvar(m) : msg_read_svar(m);
        if (m->badread)
            return false;
        if (fn)
            fn(&ev, user);
    }
    return true;
}

/* --- the game's calls ---------------------------------------------------------------------------- */

static int slot_of(const mobj_t *mo)
{
    return mo && mo->player ? (int)(mo->player - players) + 1 : 0;
}

#define NOTE(type, x, y, only, ...)                                                                \
    do {                                                                                           \
        int32_t args_[] = { __VA_ARGS__ };                                                         \
        net_ev_add(type, x, y, only, (int)(sizeof args_ / sizeof *args_), args_);                  \
    } while (0)

void net_ev_sound(const mobj_t *origin, int sfx)
{
    if (!net_ev_recording || !origin)
        return;
    NOTE(EV_SOUND, origin->x, origin->y, 0, sfx, origin->netid, net_ev_pos(origin->x),
         net_ev_pos(origin->y), slot_of(origin));
}

void net_ev_sound_at(fixed_t x, fixed_t y, int sfx)
{
    if (!net_ev_recording)
        return;
    NOTE(EV_SOUND, x, y, 0, sfx, 0, net_ev_pos(x), net_ev_pos(y), 0);
}

void net_ev_own_sound(int slot, int sfx)
{
    if (!net_ev_recording)
        return;
    int32_t args[5] = { sfx, 0, 0, 0, slot + 1 }; /* no thing and a player: the guest's own */
    net_ev_add(EV_SOUND, 0, 0, slot + 1, 5, args);
}

void net_ev_message(int slot, int text, int tics)
{
    if (!net_ev_recording)
        return;
    int32_t args[2] = { text, tics };
    net_ev_add(EV_MESSAGE, 0, 0, slot + 1, 2, args);
}

void net_ev_match(int slot, int winner)
{
    if (!net_ev_recording)
        return;
    int32_t args[1] = { winner + 1 };
    net_ev_add(EV_MATCH, 0, 0, slot + 1, 1, args);
}

void net_ev_voice(int slot, int what)
{
    if (!net_ev_recording)
        return;
    int32_t args[1] = { what };
    net_ev_add(EV_VOICE, 0, 0, slot + 1, 1, args);
}

void net_ev_effect(fixed_t x, fixed_t y, fixed_t z, const mobjinfo_t *info)
{
    int index = p_mobjinfo_index(info);
    if (!net_ev_recording || index < 0)
        return;
    NOTE(EV_EFFECT, x, y, 0, index, net_ev_pos(x), net_ev_pos(y), net_ev_pos(z));
}

#include "fx.h"
#include "marks.h"

void ne_fx_casing(const mobj_t *shooter, bool shells, int count)
{
    if (net_ev_recording)
        NOTE(EV_FX_CASING, shooter->x, shooter->y, 0, shooter->netid, (shells ? 1 : 0) + 2 * count);
    p_fx_casing(shooter, shells, count);
}

void ne_fx_wall_hit(const line_t *ld, int side, fixed_t x, fixed_t y, fixed_t z)
{
    if (net_ev_recording)
        NOTE(EV_FX_WALL_HIT, x, y, 0, (int32_t)(ld - lines), side, net_ev_pos(x), net_ev_pos(y), net_ev_pos(z));
    p_fx_wall_hit(ld, side, x, y, z);
}

void ne_fx_debris(fixed_t x, fixed_t y, fixed_t z, bool stone)
{
    if (net_ev_recording)
        NOTE(EV_FX_DEBRIS, x, y, 0, net_ev_pos(x), net_ev_pos(y), net_ev_pos(z), stone);
    p_fx_debris(x, y, z, stone);
}

void ne_fx_explosion(fixed_t x, fixed_t y, fixed_t z)
{
    if (net_ev_recording)
        NOTE(EV_FX_EXPLOSION, x, y, 0, net_ev_pos(x), net_ev_pos(y), net_ev_pos(z));
    p_fx_explosion(x, y, z);
}

void ne_fx_glow(fixed_t x, fixed_t y, bool burst)
{
    /* (a bolt in flight glows every tic: guests do that for the bolts they have) */
    if (net_ev_recording && burst)
        NOTE(EV_FX_GLOW, x, y, 0, net_ev_pos(x), net_ev_pos(y), burst);
    p_fx_glow(x, y, burst);
}

void ne_fx_blood(fixed_t x, fixed_t y, fixed_t z, angle_t angle, bool pellet)
{
    if (net_ev_recording)
        NOTE(EV_FX_BLOOD, x, y, 0, net_ev_pos(x), net_ev_pos(y), net_ev_pos(z), (int32_t)(angle >> 16), pellet);
    p_fx_blood(x, y, z, angle, pellet);
}

void ne_fx_lifeforce(fixed_t x, fixed_t y, fixed_t z)
{
    if (net_ev_recording)
        NOTE(EV_FX_LIFEFORCE, x, y, 0, net_ev_pos(x), net_ev_pos(y), net_ev_pos(z));
    p_fx_lifeforce(x, y, z);
}

void ne_fx_hurt(const player_t *victim, const mobj_t *source)
{
    if (net_ev_recording && victim->mo) {
        fixed_t sx = source ? source->x : victim->mo->x, sy = source ? source->y : victim->mo->y;
        int slot = (int)(victim - players);
        NOTE(EV_FX_HURT, victim->mo->x, victim->mo->y, slot + 1, slot, net_ev_pos(sx), net_ev_pos(sy));
    }
    p_fx_hurt(victim, source);
}

void ne_mark_floor(fixed_t x, fixed_t y, int pic)
{
    if (net_ev_recording)
        NOTE(EV_MARK_FLOOR, x, y, 0, net_ev_pos(x), net_ev_pos(y), pic);
    p_mark_floor(x, y, pic);
}

void ne_mark_blast(fixed_t x, fixed_t y, fixed_t z, bool big)
{
    if (net_ev_recording)
        NOTE(EV_MARK_BLAST, x, y, 0, net_ev_pos(x), net_ev_pos(y), net_ev_pos(z), big);
    p_mark_blast(x, y, z, big);
}

void ne_mark_blood(fixed_t x, fixed_t y, fixed_t z, angle_t angle)
{
    if (net_ev_recording)
        NOTE(EV_MARK_BLOOD, x, y, 0, net_ev_pos(x), net_ev_pos(y), net_ev_pos(z), (int32_t)(angle >> 16));
    p_mark_blood(x, y, z, angle);
}

void ne_mark_wall_hit(const line_t *ld, int side, fixed_t x, fixed_t y, fixed_t z)
{
    if (net_ev_recording)
        NOTE(EV_MARK_WALL, x, y, 0, (int32_t)(ld - lines), side, net_ev_pos(x), net_ev_pos(y), net_ev_pos(z));
    p_mark_wall_hit(ld, side, x, y, z);
}
