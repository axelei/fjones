#ifndef FJ_NET_EVENTS_H
#define FJ_NET_EVENTS_H

/*
 * Things that only look or sound like something (a sound, a puff of smoke, a bullet mark, a
 * shell on the floor) are not part of the picture of the world a guest is sent: the host notes
 * that they happened, and each guest near enough is told with its next frame, once, and does
 * them itself (with its own dice). A frame that is lost loses them, as a sound that was missed.
 */

#include "fixed.h"
#include "net_msg.h"
#include "play.h"

enum {
    EV_NONE,
    EV_SOUND,         /* sfx, thing (net id or 0), x, y, who (player + 1, or 0) */
    EV_EFFECT,        /* thing kind, x, y, z */
    EV_FX_CASING,     /* thing (net id), shells + 2 * count */
    EV_FX_WALL_HIT,   /* line, side, x, y, z */
    EV_FX_DEBRIS,     /* x, y, z, stone */
    EV_FX_EXPLOSION,  /* x, y, z */
    EV_FX_GLOW,       /* x, y, burst */
    EV_FX_BLOOD,      /* x, y, z, angle, pellet */
    EV_FX_LIFEFORCE,  /* x, y, z */
    EV_FX_HURT,       /* victim (player), x, y of the source */
    EV_MARK_FLOOR,    /* x, y, picture */
    EV_MARK_BLAST,    /* x, y, z, big */
    EV_MARK_BLOOD,    /* x, y, z, angle */
    EV_MARK_WALL,     /* line, side, x, y, z */
    EV_MESSAGE,       /* (for one player) text, tics: a message on the screen */
    EV_MATCH,         /* (for one player) winner (player + 1, 0: nobody): a match is over */
    EV_VOICE,         /* (for one player) what Frankie remarks on (frankie_told) */
    EV_COUNT
};

#define NET_EV_ARGS 6

typedef struct {
    int type;
    int32_t a[NET_EV_ARGS];
    int nargs;
} net_event_t;

/* Is the host noting events? (A game with guests.) */
extern bool net_ev_recording;

/* Starts and stops noting; clears what was noted. */
bool net_ev_start(void);
void net_ev_stop(void);
/* Notes one: `x`, `y` where it happened (map units, to tell who is near enough), `only`
   (player + 1) if it is for one player alone, and its arguments, in eighths of a unit for the
   places. */
void net_ev_add(int type, fixed_t x, fixed_t y, int only, int nargs, const int32_t *args);
/* How many of each kind were written to guests, and their bytes (for reports). */
extern unsigned net_ev_written[EV_COUNT], net_ev_bytes[EV_COUNT], net_ev_recorded[EV_COUNT], net_ev_skipped[EV_COUNT];
const char *net_ev_name(int type);
/* A running sum of events (the tests compare what was sent with what was taken). */
uint32_t event_hash(uint32_t h, const net_event_t *ev);
/* The newest number given to an event. */
uint32_t net_ev_newest(void);
/* Writes the events after `*seq` that are near (x, y) and for `slot`, as far as `budget` bytes go;
   `*seq` becomes the last looked at. Returns how many. */
int net_ev_write(netmsg_t *m, uint32_t *seq, fixed_t x, fixed_t y, fixed_t near, int slot, int budget);
/* Reads what net_ev_write wrote, calling `fn` for each; false if damaged. */
bool net_ev_read(netmsg_t *m, void (*fn)(const net_event_t *ev, void *user), void *user);

/* What the game calls where it does something that looks or sounds (cheap when not noting). */
static inline int32_t net_ev_pos(fixed_t v)
{
    return (int32_t)(v >> 13);
}
static inline fixed_t net_ev_unpos(int32_t v)
{
    return (fixed_t)((uint32_t)v << 13);
}
void net_ev_sound(const mobj_t *origin, int sfx);
void net_ev_sound_at(fixed_t x, fixed_t y, int sfx);
/* A sound for one player alone, heard centred: what it picks up. */
void net_ev_own_sound(int slot, int sfx);
void net_ev_effect(fixed_t x, fixed_t y, fixed_t z, const mobjinfo_t *info);
void net_ev_message(int slot, int text, int tics);
void net_ev_match(int slot, int winner);
void net_ev_voice(int slot, int what);

/* The game files that do these things call the ones below instead (net_hooks.h): each notes the
   event, then does it here as before. */
void ne_fx_casing(const mobj_t *shooter, bool shells, int count);
void ne_fx_wall_hit(const line_t *ld, int side, fixed_t x, fixed_t y, fixed_t z);
void ne_fx_debris(fixed_t x, fixed_t y, fixed_t z, bool stone);
void ne_fx_explosion(fixed_t x, fixed_t y, fixed_t z);
void ne_fx_glow(fixed_t x, fixed_t y, bool burst);
void ne_fx_blood(fixed_t x, fixed_t y, fixed_t z, angle_t angle, bool pellet);
void ne_fx_lifeforce(fixed_t x, fixed_t y, fixed_t z);
void ne_fx_hurt(const player_t *victim, const mobj_t *source);
void ne_mark_floor(fixed_t x, fixed_t y, int pic);
void ne_mark_blast(fixed_t x, fixed_t y, fixed_t z, bool big);
void ne_mark_blood(fixed_t x, fixed_t y, fixed_t z, angle_t angle);
void ne_mark_wall_hit(const line_t *ld, int side, fixed_t x, fixed_t y, fixed_t z);

#endif
