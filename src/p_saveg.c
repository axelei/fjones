/*
 * Saved games: the whole state of a level, as Doom saves it, so loading
 * puts everything back as it was: the player, every thing (monsters
 * mid-stride, barrels mid-fuse, puffs of smoke), floors and ceilings,
 * doors and lifts on the move, the level time and the random seed.
 *
 * The file is a header (magic, version, description, level), the stats
 * the player had on entering the level (for the scoreboard), then the
 * level. Every number is stored as 32 bits little-endian whatever the
 * machine, so saves move between DOS and the other systems. Things are
 * stored by type name, so adding types to the table doesn't break saves.
 */

#include "mods.h"
#include "achievements.h"
#include "bots.h"
#include "play.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "render.h"

#define SAVE_MAGIC   "FJSV"
#define SAVE_VERSION 9 /* 2: grenades, a third ammo type; 3: the submachine gun in slot 4,
                          the plasma blaster in 6, plasma, a fourth ammo type;
                          4: cheated; 5: the difficulty, after the level;
                          6: a third keycard, the blue one;
                          7: new levels (older saves are of the old ones), lights
                          that change, more kinds of moving floors;
                          8: each sector's floor picture and damage (donuts)
                          9: the mods' maps and rules */
#define SAVE_OLDEST  7
#define NAME_LEN     16 /* thing type names, stored padded */
#define MAP_TAG      "MAP1" /* optional section at the end: the walls seen */
#define SWITCH_TAG   "SWT1" /* optional, after it: switches and buttons */
#define SECRET_TAG   "SEC1" /* optional, after it: the secrets found */
#define WALL_TAG     "WAL1" /* optional, after it: breakable walls still standing */
#define BERSERK_TAG  "BRK1" /* optional, after it: tics of berserker left */
#define ACH_TAG      "ACH1" /* optional, last: what the achievements watched on the level */
#define BOOTS_TAG    "BTS1" /* optional, after it: tics of asbestos boots left */
#define ARMOR_TAG    "ARM1" /* optional: is the armour the heavy one, now and as the level was entered */
#define INVULN_TAG   "INV1" /* optional: tics of invulnerability left */
#define TELE_TAG     "TPU1" /* optional, after ACH_TAG: the teleporters taken (for the map) */
#define BOTS_TAG     "BOT1" /* optional, after ACH_TAG: the bots of a game played with them alone */
#define LOCAL_TAG    "LOC1" /* optional, after BOTS_TAG: the others of a split screen */

saved_bots_t p_saved_bots;

/* Whether a thing goes in the save: not the other players' (bots are written apart, BOTS_TAG), nor the
   bodies they leave behind. */
static bool saved(const mobj_t *mo)
{
    return mo == players[0].mo || !p_player_shaped(mo);
}

/* --- writing ----------------------------------------------------------------- */

static FILE *out;
static bool write_ok;

static void w32(int32_t v)
{
    uint8_t b[4] = { (uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24) };
    if (fwrite(b, 1, 4, out) != 4)
        write_ok = false;
}

static void wbytes(const void *p, size_t n)
{
    if (fwrite(p, 1, n, out) != n)
        write_ok = false;
}

static void write_stats(const player_stats_t *s)
{
    w32(s->health);
    w32(s->armor);
    for (int i = 0; i < NUMAMMO; i++)
        w32(s->ammo[i]);
    for (int i = 0; i < NUMWEAPONS; i++)
        w32(s->weaponowned[i]);
    w32(s->readyweapon);
    w32((int32_t)s->score);
    w32(s->cheated);
}

/* Index of a thing in the list, or -1. */
static int32_t mobj_index(const mobj_t *target)
{
    int32_t i = 0;
    for (const mobj_t *mo = mobjs; mo; mo = mo->next) {
        if (!saved(mo))
            continue;
        if (mo == target)
            return i;
        i++;
    }
    return -1;
}

bool p_save_game(const char *path, const char *description, int level,
                 const player_stats_t *entered)
{
    out = fopen(path, "wb");
    if (!out)
        return false;
    write_ok = true;

    char desc[SAVE_DESC_LEN] = { 0 };
    snprintf(desc, sizeof desc, "%s", description);
    wbytes(SAVE_MAGIC, 4);
    w32(SAVE_VERSION);
    wbytes(desc, sizeof desc);
    w32(level);
    w32(p_skill);
    w32((int32_t)mods_hash());
    write_stats(entered);

    w32((int32_t)leveltime);
    w32((int32_t)p_get_random_seed());

    w32(numsectors);
    for (int i = 0; i < numsectors; i++) {
        w32(sectors[i].floorheight);
        w32(sectors[i].ceilingheight);
        w32(sectors[i].lightlevel);
        w32(sectors[i].floorpic); /* (a donut's ring changes both) */
        w32(sectors[i].damage);
        w32(sectors[i].newpic);
    }

    int n = p_num_movers();
    w32(n);
    for (int i = 0; i < n; i++) {
        movestate_t m;
        p_get_mover(i, &m);
        w32(m.sector);
        w32(m.kind);
        w32(m.state);
        w32(m.wait);
        w32(m.top);
        w32(m.bottom);
        w32(m.speed);
    }

    n = 0;
    for (const mobj_t *mo = mobjs; mo; mo = mo->next)
        n += saved(mo);
    w32(n);
    for (const mobj_t *mo = mobjs; mo; mo = mo->next) {
        if (!saved(mo))
            continue;
        char name[NAME_LEN] = { 0 };
        snprintf(name, sizeof name, "%s", mo->info->name);
        wbytes(name, sizeof name);
        w32(mo == players[0].mo);
        w32(mo->x);
        w32(mo->y);
        w32(mo->z);
        w32((int32_t)mo->angle);
        w32(mo->momx);
        w32(mo->momy);
        w32(mo->momz);
        w32(mo->floorz);
        w32(mo->ceilingz);
        w32(mo->flags);
        w32(mo->tics);
        w32(mo->frame);
        w32(mo->health);
        w32(mo->mstate);
        w32(mo->info->monster ? p_monster_anim(mo) : -1);
        w32(mobj_index(mo->target));
        w32(mo->movedir);
        w32(mo->movecount);
        w32(mo->waittics);
        w32(mo->spawnx);
        w32(mo->spawny);
        w32(mo->goalx);
        w32(mo->goaly);
    }

    w32(players[0].viewz);
    w32(players[0].viewheight);
    w32(players[0].deltaviewheight);
    w32(players[0].bob);
    write_stats(&players[0].stats);
    for (int i = 0; i < NUMCARDS; i++)
        w32(players[0].cards[i]);
    w32(players[0].pendingweapon);
    w32(players[0].psp.phase);
    w32(players[0].psp.step);
    w32(players[0].psp.tics);
    w32(players[0].psp.sy);
    w32(players[0].psp.flashtics);
    w32(players[0].attacktics);
    w32(players[0].bonustics);
    w32(players[0].damagecount);

    /* Added later, so older saves (without it) still load: the walls seen,
       one bit each. */
    wbytes(MAP_TAG, 4);
    w32(numlines);
    for (int i = 0; i < numlines; i += 8) {
        uint8_t bits = 0;
        for (int k = 0; k < 8 && i + k < numlines; k++)
            if (lines[i + k].flags & ML_MAPPED)
                bits |= (uint8_t)(1 << k);
        wbytes(&bits, 1);
    }

    /* Then each switch's and button's state (line_t.switchtics). */
    int switches = 0;
    for (int i = 0; i < numlines; i++)
        switches += LINE_HAS_STATE(&lines[i]);
    wbytes(SWITCH_TAG, 4);
    w32(switches);
    for (int i = 0; i < numlines; i++)
        if (LINE_HAS_STATE(&lines[i])) {
            w32(i);
            w32(lines[i].switchtics);
        }

    wbytes(SECRET_TAG, 4);
    w32(numsectors);
    for (int i = 0; i < numsectors; i += 8) {
        uint8_t b = 0;
        for (int k = 0; k < 8 && i + k < numsectors; k++)
            if (sectors[i + k].flags & SF_FOUND)
                b |= (uint8_t)(1 << k);
        wbytes(&b, 1);
    }

    int walls = 0;
    for (int i = 0; i < numsectors; i++)
        walls += (sectors[i].flags & SF_BREAKABLE) && sectors[i].health > 0;
    wbytes(WALL_TAG, 4);
    w32(walls);
    for (int i = 0; i < numsectors; i++)
        if ((sectors[i].flags & SF_BREAKABLE) && sectors[i].health > 0) {
            w32(i);
            w32(sectors[i].health);
        }

    wbytes(BERSERK_TAG, 4);
    w32(players[0].berserktics);
    wbytes(BOOTS_TAG, 4);
    w32(players[0].bootstics);
    wbytes(ARMOR_TAG, 4);
    w32(players[0].stats.armorheavy);
    w32(entered->armorheavy);
    wbytes(INVULN_TAG, 4);
    w32(players[0].invulntics);
    wbytes(ACH_TAG, 4);
    w32((int32_t)ach_level_flags());
    int taken = 0;
    for (int i = 0; i < numlines; i++)
        taken += (lines[i].flags & ML_TELEUSED) != 0;
    wbytes(TELE_TAG, 4);
    w32(taken);
    for (int i = 0; i < numlines; i++)
        if (lines[i].flags & ML_TELEUSED)
            w32(i);
    n = 0;
    for (int i = 1; i < MAXPLAYERS; i++)
        n += playeringame[i] && players[i].bot;
    if (n) {
        wbytes(BOTS_TAG, 4);
        w32(n);
        w32(bots_configured_skill());
        w32(p_rules.respawn);
        w32(p_rules.respawn_tics);
        w32(p_rules.friendly_fire);
        for (int i = 1; i < MAXPLAYERS; i++)
            if (playeringame[i] && players[i].bot) {
                write_stats(&players[i].stats);
                w32(players[i].stats.armorheavy);
            }
    }

#if FJ_SPLITSCREEN
    if (p_locals > 1) {
        wbytes(LOCAL_TAG, 4);
        w32(p_locals);
        for (int i = 1; i < p_locals; i++) {
            write_stats(&players[i].stats);
            w32(players[i].stats.armorheavy);
        }
    }
#endif

    if (fclose(out) != 0)
        write_ok = false;
    out = NULL;
    if (!write_ok)
        remove(path);
    return write_ok;
}

/* --- reading ----------------------------------------------------------------- */

static const uint8_t *in, *in_end;
static bool read_ok;

static int32_t r32(void)
{
    if (in_end - in < 4) {
        read_ok = false;
        in = in_end;
        return 0;
    }
    int32_t v = (int32_t)((uint32_t)in[0] | (uint32_t)in[1] << 8 | (uint32_t)in[2] << 16 |
                          (uint32_t)in[3] << 24);
    in += 4;
    return v;
}

static void rbytes(void *p, size_t n)
{
    if ((size_t)(in_end - in) < n) {
        read_ok = false;
        in = in_end;
        memset(p, 0, n);
        return;
    }
    memcpy(p, in, n);
    in += n;
}

static int version; /* of the save being read */
static uint32_t file_mods; /* and the mods_hash it was made with */
static int file_skill; /* its difficulty */

/* A weapon number as saved in `version`. */
static int weapon_now(int w)
{
    return version == 2 && w == 3 ? WP_LAUNCHER : w;
}

static void read_stats(player_stats_t *s)
{
    s->health = r32();
    s->armor = r32();
    if (s->armor < 0 || s->armor > ARMOR_HEAVY)
        s->armor = 0;
    s->armorheavy = false; /* said further on (ARMOR_TAG) */
    for (int i = 0; i < NUMAMMO; i++)
        s->ammo[i] = version >= 3 || i < AM_PLASMA ? r32() : 0;
    for (int i = 0; i < NUMAMMO; i++)
        if (s->ammo[i] < 0)
            s->ammo[i] = 0;
    bool owned[NUMWEAPONS];
    for (int i = 0; i < NUMWEAPONS; i++)
        owned[i] = r32() != 0;
    for (int i = 0; i < NUMWEAPONS; i++)
        s->weaponowned[i] = false;
    for (int i = 0; i < NUMWEAPONS; i++)
        if (owned[i])
            s->weaponowned[weapon_now(i)] = true;
    s->readyweapon = (weapontype_t)weapon_now(r32());
    if (s->readyweapon < 0 || s->readyweapon >= NUMWEAPONS || !weaponinfo[s->readyweapon].name) {
        read_ok = false;
        s->readyweapon = (weapontype_t)0; /* (the save is refused, but nothing may index with this) */
    }
    s->score = r32();
    s->cheated = version >= 4 ? r32() != 0 : false;
}

/* Reads a whole file; NULL if it can't be read. */
static uint8_t *slurp(const char *path, size_t *size)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return NULL;
    uint8_t *buf = NULL;
    if (fseek(f, 0, SEEK_END) == 0) {
        long n = ftell(f);
        if (n > 0 && n < (1L << 24) && fseek(f, 0, SEEK_SET) == 0 && (buf = malloc((size_t)n))) {
            if (fread(buf, 1, (size_t)n, f) == (size_t)n) {
                *size = (size_t)n;
            } else {
                free(buf);
                buf = NULL;
            }
        }
    }
    fclose(f);
    return buf;
}

/* Checks the header; leaves `in` just past it. */
static bool read_header(char desc[SAVE_DESC_LEN], int *level)
{
    char magic[4];
    rbytes(magic, 4);
    if (!read_ok || memcmp(magic, SAVE_MAGIC, 4) != 0)
        return false;
    version = r32();
    if (version < SAVE_OLDEST || version > SAVE_VERSION)
        return false;
    rbytes(desc, SAVE_DESC_LEN);
    desc[SAVE_DESC_LEN - 1] = '\0';
    *level = r32();
    file_skill = version >= 5 ? r32() : SKILL_NORMAL;
    file_mods = version >= 9 ? (uint32_t)r32() : 0;
    if (file_skill < 0 || file_skill >= NUM_SKILLS)
        return false;
    return read_ok;
}

bool p_save_info(const char *path, char desc[SAVE_DESC_LEN], int *level)
{
    size_t size;
    uint8_t *buf = slurp(path, &size);
    if (!buf)
        return false;
    in = buf;
    in_end = buf + size;
    read_ok = true;
    bool ok = read_header(desc, level);
    free(buf);
    return ok;
}

typedef struct {
    mobj_t *mo;
    int32_t target;
} loaded_t;

/* Whether a saved floor picture is one the map has (a damaged file must not point elsewhere). */
static bool floor_in_map(int pic)
{
    for (int i = 0; i < numsectors; i++)
        if (sectors[i].floorpic == pic)
            return true;
    return false;
}

const char *p_load_game(const char *path, int *level, player_stats_t *entered)
{
    size_t size;
    uint8_t *buf = slurp(path, &size);
    if (!buf)
        return "can't read the saved game";
    in = buf;
    in_end = buf + size;
    read_ok = true;

    char desc[SAVE_DESC_LEN];
    if (!read_header(desc, level) || *level < 1) {
        free(buf);
        return "not a saved game of this version";
    }
    if (file_mods != mods_hash()) {
        free(buf);
        return "saved with other mods";
    }
    read_stats(entered);
    p_skill = file_skill;

    /* From here on the current level is replaced: the map is loaded as
       new, then everything in it is set as it was saved. */
    char map[32];
    snprintf(map, sizeof map, "maps/level%02d.map", *level);
    const char *err = p_setup_level(map, NULL);
    if (err) {
        free(buf);
        return err;
    }
    while (mobjs)
        p_remove_mobj(mobjs);
    for (int i = 0; i < MAXPLAYERS; i++)
        players[i].mo = NULL;

    loaded_t *things = NULL;
    leveltime = (unsigned)r32();
    p_set_random_seed((uint32_t)r32());

    if (r32() != numsectors) {
        read_ok = false;
        goto fail;
    }
    for (int i = 0; i < numsectors; i++) {
        sectors[i].floorheight = r32();
        sectors[i].ceilingheight = r32();
        sectors[i].lightlevel = r32() & 255;
        if (version >= 8) {
            int pic = r32(), damage = r32(), newpic = r32();
            if (floor_in_map(pic))
                sectors[i].floorpic = pic;
            sectors[i].damage = damage & 255;
            sectors[i].newpic = floor_in_map(newpic) ? newpic : -1;
        }
    }

    int n = r32();
    for (int i = 0; i < n && read_ok; i++) {
        movestate_t m;
        m.sector = r32();
        m.kind = r32();
        m.state = r32();
        m.wait = r32();
        m.top = r32();
        m.bottom = r32();
        m.speed = r32();
        if (!p_add_mover(&m))
            read_ok = false;
    }

    n = r32();
    if (!read_ok || n < 0 || n > 100000 || !(things = calloc((size_t)n + 1, sizeof *things)))
        goto fail;
    /* Spawning puts each thing at the head of the list, so the last saved
       is spawned first and the list ends in the saved order. Read them all
       first. */
    typedef struct {
        char name[NAME_LEN];
        int32_t v[24];
    } raw_t;
    raw_t *raw = calloc((size_t)n + 1, sizeof *raw);
    if (!raw)
        goto fail;
    for (int i = 0; i < n; i++) {
        rbytes(raw[i].name, NAME_LEN);
        raw[i].name[NAME_LEN - 1] = '\0';
        for (int k = 0; k < 24; k++)
            raw[i].v[k] = r32();
    }
    for (int i = n - 1; i >= 0 && read_ok; i--) {
        const int32_t *v = raw[i].v;
        const mobjinfo_t *info = p_find_mobjinfo(raw[i].name);
        mobj_t *mo = info ? p_spawn_mobj(v[1], v[2], info) : NULL;
        if (!mo) {
            read_ok = false;
            break;
        }
        if (v[0]) {
            players[0].mo = mo;
            mo->player = &players[0];
        }
        mo->z = v[3];
        mo->angle = (angle_t)v[4];
        mo->momx = v[5];
        mo->momy = v[6];
        mo->momz = v[7];
        mo->floorz = v[8];
        mo->ceilingz = v[9];
        mo->flags = v[10];
        mo->tics = v[11];
        mo->frame = v[12];
        mo->health = v[13];
        if (v[14] < 0 || v[14] > MS_STUN || v[17] < 0 || v[17] > 8 /* DI_NODIR */) {
            read_ok = false;
            break;
        }
        mo->mstate = (monstate_t)v[14];
        if (info->monster) {
            if (!p_set_monster_anim(mo, v[15], v[12], v[11]))
                read_ok = false;
        } else if (info->anim) {
            if (mo->frame < 0 || mo->frame >= info->numanim)
                read_ok = false;
            else
                mo->sprite = r_sprite_num(info->anim[mo->frame]);
        }
        things[i] = (loaded_t){ mo, v[16] };
        mo->movedir = v[17];
        mo->movecount = v[18];
        mo->waittics = v[19];
        mo->spawnx = v[20];
        mo->spawny = v[21];
        mo->goalx = v[22];
        mo->goaly = v[23];
    }
    free(raw);
    for (int i = 0; i < n && read_ok; i++) {
        int32_t t = things[i].target;
        if (t >= n || t < -1)
            read_ok = false;
        else
            things[i].mo->target = t >= 0 ? things[t].mo : NULL;
    }
    if (!players[0].mo)
        read_ok = false;

    players[0].viewz = r32();
    players[0].viewheight = r32();
    players[0].deltaviewheight = r32();
    players[0].bob = r32();
    read_stats(&players[0].stats);
    for (int i = 0; i < NUMCARDS; i++)
        players[0].cards[i] = (version >= 6 || i < 2) && r32() != 0;
    int pending = r32();
    players[0].pendingweapon = pending == WP_NONE ? WP_NONE : (weapontype_t)weapon_now(pending);
    if (players[0].pendingweapon != WP_NONE &&
        (players[0].pendingweapon < 0 || players[0].pendingweapon >= NUMWEAPONS ||
         !weaponinfo[players[0].pendingweapon].name))
        read_ok = false;
    int phase = r32();
    players[0].psp.phase = (psp_phase_t)phase;
    players[0].psp.step = r32();
    if (phase < PSP_READY || phase > PSP_FIRE || players[0].psp.step < 0 ||
        players[0].psp.step >= 8 ||
        players[0].psp.step >= (weaponinfo[players[0].stats.readyweapon].numframes ? weaponinfo[players[0].stats.readyweapon].numframes : 1))
        read_ok = false;
    players[0].psp.tics = r32();
    players[0].psp.sy = r32();
    players[0].psp.flashtics = r32();
    players[0].attacktics = r32();
    players[0].bonustics = r32();
    players[0].damagecount = r32();
    if (read_ok && in_end - in >= 8 && memcmp(in, MAP_TAG, 4) == 0) {
        in += 4;
        if (r32() != numlines || in_end - in < (numlines + 7) / 8) {
            read_ok = false;
        } else {
            for (int i = 0; i < numlines; i++)
                if (in[i / 8] & (1 << (i % 8)))
                    lines[i].flags |= ML_MAPPED;
            in += (numlines + 7) / 8;
        }
    } else if (read_ok) {
        /* An older save: no map, and pickups weren't marked as the map's. */
        for (mobj_t *mo = mobjs; mo; mo = mo->next)
            if (mo->flags & MF_SPECIAL)
                mo->flags |= MF_COUNTITEM;
    }
    if (read_ok && in_end - in >= 8 && memcmp(in, SWITCH_TAG, 4) == 0) {
        in += 4;
        int switches = r32();
        if (switches < 0 || switches > numlines)
            read_ok = false;
        for (int k = 0; k < switches && read_ok; k++) {
            int i = r32(), tics = r32();
            if (i < 0 || i >= numlines || !LINE_HAS_STATE(&lines[i]) || tics < -1)
                read_ok = false;
            else
                p_set_switch(&lines[i], tics);
        }
    }
    if (read_ok && in_end - in >= 8 && memcmp(in, SECRET_TAG, 4) == 0) {
        in += 4;
        if (r32() != numsectors || in_end - in < (numsectors + 7) / 8) {
            read_ok = false;
        } else {
            for (int i = 0; i < numsectors; i++)
                if (in[i / 8] & (1 << (i % 8)))
                    sectors[i].flags |= SF_FOUND;
            in += (numsectors + 7) / 8;
        }
    }
    if (read_ok && in_end - in >= 8 && memcmp(in, WALL_TAG, 4) == 0) {
        in += 4;
        int walls = r32();
        if (walls < 0 || walls > numsectors)
            read_ok = false;
        for (int k = 0; k < walls && read_ok; k++) {
            int i = r32(), health = r32();
            if (i < 0 || i >= numsectors || !(sectors[i].flags & SF_BREAKABLE) || health < 1)
                read_ok = false;
            else
                sectors[i].health = health;
        }
    }
    if (read_ok && in_end - in >= 8 && memcmp(in, BERSERK_TAG, 4) == 0) {
        in += 4;
        players[0].berserktics = r32();
        if (players[0].berserktics < 0 || players[0].berserktics > BERSERK_TICS)
            players[0].berserktics = 0;
    }
    if (read_ok && in_end - in >= 8 && memcmp(in, BOOTS_TAG, 4) == 0) {
        in += 4;
        players[0].bootstics = r32();
        if (players[0].bootstics < 0 || players[0].bootstics > BOOTS_TICS)
            players[0].bootstics = 0;
    }
    if (read_ok && in_end - in >= 12 && memcmp(in, ARMOR_TAG, 4) == 0) {
        in += 4;
        players[0].stats.armorheavy = r32() != 0;
        entered->armorheavy = r32() != 0;
    }
    players[0].pitch = 0;      /* where you were looking isn't kept */
    players[0].invulntics = 0; /* only what the save had left, not a new level's */
    if (read_ok && in_end - in >= 8 && memcmp(in, INVULN_TAG, 4) == 0) {
        in += 4;
        players[0].invulntics = r32();
        if (players[0].invulntics < 0 || players[0].invulntics > INVULN_TICS)
            players[0].invulntics = 0;
    }
    /* What the achievements watched: a save without it counts for none of them. */
    ach_level_start(ACHF_HURT | ACHF_SHOT | ACHF_RETRY);
    if (read_ok && in_end - in >= 8 && memcmp(in, ACH_TAG, 4) == 0) {
        in += 4;
        ach_level_start((unsigned)r32() & (ACHF_HURT | ACHF_SHOT | ACHF_RETRY));
    }
    if (read_ok && in_end - in >= 8 && memcmp(in, TELE_TAG, 4) == 0) {
        in += 4;
        int taken = r32();
        if (taken < 0 || taken > numlines)
            read_ok = false;
        for (int k = 0; k < taken && read_ok; k++) {
            int i = r32();
            if (i < 0 || i >= numlines)
                read_ok = false;
            else
                lines[i].flags |= ML_TELEUSED;
        }
    }
    memset(&p_saved_bots, 0, sizeof p_saved_bots);
    if (read_ok && in_end - in >= 8 && memcmp(in, BOTS_TAG, 4) == 0) {
        in += 4;
        saved_bots_t *b = &p_saved_bots;
        b->count = r32();
        b->skill = r32();
        b->respawn = r32();
        b->respawn_tics = r32();
        b->friendly_fire = r32() != 0;
        if (b->count < 1 || b->count >= MAXPLAYERS || b->skill < 0 || b->skill >= NUM_BOT_SKILLS || b->respawn < 0 ||
            b->respawn > RESPAWN_LEVEL || b->respawn_tics < 0)
            read_ok = false;
        for (int i = 0; i < b->count && read_ok; i++) {
            read_stats(&b->stats[i]);
            b->stats[i].armorheavy = r32() != 0;
        }
    }
#if FJ_SPLITSCREEN
    if (read_ok && in_end - in >= 4 && memcmp(in, LOCAL_TAG, 4) == 0) {
        in += 4;
        const int n = (int)r32();
        for (int i = 1; i < n && n <= SPLIT_MAX && read_ok; i++) {
            read_stats(&p_saved_bots.local_stats[i]);
            p_saved_bots.local_stats[i].armorheavy = r32() != 0;
        }
        p_saved_bots.locals = read_ok && n <= SPLIT_MAX ? n : 0;
    }
#endif
    players[0].message = NULL;
    players[0].message_tics = 0;
    players[0].dead = false;
    players[0].deadtics = 0;
    level_exited = false;

fail:
    free(things);
    free(buf);
    if (!read_ok) {
        p_free_level();
        return "the saved game is damaged";
    }
    return NULL;
}
