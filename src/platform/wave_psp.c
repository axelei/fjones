/*
 * The PSP's voice mixer for the music (mus_wave.h): sceSasCore, the library games used for their sounds, which
 * mixes on the Media Engine. A thread here asks it for a grain of audio at a time and plays that on a channel
 * of its own, beside SDL's.
 */

#include <malloc.h>
#include <pspaudio.h>
#include <pspkernel.h>
#include <pspsascore.h>
#include <psputility.h>
#include <stdlib.h>
#include <string.h>

#include "mus_wave.h"

#define VOICES  24
#define SAMPLES 128
#define GRAIN   256 /* 5.8 ms */

static SceSasCore core __attribute__((aligned(64)));
static int16_t mixed[2][GRAIN * 4] __attribute__((aligned(64)));
static struct {
    int16_t *pcm;
    int len, loop_start; /* -1: it does not loop */
} samples[SAMPLES];
static int num_samples;
static SceUID lock = -1, thread = -1;
static int channel = -1;
static volatile bool running;

static void take(void) { sceKernelWaitSema(lock, 1, NULL); }
static void give(void) { sceKernelSignalSema(lock, 1); }

static int mix(SceSize size, void *arg)
{
    (void)size;
    (void)arg;
    for (int which = 0; running; which ^= 1) {
        take();
        const int ok = __sceSasCore(&core, mixed[which]);
        give();
        if (ok < 0)
            memset(mixed[which], 0, sizeof mixed[which]);
        sceAudioOutputPannedBlocking(channel, PSP_AUDIO_VOLUME_MAX, PSP_AUDIO_VOLUME_MAX, mixed[which]);
    }
    return 0;
}

static int psp_sample(const int16_t *pcm, uint32_t len, uint32_t loop_start, bool loop, uint32_t *speed)
{
    (void)speed;
    int16_t *data = num_samples < SAMPLES ? memalign(64, (len * 2 + 63) & ~63u) : NULL;
    if (!data)
        return -1;
    memcpy(data, pcm, len * 2);
    sceKernelDcacheWritebackRange(data, len * 2);
    samples[num_samples].pcm = data;
    samples[num_samples].len = (int)len;
    samples[num_samples].loop_start = loop ? (int)loop_start : -1;
    return num_samples++;
}

static void volume(int voice, int gain, int pan)
{
    const int v = gain * PSP_SAS_VOLUME_MAX / WAVE_GAIN_MAX;
    __sceSasSetVolume(&core, voice, pan <= 64 ? v : v * (127 - pan) / 63, pan >= 64 ? v : v * pan / 64, 0, 0);
}

static void pitch(int voice, uint32_t rate)
{
    const uint32_t p = (uint32_t)(((uint64_t)rate * PSP_SAS_PITCH_BASE + PSP_SAS_SAMPLE_RATE / 2) / PSP_SAS_SAMPLE_RATE);
    __sceSasSetPitch(&core, voice, p < PSP_SAS_PITCH_MIN ? PSP_SAS_PITCH_MIN : p > PSP_SAS_PITCH_MAX ? PSP_SAS_PITCH_MAX : (int)p);
}

static void psp_level(int voice, int gain, int pan)
{
    take();
    volume(voice, gain, pan);
    give();
}

static void psp_rate(int voice, uint32_t rate)
{
    take();
    pitch(voice, rate);
    give();
}

static void psp_stop(int voice)
{
    take();
    __sceSasSetKeyOff(&core, voice);
    give();
}

static void psp_start(int voice, int sample, uint32_t rate, int gain, int pan)
{
    take();
    __sceSasSetKeyOff(&core, voice);
    __sceSasSetVoicePCM(&core, voice, samples[sample].pcm, samples[sample].len, samples[sample].loop_start);
    pitch(voice, rate);
    volume(voice, gain, pan);
    __sceSasSetKeyOn(&core, voice);
    give();
}

static const wave_out out = { VOICES, psp_sample, psp_start, psp_level, psp_rate, psp_stop, NULL };

/* A module of the system's software, unless it is loaded already. */
static bool load(int module)
{
    const int r = sceUtilityLoadModule(module);
    return r >= 0 || (unsigned)r == 0x80111102u;
}

void wave_chip_close(void)
{
    running = false;
    if (thread >= 0) {
        sceKernelWaitThreadEnd(thread, NULL);
        sceKernelDeleteThread(thread);
        thread = -1;
    }
    if (channel >= 0) {
        sceAudioChRelease(channel);
        channel = -1;
    }
    if (lock >= 0) {
        sceKernelDeleteSema(lock);
        lock = -1;
    }
    for (int i = 0; i < num_samples; i++)
        free(samples[i].pcm);
    num_samples = 0;
}

const wave_out *wave_chip_open(void)
{
    if (!load(PSP_MODULE_AV_AVCODEC) || !load(PSP_MODULE_AV_SASCORE) ||
        __sceSasInit(&core, GRAIN, VOICES, PSP_SAS_OUTPUTMODE_STEREO, PSP_SAS_SAMPLE_RATE) < 0)
        return NULL;
    /* The envelopes are the player's: the chip's goes straight to the top and stays. */
    for (int i = 0; i < VOICES; i++) {
        __sceSasSetADSRmode(&core, i, PSP_SAS_ADSR_EVERYTHING, PSP_SAS_ADSR_CURVE_MODE_LINEAR_INCREASE,
                            PSP_SAS_ADSR_CURVE_MODE_LINEAR_DECREASE, PSP_SAS_ADSR_CURVE_MODE_LINEAR_INCREASE,
                            PSP_SAS_ADSR_CURVE_MODE_DIRECT);
        __sceSasSetADSR(&core, i, PSP_SAS_ADSR_EVERYTHING, PSP_SAS_ENVELOPE_HEIGHT_MAX, 0, 0, 0);
        __sceSasSetSL(&core, i, PSP_SAS_ENVELOPE_HEIGHT_MAX);
    }
    memset(mixed, 0, sizeof mixed);
    sceKernelDcacheWritebackInvalidateRange(mixed, sizeof mixed);
    lock = sceKernelCreateSema("fj_sas", 0, 1, 1, NULL);
    channel = sceAudioChReserve(PSP_AUDIO_NEXT_CHANNEL, GRAIN, PSP_AUDIO_FORMAT_STEREO);
    running = true;
    if (lock >= 0 && channel >= 0) {
        thread = sceKernelCreateThread("fj_sas", mix, 0x11, 0x2000, PSP_THREAD_ATTR_USER, NULL);
        if (thread >= 0 && sceKernelStartThread(thread, 0, NULL) >= 0)
            return &out;
    }
    wave_chip_close();
    return NULL;
}
