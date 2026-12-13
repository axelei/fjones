/*
 * Music on a Gravis Ultrasound: the AWE32's sample bank (music/awe32.bnk,
 * tools/build_awe_bank.py) turned into 8-bit samples on the way into the
 * card, played on 16 of its voices. The envelopes the EMU8000 runs by itself
 * are run here, from the music's clock.
 */

#include "gus.h"
#include "mus_dos.h"
#include "pak.h"

#include <stdlib.h>
#include <string.h>

#define BANK "music/awe32.bnk"
#define BANK_HEADER 16
#define BANK_PRESET 6
#define BANK_ZONE 36

typedef struct {
    uint8_t bank, program;
    uint16_t first, count;
} preset_t;

typedef struct {
    uint8_t key_lo, key_hi, vel_lo, vel_hi, root, pan, atten, loop;
    int32_t pitch;                 /* 1/4096 octaves from 44100 Hz, at the root key */
    uint32_t start, end, loop_start, loop_end; /* on the card, in 1/16 byte */
    uint16_t excl;
    uint16_t attack_ms, hold_ms, decay_ms, release_ms;
    uint16_t sustain;              /* volume units below the peak */
} zone_t;

static preset_t *presets;
static zone_t *zones;
static int num_presets;

enum { ATTACK, HOLD, DECAY, SUSTAIN, RELEASE };

typedef struct {
    const zone_t *z; /* NULL: free */
    int8_t ch;
    uint8_t key, vel, stage;
    bool on, held;
    uint32_t age;
    int32_t t;    /* ms into the stage (8.8) */
    int32_t fall; /* volume units below the peak (24.8) */
    int sent;     /* the volume on the card */
} voice_t;

static voice_t voices[GUS_MUSIC_VOICES];
static uint32_t clock_count;

/* Times of the EMU8000's attack and decay settings (as build_awe_bank.py). */
static const uint16_t attack_ms[128] = {
    32767, 32767, 5989, 4235, 2994, 2518, 2117, 1780, 1497, 1373, 1259, 1154, 1058, 970, 890, 816,
    707, 691, 662, 634, 607, 581, 557, 533, 510, 489, 468, 448, 429, 411, 393, 377, 361, 345, 331,
    317, 303, 290, 278, 266, 255, 244, 234, 224, 214, 205, 196, 188, 180, 172, 165, 158, 151, 145,
    139, 133, 127, 122, 117, 112, 107, 102, 98, 94, 90, 86, 82, 79, 75, 72, 69, 66, 63, 61, 58, 56,
    53, 51, 49, 47, 45, 43, 41, 39, 37, 36, 34, 33, 31, 30, 29, 28, 26, 25, 24, 23, 22, 21, 20, 19,
    19, 18, 17, 16, 16, 15, 15, 14, 13, 13, 12, 12, 11, 11, 10, 10, 10, 9, 9, 8, 8, 8, 8, 7, 7, 7,
    6, 0 };
static const uint16_t decay_ms[128] = {
    32767, 32767, 22614, 15990, 11307, 9508, 7995, 6723, 5653, 5184, 4754, 4359, 3997, 3665, 3361,
    3082, 2828, 2765, 2648, 2535, 2428, 2325, 2226, 2132, 2042, 1955, 1872, 1793, 1717, 1644, 1574,
    1507, 1443, 1382, 1324, 1267, 1214, 1162, 1113, 1066, 978, 936, 897, 859, 822, 787, 754, 722,
    691, 662, 634, 607, 581, 557, 533, 510, 489, 468, 448, 429, 411, 393, 377, 361, 345, 331, 317,
    303, 290, 278, 266, 255, 244, 234, 224, 214, 205, 196, 188, 180, 172, 165, 158, 151, 145, 139,
    133, 127, 122, 117, 112, 107, 102, 98, 94, 90, 86, 82, 79, 75, 72, 69, 66, 63, 61, 58, 56, 53,
    51, 49, 47, 45, 43, 41, 39, 37, 36, 34, 33, 31, 30, 29, 28, 26, 25, 24, 23, 22 };

/* 2^(i/32), 16.16 */
static const uint32_t pow2[33] = {
    65536, 66971, 68438, 69936, 71468, 73032, 74632, 76266, 77936, 79642, 81386, 83169, 84990,
    86851, 88752, 90696, 92682, 94711, 96785, 98905, 101070, 103283, 105545, 107856, 110218,
    112631, 115098, 117618, 120194, 122825, 125515, 128263, 131072 };

/* The sample rate that sounds `pitch` 1/4096 octaves from 44100 Hz. */
static uint32_t rate_of(int32_t pitch)
{
    int oct = pitch >> 12, frac = pitch & 0xFFF;
    int i = frac >> 7, f = frac & 127;
    uint32_t m = pow2[i] + (((pow2[i + 1] - pow2[i]) * (uint32_t)f) >> 7);
    uint32_t r = (uint32_t)(((uint64_t)44100 * m) >> 16);
    return oct >= 0 ? r << (oct > 4 ? 4 : oct) : r >> (oct < -16 ? 16 : -oct);
}

static unsigned le16(const uint8_t *p)
{
    return (unsigned)(p[0] | p[1] << 8);
}

static uint32_t le32(const uint8_t *p)
{
    return le16(p) | (uint32_t)le16(p + 2) << 16;
}

/* A card with less than 512 KB takes every other sample. */
static int shift_for(void)
{
    return gus_memory() >= (512u << 10) ? 0 : 1;
}

uint32_t mus_gus_reserve(void)
{
    uint8_t h[BANK_HEADER];
    int index = pak_find(BANK);
    if (index < 0 || !pak_read_part(index, 0, sizeof h, h))
        return 0;
    return ((le32(h + 12) >> shift_for()) + 64) & ~31u;
}

/* Reads the tables, once, and streams the samples into the card. */
static bool load_bank(void)
{
    uint8_t h[BANK_HEADER];
    int index = pak_find(BANK);
    if (index < 0 || !pak_read_part(index, 0, sizeof h, h) || memcmp(h, "FJAWE1", 6) != 0)
        return false;
    int np = (int)le16(h + 8), nz = (int)le16(h + 10), shift = shift_for();
    uint32_t words = le32(h + 12);
    uint32_t tables = (uint32_t)(np * BANK_PRESET + nz * BANK_ZONE);
    if (pak_entry_size(index) < BANK_HEADER + tables + words * 2 ||
        (words >> shift) + 64 > gus_memory())
        return false;

    if (!presets) {
        uint8_t *t = malloc(tables);
        presets = malloc((size_t)np * sizeof *presets);
        zones = malloc((size_t)nz * sizeof *zones);
        if (!t || !presets || !zones || !pak_read_part(index, BANK_HEADER, tables, t)) {
            free(t);
            free(presets);
            free(zones);
            presets = NULL;
            zones = NULL;
            return false;
        }
        const uint8_t *p = t;
        for (int i = 0; i < np; i++, p += BANK_PRESET)
            presets[i] = (preset_t){ p[0], p[1], (uint16_t)le16(p + 2), (uint16_t)le16(p + 4) };
        for (int i = 0; i < nz; i++, p += BANK_ZONE) {
            zone_t *z = &zones[i];
            z->key_lo = p[0];
            z->key_hi = p[1];
            z->vel_lo = p[2];
            z->vel_hi = p[3];
            z->root = p[4];
            z->pan = p[5];
            z->atten = p[6];
            z->loop = p[7];
            z->pitch = (int16_t)le16(p + 8) * 4096 / 1200 + (int16_t)le16(p + 10) - (shift << 12);
            z->start = (le32(p + 12) << 4) >> shift;
            z->end = (le32(p + 16) << 4) >> shift;
            z->loop_start = (le32(p + 20) << 4) >> shift;
            z->loop_end = (le32(p + 24) << 4) >> shift;
            unsigned atk = le16(p + 28), dcy = le16(p + 30), rel = le16(p + 32);
            z->excl = (uint16_t)le16(p + 34);
            z->attack_ms = attack_ms[(atk & 0xFF) > 127 ? 127 : atk & 0xFF];
            z->hold_ms = (uint16_t)((127 - ((atk >> 8) & 127)) * 92);
            z->decay_ms = decay_ms[dcy & 127];
            z->release_ms = decay_ms[rel & 127];
            z->sustain = (uint16_t)((127 - ((dcy >> 8) & 127)) * 32); /* 0.75 dB a step */
        }
        num_presets = np;
        free(t);
    }

    /* The samples, signed 16-bit in the bank: the top byte of each. */
    int16_t in[512];
    uint8_t out[512];
    uint32_t addr = 0;
    for (uint32_t i = 0; i < words; i += 512) {
        uint32_t n = words - i < 512 ? words - i : 512, k = 0;
        if (!pak_read_part(index, BANK_HEADER + tables + i * 2, n * 2, in))
            return false;
        for (uint32_t j = 0; j < n; j += 1u << shift)
            out[k++] = (uint8_t)(in[j] >> 8);
        gus_write(addr, out, k, 0);
        addr += k;
    }
    return true;
}

bool mus_gus_open(void)
{
    if (!gus_detect())
        return false;
    gus_open();
    if (!load_bank()) {
        gus_close();
        return false;
    }
    memset(voices, 0, sizeof voices);
    return true;
}

void mus_gus_close(void)
{
    for (int i = 0; i < GUS_MUSIC_VOICES; i++)
        gus_voice_stop(i);
    gus_close();
}

/* The card volume of a voice: the peak for this note, less the envelope. */
static int volume_of(const voice_t *v)
{
    const midi_chan *c = &mus_chans[v->ch];
    /* 0.375 dB is 16 units. */
    int vol = GUS_VOLUME_MAX - mus_attenuation(c->volume, v->vel, c->expression, v->z->atten) * 16 -
              (v->fall >> 8);
    return vol < 0 ? 0 : vol;
}

static unsigned frequency_of(const voice_t *v)
{
    int32_t pitch = v->z->pitch + (v->key - v->z->root) * 4096 / 12 +
                    mus_chans[v->ch].bend * 4096 / (12 * 32);
    return gus_frequency(rate_of(pitch));
}

/* 0 left .. 15 right. */
static int pan_of(const voice_t *v)
{
    int pan = 64 + (mus_chans[v->ch].pan - 64 + v->z->pan - 64) * 2;
    return (pan < 0 ? 0 : pan > 127 ? 127 : pan) / 8;
}

static void update(int i)
{
    voice_t *v = &voices[i];
    int volume = volume_of(v);
    if (volume != v->sent) {
        gus_voice_volume(i, volume);
        v->sent = volume;
    }
}

static void release(voice_t *v)
{
    v->on = v->held = false;
    v->stage = RELEASE;
    v->age = ++clock_count;
}

static void silence(int i)
{
    gus_voice_stop(i);
    voices[i].z = NULL;
    voices[i].on = voices[i].held = false;
}

/* A free voice; else the one released longest ago; else the oldest. */
static int allocate(void)
{
    int best = 0, best_rank = 3;
    uint32_t best_age = 0;
    for (int i = 0; i < GUS_MUSIC_VOICES; i++) {
        const voice_t *v = &voices[i];
        int rank = !v->z ? 0 : !v->on ? 1 : 2;
        if (rank < best_rank || (rank == best_rank && v->age < best_age)) {
            best = i;
            best_rank = rank;
            best_age = v->age;
        }
    }
    return best;
}

static void start_note(int ch, uint8_t key, uint8_t vel, const zone_t *z)
{
    if (z->excl) /* e.g. a closed hi-hat cuts the open one */
        for (int k = 0; k < GUS_MUSIC_VOICES; k++)
            if (voices[k].z && voices[k].on && voices[k].ch == ch && voices[k].z->excl == z->excl)
                release(&voices[k]);
    int i = allocate();
    voice_t *v = &voices[i];
    *v = (voice_t){ .z = z, .ch = (int8_t)ch, .key = key, .vel = vel, .stage = ATTACK, .on = true,
                    .age = ++clock_count, .fall = 1024 << 8 };
    if (z->attack_ms < 8) {
        v->stage = HOLD;
        v->fall = 0;
    }
    v->sent = volume_of(v);
    gus_voice_start(i, z->start, z->loop_start, z->loop ? z->loop_end : z->end, z->loop,
                    frequency_of(v), pan_of(v), v->sent);
}

/* One step of the envelopes: every other tick of the clock, 7.8 ms. */
void mus_gus_tick(void)
{
    static bool odd;
    odd = !odd;
    if (odd)
        return;
    const int32_t step = 2000; /* 7.8 ms, 8.8 */
    for (int i = 0; i < GUS_MUSIC_VOICES; i++) {
        voice_t *v = &voices[i];
        const zone_t *z = v->z;
        if (!z)
            continue;
        v->t += step;
        switch (v->stage) {
        case ATTACK: { /* 24 dB up to the peak */
            int32_t whole = (int32_t)z->attack_ms << 8;
            if (v->t >= whole) {
                v->stage = HOLD;
                v->t = 0;
                v->fall = 0;
            } else {
                v->fall = (int32_t)(((int64_t)(1024 << 8) * (whole - v->t)) / whole);
            }
            break;
        }
        case HOLD:
            if (v->t >= (int32_t)z->hold_ms << 8) {
                v->stage = DECAY;
                v->t = 0;
            }
            break;
        case DECAY:
        case RELEASE: { /* the time given is for 96 dB, 4096 units */
            uint32_t ms = v->stage == DECAY ? z->decay_ms : z->release_ms;
            v->fall += (int32_t)((4096u << 8) / (ms / 8 + 1));
            if (v->stage == DECAY && v->fall >= (int32_t)z->sustain << 8) {
                v->stage = SUSTAIN;
                v->fall = (int32_t)z->sustain << 8;
            }
            break;
        }
        default:
            break;
        }
        /* Gone quiet for good, or a one-shot sample that has ended. */
        if ((v->stage != ATTACK && volume_of(v) <= 1024) || (!z->loop && !gus_voice_playing(i))) {
            silence(i);
            continue;
        }
        update(i);
    }
}

static const preset_t *find_preset(int ch)
{
    int bank = ch == 9 ? 128 : 0, prog = ch == 9 ? 0 : mus_chans[ch].program;
    for (int i = 0; i < num_presets; i++)
        if (presets[i].bank == bank && presets[i].program == prog)
            return &presets[i];
    /* A program the songs don't use: the first one rather than silence. */
    return ch == 9 ? NULL : &presets[0];
}

void mus_gus_send(uint8_t status, uint8_t d1, uint8_t d2)
{
    int ch = status & 15;
    midi_chan *c = &mus_chans[ch];
    uint8_t kind = status & 0xF0;
    if (kind == 0x90 && !d2)
        kind = 0x80;
    switch (kind) {
    case 0x90: {
        const preset_t *pr = find_preset(ch);
        if (!pr)
            return;
        for (int k = pr->first; k < pr->first + pr->count; k++) {
            const zone_t *z = &zones[k];
            if (d1 >= z->key_lo && d1 <= z->key_hi && d2 >= z->vel_lo && d2 <= z->vel_hi)
                start_note(ch, d1, d2, z);
        }
        break;
    }
    case 0x80:
        for (int i = 0; i < GUS_MUSIC_VOICES; i++) {
            voice_t *v = &voices[i];
            if (v->z && v->on && v->ch == ch && v->key == d1) {
                if (c->sustain)
                    v->held = true;
                else
                    release(v);
            }
        }
        break;
    case 0xC0:
        c->program = d1;
        break;
    case 0xE0:
        c->bend = ((d1 | d2 << 7) - 8192) / 128;
        for (int i = 0; i < GUS_MUSIC_VOICES; i++)
            if (voices[i].z && voices[i].ch == ch)
                gus_voice_frequency(i, frequency_of(&voices[i]));
        break;
    case 0xB0:
        switch (d1) {
        case 7:
        case 11:
            if (d1 == 7)
                c->volume = d2;
            else
                c->expression = d2;
            for (int i = 0; i < GUS_MUSIC_VOICES; i++)
                if (voices[i].z && voices[i].ch == ch)
                    update(i);
            break;
        case 10:
            c->pan = d2;
            break;
        case 64:
            c->sustain = d2 >= 64;
            if (!c->sustain)
                for (int i = 0; i < GUS_MUSIC_VOICES; i++)
                    if (voices[i].z && voices[i].held && voices[i].ch == ch)
                        release(&voices[i]);
            break;
        case 120:
            for (int i = 0; i < GUS_MUSIC_VOICES; i++)
                if (voices[i].z && voices[i].ch == ch)
                    silence(i);
            break;
        case 123:
            for (int i = 0; i < GUS_MUSIC_VOICES; i++)
                if (voices[i].z && voices[i].on && voices[i].ch == ch)
                    release(&voices[i]);
            break;
        case 121:
            c->expression = 127;
            c->sustain = false;
            c->bend = 0;
            break;
        }
        break;
    }
}
