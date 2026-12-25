/*
 * The GameCube's and Wii's sound processor for the music (mus_wave.h): voices of libogc's ASND, whose
 * microcode mixes them on the DSP (voice 0 is the game's own stream: audio_ogc.c).
 *
 * ASND cannot loop back to the middle of a sample, but plays queued buffers without a gap: a voice starts
 * with the part before the loop, and its callback queues the looped part for as long as it sounds. Buffers
 * must be multiples of 32 bytes: the first part gets silence before it, and the loop is repeated until it
 * is both long enough to be queued in time and a whole number of those.
 */

#include <asndlib.h>
#include <gccore.h>
#include <malloc.h>
#include <ogc/machine/processor.h>
#include <stdlib.h>
#include <string.h>

#include "mus_wave.h"

#define VOICES   (MAX_SND_VOICES - 1) /* 15: busy songs want up to 24, and the quietest notes give way */
#define SAMPLES  128
#define LOOP_MIN 2048 /* samples: at twice the bank's rate, still 23 ms */

static struct {
    int16_t *head, *loop; /* NULL where there is none */
    uint32_t head_bytes, loop_bytes;
} samples[SAMPLES];
static int num_samples;
static int playing[VOICES]; /* the sample on each voice, -1 none */

static void more(s32 voice)
{
    const int s = playing[voice - 1];
    if (s >= 0 && samples[s].loop)
        ASND_AddVoice(voice, samples[s].loop, (s32)samples[s].loop_bytes);
}

static int16_t *block(uint32_t n)
{
    int16_t *p = memalign(32, n * 2);
    if (p)
        memset(p, 0, n * 2);
    return p;
}

static int ogc_sample(const int16_t *pcm, uint32_t len, uint32_t loop_start, bool loop, uint32_t *speed)
{
    (void)speed;
    if (num_samples == SAMPLES)
        return -1;
    const uint32_t before = loop ? loop_start : len;
    const uint32_t head = (before + 15) & ~15u; /* 16 samples are 32 bytes */
    int16_t *first = NULL, *again = NULL;
    uint32_t total = 0;
    if (head) {
        if (!(first = block(head)))
            return -1;
        memcpy(first + (head - before), pcm, before * 2);
        DCFlushRange(first, head * 2);
    }
    if (loop) {
        const uint32_t period = len - loop_start;
        uint32_t times = (LOOP_MIN + period - 1) / period;
        while (times * period % 16)
            times++;
        total = times * period;
        if (!(again = block(total))) {
            free(first);
            return -1;
        }
        for (uint32_t i = 0; i < times; i++)
            memcpy(again + i * period, pcm + loop_start, period * 2);
        DCFlushRange(again, total * 2);
    }
    samples[num_samples].head = first;
    samples[num_samples].head_bytes = head * 2;
    samples[num_samples].loop = again;
    samples[num_samples].loop_bytes = total * 2;
    return num_samples++;
}

static void volumes(int gain, int pan, int *l, int *r)
{
    const int v = gain * MAX_VOLUME / WAVE_GAIN_MAX;
    *l = pan <= 64 ? v : v * (127 - pan) / 63;
    *r = pan >= 64 ? v : v * pan / 64;
}

static void ogc_stop(int voice)
{
    playing[voice] = -1;
    ASND_StopVoice(voice + 1);
}

static void ogc_start(int voice, int sample, uint32_t rate, int gain, int pan)
{
    int l, r;
    volumes(gain, pan, &l, &r);
    ogc_stop(voice);
    u32 level;
    _CPU_ISR_Disable(level);
    playing[voice] = sample;
    const bool head = samples[sample].head != NULL;
    ASND_SetVoice(voice + 1, VOICE_MONO_16BIT, (s32)rate, 0, head ? samples[sample].head : samples[sample].loop,
                  (s32)(head ? samples[sample].head_bytes : samples[sample].loop_bytes), l, r,
                  samples[sample].loop ? more : NULL);
    _CPU_ISR_Restore(level);
}

static void ogc_level(int voice, int gain, int pan)
{
    int l, r;
    volumes(gain, pan, &l, &r);
    ASND_ChangeVolumeVoice(voice + 1, l, r);
}

static void ogc_rate(int voice, uint32_t rate)
{
    ASND_ChangePitchVoice(voice + 1, (s32)rate);
}

static const wave_out out = { VOICES, ogc_sample, ogc_start, ogc_level, ogc_rate, ogc_stop, NULL };

/* audio_ogc.c: ASND is shared with the game's stream. */
bool ogc_asnd_up(void);
void ogc_asnd_down(void);

const wave_out *wave_chip_open(void)
{
    if (!ogc_asnd_up())
        return NULL;
    num_samples = 0;
    for (int i = 0; i < VOICES; i++)
        playing[i] = -1;
    return &out;
}

void wave_chip_close(void)
{
    for (int i = 0; i < VOICES; i++)
        ogc_stop(i);
    for (int i = 0; i < num_samples; i++) {
        free(samples[i].head);
        free(samples[i].loop);
    }
    num_samples = 0;
    ogc_asnd_down();
}
