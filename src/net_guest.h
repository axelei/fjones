#ifndef FJ_NET_GUEST_H
#define FJ_NET_GUEST_H

/*
 * Playing in somebody else's game. The guest loads the level (without what the host tells of),
 * sends what its player does, and runs only its own player's movement ahead of the host
 * (prediction): everything else is shown as the host last told, moving smoothly from one
 * frame to the next. See net_client.h for the line to the host.
 */

#include "net_client.h"

/* Loads the level the host is on (the map path) with p_guest_level set; NULL, or an error. */
/* (guest_start takes a loader, or NULL and the loader is given to guest_set_loader later.) */
typedef const char *(*guest_loader_t)(const char *map);

/* A deathmatch has just ended (the scoreboard stays up). */
bool guest_match_over(void);
/* The password the next guest_start sends (empty: none). */
void guest_set_password(const char *password);
bool guest_start(net_transport_t *tr, const net_addr_t *host, const char *name, int color,
                 guest_loader_t loader);
void guest_stop(void);
bool guest_active(void);
const net_client_t *guest_client(void);
void guest_set_loader(guest_loader_t loader);
/* The host has said to load a level that is not loaded yet; and loading it with the loader (for a
   game that loads it when it is ready: guest_start was given no loader). NULL, or an error. */
bool guest_level_pending(void);
const char *guest_load_pending(void);
/* One tic of the game: `cmd` is what the player does. False once the host is gone (see
   guest_client()->reject). */
bool guest_tick(const ticcmd_t *cmd);
/* Is the level loaded and the host sending frames? */
bool guest_playing(void);
/* Playing, but nothing has come from the host for a while: it is between levels (or stuck). */
bool guest_waiting(void);
/* The level is about to be dropped for a screen between levels: it is not to be run until the host sends another. */
void guest_level_gone(void);
/* Chat: a line to say, and the lines that came (slot of who said it). */
bool guest_say(const char *text);
bool guest_take_say(int *slot, char *text, size_t size);
/* How far the player's own position was off when the host last said where it was (map units, as
   fixed point), and how often it was set right: how good the prediction is. */
void guest_prediction_stats(fixed_t *worst, unsigned *corrections, unsigned *frames);
/* Test hook: where the host last said a thing was, by net id (false if none). */
bool guest_thing(unsigned id, fixed_t *x, fixed_t *y, fixed_t *z, const mobj_t **mo);
int guest_thing_count(void);

#endif
