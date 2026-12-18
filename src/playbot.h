#ifndef FJ_PLAYBOT_H
#define FJ_PLAYBOT_H

/*
 * The play-test bot: a developer tool, built only with -DFJ_PLAYBOT=ON and never in a release.
 *
 * It plays the 32 levels in order, headless and as fast as the machine goes, along the routes
 * tools/playbot_routes.py wrote (waypoints through the doorways, to the keycards and switches,
 * and out), fighting what it sees, taking what it needs on the way, and logs per level how
 * much damage it took and from what, what it healed, the ammo spent and found, and whether it
 * got out. It is a measuring stick, not a good player: what it says about a level is for
 * comparing levels and settings, so the same bot plays every one.
 */

#include "play.h"

/* -playbot ROUTES [seed [maxtics]]: plays every level and logs to `path`. 0 if the run finished
   (whatever happened to the bot); set FJ_BOT_PROFILE to 0 (novice), 1 (average, the default) or
   2 (expert) for how well it aims and how fast it reacts. */
int playbot_run(int res, int detail, int skill, const char *routes, unsigned seed, int maxtics, const char *path);

/* Called when the player is hurt, with who by (or NULL) and how much got through the armour. */
void playbot_hurt(const mobj_t *source, int damage);

#endif
