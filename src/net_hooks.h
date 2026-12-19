#ifndef FJ_NET_HOOKS_H
#define FJ_NET_HOOKS_H

/*
 * Included at the end of the includes of the files that make things look or sound (shots,
 * blasts, deaths): their calls to the looks go through net_events.c, which notes them for the
 * guests of a network game. Not for the files that run on every machine on their own (the
 * ambient critters, the effects themselves).
 */

#include "fx.h"
#include "marks.h"
#include "net_events.h"

#define p_fx_casing ne_fx_casing
#define p_fx_wall_hit ne_fx_wall_hit
#define p_fx_debris ne_fx_debris
#define p_fx_explosion ne_fx_explosion
#define p_fx_glow ne_fx_glow
#define p_fx_blood ne_fx_blood
#define p_fx_lifeforce ne_fx_lifeforce
#define p_fx_hurt ne_fx_hurt
#define p_mark_floor ne_mark_floor
#define p_mark_blast ne_mark_blast
#define p_mark_blood ne_mark_blood
#define p_mark_wall_hit ne_mark_wall_hit

#endif
