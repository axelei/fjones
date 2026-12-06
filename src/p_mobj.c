/* Things ("map objects"): spawning, sector links and level setup. */

#include "play.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "render.h"

#define VIEWHEIGHT (41 * FRACUNIT)

static const mobjinfo_t mobjinfo[] = {
    /* name      sprite      r   h   flags                    pickup          amount score message */
    { "player",  NULL,       16, 56, MF_SOLID | MF_NODRAW,     PICKUP_NONE,    0,  0,   NULL },
    { "lamp",    "lamp",     12, 56, MF_SOLID | MF_FULLBRIGHT, PICKUP_NONE,    0,  0,   NULL },
    { "column",  "column",   12, 64, MF_SOLID,                 PICKUP_NONE,    0,  0,   NULL },
    { "barrel",  "barrel",   10, 32, MF_SOLID,                 PICKUP_NONE,    0,  0,   NULL },
    { "exit",    "exit",     16, 48, MF_SOLID | MF_EXIT,       PICKUP_NONE,    0,  0,   NULL },
    { "medkit",  "medkit",   16, 16, MF_SPECIAL,               PICKUP_HEALTH,  25, 10,  "PICKED UP A MEDKIT" },
    { "clip",    "p_clip",   12, 12, MF_SPECIAL,               PICKUP_BULLETS, 10, 10,  "PICKED UP A CLIP" },
    { "shells",  "p_shells", 12, 12, MF_SPECIAL,               PICKUP_SHELLS,  4,  20,  "PICKED UP 4 SHELLS" },
    { "shotgun", "p_sgun",   16, 12, MF_SPECIAL,               PICKUP_SHOTGUN, 8,  100, "YOU GOT THE SHOTGUN!" },
    { "redcard", "p_redcard", 12, 12, MF_SPECIAL,              PICKUP_REDCARD, 0,  50,  "PICKED UP A RED KEYCARD" },
    { "yellowcard", "p_yelcard", 12, 12, MF_SPECIAL,           PICKUP_YELLOWCARD, 0, 50, "PICKED UP A YELLOW KEYCARD" },
};

mobj_t *mobjs;
player_t player;
unsigned leveltime;
bool level_exited;

const mobjinfo_t *p_find_mobjinfo(const char *name)
{
    for (size_t i = 0; i < sizeof mobjinfo / sizeof mobjinfo[0]; i++)
        if (strcmp(mobjinfo[i].name, name) == 0)
            return &mobjinfo[i];
    return NULL;
}

void p_set_thing_position(mobj_t *mo)
{
    mo->subsector = point_in_subsector(mo->x, mo->y);
    sector_t *sec = mo->subsector->sector;
    mo->sprev = &sec->thinglist;
    mo->snext = sec->thinglist;
    if (sec->thinglist)
        sec->thinglist->sprev = &mo->snext;
    sec->thinglist = mo;
}

void p_unset_thing_position(mobj_t *mo)
{
    if (!mo->sprev)
        return;
    *mo->sprev = mo->snext;
    if (mo->snext)
        mo->snext->sprev = mo->sprev;
    mo->sprev = NULL;
    mo->snext = NULL;
}

mobj_t *p_spawn_mobj(fixed_t x, fixed_t y, const mobjinfo_t *info)
{
    int sprite = -1;
    if (info->sprite && (sprite = r_sprite_num(info->sprite)) < 0)
        return NULL;
    mobj_t *mo = calloc(1, sizeof *mo);
    if (!mo)
        return NULL;
    mo->x = x;
    mo->y = y;
    mo->radius = info->radius * FRACUNIT;
    mo->height = info->height * FRACUNIT;
    mo->info = info;
    mo->flags = info->flags;
    mo->sprite = sprite;
    p_set_thing_position(mo);
    mo->floorz = mo->subsector->sector->floorheight;
    mo->ceilingz = mo->subsector->sector->ceilingheight;
    mo->z = mo->floorz;

    mo->next = mobjs;
    if (mobjs)
        mobjs->prev = mo;
    mobjs = mo;
    return mo;
}

void p_remove_mobj(mobj_t *mo)
{
    p_unset_thing_position(mo);
    if (mo->prev)
        mo->prev->next = mo->next;
    else
        mobjs = mo->next;
    if (mo->next)
        mo->next->prev = mo->prev;
    free(mo);
}

void p_free_level(void)
{
    p_free_movers();
    while (mobjs) {
        mobj_t *next = mobjs->next;
        free(mobjs);
        mobjs = next;
    }
    memset(&player, 0, sizeof player);
    level_free();
}

const char *p_setup_level(const char *map, const player_stats_t *carry)
{
    static char error[96];

    p_free_level();
    const char *err = level_load(map);
    if (err)
        return err;

    for (int i = 0; i < nummapthings; i++) {
        const mapthing_t *mt = &mapthings[i];
        const mobjinfo_t *info = p_find_mobjinfo(mt->type);
        if (!info) {
            snprintf(error, sizeof error, "unknown thing type '%s'", mt->type);
            p_free_level();
            return error;
        }
        mobj_t *mo = p_spawn_mobj(mt->x, mt->y, info);
        if (!mo) {
            snprintf(error, sizeof error, "%s", info->sprite ? r_error() : "out of memory");
            p_free_level();
            return error;
        }
        mo->angle = mt->angle;
        if (strcmp(info->name, "player") == 0)
            player.mo = mo;
    }
    if (!player.mo) {
        p_free_level();
        return "map has no player start";
    }

    /* Settle floor and ceiling heights against nearby lines. */
    for (mobj_t *mo = mobjs; mo; mo = mo->next) {
        p_check_position(mo, mo->x, mo->y);
        mo->floorz = tmfloorz;
        mo->ceilingz = tmceilingz;
        mo->z = mo->floorz;
    }

    leveltime = 0;
    level_exited = false;
    player.stats = carry ? *carry : p_new_game_stats();
    memset(player.cards, 0, sizeof player.cards); /* keycards don't carry over */
    p_bring_up_weapon(&player);
    player.viewheight = VIEWHEIGHT;
    player.viewz = player.mo->z + VIEWHEIGHT;
    return NULL;
}
