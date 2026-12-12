/* Reads Creative's SoundFont 1 files (SYNTHGM.SBK) and turns the instruments
 * into EMU8000 register values, for AWE cards without the RAM to take our own
 * bank: these instruments' samples are in the ROM of every AWE card. The
 * file is the user's, from their Creative installation; none of it is part of
 * the game.
 *
 * The units and the way settings combine follow Takashi Iwai's awesfx
 * (GPL v2 or later; sbkconv.c, awe_parm.c, parsesf.c). The file is not
 * trusted: every index is checked. */

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "awe_bank.h"

#define GENS 60
#define ROM_WORDS 0x80000u /* the 1 MB of the card's ROM */

enum {
    G_START, G_END, G_LOOPSTART, G_LOOPEND, G_STARTHI, G_LFO1PITCH, G_LFO2PITCH, G_ENV1PITCH,
    G_CUTOFF, G_Q, G_LFO1CUTOFF, G_ENV1CUTOFF, G_ENDHI, G_LFO1VOL,
    G_PAN = 17, G_LFO1DELAY = 21, G_LFO1FREQ, G_LFO2DELAY, G_LFO2FREQ,
    G_MODDELAY, G_MODATTACK, G_MODHOLD, G_MODDECAY, G_MODSUSTAIN, G_MODRELEASE,
    G_VOLDELAY = 33, G_VOLATTACK, G_VOLHOLD, G_VOLDECAY, G_VOLSUSTAIN, G_VOLRELEASE,
    G_INSTRUMENT = 41, G_KEYRANGE = 43, G_VELRANGE, G_LOOPSTARTHI, G_ATTEN = 48,
    G_LOOPENDHI = 50, G_COARSE, G_FINE, G_SAMPLE, G_FLAGS, G_PITCH, G_SCALE, G_EXCLUSIVE
};

typedef struct {
    int val[GENS];
    bool set[GENS];
} table;

typedef struct {
    const uint8_t *p;
    uint32_t n; /* records */
} list;

typedef struct {
    list phdr, pbag, pgen, inst, ibag, igen, shdr;
} sbk;

static unsigned le16(const uint8_t *p)
{
    return (unsigned)(p[0] | p[1] << 8);
}

static uint32_t le32(const uint8_t *p)
{
    return le16(p) | (uint32_t)le16(p + 2) << 16;
}

void awe_zone_plain(awe_zone *z)
{
    z->cutoff = 0xFF;
    z->q = 0;
    z->scale = 100;
    z->voldelay = z->moddelay = z->lfo1delay = z->lfo2delay = 0x8000;
    z->modatkhld = z->moddcysus = 0x7F7F;
    z->modrelease = 0x807F;
    z->pefe = z->fmmod = z->tremfrq = z->fm2frq2 = 0;
}

/* --- the file -------------------------------------------------------------------------- */

static bool parse(const uint8_t *data, uint32_t size, sbk *f)
{
    memset(f, 0, sizeof *f);
    if (size < 12 || memcmp(data, "RIFF", 4) != 0 || memcmp(data + 8, "sfbk", 4) != 0)
        return false;
    static const struct {
        char id[5];
        uint8_t size;
    } kinds[7] = { { "phdr", 38 }, { "pbag", 4 }, { "pgen", 4 }, { "inst", 22 },
                   { "ibag", 4 },  { "igen", 4 }, { "shdr", 16 } };
    list *lists[7] = { &f->phdr, &f->pbag, &f->pgen, &f->inst, &f->ibag, &f->igen, &f->shdr };
    bool version1 = false;
    uint32_t at = 12;
    while (at <= size - 8) {
        const uint8_t *chunk = data + at;
        uint32_t len = le32(chunk + 4);
        if (len > size - at - 8)
            return false;
        if (memcmp(chunk, "LIST", 4) == 0) {
            if (len < 4)
                return false;
            at += 12; /* into the list: its chunks follow */
            continue;
        }
        if (memcmp(chunk, "ifil", 4) == 0 && len >= 4)
            version1 = le16(chunk + 8) == 1;
        for (int k = 0; k < 7; k++)
            if (memcmp(chunk, kinds[k].id, 4) == 0)
                *lists[k] = (list){ chunk + 8, len / kinds[k].size };
        at += 8 + len + (len & 1);
    }
    for (int k = 0; k < 7; k++)
        if (lists[k]->n < 2)
            return false;
    return version1;
}

/* Reads the generators of one zone into a table. */
static void read_zone(const list *bags, const list *gens, uint32_t bag, table *t)
{
    if (bag + 1 >= bags->n)
        return;
    uint32_t first = le16(bags->p + bag * 4), end = le16(bags->p + (bag + 1) * 4);
    for (uint32_t g = first; g < end && g < gens->n; g++) {
        unsigned oper = le16(gens->p + g * 4);
        if (oper >= GENS)
            continue;
        t->val[oper] = (int16_t)le16(gens->p + g * 4 + 2);
        t->set[oper] = true;
    }
}

/* --- units ----------------------------------------------------------------------------- */

static int timecents(int ms)
{
    return (int)(log((ms <= 0 ? 1 : ms) / 1000.0) / log(2.0) * 1200.0);
}

/* A SoundFont 1 value in SoundFont 2's units. */
static int convert(int gen, int v)
{
    switch (gen) {
    case G_CUTOFF:
        return v == 127 ? 14400 : 59 * v + 4366;
    case G_Q:
        return v * 3 / 2;
    case G_PAN:
        return v * 1000 / 127 - 500;
    case G_ATTEN:
        return v <= 0 ? 1000 : (int)(-200.0 * log10(v / 127.0) * 10);
    case G_SCALE:
        return v ? 50 : 100;
    case G_LFO1DELAY:
    case G_LFO2DELAY:
    case G_MODDELAY:
    case G_MODATTACK:
    case G_MODHOLD:
    case G_MODDECAY:
    case G_MODRELEASE:
    case G_VOLDELAY:
    case G_VOLATTACK:
    case G_VOLHOLD:
    case G_VOLDECAY:
    case G_VOLRELEASE:
        return timecents(v);
    case G_LFO1FREQ:
    case G_LFO2FREQ:
        if (v <= 0)
            return gen == G_LFO1FREQ ? -725 : -15600;
        return (int)(1200 * log10((double)v) / log10(2.0) - 7925.0);
    case G_LFO1PITCH:
    case G_LFO2PITCH:
    case G_ENV1PITCH:
        return (1200 * v / 64 + 1) / 2;
    case G_LFO1CUTOFF:
        return 1200 * 3 * v / 64;
    case G_ENV1CUTOFF:
        return 1200 * 6 * v / 64;
    case G_LFO1VOL:
        return 120 * v / 64;
    case G_MODSUSTAIN:
        return v < 96 ? 1000 * (96 - v) / 96 : 0;
    case G_VOLSUSTAIN:
        return v < 96 ? (2000 - 21 * v) / 2 : 0;
    default:
        return v;
    }
}

/* --- EMU8000 registers ----------------------------------------------------------------- */

static int clamp(int v, int lo, int hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

/* Times in ms of the attack and of the decay/release settings. */
static const uint16_t attack_ms[128] = {
    32767, 32767, 5989, 4235, 2994, 2518, 2117, 1780, 1497, 1373, 1259, 1154, 1058, 970, 890,
    816, 707, 691, 662, 634, 607, 581, 557, 533, 510, 489, 468, 448, 429, 411, 393, 377, 361,
    345, 331, 317, 303, 290, 278, 266, 255, 244, 234, 224, 214, 205, 196, 188, 180, 172, 165,
    158, 151, 145, 139, 133, 127, 122, 117, 112, 107, 102, 98, 94, 90, 86, 82, 79, 75, 72, 69,
    66, 63, 61, 58, 56, 53, 51, 49, 47, 45, 43, 41, 39, 37, 36, 34, 33, 31, 30, 29, 28, 26, 25,
    24, 23, 22, 21, 20, 19, 19, 18, 17, 16, 16, 15, 15, 14, 13, 13, 12, 12, 11, 11, 10, 10, 10,
    9, 9, 8, 8, 8, 8, 7, 7, 7, 6, 0
};
static const uint16_t decay_ms[128] = {
    32767, 32767, 22614, 15990, 11307, 9508, 7995, 6723, 5653, 5184, 4754, 4359, 3997, 3665,
    3361, 3082, 2828, 2765, 2648, 2535, 2428, 2325, 2226, 2132, 2042, 1955, 1872, 1793, 1717,
    1644, 1574, 1507, 1443, 1382, 1324, 1267, 1214, 1162, 1113, 1066, 978, 936, 897, 859, 822,
    787, 754, 722, 691, 662, 634, 607, 581, 557, 533, 510, 489, 468, 448, 429, 411, 393, 377,
    361, 345, 331, 317, 303, 290, 278, 266, 255, 244, 234, 224, 214, 205, 196, 188, 180, 172,
    165, 158, 151, 145, 139, 133, 127, 122, 117, 112, 107, 102, 98, 94, 90, 86, 82, 79, 75, 72,
    69, 66, 63, 61, 58, 56, 53, 51, 49, 47, 45, 43, 41, 39, 37, 36, 34, 33, 31, 30, 29, 28, 26,
    25, 24, 23, 22
};

static int search(int ms, const uint16_t *tab)
{
    int left = 1, right = 127;
    while (left < right) {
        int mid = (left + right) / 2;
        if (ms < tab[mid])
            left = mid + 1;
        else
            right = mid;
    }
    return left;
}

static int milliseconds(int tc)
{
    return (int)(1000 * pow(2.0, clamp(tc, -12000, 12000) / 1200.0));
}

static int attack(int tc)
{
    return search(milliseconds(tc), attack_ms);
}

static int decay(int tc)
{
    return search(milliseconds(tc), decay_ms);
}

/* The logarithmic encoding that delay, hold and LFO frequency use. */
static int exponent(int x)
{
    int32_t q = (int32_t)(((int64_t)x << 16) / 1200);
    int32_t mantissa = 0x10000 | (q & 0xFFFF);
    int shift = (16 - ((q >> 16) & 0xFF)) & 31;
    return (int)(mantissa >> shift);
}

static uint16_t delay(int tc)
{
    if (tc <= -12000)
        return 0x8000;
    return (uint16_t)clamp(0x8000 - exponent(clamp(tc, -12000, 12000) + 0x30E4), 0, 0x8000);
}

static uint16_t atkhld(int atk, int hold)
{
    int h = hold < -5368 ? 127 : clamp(127 - exponent(clamp(hold, -5368, 12000) + 4130), 0, 127);
    return (uint16_t)(attack(atk) | h << 8);
}

static int sustain(int amount)
{
    return clamp(127 - clamp(amount, 0, 2000) * 127 / 1000, 0, 127);
}

static int lfo_frequency(int tc)
{
    if (tc <= -16000)
        return 0;
    return clamp(exponent(clamp(tc, -16000, 12000) + 0x23A6), 0, 255);
}

/* Signed bytes. */
static int pitch_shift(int cents)
{
    return clamp((clamp(cents, -12000, 12000) * 0x1B4F) >> 16, -128, 127) & 0xFF;
}

static int cutoff_shift(int cents, int octaves)
{
    int k = octaves == 3 ? 0x0919 : 0x048D;
    return clamp((clamp(cents, -12000, 12000) * k) >> 16, -128, 127) & 0xFF;
}

static int tremolo(int centibels)
{
    return clamp(clamp(centibels, -960, 960) * 128 / 0x78, -128, 127) & 0xFF;
}

/* --- zones ----------------------------------------------------------------------------- */

/* The preset's settings added to the instrument zone's: false if the zone
   has no usable sample. */
static bool make_zone(const sbk *f, const table *preset, const table *inst, awe_zone *z)
{
    table t = *inst;
    /* In SoundFont 1 the preset only fills what the instrument leaves out,
       except for the ranges. */
    for (int i = 0; i < GENS; i++)
        if (preset->set[i] && (!t.set[i] || i == G_KEYRANGE || i == G_VELRANGE)) {
            t.val[i] = preset->val[i];
            t.set[i] = true;
        }
    for (int i = 0; i < GENS; i++)
        if (t.set[i])
            t.val[i] = convert(i, t.val[i]);
        else
            t.val[i] = i >= G_LFO1DELAY && i <= G_VOLRELEASE ? -12000 : 0;
    /* Defaults that aren't 0 or the shortest time. */
    static const struct {
        uint8_t gen;
        int16_t val;
    } defaults[] = { { G_CUTOFF, 13500 },      { G_LFO1FREQ, -725 },   { G_LFO2FREQ, -15600 },
                     { G_MODSUSTAIN, 1000 },   { G_VOLSUSTAIN, 1000 }, { G_SCALE, 100 },
                     { G_KEYRANGE, 127 << 8 }, { G_VELRANGE, 127 << 8 } };
    for (unsigned i = 0; i < sizeof defaults / sizeof *defaults; i++)
        if (!t.set[defaults[i].gen])
            t.val[defaults[i].gen] = defaults[i].val;

    const int *v = t.val;
    z->key_lo = (uint8_t)(v[G_KEYRANGE] & 0xFF);
    z->key_hi = (uint8_t)((v[G_KEYRANGE] >> 8) & 0xFF);
    z->vel_lo = (uint8_t)(v[G_VELRANGE] & 0xFF);
    z->vel_hi = (uint8_t)((v[G_VELRANGE] >> 8) & 0xFF);
    if (z->key_lo > z->key_hi || z->vel_lo > z->vel_hi)
        return false;

    uint32_t id = (uint16_t)v[G_SAMPLE];
    if (id >= f->shdr.n)
        return false;
    const uint8_t *sh = f->shdr.p + id * 16;
    uint32_t start = le32(sh) + (uint32_t)(v[G_STARTHI] * 32768 + v[G_START]);
    uint32_t end = le32(sh + 4) + (uint32_t)(v[G_ENDHI] * 32768 + v[G_END]);
    uint32_t loop_start = le32(sh + 8) + (uint32_t)(v[G_LOOPSTARTHI] * 32768 + v[G_LOOPSTART]);
    uint32_t loop_end = le32(sh + 12) + (uint32_t)(v[G_LOOPENDHI] * 32768 + v[G_LOOPEND]);
    int flags = t.set[G_FLAGS] ? v[G_FLAGS] : 0;
    z->loops = flags == 1 || flags == 3;
    if (!z->loops) { /* goes round in the silence after it */
        loop_start = end + 8;
        loop_end = end + 40;
    }
    /* Samples that a file brings along for the card's RAM start at 0; these
       files' don't. */
    if (!start || start >= end || end >= ROM_WORDS || loop_start >= loop_end || !loop_start ||
        loop_end >= ROM_WORDS)
        return false;
    z->start = start;
    z->end = end;
    z->loop_start = loop_start;
    z->loop_end = loop_end;
    z->rate_offset = 0; /* 44100 Hz */

    int scale = v[G_SCALE], root = 60, tune = 0;
    if (t.set[G_PITCH]) {
        root = v[G_PITCH] / 100;
        tune = -v[G_PITCH] % 100;
        if (tune <= -50) {
            root++;
            tune += 100;
        }
        if (scale == 50)
            tune /= 2;
    }
    tune += v[G_COARSE] * scale + v[G_FINE] * scale / 100;
    if (root >= z->key_hi + 60)
        root -= 60;
    z->root = (uint8_t)clamp(root, 0, 255);
    z->tune = (int16_t)clamp(tune, -32768, 32767);
    z->scale = (uint8_t)scale;

    z->pan = (uint8_t)clamp((v[G_PAN] + 500) * 127 / 1000, 0, 127);
    z->atten = (uint8_t)clamp((v[G_ATTEN] + 12) / 24 * 8 / 3, 0, 255);
    z->excl = (uint16_t)v[G_EXCLUSIVE];
    z->cutoff = (uint8_t)clamp((v[G_CUTOFF] + 15) / 29 - 153, 0, 255);
    z->q = (uint8_t)clamp(v[G_Q] / 12, 0, 15);

    z->voldelay = delay(v[G_VOLDELAY]);
    z->volatkhld = atkhld(v[G_VOLATTACK], v[G_VOLHOLD]);
    z->voldcysus = (uint16_t)(sustain(v[G_VOLSUSTAIN]) << 8 | decay(v[G_VOLDECAY]));
    z->volrelease = (uint16_t)(0x8000 | decay(v[G_VOLRELEASE]));
    z->moddelay = delay(v[G_MODDELAY]);
    z->modatkhld = atkhld(v[G_MODATTACK], v[G_MODHOLD]);
    z->moddcysus = (uint16_t)(sustain(v[G_MODSUSTAIN]) << 8 | decay(v[G_MODDECAY]));
    z->modrelease = (uint16_t)(0x8000 | decay(v[G_MODRELEASE]));
    z->lfo1delay = delay(v[G_LFO1DELAY]);
    z->lfo2delay = delay(v[G_LFO2DELAY]);
    z->pefe = (uint16_t)(pitch_shift(v[G_ENV1PITCH]) << 8 | cutoff_shift(v[G_ENV1CUTOFF], 6));
    z->fmmod = (uint16_t)(pitch_shift(v[G_LFO1PITCH]) << 8 | cutoff_shift(v[G_LFO1CUTOFF], 3));
    z->tremfrq = (uint16_t)(tremolo(v[G_LFO1VOL]) << 8 | lfo_frequency(v[G_LFO1FREQ]));
    z->fm2frq2 = (uint16_t)(pitch_shift(v[G_LFO2PITCH]) << 8 | lfo_frequency(v[G_LFO2FREQ]));
    return true;
}

/* The zones of a preset: how many, written to `out` if that isn't NULL. */
static int preset_zones(const sbk *f, uint32_t p, awe_zone *out)
{
    const uint8_t *hdr = f->phdr.p + p * 38;
    uint32_t first = le16(hdr + 24), end = le16(hdr + 38 + 24);
    table global = { 0 };
    int count = 0;
    for (uint32_t pb = first; pb < end && pb + 1 < f->pbag.n; pb++) {
        table preset = { 0 };
        read_zone(&f->pbag, &f->pgen, pb, &preset);
        if (!preset.set[G_INSTRUMENT]) {
            if (pb == first)
                global = preset;
            continue;
        }
        for (int i = 0; i < GENS; i++)
            if (!preset.set[i] && global.set[i]) {
                preset.val[i] = global.val[i];
                preset.set[i] = true;
            }
        uint32_t in = (uint16_t)preset.val[G_INSTRUMENT];
        if (in + 1 >= f->inst.n)
            continue;
        uint32_t ifirst = le16(f->inst.p + in * 22 + 20), iend = le16(f->inst.p + (in + 1) * 22 + 20);
        table iglobal = { 0 };
        for (uint32_t ib = ifirst; ib < iend && ib + 1 < f->ibag.n; ib++) {
            table inst = iglobal, local = { 0 };
            read_zone(&f->ibag, &f->igen, ib, &local);
            if (!local.set[G_SAMPLE]) {
                if (ib == ifirst)
                    iglobal = local;
                continue;
            }
            for (int i = 0; i < GENS; i++)
                if (local.set[i]) {
                    inst.val[i] = local.val[i];
                    inst.set[i] = true;
                }
            awe_zone z;
            memset(&z, 0, sizeof z);
            if (!make_zone(f, &preset, &inst, &z))
                continue;
            if (out)
                out[count] = z;
            count++;
        }
    }
    return count;
}

/* The file's preset of this bank and program, or -1. */
static int find_preset(const sbk *f, int bank, int program)
{
    for (uint32_t p = 0; p + 1 < f->phdr.n; p++)
        if (le16(f->phdr.p + p * 38 + 20) == (unsigned)program &&
            le16(f->phdr.p + p * 38 + 22) == (unsigned)bank)
            return (int)p;
    return -1;
}

bool awe_sbk_convert(const uint8_t *data, uint32_t size, const awe_preset *wanted, int num_wanted,
                     awe_preset **presets, int *num_presets, awe_zone **zones, int *num_zones)
{
    sbk f;
    if (num_wanted <= 0 || !parse(data, size, &f))
        return false;
    int total = 0;
    for (int i = 0; i < num_wanted; i++) {
        int p = find_preset(&f, wanted[i].bank, wanted[i].program);
        if (p >= 0)
            total += preset_zones(&f, (uint32_t)p, NULL);
        if (total > 4000) /* far more than any real file */
            return false;
    }
    if (!total)
        return false;
    awe_preset *pr = malloc((size_t)num_wanted * sizeof *pr);
    awe_zone *zn = malloc((size_t)total * sizeof *zn);
    if (!pr || !zn) {
        free(pr);
        free(zn);
        return false;
    }
    int np = 0, nz = 0;
    for (int i = 0; i < num_wanted; i++) {
        int p = find_preset(&f, wanted[i].bank, wanted[i].program);
        int n = p >= 0 ? preset_zones(&f, (uint32_t)p, zn + nz) : 0;
        if (!n)
            continue;
        pr[np++] = (awe_preset){ wanted[i].bank, wanted[i].program, (uint16_t)nz, (uint16_t)n };
        nz += n;
    }
    *presets = pr;
    *num_presets = np;
    *zones = zn;
    *num_zones = nz;
    return true;
}
