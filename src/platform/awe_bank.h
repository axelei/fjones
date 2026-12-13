#ifndef FJ_AWE_BANK_H
#define FJ_AWE_BANK_H

/* Instruments as the EMU8000 takes them: what mus_dos.c plays, whether they
   come from our bank (in the card's RAM) or from a Creative SoundFont 1
   file whose samples are in the card's ROM (awe_sbk.c). */

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint8_t key_lo, key_hi, vel_lo, vel_hi, root, pan, atten, loops;
    int16_t tune, rate_offset;
    uint32_t start, end, loop_start, loop_end; /* in words, as the chip counts */
    uint16_t volatkhld, voldcysus, volrelease, excl;
    /* Our bank leaves what follows alone; the ROM's instruments use it. */
    uint8_t cutoff, q, scale; /* scale: cents a key */
    uint16_t voldelay, moddelay, modatkhld, moddcysus, modrelease;
    uint16_t lfo1delay, lfo2delay, pefe, fmmod, tremfrq, fm2frq2;
} awe_zone;

typedef struct {
    uint8_t bank, program; /* bank 128 holds the drums */
    uint16_t first, count; /* its zones */
} awe_preset;

/* Sets everything after `excl` so that the chip leaves the sound alone. */
void awe_zone_plain(awe_zone *z);

/* Converts the presets of an .SBK file that `wanted` lists (the bank and
   program are all it reads there). Only ROM samples are used. On success the
   two arrays are the caller's to free. */
bool awe_sbk_convert(const uint8_t *data, uint32_t size, const awe_preset *wanted, int num_wanted,
                     awe_preset **presets, int *num_presets, awe_zone **zones, int *num_zones);

#endif
