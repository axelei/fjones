/* See modrules.h. */
#include "modrules.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ambient.h"
#include "game.h"
#include "pak.h"
#include "play.h"

#define FILE_NAME "rules.ini"

int num_levels = NUM_LEVELS;

static bool active;
static char *given_name[MAX_LEVELS];
static signed char given_sky[MAX_LEVELS];
static bool sky_given[MAX_LEVELS];

bool modrules_active(void)
{
    return active;
}

const char *modrules_level_name(int n)
{
    return n >= 1 && n <= MAX_LEVELS ? given_name[n - 1] : NULL;
}

int modrules_weather(int n)
{
    return n >= 1 && n <= MAX_LEVELS && sky_given[n - 1] ? given_sky[n - 1] : -1;
}

/* A whole number of low..high. */
static bool number(const char *s, int low, int high, int *out)
{
    char *end;
    long v = strtol(s, &end, 10);
    if (end == s || *end || v < low || v > high)
        return false;
    *out = (int)v;
    return true;
}

/* "7" or "3-15". */
static bool range(const char *s, int *low, int *high)
{
    char *end;
    long a = strtol(s, &end, 10), b = a;
    if (end == s)
        return false;
    while (*end == ' ')
        end++;
    if (*end == '-') {
        const char *rest = end + 1;
        b = strtol(rest, &end, 10);
        if (end == rest)
            return false;
    }
    if (*end || a < 0 || b < a || b > 10000)
        return false;
    *low = (int)a;
    *high = (int)b;
    return true;
}

#define UNKNOWN "unknown key"
#define BAD     "bad value"

static const char *set_number(int *field, const char *value, int low, int high)
{
    return number(value, low, high, field) ? NULL : BAD;
}

static const char *monster_key(mobjinfo_t *info, const char *key, const char *value)
{
    monsterinfo_t *m = info->monster;
    if (!strcmp(key, "health"))
        return set_number(&m->health, value, 1, 30000);
    if (!strcmp(key, "speed"))
        return set_number(&m->speed, value, 0, 32);
    if (!strcmp(key, "damage"))
        return range(value, &m->damage_min, &m->damage_max) ? NULL : BAD;
    if (!strcmp(key, "lob_damage") && m->lob)
        return range(value, &m->lob_damage_min, &m->lob_damage_max) ? NULL : BAD;
    if (!strcmp(key, "pellets"))
        return set_number(&m->pellets, value, 0, 16);
    if (!strcmp(key, "aim_error") && m->aim_error)
        return set_number(&m->aim_error, value, 1, 45);
    if (!strcmp(key, "score"))
        return set_number(&info->score, value, 0, 1000000);
    if (!strcmp(key, "drop")) {
        const mobjinfo_t *drop = p_find_mobjinfo(value);
        if (!strcmp(value, "none"))
            m->drop = NULL;
        else if (drop && !drop->monster && (drop->flags & MF_SPECIAL))
            m->drop = drop->name;
        else
            return BAD;
        return NULL;
    }
    return UNKNOWN;
}

static const char *thing_key(mobjinfo_t *info, const char *key, const char *value)
{
    if (!strcmp(key, "amount") && info->pickup != PICKUP_NONE)
        return set_number(&info->amount, value, 0, 1000);
    if (!strcmp(key, "score"))
        return set_number(&info->score, value, 0, 1000000);
    if (!strcmp(key, "health") && info->health)
        return set_number(&info->health, value, 1, 30000);
    if (!strcmp(key, "speed") && info->speed)
        return set_number(&info->speed, value, 1, 64);
    if (!strcmp(key, "splash") && info->splash)
        return set_number(&info->splash, value, 0, 10000);
    return UNKNOWN;
}

static const char *weapon_key(int w, const char *key, const char *value)
{
    weaponinfo_t *wi = &weaponinfo[w];
    if (!strcmp(key, "damage")) {
        if (w != WP_LAUNCHER)
            return set_number(&wi->damage, value, 0, 10000);
        mobjinfo_t *grenade = p_rules_thing("grenade");
        return grenade ? set_number(&grenade->splash, value, 0, 10000) : UNKNOWN;
    }
    if (!strcmp(key, "dice") && w != WP_LAUNCHER)
        return set_number(&wi->dice, value, 1, 100);
    if (!strcmp(key, "pellets") && w == WP_SHOTGUN)
        return set_number(&wi->pellets, value, 1, 32);
    if (!strcmp(key, "ammo") && wi->ammo != AM_NONE)
        return set_number(&wi->per_shot, value, 0, 50);
    return UNKNOWN;
}

static const char *level_key(const char *key, const char *value)
{
    static const char *const skies[] = { "clear", "rain", "snow" };
    static const int kinds[] = { WEATHER_CLEAR, WEATHER_RAIN, WEATHER_SNOW };
    int n;
    if (!strcmp(key, "count"))
        return set_number(&num_levels, value, 1, MAX_LEVELS);
    if (!strncmp(key, "level", 5) && number(key + 5, 1, MAX_LEVELS, &n)) {
        free(given_name[n - 1]);
        given_name[n - 1] = malloc(32);
        if (given_name[n - 1])
            snprintf(given_name[n - 1], 32, "%s", value);
        return NULL;
    }
    if (!strncmp(key, "weather", 7) && number(key + 7, 1, MAX_LEVELS, &n)) {
        for (int i = 0; i < 3; i++)
            if (!strcmp(value, skies[i])) {
                given_sky[n - 1] = (signed char)kinds[i];
                sky_given[n - 1] = true;
                return NULL;
            }
        return BAD;
    }
    return UNKNOWN;
}

/* One line under [section]: NULL if it was applied, else why not. */
static const char *apply(const char *section, const char *key, const char *value)
{
    static const char *const weapons[NUMWEAPONS] = { "knife", "pistol", "shotgun", "smg", "launcher", "plasma" };
    static const char *const ammo[NUMAMMO] = { "bullets", "shells", "grenades", "plasma" };
    if (!strncmp(section, "monster ", 8)) {
        mobjinfo_t *info = p_rules_thing(section + 8);
        return info && info->monster ? monster_key(info, key, value) : "unknown monster";
    }
    if (!strncmp(section, "thing ", 6)) {
        mobjinfo_t *info = p_rules_thing(section + 6);
        return info && !info->monster ? thing_key(info, key, value) : "unknown thing";
    }
    if (!strncmp(section, "weapon ", 7)) {
        for (int w = 0; w < NUMWEAPONS; w++)
            if (!strcmp(section + 7, weapons[w]))
                return weapon_key(w, key, value);
        return "unknown weapon";
    }
    if (!strcmp(section, "ammo")) {
        for (int a = 0; a < NUMAMMO; a++)
            if (!strcmp(key, ammo[a]))
                return set_number(&maxammo[a], value, 1, 999);
        return UNKNOWN;
    }
    if (!strcmp(section, "levels"))
        return level_key(key, value);
    return "unknown section";
}

static char *trim(char *s)
{
    while (isspace((unsigned char)*s))
        s++;
    char *end = s + strlen(s);
    while (end > s && isspace((unsigned char)end[-1]))
        *--end = '\0';
    return s;
}

/* One mod's rules.ini, `text` ending in a NUL. */
static void read_rules(char *text, const char *mod)
{
    char file[64];
    snprintf(file, sizeof file, "%s/" FILE_NAME, mod);

    char section[48] = "";
    int number_of_line = 0;
    for (char *p = text; *p;) {
        char *eol = strchr(p, '\n');
        char *next = eol ? eol + 1 : p + strlen(p);
        if (eol)
            *eol = '\0';
        char *comment = strpbrk(p, "#;");
        if (comment)
            *comment = '\0';
        char *line = trim(p);
        p = next;
        number_of_line++;
        if (!*line)
            continue;

        const char *why = NULL;
        char *eq = strchr(line, '=');
        if (*line == '[') {
            char *close = strchr(line, ']');
            if (close)
                *close = '\0';
            snprintf(section, sizeof section, "%s", close ? trim(line + 1) : "?");
        } else if (!eq) {
            why = "not key = value";
        } else {
            *eq = '\0';
            const char *key = trim(line), *value = trim(eq + 1);
            if (!*section && !strcmp(key, "version")) {
                int v;
                if (!number(value, 1, 9999, &v) || v > 1) {
                    pak_warn(file, "made for a newer version");
                    break;
                }
            } else {
                why = apply(section, key, value);
                active |= why == NULL;
            }
        }
        if (why) {
            char where[80];
            snprintf(where, sizeof where, "%s line %d", file, number_of_line);
            pak_warn(where, why);
        }
    }
}

static weaponinfo_t first_weapon[NUMWEAPONS];
static int first_ammo[NUMAMMO];
static bool saved;

void modrules_load(void)
{
    if (pak_find(FILE_NAME) < 0)
        return; /* (nothing to change: nothing to keep a copy of) */
    if (!saved) {
        if (!p_rules_save())
            return;
        saved = true;
        memcpy(first_weapon, weaponinfo, sizeof first_weapon);
        memcpy(first_ammo, maxammo, sizeof first_ammo);
    }
    int index = pak_find(FILE_NAME);
    for (int layer = 0; index >= 0 && layer < pak_layers(index); layer++) {
        uint32_t size;
        const char *mod;
        char *text = pak_load_layer(index, layer, &size, &mod);
        if (!text)
            continue;
        text[size] = '\0';
        read_rules(text, mod ? mod : "game");
        free(text);
    }
}

void modrules_reload(void)
{
    if (saved) {
        memcpy(weaponinfo, first_weapon, sizeof first_weapon);
        memcpy(maxammo, first_ammo, sizeof first_ammo);
        p_rules_restore();
    }
    for (int i = 0; i < MAX_LEVELS; i++) {
        free(given_name[i]);
        given_name[i] = NULL;
        sky_given[i] = false;
    }
    num_levels = NUM_LEVELS;
    active = false;
    modrules_load();
}
