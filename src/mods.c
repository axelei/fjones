/* The mods (see mods.h): which there are, which are on, and the check of each
   of their files before it is used: the loaders were written for DATA.PAK, so
   nothing that could lead one of them outside its data gets to them. */
#include "mods.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "level.h"
#include "pak.h"
#include "platform.h"

#define DAMAGED "damaged"

static uint32_t u16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint32_t u32(const uint8_t *p) { return u16(p) | u16(p + 2) << 16; }
static int pow2(uint32_t n) { return n && !(n & (n - 1)); }

/* Every column's posts lie inside the file and the picture. */
static const char *sprite(const uint8_t *d, uint32_t size)
{
    if (size < 8)
        return DAMAGED;
    uint32_t w = u16(d), h = u16(d + 2);
    if (w < 1 || w > 1024 || h < 1 || h > 1024 || size < 8 + 4 * w)
        return DAMAGED;
    for (uint32_t x = 0; x < w; x++) {
        uint32_t at = u32(d + 8 + 4 * x);
        for (;;) {
            if (at < 8 + 4 * w || at >= size)
                return DAMAGED;
            if (d[at] == 0xFF)
                break;
            if (size - at < 2 || (uint32_t)d[at] + d[at + 1] > h || d[at + 1] > size - at - 2)
                return DAMAGED;
            at += 2 + d[at + 1];
        }
    }
    return NULL;
}

/* The wavetable instruments: every preset's zones and every zone's samples are
   in the file (the layout: tools/build_awe_bank.py, wave_synth.c). */
static const char *bank(const uint8_t *d, uint32_t size)
{
    if (size < 16 || memcmp(d, "FJAWE1", 6) != 0)
        return DAMAGED;
    uint32_t np = u16(d + 8), nz = u16(d + 10), words = u32(d + 12);
    uint32_t samples = 16 + np * 6 + nz * 36;
    if (!np || !nz || samples > size || words > (size - samples) / 2)
        return DAMAGED;
    for (uint32_t i = 0; i < np; i++) {
        const uint8_t *p = d + 16 + i * 6;
        if (u16(p + 2) + u16(p + 4) > nz)
            return DAMAGED;
    }
    for (uint32_t i = 0; i < nz; i++) {
        const uint8_t *z = d + 16 + np * 6 + i * 36;
        uint32_t start = u32(z + 12), end = u32(z + 16), loop_start = u32(z + 20), loop_end = u32(z + 24);
        if (start >= end || end > words || loop_end > words || loop_start > words ||
            (z[7] && (loop_start < start || loop_start >= loop_end)))
            return DAMAGED;
    }
    return NULL;
}

static const char *font(const uint8_t *d, uint32_t size)
{
    const uint32_t start = 12 + 256 + 4 * 256; /* see font.c */
    if (size < start || memcmp(d, "FJFN", 4) != 0 || !d[12 + '?'])
        return DAMAGED;
    for (int c = 0; c < 256; c++) {
        uint32_t w = d[12 + c], at = u32(d + 12 + 256 + 4 * c);
        if (w && (at < start || at > size || w * d[4] > size - at))
            return DAMAGED;
    }
    return NULL;
}

static const char *check(const char *name, const uint8_t *d, uint32_t size, const uint8_t *head,
                         uint32_t orig_size)
{
    if (strcmp(name, "mod.ini") == 0)
        return ""; /* (about the mod, not of the game) */
    const char *ext = strrchr(name, '.');
    if (!ext || strchr(ext, '/'))
        return "";
    ext++;
    if (pak_has_header(name)) {
        if (size < PAK_FORMAT_HEADER || memcmp(d, "FJ", 2) != 0 || !d[2])
            return DAMAGED;
        if (d[2] > PAK_FORMAT_VERSION) /* (an older one, once there is, is read with what it lacks filled in) */
            return "made for a newer version";
        d += PAK_FORMAT_HEADER;
        size -= PAK_FORMAT_HEADER;
    }
    if (!strcmp(ext, "tex")) {
        if (size < 4 || !pow2(u16(d)) || !pow2(u16(d + 2)) || u16(d) > 1024 || u16(d + 2) > 1024 ||
            size != 4 + u16(d) * u16(d + 2))
            return DAMAGED;
    } else if (!strcmp(ext, "flt")) {
        if (size != 64 * 64)
            return DAMAGED;
    } else if (!strcmp(ext, "spr")) {
        return sprite(d, size);
    } else if (!strcmp(ext, "pic") || !strcmp(ext, "img")) {
        const uint32_t extra = ext[0] == 'p' ? 4 : 4 + 768;
        if (size < extra || !u16(d) || !u16(d + 2) || u16(d) > 4096 || u16(d + 2) > 4096 ||
            size != extra + u16(d) * u16(d + 2))
            return DAMAGED;
        /* The screens and the status bar are laid out for the sizes ours have. */
        if (head && memcmp(d, head, 4) != 0)
            return "wrong size";
    } else if (!strcmp(ext, "snd")) {
        if (size < 8 || u32(d + 4) > size - 8 || u16(d) < 4000 || u16(d) > 48000)
            return DAMAGED;
    } else if (!strcmp(ext, "lmp") || !strcmp(ext, "pal")) {
        if (!head || size != orig_size)
            return "wrong size";
    } else if (!strcmp(ext, "fnt")) {
        return font(d, size);
    } else if (!strcmp(ext, "map")) {
        if (size < 84 || memcmp(d, "FJMP", 4) != 0)
            return DAMAGED;
        if (u32(d + 4) != MAP_VERSION) /* the rest is checked as it loads (level.c) */
            return u32(d + 4) > MAP_VERSION ? "made for a newer version" : "made for an older version";
    } else if (!strcmp(ext, "mid")) {
        if (size < 14 || memcmp(d, "MThd", 4) != 0)
            return DAMAGED;
    } else if (!strcmp(ext, "op2")) {
        if (!head || size != orig_size || memcmp(d, "#OPL_II#", 8) != 0)
            return DAMAGED;
    } else if (!strcmp(ext, "bnk")) {
        return bank(d, size);
    } else if (!strcmp(ext, "ini") || !strcmp(ext, "txt")) {
        if (memchr(d, 0, size))
            return DAMAGED;
    } else {
        return ""; /* (sources, readmes) */
    }
    return NULL;
}

/* ---- the list ---------------------------------------------------------- */

#define MAX_MODS 32

static mod_t mods[MAX_MODS], loaded[MAX_MODS]; /* as chosen; as at the start */
static int count;

int mods_count(void)
{
    return count;
}

const mod_t *mods_get(int i)
{
    return &mods[i];
}

static void mods_dir(char *path, size_t size)
{
    snprintf(path, size, "%smods", plat_base_dir());
}

static void config_path(char *path, size_t size)
{
    snprintf(path, size, "%sFJMODS.CFG", plat_save_dir());
}

/* "on folder" or "off folder" a line, in the mods' order. */
static void save(void)
{
    char path[512];
    config_path(path, sizeof path);
    FILE *f = fopen(path, "w");
    if (!f)
        return;
    for (int i = 0; i < count; i++)
        fprintf(f, "%s %s\n", mods[i].on ? "on" : "off", mods[i].folder);
    fclose(f);
    plat_save_committed(path, NULL);
}

void mods_toggle(int i)
{
    if (i >= 0 && i < count) {
        mods[i].on = !mods[i].on;
        save();
    }
}

void mods_move(int i, int by)
{
    if (i >= 0 && i < count && i + by >= 0 && i + by < count) {
        mod_t t = mods[i];
        mods[i] = mods[i + by];
        mods[i + by] = t;
        save();
    }
}

bool mods_changed(void)
{
    /* Only those on matter, and their order. */
    int a = 0, b = 0;
    for (;;) {
        while (a < count && !mods[a].on)
            a++;
        while (b < count && !loaded[b].on)
            b++;
        if (a == count || b == count)
            return a != b;
        if (strcmp(mods[a++].folder, loaded[b++].folder) != 0)
            return true;
    }
}

/* name, author and description of a mod's mod.ini. */
static void about(mod_t *m)
{
    char path[640], line[128];
    mods_dir(path, sizeof path);
    size_t n = strlen(path);
    snprintf(path + n, sizeof path - n, "/%s/mod.ini", m->folder);
    FILE *f = fopen(path, "r");
    while (f && fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = '\0';
        char *eq = strchr(line, '=');
        if (!eq)
            continue;
        char *key_end = eq, *value = eq + 1;
        while (key_end > line && key_end[-1] == ' ')
            key_end--;
        *key_end = '\0';
        while (*value == ' ')
            value++;
        if (strcmp(line, "name") == 0 && *value)
            snprintf(m->name, sizeof m->name, "%s", value);
        else if (strcmp(line, "author") == 0)
            snprintf(m->author, sizeof m->author, "%s", value);
        else if (strcmp(line, "description") == 0)
            snprintf(m->description, sizeof m->description, "%s", value);
    }
    if (f)
        fclose(f);
}

/* A folder of the game's own files left in mods/ itself: it needs a mod's
   folder round it. */
static bool loose_part(const char *name)
{
    static const char *const parts[] = { "maps", "textures", "flats", "sprites", "sounds", "music",
                                         "hud", "gfx", "lang", "fonts", "trans", "text", "rules.ini" };
    for (size_t i = 0; i < sizeof parts / sizeof parts[0]; i++) {
        const char *a = name, *b = parts[i];
        while (*a && (*a | 32) == *b)
            a++, b++;
        if (!*a && !*b)
            return true;
    }
    return false;
}

static void found_mod(void *ctx, const char *name, bool folder)
{
    (void)ctx;
    if (loose_part(name)) {
        pak_warn(name, "not in a mod's folder");
    } else if (folder && count < MAX_MODS && strlen(name) < sizeof mods[0].folder) {
        mod_t *m = &mods[count++];
        memset(m, 0, sizeof *m);
        strcpy(m->folder, name);
        snprintf(m->name, sizeof m->name, "%s", name);
        m->on = true; /* (a new one: dropping it in is enough) */
    } else if (folder) {
        pak_warn(name, count < MAX_MODS ? "name too long" : "too many mods");
    }
}

static int by_folder(const void *a, const void *b)
{
    return strcmp(((const mod_t *)a)->folder, ((const mod_t *)b)->folder);
}

void mods_load(void)
{
    char dir[512], path[640];
    mods_dir(dir, sizeof dir);
    count = 0;
    pak_list(dir, found_mod, NULL);
    qsort(mods, (size_t)count, sizeof mods[0], by_folder);

    /* The order and the choices kept from before come first; new ones after. */
    config_path(path, sizeof path);
    FILE *f = fopen(path, "r");
    int placed = 0;
    char line[64];
    while (f && fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = '\0';
        char *folder = strchr(line, ' ');
        if (!folder)
            continue;
        *folder++ = '\0';
        for (int i = placed; i < count; i++) {
            if (strcmp(mods[i].folder, folder) != 0)
                continue;
            mod_t t = mods[i];
            memmove(&mods[placed + 1], &mods[placed], (size_t)(i - placed) * sizeof t);
            t.on = strcmp(line, "off") != 0;
            mods[placed++] = t;
            break;
        }
    }
    if (f)
        fclose(f);

    for (int i = 0; i < count; i++)
        about(&mods[i]);
    memcpy(loaded, mods, sizeof mods);
    for (int i = 0; i < count; i++) {
        if (!loaded[i].on)
            continue;
        snprintf(path, sizeof path, "%s/%s", dir, loaded[i].folder);
        pak_add_dir(path, loaded[i].folder, check); /* (`loaded` stays as it is) */
    }
}

const char *mods_file(const char *name, char *path, size_t size)
{
    for (int i = count - 1; i >= 0; i--) {
        if (!loaded[i].on)
            continue;
        mods_dir(path, size);
        size_t n = strlen(path);
        snprintf(path + n, size - n, "/%s/%s", loaded[i].folder, name);
        FILE *f = fopen(path, "rb");
        if (f) {
            fclose(f);
            return path;
        }
    }
    return NULL;
}

static uint32_t mix(uint32_t h, const void *data, size_t n)
{
    const uint8_t *p = data;
    while (n--)
        h = (h ^ *p++) * 16777619u; /* (FNV-1a) */
    return h;
}

/* An entry's part in the fingerprint: its name and what the mods put there. */
static uint32_t mix_entry(uint32_t h, int index)
{
    for (int layer = 0; layer < pak_layers(index); layer++) {
        uint32_t size;
        const char *mod;
        void *data = pak_load_layer(index, layer, &size, &mod);
        if (data && mod) {
            h = mix(h, pak_name(index), strlen(pak_name(index)) + 1);
            h = mix(h, data, size);
        }
        free(data);
    }
    return h;
}

uint32_t mods_hash(void)
{
    static uint32_t hash;
    static bool known;
    if (known)
        return hash;
    known = true;
    const uint32_t start = 2166136261u;
    uint32_t h = start;
    for (int i = 0; i < pak_count(); i++)
        if (pak_is_loose(i) && (strncmp(pak_name(i), "maps/", 5) == 0 || strcmp(pak_name(i), "rules.ini") == 0))
            h = mix_entry(h, i);
    hash = h == start ? 0 : h;
    return hash;
}
