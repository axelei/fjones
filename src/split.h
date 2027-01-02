/*
 * Split screen: two to four people at one machine, each with a gamepad and a part of the screen.
 * The first may use the keyboard and mouse instead. They are players 0 to p_locals - 1 of a game
 * of this machine alone; player 0's controls are the game's usual ones (input.c), the others' are
 * read here. Without FJ_SPLITSCREEN only split_rumble is left.
 */
#ifndef FJ_SPLIT_H
#define FJ_SPLIT_H

#include "input.h"
#include "platform.h"
#include "platform/caps.h"
#include "play.h"

#if FJ_SPLITSCREEN

/* Where the others' pads are read from: the platform's, unless a test stands in. */
typedef struct {
    int (*list)(int *ids); /* the pads connected (at most PLAT_PADS), each by a number that is not 0 */
    bool (*read)(int id, plat_pad_t *p);
} split_io_t;
extern split_io_t split_io;

/* People wanted in a game about to start: 1 (or 0) for one alone. -1: not decided, the developer's
   FJ_SPLIT (2 to 4) says. */
extern int split_asked;
int split_people(void);

/* The join screen: who plays, and with what. */
void split_join_begin(void);
/* Once a tic: reads the pads. `key` is the keyboard's "I play". */
typedef enum {
    SPLIT_JOIN_ON,    /* still joining */
    SPLIT_JOIN_BEGIN, /* a joined pad's START */
    SPLIT_JOIN_BACK   /* a pad's B with nobody in */
} split_join_t;
split_join_t split_join_update(bool key);
int split_join_count(void);
/* What player i of the list holds: the pad's number among those connected (1 up), or 0 for the keyboard. */
int split_join_pad(int i);
void split_join_done(void); /* the list is who plays the next game */

/* Puts players 1 to n - 1 in the game about to start, beside player 0; takes them out again. */
void split_add(int n);
/* The PAD_STYLE_* of player i's pad (1 and up), for what their view asks them to press. */
int split_pad_style(int i);
void split_remove(void);

/* Once a tic of a split game, menu or not: reads the others' pads. */
void split_poll(void);
/* One of them pressed START since the last poll. */
bool split_pause_hit(void);
/* The first of them left without a pad, or 0. Any free pad becomes theirs by pressing a button. */
int split_lost(void);
/* Each tic of a level, before the host runs it: their commands (none while `idle`) and their
   messages' time. */
void split_tick(bool idle);

/* Each player's map, over their own view: it follows them, and they walk on. */
bool split_map(int i);
bool split_map_any(void);
void split_map_toggle(int i);
void split_maps_close(void);

/* Where player i's view goes on a screen of sw x sh, of n players. Two: one above the other, or side
   by side. Three and four: quarters. */
void split_view(int i, int n, bool side, int sw, int sh, int *x, int *y, int *w, int *h);

#endif

/* Whether pl is one of the people at this machine: what they do counts for its achievements. */
bool split_is_local(const player_t *pl);

/* Shakes the pad of a player at this machine (nothing for anyone else): percent and milliseconds,
   as input_rumble. */
void split_rumble(const player_t *pl, int heavy, int light, int ms);

#endif
