/*
 * The Dreamcast's sound chip for the music (mus_wave.h): voices of the AICA, which its own processor
 * drives as KallistiOS tells it to, with the samples in the chip's memory.
 */

#include <dc/sound/aica_comm.h>
#include <dc/sound/sfxmgr.h>
#include <dc/sound/sound.h>
#include <dc/spu.h>
#include <string.h>

#include "mus_wave.h"

#define VOICES  24
#define SAMPLES 128

static struct {
    uint32_t at, len, loop_start;
    bool loop;
} samples[SAMPLES];
static int num_samples;
static int channel[VOICES], num_channels;

static void send(int voice, uint32_t what, uint32_t rate, int gain, int pan, int sample)
{
    AICA_CMDSTR_CHANNEL(packet, cmd, chan);
    memset(packet, 0, sizeof packet);
    cmd->cmd = AICA_CMD_CHAN;
    cmd->size = AICA_CMDSTR_CHANNEL_SIZE;
    cmd->cmd_id = (uint32_t)channel[voice];
    chan->cmd = what;
    chan->freq = rate;
    /* The driver takes a volume as an amplitude, and 128 as the middle. */
    chan->vol = (uint32_t)(gain * 255 / WAVE_GAIN_MAX);
    chan->pan = (uint32_t)(pan >= 127 ? 255 : pan * 2);
    if (sample >= 0) {
        chan->base = samples[sample].at;
        chan->type = AICA_SM_16BIT;
        chan->length = samples[sample].len;
        chan->loop = samples[sample].loop;
        chan->loopstart = samples[sample].loop_start;
        chan->loopend = samples[sample].len;
    }
    snd_sh4_to_aica(packet, cmd->size);
}

static int dc_sample(const int16_t *pcm, uint32_t len, uint32_t loop_start, bool loop, uint32_t *speed)
{
    (void)speed;
    if (num_samples == SAMPLES || len > 65534)
        return -1;
    const uint32_t bytes = (len * 2 + 31) & ~31u;
    const uint32_t at = snd_mem_malloc(bytes);
    if (!at)
        return -1;
    static int16_t aligned[2048] __attribute__((aligned(32)));
    for (uint32_t done = 0; done < len; done += 2048) {
        const uint32_t n = len - done < 2048 ? len - done : 2048;
        memset(aligned, 0, sizeof aligned);
        memcpy(aligned, pcm + done, n * 2);
        spu_memload(at + done * 2, aligned, (n * 2 + 3) & ~3u);
    }
    samples[num_samples].at = at;
    samples[num_samples].len = len;
    samples[num_samples].loop_start = loop_start;
    samples[num_samples].loop = loop;
    return num_samples++;
}

static void dc_start(int voice, int sample, uint32_t rate, int gain, int pan)
{
    send(voice, AICA_CH_CMD_START, rate, gain, pan, sample);
}

static void dc_level(int voice, int gain, int pan)
{
    send(voice, AICA_CH_CMD_UPDATE | AICA_CH_UPDATE_SET_VOL | AICA_CH_UPDATE_SET_PAN, 0, gain, pan, -1);
}

static void dc_rate(int voice, uint32_t rate)
{
    send(voice, AICA_CH_CMD_UPDATE | AICA_CH_UPDATE_SET_FREQ, rate, 0, 64, -1);
}

static void dc_stop(int voice)
{
    send(voice, AICA_CH_CMD_STOP, 0, 0, 64, -1);
}

static wave_out out = { 0, dc_sample, dc_start, dc_level, dc_rate, dc_stop, NULL };

const wave_out *wave_chip_open(void)
{
    if (snd_init() < 0)
        return NULL;
    num_samples = 0;
    for (num_channels = 0; num_channels < VOICES; num_channels++) {
        channel[num_channels] = snd_sfx_chn_alloc();
        if (channel[num_channels] < 0)
            break;
    }
    out.voices = num_channels;
    return num_channels ? &out : NULL;
}

void wave_chip_close(void)
{
    for (int i = 0; i < num_channels; i++) {
        dc_stop(i);
        snd_sfx_chn_free(channel[i]);
    }
    num_channels = 0;
    for (int i = 0; i < num_samples; i++)
        snd_mem_free(samples[i].at);
    num_samples = 0;
}
