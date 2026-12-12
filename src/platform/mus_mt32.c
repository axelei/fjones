/*
 * Music on a Roland MT-32 (or CM-32L) behind an MPU-401. It isn't General
 * MIDI, so the unit is set up for our songs as it is opened:
 *
 *   - its patch memory is filled so that program n is the MT-32 timbre
 *     closest to General MIDI's program n, bending 2 semitones each way (the
 *     unit's own default is 12),
 *   - its pan runs the other way, and is mirrored here.
 *
 * The rest needs no change: its parts listen on the channels the songs use
 * (2-9, and 10 for the drums), and its drum keys are where General MIDI's are.
 *
 * Its settings are put back with a reset when the music is closed.
 */

#include <string.h>
#include <time.h>

#include "mus_dos.h"

/* The MT-32 timbre (0-127) for each General MIDI program. */
static const uint8_t timbres[128] = {
    0,   1,   2,   7,   3,   4,   16,  19,  /* pianos */
    22,  101, 23,  97,  104, 103, 102, 105, /* mallets */
    8,   9,   10,  12,  14,  15,  87,  15,  /* organs */
    59,  60,  61,  61,  62,  62,  62,  58,  /* guitars */
    64,  66,  67,  70,  68,  69,  28,  29,  /* basses */
    52,  53,  54,  56,  48,  51,  57,  112, /* strings */
    48,  49,  50,  50,  34,  34,  39,  122, /* ensembles */
    88,  90,  94,  89,  92,  95,  24,  25,  /* brass */
    78,  79,  80,  81,  84,  85,  86,  82,  /* reeds */
    74,  72,  76,  77,  110, 107, 108, 109, /* pipes */
    47,  44,  75,  111, 45,  39,  42,  43,  /* leads */
    32,  37,  26,  34,  35,  38,  46,  33,  /* pads */
    41,  36,  40,  37,  46,  39,  43,  42,  /* effects */
    63,  60,  105, 105, 104, 84,  53,  84,  /* folk */
    100, 121, 99,  120, 117, 113, 115, 119, /* percussion */
    125, 111, 126, 124, 123, 127, 127, 114  /* noises */
};

static void wait_ms(unsigned ms)
{
    uclock_t end = uclock() + (uclock_t)ms * UCLOCKS_PER_SEC / 1000;
    while (uclock() < end)
        ;
}

/* A Roland "data set": up to 256 bytes written from a 21-bit address whose
   three bytes have 7 bits each. */
static void sysex(void (*out)(uint8_t), uint32_t address, const uint8_t *data, unsigned n)
{
    uint8_t a[3] = { (uint8_t)(address >> 14 & 0x7F), (uint8_t)(address >> 7 & 0x7F),
                     (uint8_t)(address & 0x7F) };
    unsigned sum = 0;
    static const uint8_t head[] = { 0xF0, 0x41, 0x10, 0x16, 0x12 };
    for (unsigned i = 0; i < sizeof head; i++)
        out(head[i]);
    for (int i = 0; i < 3; i++) {
        out(a[i]);
        sum += a[i];
    }
    for (unsigned i = 0; i < n; i++) {
        out(data[i]);
        sum += data[i];
    }
    out((uint8_t)((128 - sum % 128) % 128));
    out(0xF7);
    wait_ms(40); /* the first MT-32s lose what follows too closely */
}

/* Addresses, as one number of 7-bit digits. */
#define ADDRESS(a, b, c) ((uint32_t)(a) << 14 | (b) << 7 | (c))
#define PATCH_MEMORY ADDRESS(0x05, 0, 0)
#define DISPLAY      ADDRESS(0x20, 0, 0)
#define RESET        ADDRESS(0x7F, 0, 0)

void mus_mt32_reset(void (*out)(uint8_t))
{
    static const uint8_t zero = 0;
    sysex(out, RESET, &zero, 1);
    wait_ms(120);
}

void mus_mt32_setup(void (*out)(uint8_t))
{
    mus_mt32_reset(out); /* whatever the last game left in it */
    sysex(out, DISPLAY, (const uint8_t *)"  Frankie Jones 3D  ", 20);
    /* 128 patches of 8 bytes, 32 at a time. */
    for (int first = 0; first < 128; first += 32) {
        uint8_t block[32 * 8];
        for (int i = 0; i < 32; i++) {
            int t = timbres[first + i];
            const uint8_t patch[8] = { (uint8_t)(t / 64), (uint8_t)(t % 64), /* its group and number */
                                       24, 50,  /* key shift and fine tune: none */
                                       2,       /* bend range */
                                       0, 1, 0  /* poly, reverb on */ };
            memcpy(block + i * 8, patch, 8);
        }
        sysex(out, PATCH_MEMORY + first * 8, block, sizeof block);
    }
}

void mus_mt32_send(void (*out)(uint8_t), uint8_t status, uint8_t d1, uint8_t d2)
{
    uint8_t kind = status & 0xF0;
    if (kind == 0xB0 && d1 == 10)
        d2 = (uint8_t)(127 - d2);
    out(status);
    out(d1);
    if (kind != 0xC0 && kind != 0xD0)
        out(d2);
}
