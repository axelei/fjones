/* Checks the players' loose files (mods/) before they are used: the loaders
   were written for DATA.PAK, so nothing that could lead one of them outside
   its data gets to them. See docs/MODS.md. */
#include "mods.h"

#include <string.h>

#include "level.h"
#include "pak.h"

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

const char *mods_check(const char *name, const uint8_t *d, uint32_t size, const uint8_t *head,
                       uint32_t orig_size)
{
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
