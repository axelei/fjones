/* Textures, flats and sprites, loaded from DATA.PAK on first use. */

#include "r_local.h"
#include "platform/caps.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pak.h"
#include "zone.h"

#define MAX_TEXTURES 192
#define MAX_FLATS    128
#if FJ_LOW_MEMORY
#define MAX_SPRITES  1152 /* (the 8 MB machine counts every KB; there are some 900) */
#else
#define MAX_SPRITES  1536
#endif
#define FLAT_SIZE    (64 * 64)

typedef struct {
    char name[32];
    uint8_t *pixels;
    uint8_t colour; /* its average, for flat floors */
} flat_t;

typedef struct {
    char name[32];
    sprite_t sprite;
    void *data;
    bool loaded;   /* data is in memory (the name and number stay for good) */
    bool pinned;   /* kept between levels */
} sprite_entry_t;

/* How sprites registered now are treated (see r_sprite_mode). */
static int sprite_mode = R_SPRITES_KEEP;

static texture_t texture_store[MAX_TEXTURES];
texture_t *textures = texture_store;
static int numtextures;
static flat_t flats[MAX_FLATS];
static int numflats;
static sprite_entry_t sprites[MAX_SPRITES];
static int numsprites;
static char error[96];

const char *r_error(void)
{
    return error;
}

static int fail(const char *fmt, const char *name)
{
    snprintf(error, sizeof error, fmt, name);
    return -1;
}

static unsigned u16le(const uint8_t *p) { return (unsigned)(p[0] | p[1] << 8); }

/* `keep` is for what stays for the whole run; the rest is the level's, in
   its zone. */
static void *load(const char *dir, const char *name, const char *ext, uint32_t *size, bool keep)
{
    char path[64];
    snprintf(path, sizeof path, "%s/%s.%s", dir, name, ext);
    void *data = keep ? pak_load(path, size) : z_pak_load(path, size);
    if (!data)
        snprintf(error, sizeof error, "%s", pak_error());
    return data;
}

/* The palette's colour closest to the average of a picture's pixels. */
static uint8_t average_colour(const uint8_t *pixels, int count)
{
    static uint8_t pal[768];
    static bool loaded;
    if (!loaded) {
        uint32_t size;
        uint8_t *rgb = pak_load("palette.pal", &size);
        if (!rgb || size != sizeof pal) {
            free(rgb);
            return pixels[0];
        }
        memcpy(pal, rgb, sizeof pal);
        free(rgb);
        loaded = true;
    }
    uint32_t sum[3] = { 0, 0, 0 };
    for (int i = 0; i < count; i++)
        for (int c = 0; c < 3; c++)
            sum[c] += pal[pixels[i] * 3 + c];
    int best = 0, best_d = 0x7FFFFFFF;
    for (int i = 0; i < 256; i++) {
        int d = 0;
        for (int c = 0; c < 3; c++) {
            int e = pal[i * 3 + c] - (int)(sum[c] / (uint32_t)count);
            d += e * e;
        }
        if (d < best_d)
            best = i, best_d = d;
    }
    return (uint8_t)best;
}

static bool is_pow2(unsigned n) { return n && !(n & (n - 1)); }

int r_texture_num(const char *name)
{
    for (int i = 0; i < numtextures; i++)
        if (strcmp(textures[i].name, name) == 0)
            return i;
    if (numtextures == MAX_TEXTURES)
        return fail("too many textures (%s)", name);

    uint32_t size;
    uint8_t *data = load("textures", name, "tex", &size, false);
    if (!data)
        return -1;
    unsigned w = size >= 4 ? u16le(data) : 0, h = size >= 4 ? u16le(data + 2) : 0;
    if (!is_pow2(w) || !is_pow2(h) || size != 4 + w * h) {
        z_free(data);
        return fail("texture %s is damaged", name);
    }
    texture_t *t = &textures[numtextures];
    snprintf(t->name, sizeof t->name, "%s", name);
    t->width = (int)w;
    t->height = (int)h;
    t->pixels = data + 4;
    t->data = data;
    t->colour = average_colour(t->pixels, t->width * t->height);
    return numtextures++;
}

uint8_t r_flat_colour(int flat)
{
    return flats[flat].colour;
}

int r_flat_find(const char *name)
{
    for (int i = 0; i < numflats; i++)
        if (strcmp(flats[i].name, name) == 0)
            return i;
    return -1;
}

int r_flat_num(const char *name)
{
    for (int i = 0; i < numflats; i++)
        if (strcmp(flats[i].name, name) == 0)
            return i;
    if (numflats == MAX_FLATS)
        return fail("too many flats (%s)", name);

    uint32_t size;
    uint8_t *data = load("flats", name, "flt", &size, false);
    if (!data)
        return -1;
    if (size != FLAT_SIZE) {
        z_free(data);
        return fail("flat %s is damaged", name);
    }
    snprintf(flats[numflats].name, sizeof flats[numflats].name, "%s", name);
    flats[numflats].pixels = data;
    flats[numflats].colour = average_colour(data, FLAT_SIZE);
    return numflats++;
}

int r_texture_count(void)
{
    return numtextures;
}

int r_flat_count(void)
{
    return numflats;
}

const uint8_t *r_flat_pixels(int flat)
{
    return flats[flat].pixels;
}

/* Loads and checks sprites/<name>.spr into *e. */
static bool read_sprite(sprite_entry_t *e, const char *name, bool keep)
{
    uint32_t size;
    uint8_t *data = load("sprites", name, "spr", &size, keep);
    if (!data)
        return false;
    sprite_t *s = &e->sprite;
    s->width = size >= 8 ? (int)u16le(data) : 0;
    s->height = size >= 8 ? (int)u16le(data + 2) : 0;
    s->leftoffset = size >= 8 ? (int16_t)u16le(data + 4) : 0;
    s->topoffset = size >= 8 ? (int16_t)u16le(data + 6) : 0;
    if (s->width < 1 || size < 8 + 4 * (uint32_t)s->width ||
        !(s->columns = keep ? malloc((size_t)s->width * sizeof *s->columns)
                            : z_malloc((size_t)s->width * sizeof *s->columns))) {
        z_free(data);
        return fail("sprite %s is damaged", name) >= 0;
    }
    for (int x = 0; x < s->width; x++) {
        const uint8_t *p = data + 8 + x * 4;
        uint32_t off = p[0] | p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
        /* Each column's posts must stay inside the entry and end with 0xFF. */
        bool ok = true;
        uint32_t q = off;
        for (;;) {
            if (q >= size) {
                ok = false;
                break;
            }
            if (data[q] == 0xFF)
                break;
            if (q + 2 > size || q + 2u + data[q + 1] > size) {
                ok = false;
                break;
            }
            q += 2u + data[q + 1];
        }
        if (!ok) {
            z_free(s->columns);
            z_free(data);
            return fail("sprite %s is damaged", name) >= 0;
        }
        s->columns[x] = data + off;
    }
    snprintf(e->name, sizeof e->name, "%s", name);
    e->data = data;
    return true;
}

static void unload_sprite(sprite_entry_t *e)
{
    z_free(e->sprite.columns);
    z_free(e->data);
    e->sprite.columns = NULL;
    e->data = NULL;
    e->loaded = false;
}

/* A sprite that could not be read when needed: nothing to draw. */
static const uint8_t no_column[1] = { 0xFF };
static const uint8_t *no_columns[1] = { no_column };
static const sprite_t missing_sprite = { .width = 1, .height = 1, .columns = (const uint8_t **)no_columns };

bool r_texture_is_metal(int num)
{
    static const char *const metals[] = {
        "metal", "tech", "pipes", "door", "computer", "lift", "trak"
    };
    for (int i = 0; i < (int)(sizeof metals / sizeof *metals); i++)
        if (strstr(textures[num].name, metals[i]))
            return true;
    return false;
}

int r_sprite_num(const char *name)
{
    for (int i = 0; i < numsprites; i++)
        if (strcmp(sprites[i].name, name) == 0) {
            if (!sprites[i].loaded) {
                sprite_entry_t fresh;
                if (!read_sprite(&fresh, name, sprites[i].pinned))
                    return -1;
                fresh.pinned = sprites[i].pinned;
                fresh.loaded = true;
                sprites[i] = fresh;
            }
            return i;
        }
    if (numsprites == MAX_SPRITES)
        return fail("too many sprites (%s)", name);
    sprite_entry_t *e = &sprites[numsprites];
    if (!read_sprite(e, name, sprite_mode == R_SPRITES_KEEP))
        return -1;
    e->loaded = true;
    e->pinned = sprite_mode == R_SPRITES_KEEP;
    if (sprite_mode == R_SPRITES_CHECK)
        unload_sprite(e); /* only checked to exist: read again when needed */
    return numsprites++;
}

void r_sprite_mode(int mode)
{
    sprite_mode = mode;
}

void r_reload_localized(void)
{
    /* Sprites with a version in some language: lang/<code>/sprites/<name>.spr. */
    for (int i = 0; i < pak_count(); i++) {
        const char *n = pak_name(i), *slash;
        if (strncmp(n, "lang/", 5) != 0 || !(slash = strchr(n + 5, '/')) ||
            strncmp(slash, "/sprites/", 9) != 0)
            continue;
        char name[32];
        snprintf(name, sizeof name, "%s", slash + 9);
        char *dot = strrchr(name, '.');
        if (!dot || strcmp(dot, ".spr") != 0)
            continue;
        *dot = '\0';
        for (int k = 0; k < numsprites; k++) {
            sprite_entry_t fresh;
            if (strcmp(sprites[k].name, name) != 0 || !sprites[k].loaded ||
                !read_sprite(&fresh, name, sprites[k].pinned))
                continue;
            fresh.pinned = sprites[k].pinned;
            fresh.loaded = true;
            unload_sprite(&sprites[k]);
            sprites[k] = fresh;
        }
    }
}

const sprite_t *r_sprite(int num)
{
    if (num < 0 || num >= numsprites)
        return &missing_sprite; /* (a thing with none, or a damaged packet's) */
    sprite_entry_t *e = &sprites[num];
    if (!e->loaded) { /* freed at the start of the level: read it again */
        sprite_entry_t fresh;
        if (!read_sprite(&fresh, e->name, e->pinned))
            return &missing_sprite;
        fresh.pinned = e->pinned;
        fresh.loaded = true;
        *e = fresh;
    }
    return &e->sprite;
}

void r_purge_level(void)
{
    for (int i = 0; i < numtextures; i++)
        z_free(textures[i].data);
    for (int i = 0; i < numflats; i++)
        z_free(flats[i].pixels);
    numtextures = numflats = 0;
    for (int i = 0; i < numsprites; i++)
        if (sprites[i].loaded && !sprites[i].pinned)
            unload_sprite(&sprites[i]);
    r_plane_release();
}

void r_free_resources(void)
{
    for (int i = 0; i < numtextures; i++)
        z_free(textures[i].data);
    for (int i = 0; i < numflats; i++)
        z_free(flats[i].pixels);
    for (int i = 0; i < numsprites; i++)
        if (sprites[i].loaded)
            unload_sprite(&sprites[i]);
    numtextures = numflats = numsprites = 0;
}
