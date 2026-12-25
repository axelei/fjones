/*
 * The AWE32's sample bank on a console's sound chip (wave_synth.h): the same player as the Gravis Ultrasound's
 * (platform/mus_gus.c), with the card left to the console's part.
 */

#include "wave_synth.h"

#include "awe_volume.h"
#include "pak.h"

#include <stdlib.h>
#include <string.h>

#define BANK "music/awe32.bnk"
#define BANK_HEADER 16
#define BANK_PRESET 6
#define BANK_ZONE 36
#define VOICES_MAX 32
#define STEP_US 8000 /* the envelopes' */
/* The music's own loudness against the effects'. */
#define MUSIC_GAIN WAVE_GAIN_MAX

typedef struct {
    uint8_t bank, program;
    uint16_t first, count;
} preset_t;

typedef struct {
    uint8_t key_lo, key_hi, vel_lo, vel_hi, root, pan, atten, loop;
    int32_t pitch; /* 1/4096 octaves from 44100 Hz, at the root key */
    uint32_t start, end, loop_start; /* in the bank, samples */
    int sample;                      /* the console's */
    uint32_t speed;                  /* and its correction, 16.16 */
    uint32_t ms_at_44100;            /* how long a sample that doesn't loop lasts */
    uint16_t excl;
    uint16_t attack_ms, hold_ms, decay_ms, release_ms;
    uint16_t sustain; /* volume units below the peak */
} zone_t;

enum { ATTACK, HOLD, DECAY, SUSTAIN, RELEASE };

typedef struct {
    const zone_t *z; /* NULL: free */
    int8_t ch;
    uint8_t key, vel, stage;
    bool on, held;
    uint32_t age;
    int32_t t;     /* ms into the stage (8.8) */
    int32_t fall;  /* volume units below the peak (24.8) */
    int64_t left;  /* of a sample that doesn't loop: us at 44100 Hz still to play */
    int sent_gain, sent_pan;
} voice_t;

typedef struct {
    uint8_t program, volume, expression, pan;
    bool sustain;
    int bend; /* 1/32 semitones */
} channel_t;

static const wave_out *out;
static preset_t *presets;
static zone_t *zones;
static int num_presets, num_voices;
static voice_t voices[VOICES_MAX];
static channel_t chans[16];
static uint32_t clock_count, pending_us;

/* Times of the EMU8000's attack and decay settings (as build_awe_bank.py). */
static const uint16_t attack_table[128] = {
    32767, 32767, 5989, 4235, 2994, 2518, 2117, 1780, 1497, 1373, 1259, 1154, 1058, 970, 890, 816,
    707, 691, 662, 634, 607, 581, 557, 533, 510, 489, 468, 448, 429, 411, 393, 377, 361, 345, 331,
    317, 303, 290, 278, 266, 255, 244, 234, 224, 214, 205, 196, 188, 180, 172, 165, 158, 151, 145,
    139, 133, 127, 122, 117, 112, 107, 102, 98, 94, 90, 86, 82, 79, 75, 72, 69, 66, 63, 61, 58, 56,
    53, 51, 49, 47, 45, 43, 41, 39, 37, 36, 34, 33, 31, 30, 29, 28, 26, 25, 24, 23, 22, 21, 20, 19,
    19, 18, 17, 16, 16, 15, 15, 14, 13, 13, 12, 12, 11, 11, 10, 10, 10, 9, 9, 8, 8, 8, 8, 7, 7, 7,
    6, 0 };
static const uint16_t decay_table[128] = {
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

static void free_tables(void)
{
    free(presets);
    free(zones);
    presets = NULL;
    zones = NULL;
    num_presets = 0;
}

/* One zone's sample given to the console, unless an earlier zone has the same one. */
static bool give_sample(int index, uint32_t data_at, int i)
{
    zone_t *z = &zones[i];
    for (int k = 0; k < i; k++) {
        const zone_t *o = &zones[k];
        if (o->start == z->start && o->end == z->end && o->loop == z->loop &&
            (!z->loop || o->loop_start == z->loop_start)) {
            z->sample = o->sample;
            z->speed = o->speed;
            return true;
        }
    }
    uint32_t len = z->end - z->start;
    int16_t *pcm = malloc(len * sizeof *pcm);
    if (!pcm || !pak_read_part(index, data_at + z->start * 2, len * 2, pcm)) {
        free(pcm);
        return false;
    }
    /* The bank is little-endian. */
    for (uint32_t k = 0; k < len; k++)
        pcm[k] = (int16_t)le16((const uint8_t *)&pcm[k]);
    z->speed = 65536;
    z->sample = out->sample(pcm, len, z->loop ? z->loop_start - z->start : 0, z->loop != 0, &z->speed);
    free(pcm);
    return z->sample >= 0;
}

bool wave_synth_load(const wave_out *to)
{
    uint8_t h[BANK_HEADER];
    int index = pak_find(BANK);
    if (index < 0 || !pak_read_part(index, 0, sizeof h, h) || memcmp(h, "FJAWE1", 6) != 0)
        return false;
    int np = (int)le16(h + 8), nz = (int)le16(h + 10);
    uint32_t words = le32(h + 12);
    uint32_t tables = (uint32_t)(np * BANK_PRESET + nz * BANK_ZONE);
    if (!np || pak_entry_size(index) < BANK_HEADER + tables + words * 2)
        return false;

    uint8_t *t = malloc(tables);
    presets = malloc((size_t)np * sizeof *presets);
    zones = malloc((size_t)nz * sizeof *zones);
    if (!t || !presets || !zones || !pak_read_part(index, BANK_HEADER, tables, t)) {
        free(t);
        free_tables();
        return false;
    }
    out = to;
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
        z->pitch = (int16_t)le16(p + 8) * 4096 / 1200 + (int16_t)le16(p + 10);
        z->start = le32(p + 12);
        z->loop_start = le32(p + 20);
        z->end = z->loop ? le32(p + 24) : le32(p + 16);
        unsigned atk = le16(p + 28), dcy = le16(p + 30), rel = le16(p + 32);
        z->excl = (uint16_t)le16(p + 34);
        z->attack_ms = attack_table[(atk & 0xFF) > 127 ? 127 : atk & 0xFF];
        z->hold_ms = (uint16_t)((127 - ((atk >> 8) & 127)) * 92);
        z->decay_ms = decay_table[dcy & 127];
        z->release_ms = decay_table[rel & 127];
        z->sustain = (uint16_t)((127 - ((dcy >> 8) & 127)) * 32); /* 0.75 dB a step */
        z->ms_at_44100 = (uint32_t)(((uint64_t)(z->end - z->start) * 1000) / 44100) + 1;
        if (z->end <= z->start || z->end > words || (z->loop && (z->loop_start < z->start || z->loop_start >= z->end))) {
            free(t);
            free_tables();
            return false;
        }
    }
    free(t);
    for (int i = 0; i < nz; i++)
        if (!give_sample(index, BANK_HEADER + tables, i)) {
            free_tables();
            return false;
        }
    num_presets = np;
    num_voices = out->voices < VOICES_MAX ? out->voices : VOICES_MAX;
    memset(voices, 0, sizeof voices);
    for (int i = 0; i < 16; i++)
        chans[i] = (channel_t){ .volume = 100, .expression = 127, .pan = 64 };
    pending_us = 0;
    return true;
}

void wave_synth_unload(void)
{
    if (out) {
        for (int i = 0; i < num_voices; i++)
            if (voices[i].z)
                out->stop(i);
        if (out->flush)
            out->flush();
    }
    memset(voices, 0, sizeof voices);
    free_tables();
    out = NULL;
}

/* A voice's amplitude: the peak for this note, less the envelope. 256 units are 6 dB. */
static int gain_of(const voice_t *v)
{
    const channel_t *c = &chans[v->ch];
    int units = awe_attenuation(c->volume, v->vel, c->expression, v->z->atten) * 16 + (v->fall >> 8);
    int i = (units & 255) >> 3, f = units & 7, shift = units >> 8;
    if (shift > 15)
        return 0;
    /* 2^-x for x in 0..1: half of 2^(1-x). */
    uint32_t m = pow2[32 - i] - (((pow2[32 - i] - pow2[31 - i]) * (uint32_t)f) >> 3);
    return (int)((((uint32_t)MUSIC_GAIN * (m >> 1)) >> 16) >> shift);
}

static uint32_t frequency_of(const voice_t *v)
{
    int32_t pitch = v->z->pitch + (v->key - v->z->root) * 4096 / 12 + chans[v->ch].bend * 4096 / (12 * 32);
    return (uint32_t)(((uint64_t)rate_of(pitch) * v->z->speed) >> 16);
}

static int pan_of(const voice_t *v)
{
    int pan = chans[v->ch].pan + v->z->pan - 64;
    return pan < 0 ? 0 : pan > 127 ? 127 : pan;
}

static void update(int i)
{
    voice_t *v = &voices[i];
    int gain = gain_of(v), pan = pan_of(v);
    if (gain != v->sent_gain || pan != v->sent_pan) {
        out->level(i, gain, pan);
        v->sent_gain = gain;
        v->sent_pan = pan;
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
    out->stop(i);
    voices[i].z = NULL;
    voices[i].on = voices[i].held = false;
}

/* A free voice; else the quietest of those released, else the quietest of all: what is least missed. */
static int allocate(void)
{
    int best = 0, best_rank = 3, best_gain = 0;
    uint32_t best_age = 0;
    for (int i = 0; i < num_voices; i++) {
        const voice_t *v = &voices[i];
        int rank = !v->z ? 0 : !v->on ? 1 : 2;
        int gain = v->z ? gain_of(v) : 0;
        if (rank < best_rank ||
            (rank == best_rank && (gain < best_gain || (gain == best_gain && v->age < best_age)))) {
            best = i;
            best_rank = rank;
            best_gain = gain;
            best_age = v->age;
        }
    }
    return best;
}

static void start_note(int ch, uint8_t key, uint8_t vel, const zone_t *z)
{
    if (z->excl) /* e.g. a closed hi-hat cuts the open one */
        for (int k = 0; k < num_voices; k++)
            if (voices[k].z && voices[k].on && voices[k].ch == ch && voices[k].z->excl == z->excl)
                release(&voices[k]);
    int i = allocate();
    if (voices[i].z)
        silence(i);
    voice_t *v = &voices[i];
    *v = (voice_t){ .z = z, .ch = (int8_t)ch, .key = key, .vel = vel, .stage = ATTACK, .on = true,
                    .age = ++clock_count, .fall = 1024 << 8, .left = (int64_t)z->ms_at_44100 * 1000 };
    if (z->attack_ms < 8) {
        v->stage = HOLD;
        v->fall = 0;
    }
    v->sent_gain = gain_of(v);
    v->sent_pan = pan_of(v);
    out->start(i, z->sample, frequency_of(v), v->sent_gain, v->sent_pan);
}

/* One step of the envelopes. */
static void step(void)
{
    for (int i = 0; i < num_voices; i++) {
        voice_t *v = &voices[i];
        const zone_t *z = v->z;
        if (!z)
            continue;
        v->t += STEP_US * 256 / 1000;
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
            v->fall += (int32_t)((4096u << 8) / (ms / (STEP_US / 1000) + 1));
            if (v->stage == DECAY && v->fall >= (int32_t)z->sustain << 8) {
                v->stage = SUSTAIN;
                v->fall = (int32_t)z->sustain << 8;
            }
            break;
        }
        default:
            break;
        }
        if (!z->loop) /* played at its rate, which the pitch bend may have changed */
            v->left -= (int64_t)STEP_US * frequency_of(v) / 44100;
        /* Gone quiet for good, or a one-shot sample that has ended. */
        if ((v->stage != ATTACK && gain_of(v) <= MUSIC_GAIN >> 10) || (!z->loop && v->left <= 0)) {
            silence(i);
            continue;
        }
        update(i);
    }
}

void wave_synth_advance(uint32_t us)
{
    if (!out)
        return;
    pending_us += us;
    while (pending_us >= STEP_US) {
        pending_us -= STEP_US;
        step();
    }
    if (out->flush)
        out->flush();
}

int wave_synth_sounding(void)
{
    int n = 0;
    for (int i = 0; i < num_voices; i++)
        n += voices[i].z != NULL;
    return n;
}

static const preset_t *find_preset(int ch)
{
    int bank = ch == 9 ? 128 : 0, prog = ch == 9 ? 0 : chans[ch].program;
    for (int i = 0; i < num_presets; i++)
        if (presets[i].bank == bank && presets[i].program == prog)
            return &presets[i];
    /* A program the songs don't use: the first one rather than silence. */
    return ch == 9 ? NULL : &presets[0];
}

void wave_synth_send(uint8_t status, uint8_t d1, uint8_t d2)
{
    if (!out)
        return;
    int ch = status & 15;
    channel_t *c = &chans[ch];
    uint8_t kind = status & 0xF0;
    d1 &= 127;
    d2 &= 127;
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
        for (int i = 0; i < num_voices; i++) {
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
        for (int i = 0; i < num_voices; i++)
            if (voices[i].z && voices[i].ch == ch)
                out->rate(i, frequency_of(&voices[i]));
        break;
    case 0xB0:
        switch (d1) {
        case 7:
        case 11:
        case 10:
            if (d1 == 7)
                c->volume = d2;
            else if (d1 == 11)
                c->expression = d2;
            else
                c->pan = d2;
            for (int i = 0; i < num_voices; i++)
                if (voices[i].z && voices[i].ch == ch)
                    update(i);
            break;
        case 64:
            c->sustain = d2 >= 64;
            if (!c->sustain)
                for (int i = 0; i < num_voices; i++)
                    if (voices[i].z && voices[i].held && voices[i].ch == ch)
                        release(&voices[i]);
            break;
        case 120:
            for (int i = 0; i < num_voices; i++)
                if (voices[i].z && voices[i].ch == ch)
                    silence(i);
            break;
        case 123:
            for (int i = 0; i < num_voices; i++)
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
