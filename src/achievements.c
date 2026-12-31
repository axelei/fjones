/*
 * The achievements (see achievements.h). The file is text: "u <name>" for each
 * one unlocked, "k <kills>" and "s <levels whose secrets were all found, as
 * bits>".
 */

#include "modrules.h"
#include "pak.h"
#include "achievements.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "game.h"
#include "platform.h"
#include "play.h"

/* The names in the file: they stay as they are, whatever the list becomes. */
static const char *const names[ACH_COUNT] = {
    "level1",  "level8",   "level16",   "level24",    "level32", "hardgame",
    "secrets", "treasure", "perfect",   "allsecrets",
    "kills100", "kills1000", "kills10000", "grenade", "knife",
    "unhurt",  "quick",    "hardfirst",
    "coop",    "deathmatch", "dmbots",
};

static bool got[ACH_COUNT];
static long kills;
static uint32_t secret_levels;
static bool loaded, disabled, unsaved;
static unsigned level_flags;
static uint8_t queue[ACH_COUNT];
static int queued;

static void file_path(char *buf, size_t size)
{
    snprintf(buf, size, "%sFJACH.DAT", plat_save_dir());
}

static void load(void)
{
    if (loaded)
        return;
    loaded = true;
    char path[512], line[64];
    file_path(path, sizeof path);
    FILE *f = fopen(path, "r");
    if (!f)
        return;
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = '\0';
        if (line[0] == '\0' || line[1] != ' ')
            continue;
        const char *value = line + 2;
        if (line[0] == 'u') {
            for (int i = 0; i < ACH_COUNT; i++)
                if (strcmp(value, names[i]) == 0)
                    got[i] = true;
        } else if (line[0] == 'k') {
            kills = atol(value);
        } else if (line[0] == 's') {
            secret_levels = (uint32_t)strtoul(value, NULL, 10);
        }
    }
    fclose(f);
}

static void store(void)
{
    if (disabled)
        return;
    char path[512];
    file_path(path, sizeof path);
    FILE *f = fopen(path, "w");
    if (!f)
        return;
    for (int i = 0; i < ACH_COUNT; i++)
        if (got[i])
            fprintf(f, "u %s\n", names[i]);
    fprintf(f, "k %ld\ns %lu\n", kills, (unsigned long)secret_levels);
    fclose(f);
    plat_save_committed(path, NULL);
    unsaved = false;
}

/* Is anything being counted? */
static bool counting(void)
{
    load();
    return !disabled && !players[consoleplayer].stats.cheated && !pak_has_loose_maps() && !modrules_active(); /* (the game's mark, which its saves keep) */
}

void ach_unlock(ach_t a)
{
    if (a < 0 || a >= ACH_COUNT || !counting() || got[a])
        return;
    got[a] = true;
    if (queued < ACH_COUNT)
        queue[queued++] = (uint8_t)a;
    store();
}

bool ach_unlocked(ach_t a)
{
    load();
    return a >= 0 && a < ACH_COUNT && got[a];
}

int ach_peek(int i)
{
    return i >= 0 && i < queued ? queue[i] : -1;
}

int ach_pop(void)
{
    int a = ach_peek(0);
    if (a >= 0)
        memmove(queue, queue + 1, (size_t)--queued);
    return a;
}

void ach_kill(void)
{
    if (!counting())
        return;
    kills++;
    unsaved = true; /* (written at the end of the level: not at every kill) */
    if (kills >= 100)
        ach_unlock(ACH_KILLS100);
    if (kills >= 1000)
        ach_unlock(ACH_KILLS1000);
    if (kills >= 10000)
        ach_unlock(ACH_KILLS10000);
}

void ach_level_secrets(int n)
{
    if (n < 1 || n > NUM_LEVELS || !counting())
        return;
    secret_levels |= (uint32_t)1 << (n - 1);
    unsaved = true;
    if (secret_levels == 0xFFFFFFFFu >> (32 - NUM_LEVELS))
        ach_unlock(ACH_ALL_SECRETS);
}

void ach_level_start(unsigned flags)
{
    level_flags = flags;
}

void ach_level_note(unsigned flag)
{
    level_flags |= flag;
}

unsigned ach_level_flags(void)
{
    return level_flags;
}

void ach_disable(void)
{
    disabled = true;
}

void ach_flush(void)
{
    if (unsaved)
        store();
}
