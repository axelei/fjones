#ifndef FJ_NET_SERVER_H
#define FJ_NET_SERVER_H

/*
 * The host of a network game. It plays the game as it does alone, and also takes in what the
 * guests do, each tic, and tells each of them how the world looks (net_frame.h). It can play
 * itself (the console player), or only host.
 */

#include "net_frame.h"
#include "net_proto.h"

typedef struct {
    unsigned frames_sent, frames_full, bytes_frames, truncated, cmds_in, cmds_lost, cmds_merged,
        cmds_repeated, joined, left, timeouts;
    unsigned bytes_header, bytes_player, bytes_world, bytes_events, bytes_ents; /* of bytes_frames */
    int max_frame_bytes;
} sv_stats_t;

/* Starts hosting on a transport (made by the caller, which keeps it). */
bool sv_start(net_transport_t *tr, const sv_info_t *info);
void sv_stop(void);
bool sv_active(void);
/* The game's password: a guest that does not send it is turned away (empty or NULL: none). */
void sv_set_password(const char *password);
/* Puts a guest out ("kicked by the host"). `ban`: it cannot join again until the game ends
   (by its address, so another guest on the same machine is turned away too; only UDP
   and IPX are told apart, a browser guest can come back). false: no such guest. */
bool sv_kick(int slot, bool ban);
/* The guest in this slot: its name, or NULL if there is none (for a list to pick from). */
const char *sv_guest_name(int slot);
/* The level has just been set up (or changed): guests are told to load it. */
void sv_level_changed(const char *map);
/* Between levels: which screen the host is on (a scene_id), for the guests to show too. */
void sv_screen(int screen, int level, int kills, int treasure, int secrets); /* NULL: there is no level for now */
/* Between levels (no game running): keeps the guests, lets new ones in. */
void sv_idle(void);
/* Chat: a line from a player (the host's own is `consoleplayer`) goes to every guest and to `sv_say_hook`. */
void sv_say(int slot, const char *text);
extern void (*sv_say_hook)(int slot, const char *text);
/* One game tic: reads what has come, runs the game (`local`: what the host's own player does,
   NULL if there is none) and sends the frames. Replaces p_tick_one. */
void sv_tick(const ticcmd_t *local);
#if FJ_SPLITSCREEN
/* The command of a second player at this machine, for the next sv_tick. */
void sv_local_cmd(int slot, const ticcmd_t *cmd);
#endif
int sv_num_guests(void);
const sv_stats_t *sv_stats(void);
/* Test hooks: the frame the host believes a guest has (NULL if none). */
const frame_t *sv_guest_frame(int slot, uint32_t number);
/* Is the guest in this slot playing (loaded the level)? */
bool sv_guest_active(int slot);
uint32_t sv_guest_ack(int slot);
int sv_guest_ping(int slot);        /* the round trip to a guest in ms (0: not known) */
uint32_t sv_guest_latest(int slot);  /* the newest frame sent */
void sv_guest_events(int slot, uint32_t *count, uint32_t *hash); /* events told so far: how many, and a sum of them */
int sv_guest_skipped(int slot);      /* changes of it that did not fit */

#endif
