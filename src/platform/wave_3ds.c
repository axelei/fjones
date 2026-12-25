/*
 * The 3DS's sound processor for the music (mus_wave.h): channels of libctru's ndsp, which mixes on the DSP
 * (channel 0 is SDL's, for the game's sounds). A looped sample is two buffers in the channel's queue: the
 * part before the loop, then the loop itself, which ndsp repeats until the queue is cleared.
 */

/* (Not <3ds.h>, whose key names are the game's too.) */
#include <3ds/types.h>
#include <3ds/result.h>
#include <3ds/svc.h>
#include <3ds/allocator/linear.h>
#include <3ds/ndsp/ndsp.h>
#include <3ds/ndsp/channel.h>
#include <3ds/services/dsp.h>
#include <string.h>

#include "mus_wave.h"

#define VOICES  23
#define FIRST   1 /* channel */
#define SAMPLES 128

static struct {
    int16_t *data; /* linear memory, as the DSP needs */
    uint32_t len, loop_start;
    bool loop;
} samples[SAMPLES];
static int num_samples;
static ndspWaveBuf queued[VOICES][2];

static int ctr_sample(const int16_t *pcm, uint32_t len, uint32_t loop_start, bool loop, uint32_t *speed)
{
    (void)speed;
    int16_t *data = num_samples < SAMPLES ? linearAlloc(len * 2) : NULL;
    if (!data)
        return -1;
    memcpy(data, pcm, len * 2);
    DSP_FlushDataCache(data, len * 2);
    samples[num_samples].data = data;
    samples[num_samples].len = len;
    samples[num_samples].loop_start = loop_start;
    samples[num_samples].loop = loop;
    return num_samples++;
}

static void ctr_level(int voice, int gain, int pan)
{
    const float v = (float)gain / WAVE_GAIN_MAX;
    float mix[12] = { 0 };
    mix[0] = pan <= 64 ? v : v * (float)(127 - pan) / 63.0f;
    mix[1] = pan >= 64 ? v : v * (float)pan / 64.0f;
    ndspChnSetMix(FIRST + voice, mix);
}

static void ctr_rate(int voice, uint32_t rate)
{
    ndspChnSetRate(FIRST + voice, (float)rate);
}

static void ctr_stop(int voice)
{
    ndspChnWaveBufClear(FIRST + voice);
}

static void add(int voice, int which, const int16_t *data, uint32_t len, bool loop)
{
    ndspWaveBuf *b = &queued[voice][which];
    memset(b, 0, sizeof *b);
    b->data_vaddr = data;
    b->nsamples = len;
    b->looping = loop;
    ndspChnWaveBufAdd(FIRST + voice, b);
}

static void ctr_start(int voice, int sample, uint32_t rate, int gain, int pan)
{
    const int16_t *data = samples[sample].data;
    const uint32_t len = samples[sample].len, at = samples[sample].loop_start;
    ctr_stop(voice);
    ctr_rate(voice, rate);
    ctr_level(voice, gain, pan);
    if (!samples[sample].loop) {
        add(voice, 0, data, len, false);
        return;
    }
    if (at)
        add(voice, 0, data, at, false);
    add(voice, 1, data + at, len - at, true);
}

static const wave_out out = { VOICES, ctr_sample, ctr_start, ctr_level, ctr_rate, ctr_stop, NULL };

const wave_out *wave_chip_open(void)
{
    if (R_FAILED(ndspInit())) /* (counted: SDL's audio has it up too) */
        return NULL;
    num_samples = 0;
    for (int i = 0; i < VOICES; i++) {
        ndspChnReset(FIRST + i);
        ndspChnSetFormat(FIRST + i, NDSP_FORMAT_MONO_PCM16);
        ndspChnSetInterp(FIRST + i, NDSP_INTERP_LINEAR);
    }
    return &out;
}

void wave_chip_close(void)
{
    for (int i = 0; i < VOICES; i++)
        ctr_stop(i);
    svcSleepThread(20 * 1000 * 1000); /* the DSP lets go of the samples at its next frame */
    for (int i = 0; i < num_samples; i++)
        linearFree(samples[i].data);
    num_samples = 0;
    ndspExit();
}
