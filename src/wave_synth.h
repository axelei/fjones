#ifndef FJ_WAVE_SYNTH_H
#define FJ_WAVE_SYNTH_H

/*
 * Music on a console's sound chip: the AWE32's sample bank (music/awe32.bnk, tools/build_awe_bank.py) played
 * on the chip's voices. This reads the songs' MIDI messages, picks the samples and runs the envelopes; the
 * console's part (platform/wave_*.c) only holds samples and drives voices.
 */

#include <stdbool.h>
#include <stdint.h>

#define WAVE_GAIN_MAX 32767

typedef struct {
    int voices; /* how many it gives the music */
    /* Takes a sample into sound memory: `len` samples of 16 bits, which loop back to `loop_start` if `loop`.
       Returns what start() knows it by, or -1. `*speed` (65536 as it comes) is how much faster it has to be
       played than asked, if it was stretched to suit the chip. */
    int (*sample)(const int16_t *pcm, uint32_t len, uint32_t loop_start, bool loop, uint32_t *speed);
    /* gain: 0..WAVE_GAIN_MAX, the amplitude; pan: 0 left, 64 middle, 127 right. */
    void (*start)(int voice, int sample, uint32_t rate, int gain, int pan);
    void (*level)(int voice, int gain, int pan);
    void (*rate)(int voice, uint32_t rate);
    void (*stop)(int voice);
    /* After a step's changes, where the chip wants them told together (NULL: not needed). */
    void (*flush)(void);
} wave_out;

/* Reads the bank and gives its samples to `out`. */
bool wave_synth_load(const wave_out *out);
/* Silences the voices and frees the tables (the samples go with the console's part). */
void wave_synth_unload(void);
void wave_synth_send(uint8_t status, uint8_t d1, uint8_t d2);
/* Time passes: the envelopes move on. */
void wave_synth_advance(uint32_t us);
/* The voices sounding now (for tests). */
int wave_synth_sounding(void);

#endif
