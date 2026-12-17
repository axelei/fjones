/*
 * A MIDI player for an OPL2 or OPL3 FM chip: see opl_synth.h. The voices
 * follow the DMX sound library: two operators a voice, an instrument being
 * one or two voices, the bank's own pitch offsets.
 */

#include "opl_synth.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "pak.h"

#define OPL_BOOST_DB 8.0

typedef struct {
    uint8_t tremolo, attack, sustain, waveform, scale, level;
} op2_op;

typedef struct {
    op2_op mod;
    uint8_t feedback;
    op2_op car;
    uint8_t unused;
    int16_t base_note;
} op2_voice;

typedef struct {
    uint16_t flags;   /* 1 fixed pitch, 4 two voices */
    uint8_t finetune; /* second voice detune: 128 = none */
    uint8_t fixed_note;
    op2_voice voice[2];
} op2_instr;

#define OP2_INSTRS 175 /* 128 melodic, then percussion notes 35-81 */

typedef struct {
    int8_t ch;          /* MIDI channel, -1 if free */
    uint8_t key;        /* MIDI key that started it */
    uint8_t note;       /* note played (after fixed pitch and offsets) */
    uint8_t vel;
    bool on, held;      /* key down; kept on by the sustain pedal */
    int detune;         /* 1/32 semitones (second voice) */
    const op2_voice *v;
    uint16_t base;      /* register bank: 0 or 0x100 */
    uint8_t slot;       /* channel 0-8 within the bank */
    uint8_t block_fnum_hi;
    uint32_t age;
} opl_voice;

typedef struct {
    uint8_t program, volume, expression, pan;
    bool sustain;
    int bend; /* 1/32 semitones */
} midi_chan;

static op2_instr *instrs;
static opl_voice opl_voices[18];
static int num_opl_voices;
static bool opl3;
static opl_write_fn opl_write;
static midi_chan chans[16];
static uint32_t voice_clock;
#ifdef FJ_BAKED_TABLES
/* The 386 build has them computed when it is built (tools/build_tables.py, where the
   boost is too): its coprocessor is emulated, and pow() and log10() are slow. */
#define FJ_BAKE_OPL
#include "tables_baked.h"
#else
static uint16_t fnum_table[384]; /* one octave from C4, block 4, in 1/32 semitones */
static uint8_t atten_table[128]; /* volume 0-127 -> OPL attenuation steps */
#endif

static const uint8_t op_offset[9] = { 0x00, 0x01, 0x02, 0x08, 0x09, 0x0A, 0x10, 0x11, 0x12 };

static void build_opl_tables(void)
{
#ifndef FJ_BAKED_TABLES
    for (int k = 0; k < 384; k++) {
        double f = 261.6255653 * pow(2.0, k / 384.0);
        fnum_table[k] = (uint16_t)(f * 65536.0 / 49716.0 + 0.5); /* 2^(20-4) */
    }
    /* Velocity and volume: 40 log10 (square law), in 0.75 dB steps. Played
       just like that the FM is faint next to the effects and the other
       music devices, so everything is lifted by 8 dB; only the very
       loudest notes run into the top. */
    for (int v = 0; v < 128; v++) {
        double db = v ? -40.0 * log10(v / 127.0) - OPL_BOOST_DB : 96.0;
        int steps = db > 0 ? (int)(db / 0.75 + 0.5) : 0;
        atten_table[v] = (uint8_t)(steps > 63 ? 63 : steps);
    }
#endif
}

static void opl_set_level(const opl_voice *ov)
{
    const midi_chan *c = &chans[ov->ch];
    int v = ov->vel * c->volume * c->expression / (127 * 127);
    int att = atten_table[v];
    unsigned mod = ov->base + op_offset[ov->slot], car = mod + 3;
    int lc = (ov->v->car.level & 0x3F) + att;
    opl_write(0x40 + car, (uint8_t)((ov->v->car.scale & 0xC0) | (lc > 63 ? 63 : lc)));
    int lm = ov->v->mod.level & 0x3F;
    if (ov->v->feedback & 1) { /* additive: the modulator is heard too */
        lm += att;
        if (lm > 63)
            lm = 63;
    }
    opl_write(0x40 + mod, (uint8_t)((ov->v->mod.scale & 0xC0) | lm));
}

static void opl_set_freq(opl_voice *ov, bool keyon)
{
    /* DMX plays a note an octave above MIDI pitch (the GENMIDI bank
       makes up for it with -12 offsets). */
    int idx = ov->note * 32 + chans[ov->ch].bend + ov->detune - 48 * 32;
    int oct = idx >= 0 ? idx / 384 : -((-idx + 383) / 384);
    int k = idx - oct * 384;
    int block = 4 + oct;
    unsigned fnum = fnum_table[k];
    if (block < 0) {
        fnum >>= -block;
        block = 0;
    }
    if (block > 7) {
        block = 7;
        fnum = 1023;
    }
    ov->block_fnum_hi = (uint8_t)((block << 2) | (fnum >> 8));
    opl_write(0xA0 + ov->base + ov->slot, (uint8_t)fnum);
    opl_write(0xB0 + ov->base + ov->slot, (uint8_t)(ov->block_fnum_hi | (keyon ? 0x20 : 0)));
}

static void opl_key_off(opl_voice *ov)
{
    opl_write(0xB0 + ov->base + ov->slot, ov->block_fnum_hi);
    ov->on = false;
    ov->held = false;
    ov->age = ++voice_clock;
}

static opl_voice *opl_alloc(void)
{
    opl_voice *best = NULL;
    /* A free voice released longest ago, else the oldest playing one. */
    for (int i = 0; i < num_opl_voices; i++) {
        opl_voice *ov = &opl_voices[i];
        if (!ov->on && (!best || best->on || ov->age < best->age))
            best = ov;
        else if (ov->on && (!best || (best->on && ov->age < best->age)))
            best = ov;
    }
    if (best->on)
        opl_key_off(best);
    return best;
}

static void opl_start(int ch, uint8_t key, uint8_t vel, const op2_instr *in, int which)
{
    opl_voice *ov = opl_alloc();
    const op2_voice *v = &in->voice[which];
    ov->ch = (int8_t)ch;
    ov->key = key;
    ov->vel = vel;
    ov->v = v;
    int note = (in->flags & 1) ? in->fixed_note : key;
    note += v->base_note;
    ov->note = (uint8_t)(note < 0 ? 0 : note > 127 ? 127 : note);
    ov->detune = which ? (in->finetune - 128) / 2 : 0;
    ov->on = true;
    ov->held = false;
    ov->age = ++voice_clock;

    unsigned mod = ov->base + op_offset[ov->slot], car = mod + 3;
    opl_write(0xB0 + ov->base + ov->slot, 0); /* key off first */
    opl_write(0x20 + mod, v->mod.tremolo);
    opl_write(0x60 + mod, v->mod.attack);
    opl_write(0x80 + mod, v->mod.sustain);
    opl_write(0xE0 + mod, v->mod.waveform);
    opl_write(0x20 + car, v->car.tremolo);
    opl_write(0x60 + car, v->car.attack);
    opl_write(0x80 + car, v->car.sustain);
    opl_write(0xE0 + car, v->car.waveform);
    uint8_t pan = 0x30;
    if (opl3 && chans[ch].pan < 40)
        pan = 0x10;
    else if (opl3 && chans[ch].pan > 88)
        pan = 0x20;
    opl_write(0xC0 + ov->base + ov->slot, (uint8_t)(v->feedback | (opl3 ? pan : 0)));
    opl_set_level(ov);
    opl_set_freq(ov, true);
}

void opl_synth_send(uint8_t status, uint8_t d1, uint8_t d2)
{
    int ch = status & 15;
    midi_chan *c = &chans[ch];
    switch (status & 0xF0) {
    case 0x90: {
        const op2_instr *in;
        if (ch == 9) {
            if (d1 < 35 || d1 > 81)
                return;
            in = &instrs[128 + d1 - 35];
        } else {
            in = &instrs[c->program];
        }
        opl_start(ch, d1, d2, in, 0);
        if ((in->flags & 4) && opl3)
            opl_start(ch, d1, d2, in, 1);
        break;
    }
    case 0x80:
        for (int i = 0; i < num_opl_voices; i++) {
            opl_voice *ov = &opl_voices[i];
            if (ov->on && ov->ch == ch && ov->key == d1) {
                if (c->sustain)
                    ov->held = true;
                else
                    opl_key_off(ov);
            }
        }
        break;
    case 0xC0:
        c->program = d1;
        break;
    case 0xE0:
        c->bend = ((d1 | d2 << 7) - 8192) / 128; /* +-2 semitones in 1/32 */
        for (int i = 0; i < num_opl_voices; i++)
            if (opl_voices[i].on && opl_voices[i].ch == ch)
                opl_set_freq(&opl_voices[i], true);
        break;
    case 0xB0:
        switch (d1) {
        case 7:
        case 11:
            if (d1 == 7)
                c->volume = d2;
            else
                c->expression = d2;
            for (int i = 0; i < num_opl_voices; i++)
                if (opl_voices[i].on && opl_voices[i].ch == ch)
                    opl_set_level(&opl_voices[i]);
            break;
        case 10:
            c->pan = d2;
            break;
        case 64:
            c->sustain = d2 >= 64;
            if (!c->sustain)
                for (int i = 0; i < num_opl_voices; i++)
                    if (opl_voices[i].held && opl_voices[i].ch == ch)
                        opl_key_off(&opl_voices[i]);
            break;
        case 120:
        case 123:
            for (int i = 0; i < num_opl_voices; i++)
                if (opl_voices[i].on && opl_voices[i].ch == ch)
                    opl_key_off(&opl_voices[i]);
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

void opl_synth_silence(void)
{
    for (unsigned bank = 0; bank <= (opl3 ? 0x100u : 0u); bank += 0x100)
        for (int i = 0; i < 9; i++) {
            opl_write(0xB0 + bank + i, 0);
            opl_write(0x40 + bank + op_offset[i], 0x3F);
            opl_write(0x43 + bank + op_offset[i], 0x3F);
        }
}


bool opl_synth_load(void)
{
    if (instrs)
        return true;
    uint32_t size;
    uint8_t *data = pak_load("music/genmidi.op2", &size);
    if (!data || size < 8 + OP2_INSTRS * 36 || memcmp(data, "#OPL_II#", 8) != 0) {
        free(data);
        return false;
    }
    instrs = malloc(OP2_INSTRS * sizeof *instrs);
    if (!instrs) {
        free(data);
        return false;
    }
    for (int i = 0; i < OP2_INSTRS; i++) {
        const uint8_t *p = data + 8 + i * 36;
        op2_instr *in = &instrs[i];
        in->flags = (uint16_t)(p[0] | p[1] << 8);
        in->finetune = p[2];
        in->fixed_note = p[3];
        for (int v = 0; v < 2; v++) {
            const uint8_t *q = p + 4 + v * 16;
            op2_voice *ov = &in->voice[v];
            memcpy(&ov->mod, q, 6);
            ov->feedback = q[6];
            memcpy(&ov->car, q + 7, 6);
            ov->base_note = (int16_t)(q[14] | q[15] << 8);
        }
    }
    free(data);
    build_opl_tables();
    return true;
}

void opl_synth_start(bool want_opl3, opl_write_fn write)
{
    opl_write = write;
    opl3 = want_opl3;
    for (int i = 0; i < 16; i++)
        chans[i] = (midi_chan){ 0, 100, 127, 64, false, 0 };
    opl_write(0x01, 0x20);   /* waveform select on */
    opl_write(0x08, 0x40);
    opl_write(0xBD, 0x00);   /* melodic mode */
    num_opl_voices = opl3 ? 18 : 9;
    for (int i = 0; i < num_opl_voices; i++) {
        opl_voice *ov = &opl_voices[i];
        memset(ov, 0, sizeof *ov);
        ov->ch = 0;
        ov->base = i < 9 ? 0 : 0x100;
        ov->slot = (uint8_t)(i % 9);
    }
    opl_synth_silence();
}
