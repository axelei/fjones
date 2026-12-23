/*
 * Weapons. The first-person weapon is a small state machine: ready,
 * lowering (switching away), raising (switching to) and firing, where firing
 * steps through the weapon's frames and the shot happens on one of them.
 */

#include "frankie.h"
#include "menu.h"
#include "net_events.h"
#include "play.h"
#include <string.h>
#include "sound.h"

#include <stdio.h>

#include "render.h"

#define WEAPONBOTTOM (96 * FRACUNIT)
#define SWAPSPEED    (6 * FRACUNIT)
#define BONUSTICS    (2 * 35)

static const weaponframe_t knife_frames[] = {
    { "w_knife2", 4, false, 0 }, { "w_knife3", 4, true, 0 }, { "w_knife2", 5, false, 0 },
};
static const weaponframe_t pistol_frames[] = {
    { "w_pistol", 4, false, 0 }, { "w_pistol2", 6, true, 0 }, { "w_pistol", 4, false, 0 },
    { "w_pistol", 5, false, 0 },
};
static const weaponframe_t shotgun_frames[] = {
    { "w_sgun", 3, false, 0 }, { "w_sgun2", 7, true, 0 }, { "w_sgun3", 7, false, SFX_SHOTGUN_PUMP },
    { "w_sgun4", 7, false, 0 }, { "w_sgun3", 6, false, 0 }, { "w_sgun", 5, false, 0 },
};

/* The submachine gun: like the pistol, but a shot every 4 tics (almost
   9 a second) for as long as the trigger is held, aimed straight ahead. */
static const weaponframe_t smg_frames[] = {
    { "w_smg2", 2, true, 0 }, { "w_smg3", 2, false, 0 },
};

/* The plasma blaster: a bolt every 3 tics (almost 12 a second). */
static const weaponframe_t plasma_frames[] = {
    { "w_plas2", 2, true, 0 }, { "w_plas3", 1, false, 0 },
};

/* Fires, kicks, breaks open to take the next grenade: 53 tics, a second and a half from shot to shot. */
static const weaponframe_t launcher_frames[] = {
    { "w_gl4", 2, false, 0 }, { "w_gl2", 12, true, 0 }, { "w_gl3", 24, false, SFX_GLAUNCHER_LOAD },
    { "w_gl", 15, false, 0 },
};

#define FRAMES(f) f, (int)(sizeof f / sizeof f[0])

const weaponinfo_t weaponinfo[NUMWEAPONS] = {
    { "KNIFE",   AM_NONE,    0, "w_knife",  FRAMES(knife_frames),   NULL,       0 },
    { "PISTOL",  AM_BULLETS, 1, "w_pistol", FRAMES(pistol_frames),  "w_pflash", 5 },
    { "SHOTGUN", AM_SHELLS,  2, "w_sgun",   FRAMES(shotgun_frames), "w_sflash", 5 },
    { "SUBMACHINE GUN", AM_BULLETS, 1, "w_smg", FRAMES(smg_frames), "w_smgflash", 2 },
    { "GRENADE LAUNCHER", AM_GRENADES, 1, "w_gl", FRAMES(launcher_frames), "w_glflash", 4 },
    { "PLASMA BLASTER", AM_PLASMA, 1, "w_plas", FRAMES(plasma_frames), "w_plasflash", 2 },
};

const int maxammo[NUMAMMO] = { 200, 50, 50, 300 };

/* Resolved sprite numbers. */
static int ready_sprite[NUMWEAPONS], flash_sprite[NUMWEAPONS];
static int frame_sprite[NUMWEAPONS][8];

const char *p_init_weapons(void)
{
    static char error[96];
    for (int w = 0; w < NUMWEAPONS; w++) {
        const weaponinfo_t *wi = &weaponinfo[w];
        ready_sprite[w] = flash_sprite[w] = -1;
        if (!wi->name)
            continue;
        if ((ready_sprite[w] = r_sprite_num(wi->ready)) < 0 ||
            (wi->flash && (flash_sprite[w] = r_sprite_num(wi->flash)) < 0))
            goto fail;
        for (int i = 0; i < wi->numframes && i < 8; i++)
            if ((frame_sprite[w][i] = r_sprite_num(wi->frames[i].sprite)) < 0)
                goto fail;
    }
    return NULL;
fail:
    snprintf(error, sizeof error, "%s", r_error());
    return error;
}

player_stats_t p_new_game_stats(void)
{
    player_stats_t s = { 0 };
    s.health = 100;
    s.ammo[AM_BULLETS] = 50;
    s.weaponowned[WP_MELEE] = true;
    s.weaponowned[WP_PISTOL] = true;
    s.readyweapon = WP_PISTOL;
    return s;
}

static bool has_ammo(const player_stats_t *s, weapontype_t w)
{
    const weaponinfo_t *wi = &weaponinfo[w];
    return wi->ammo == AM_NONE || s->ammo[wi->ammo] >= wi->per_shot;
}

/* Best owned weapon with ammo, preferring the strongest; never the
   grenade launcher, which is only taken up on purpose (as in Doom). */
static weapontype_t best_weapon(const player_stats_t *s)
{
    for (int w = NUMWEAPONS - 1; w >= 0; w--)
        if (weaponinfo[w].name && w != WP_LAUNCHER && s->weaponowned[w] && has_ammo(s, (weapontype_t)w))
            return (weapontype_t)w;
    return WP_MELEE;
}

void p_bring_up_weapon(player_t *pl)
{
    pl->pendingweapon = WP_NONE;
    pl->psp.phase = PSP_RAISE;
    pl->psp.sy = WEAPONBOTTOM;
    pl->psp.flashtics = 0;
}

static void enter_frame(player_t *pl, int step)
{
    const weaponinfo_t *wi = &weaponinfo[pl->stats.readyweapon];
    pl->psp.step = step;
    pl->psp.tics = wi->frames[step].tics;
    if (pl->berserktics > 0 && pl->stats.readyweapon == WP_MELEE)
        pl->psp.tics = (pl->psp.tics + 1) / 3; /* berserk: a swing in 4 tics, not 13 */
    /* (A guest plays its own weapon ahead of the host: the animation, the flash and the sound at once; the shot,
       the ammunition and what the shot does are the host's, and come back in its pictures.) */
    if (wi->frames[step].sound && (!p_predicting || !p_replaying)) {
        sound_start(pl->mo, (sfx_id)wi->frames[step].sound);
        if (p_predicting && p_predicted_sound_hook)
            p_predicted_sound_hook(wi->frames[step].sound);
    }
    if (wi->frames[step].fire) {
        pl->psp.flashtics = wi->flashtics;
        if (!p_predicting) {
            if (wi->ammo != AM_NONE)
                pl->stats.ammo[wi->ammo] -= wi->per_shot;
            p_fire_weapon(pl);
        }
    }
}

static void start_fire(player_t *pl)
{
    pl->psp.phase = PSP_FIRE;
    enter_frame(pl, 0);
}

void p_tick_weapon(player_t *pl, const ticcmd_t *cmd)
{
    player_stats_t *s = &pl->stats;
    psprite_t *psp = &pl->psp;

    weapontype_t want = cmd->weapon;
    /* (Asking for the one in hand takes back a change under way.) */
    if (want >= 0 && want < NUMWEAPONS && weaponinfo[want].name && s->weaponowned[want] &&
        (want != s->readyweapon || pl->pendingweapon != WP_NONE))
        pl->pendingweapon = want;

    pl->attacktics = cmd->attack ? pl->attacktics + 1 : 0;
    if (psp->flashtics > 0)
        psp->flashtics--;

    if (pl->dead) { /* the weapon drops out of view */
        if (psp->sy < WEAPONBOTTOM)
            psp->sy += SWAPSPEED;
        return;
    }

    switch (psp->phase) {
    case PSP_READY:
        if (pl->pendingweapon != WP_NONE) {
            psp->phase = PSP_LOWER;
        } else if (cmd->attack) {
            if (has_ammo(s, s->readyweapon)) {
                start_fire(pl);
            } else {
                weapontype_t w = best_weapon(s);
                if (w != s->readyweapon)
                    pl->pendingweapon = w;
            }
        }
        break;
    case PSP_LOWER:
        psp->sy += SWAPSPEED;
        if (psp->sy >= WEAPONBOTTOM) {
            psp->sy = WEAPONBOTTOM;
            s->readyweapon = pl->pendingweapon;
            pl->pendingweapon = WP_NONE;
            psp->phase = PSP_RAISE;
        }
        break;
    case PSP_RAISE:
        psp->sy -= SWAPSPEED;
        if (psp->sy <= 0) {
            psp->sy = 0;
            psp->phase = PSP_READY;
        }
        break;
    case PSP_FIRE:
        if (--psp->tics > 0)
            break;
        if (psp->step + 1 < weaponinfo[s->readyweapon].numframes) {
            enter_frame(pl, psp->step + 1);
        } else if (cmd->attack && pl->pendingweapon == WP_NONE && has_ammo(s, s->readyweapon)) {
            start_fire(pl); /* held fire repeats */
        } else {
            psp->phase = PSP_READY;
        }
        break;
    }
}

int p_weapon_sprite(const player_t *pl)
{
    int w = pl->stats.readyweapon;
    return pl->psp.phase == PSP_FIRE ? frame_sprite[w][pl->psp.step] : ready_sprite[w];
}

int p_flash_sprite(const player_t *pl)
{
    return pl->psp.flashtics > 0 ? flash_sprite[pl->stats.readyweapon] : -1;
}

static bool give_ammo(player_stats_t *s, ammotype_t type, int amount)
{
    if (s->ammo[type] >= maxammo[type])
        return false;
    s->ammo[type] += p_skill == SKILL_EASY ? amount * 2 : amount; /* easy: double */
    if (s->ammo[type] > maxammo[type])
        s->ammo[type] = maxammo[type];
    return true;
}

/* To a weapon just picked up, if the options want that. */
static void switch_to(player_t *pl, weapontype_t w)
{
    if (settings.auto_switch)
        pl->pendingweapon = w;
}

weapontype_t p_cycle_weapon(const player_t *pl, int dir)
{
    const player_stats_t *s = &pl->stats;
    int from = pl->pendingweapon != WP_NONE ? pl->pendingweapon : s->readyweapon;
    for (int i = 1; i < NUMWEAPONS; i++) {
        int w = (from + (dir > 0 ? i : NUMWEAPONS - i)) % NUMWEAPONS;
        if (weaponinfo[w].name && s->weaponowned[w] && has_ammo(s, (weapontype_t)w))
            return (weapontype_t)w;
    }
    return WP_NONE;
}

#define MAX_BACKPACKS 32
static struct {
    mobj_t *mo;
    int ammo[NUMAMMO];
    bool weapons[NUMWEAPONS];
} packs[MAX_BACKPACKS];
static int next_pack;

void p_clear_backpacks(void)
{
    memset(packs, 0, sizeof packs);
    next_pack = 0;
}

void p_drop_backpack(player_t *pl)
{
    const mobjinfo_t *info = p_find_mobjinfo("backpack");
    if (!info || !pl->mo)
        return;
    mobj_t *mo = p_spawn_mobj(pl->mo->x, pl->mo->y, info);
    if (!mo)
        return;
    mo->z = pl->mo->floorz;
    int k = next_pack;
    next_pack = (next_pack + 1) % MAX_BACKPACKS;
    if (packs[k].mo) /* the oldest one goes (what it had is lost) */
        p_remove_mobj(packs[k].mo);
    packs[k].mo = mo;
    memcpy(packs[k].ammo, pl->stats.ammo, sizeof packs[k].ammo);
    memcpy(packs[k].weapons, pl->stats.weaponowned, sizeof packs[k].weapons);
    mo->health = k;
    memset(pl->stats.ammo, 0, sizeof pl->stats.ammo);
    for (int w = 0; w < NUMWEAPONS; w++)
        if (w != WP_MELEE)
            pl->stats.weaponowned[w] = false;
}

void p_player_sound(const player_t *pl, sfx_id id)
{
    if (pl == CONPLAYER)
        sound_start(NULL, id);
    else
        net_ev_own_sound((int)(pl - players), (int)id);
}

/* Picked up: its contents, the sound, the message, and it is gone. */
void p_pick_up_backpack(player_t *pl, mobj_t *pack)
{
    if (pl->dead || !p_take_backpack(pl, pack))
        return;
    p_player_sound(pl, SFX_WEAPON_PICKUP);
    pl->message = T(TXT_PICKUP_BACKPACK);
    pl->message_tics = 2 * 35;
    p_remove_mobj(pack);
}

/* One lying under a player who stands still is picked up too (walking into one does it as well). */
void p_check_backpacks(void)
{
    for (int k = 0; k < MAX_BACKPACKS; k++) {
        mobj_t *pack = packs[k].mo;
        if (!pack)
            continue;
        for (int i = 0; i < MAXPLAYERS; i++) {
            player_t *pl = &players[i];
            if (!playeringame[i] || !pl->mo || pl->dead)
                continue;
            fixed_t reach = pl->mo->radius + pack->radius;
            if (abs(pl->mo->x - pack->x) < reach && abs(pl->mo->y - pack->y) < reach &&
                pack->z < pl->mo->z + pl->mo->height && pl->mo->z < pack->z + pack->height) {
                p_pick_up_backpack(pl, pack);
                break;
            }
        }
    }
}

bool p_take_backpack(player_t *pl, mobj_t *pack)
{
    int k = pack->health;
    if (k < 0 || k >= MAX_BACKPACKS || packs[k].mo != pack)
        return true; /* (its contents were lost: it just goes) */
    player_stats_t *s = &pl->stats;
    bool got_weapon = false;
    for (int w = 0; w < NUMWEAPONS; w++)
        if (packs[k].weapons[w] && !s->weaponowned[w]) {
            s->weaponowned[w] = true;
            got_weapon = true;
        }
    for (int a = 0; a < NUMAMMO; a++) {
        s->ammo[a] += packs[k].ammo[a];
        if (s->ammo[a] > maxammo[a])
            s->ammo[a] = maxammo[a];
    }
    packs[k].mo = NULL;
    if (got_weapon)
        pl->bonustics = BONUSTICS;
    return true;
}

bool p_give_pickup(player_t *pl, const mobjinfo_t *info)
{
    player_stats_t *s = &pl->stats;
    switch (info->pickup) {
    case PICKUP_HEALTH:
        if (s->health >= 100)
            return false;
        s->health += info->amount;
        if (s->health > 100)
            s->health = 100;
        return true;
    case PICKUP_BULLETS:
        return give_ammo(s, AM_BULLETS, info->amount);
    case PICKUP_SHELLS:
        return give_ammo(s, AM_SHELLS, info->amount);
    case PICKUP_SHOTGUN:
        if (s->weaponowned[WP_SHOTGUN])
            return give_ammo(s, AM_SHELLS, info->amount);
        s->weaponowned[WP_SHOTGUN] = true;
        if (pl == CONPLAYER)
            frankie_say(VOICE_SHOTGUN);
        give_ammo(s, AM_SHELLS, info->amount);
        switch_to(pl, WP_SHOTGUN);
        pl->bonustics = BONUSTICS;
        return true;
    case PICKUP_GRENADES:
        return give_ammo(s, AM_GRENADES, info->amount);
    case PICKUP_TREASURE:
        return true; /* the score is added by whoever picks it up */
    case PICKUP_SMG:
        if (s->weaponowned[WP_SMG])
            return give_ammo(s, AM_BULLETS, info->amount);
        s->weaponowned[WP_SMG] = true;
        if (pl == CONPLAYER)
            frankie_say(VOICE_SMG);
        give_ammo(s, AM_BULLETS, info->amount);
        switch_to(pl, WP_SMG);
        pl->bonustics = BONUSTICS;
        return true;
    case PICKUP_PLASMA:
        return give_ammo(s, AM_PLASMA, info->amount);
    case PICKUP_PLASMAGUN:
        if (s->weaponowned[WP_PLASMA])
            return give_ammo(s, AM_PLASMA, info->amount);
        s->weaponowned[WP_PLASMA] = true;
        if (pl == CONPLAYER)
            frankie_say(VOICE_PLASMA);
        give_ammo(s, AM_PLASMA, info->amount);
        switch_to(pl, WP_PLASMA);
        pl->bonustics = BONUSTICS;
        return true;
    case PICKUP_LAUNCHER:
        if (s->weaponowned[WP_LAUNCHER])
            return give_ammo(s, AM_GRENADES, info->amount);
        s->weaponowned[WP_LAUNCHER] = true;
        if (pl == CONPLAYER)
            frankie_say(VOICE_LAUNCHER);
        give_ammo(s, AM_GRENADES, info->amount);
        switch_to(pl, WP_LAUNCHER);
        pl->bonustics = BONUSTICS;
        return true;
    case PICKUP_LIFEFORCE:
        if (s->health >= LIFEFORCE_HEALTH)
            return false;
        s->health = LIFEFORCE_HEALTH;
        if (pl == CONPLAYER)
            frankie_say(VOICE_LIFEFORCE);
        return true;
    case PICKUP_BOOTS:
        pl->bootstics = BOOTS_TICS; /* a second pair starts it over */
        return true;
    case PICKUP_ARMOR:
        if (s->armor >= info->amount)
            return false;
        s->armor = info->amount;
        s->armorheavy = info->amount > ARMOR_LIGHT;
        return true;
    case PICKUP_BERSERK:
        pl->berserktics = BERSERK_TICS; /* taking another starts it over */
        if (pl == CONPLAYER)
            frankie_say(VOICE_BERSERK);
        if (s->readyweapon != WP_MELEE)
            switch_to(pl, WP_MELEE); /* and the knife is drawn */
        return true;
    case PICKUP_REDCARD:
    case PICKUP_YELLOWCARD:
    case PICKUP_BLUECARD: {
        card_t card = info->pickup == PICKUP_REDCARD ? CARD_RED
                    : info->pickup == PICKUP_YELLOWCARD ? CARD_YELLOW : CARD_BLUE;
        if (p_team_has_cards()) { /* co-op: the card is the team's */
            if (p_team_cards[card])
                return false;
            p_team_cards[card] = true;
            for (int i = 0; i < MAXPLAYERS; i++)
                if (playeringame[i])
                    players[i].cards[card] = true;
            return true;
        }
        if (pl->cards[card])
            return false;
        pl->cards[card] = true;
        return true;
    }
    default:
        return false;
    }
}
