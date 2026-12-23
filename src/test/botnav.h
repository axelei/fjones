/*
 * Path finding for the play-test bot (developer builds only, -DFJ_PLAYBOT=ON).
 *
 * The level is laid over with a grid of 8-unit cells. A cell can be stood on when the player's own
 * box fits there by the same rules as p_check_position (walls, blocking lines, solid scenery,
 * headroom); doors, lifts and moving floors count as open when they can open, so what is found
 * is "can it ever be got to". Each search then looks at the level as it is now: a locked door
 * is shut to someone without the key, a floor or door only a switch moves is shut until it has
 * moved. A teleporter is a one-way edge to its pad.
 */

#ifndef BOTNAV_H
#define BOTNAV_H

#include <stdbool.h>

#define NAV_CELL 8 /* map units */
#define NAV_COST_UNIT 8

void nav_init(void);     /* once a level is loaded */
void nav_shutdown(void);

/* How much wider than the player the box is taken to be (0 for the real box). */
void nav_set_margin(int units);

/* Finds the cost from (sx, sy) to every cell, up to maxcost. open_all: take every lock and
   every switch-moved sector as open (for "is it connected at all"). */
void nav_flood(double sx, double sy, unsigned maxcost, bool open_all);

/* The cheapest settled cell within `radius` units of (x, y): its cost and index. */
bool nav_reach(double x, double y, double radius, unsigned *cost, int *cell);

/* The way from the flood's start to a cell: up to `max` points, ending where a teleporter
   would send it (hop is set then, and the last point is the line to cross). */
int nav_path(int cell, double *px, double *py, int max, bool *hop);

/* Can the player walk straight from one point to the other over passable cells? */
bool nav_clear_line(double x0, double y0, double x1, double y1);

/* This cell and what is round it can't be got through, for a while (a spot the bot got stuck at). */
void nav_penalize(double x, double y, double radius, int until_tic);
void nav_tick(int tic);
void nav_clear_penalties(void);

/* Is the cell there passable at all (ignoring locks and moving floors)? */
bool nav_cell_ok(double x, double y);

/* How many cells a flood has settled; the grid's size. */
int nav_settled(void);
int nav_cells(void);

#include <stdint.h>
void nav_touched(uint8_t *out, int nsec);

void nav_debug_sector(int sector, const char *path);
void nav_frontier(const char *path);
void nav_snapshot(void);
void nav_gap_report(const char *path);
void nav_set_thrown(int tag, bool on);
bool nav_is_thrown(int tag);
void nav_set_breakables_open(bool on);
bool nav_block_report(double sx, double sy, double tx, double ty, const char *path, bool say);

void nav_dump_pgm(const char *path);

void nav_why(double x, double y, const char *path);

int nav_choke_points(int cell, int real_margin, double *xs, double *ys, int max);

#endif
