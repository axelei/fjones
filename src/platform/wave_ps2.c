/*
 * The PlayStation 2's sound chip for the music (mus_wave.h): voices of the SPU2's second core, which SDL's
 * audio (audsrv) leaves alone, as it only streams into it. The chip belongs to the I/O processor: a module of
 * ours there (ps2iop/fjspu.c) makes libsd's calls for us (libsd is SDL's to load), the writes in batches.
 *
 * The samples go to sound memory as ADPCM (vag.h). Every one ends in a loop, a silent one if it has none of
 * its own, so a voice is never stopped: it is turned down, and the next note keys it on again.
 */

#include <iopheap.h>
#include <kernel.h>
#include <libsd.h>
#include <loadfile.h>
#include <malloc.h>
#include <sbv_patches.h>
#include <SDL3/SDL.h>
#include <sifdma.h>
#include <sifrpc.h>
#include <string.h>

#include "mus_wave.h"
#include "ps2iop/fjspu.h"
#include "vag.h"

extern unsigned char fjspu_irx[];
extern unsigned int size_fjspu_irx;

#define VOICES    24
#define CORE      1
#define SAMPLES   128
#define SPU_BASE  0x5010   /* below: the chip's own buffers */
#define SPU_TOP   0x1D0000 /* above: left for effects */
#define VOLUME    0x3FFF

static SifRpcClientData_t spu;
static bool loaded;
static fjspu_write batch[FJSPU_WRITES] __attribute__((aligned(64)));
static uint32_t request[16] __attribute__((aligned(64)));
static uint32_t answer[16] __attribute__((aligned(64)));
static int batched;
static uint32_t address[SAMPLES];
static int num_samples;
static uint32_t spu_free;

static void flush(void)
{
    if (!batched)
        return;
    sceSifCallRpc(&spu, FJSPU_BATCH, 0, batch, batched * (int)sizeof *batch, answer, 4, NULL, NULL);
    batched = 0;
}

static void put(int what, int entry, uint32_t value)
{
    if (batched == FJSPU_WRITES)
        flush();
    batch[batched++] = (fjspu_write){ (unsigned short)what, (unsigned short)entry, value };
}

static int call(int function, uint32_t a, uint32_t b, uint32_t c)
{
    flush();
    request[0] = a;
    request[1] = b;
    request[2] = c;
    if (sceSifCallRpc(&spu, function, 0, request, 16, answer, 4, NULL, NULL) < 0)
        return -1;
    return (int)answer[0];
}

/* To sound memory, by way of the I/O processor's. */
static bool upload(uint8_t *data, uint32_t size, uint32_t to)
{
    void *iop = SifAllocIopHeap((int)size);
    if (!iop)
        return false;
    SifDmaTransfer_t dma = { .src = data, .dest = iop, .size = (int)size, .attr = 0 };
    FlushCache(0);
    int id;
    while (!(id = SifSetDma(&dma, 1)))
        ;
    while (SifDmaStat(id) >= 0)
        ;
    const bool ok = call(FJSPU_UPLOAD, (uint32_t)iop, to, size) >= 0;
    SifFreeIopHeap(iop);
    return ok;
}

static int ps2_sample(const int16_t *pcm, uint32_t len, uint32_t loop_start, bool loop, uint32_t *speed)
{
    uint32_t size;
    uint8_t *vag = num_samples < SAMPLES ? vag_encode(pcm, len, loop_start, loop, &size, speed) : NULL;
    if (!vag)
        return -1;
    const uint32_t padded = (size + 63) & ~63u; /* a DMA's unit */
    uint8_t *data = memalign(64, padded);
    bool ok = data && spu_free + padded <= SPU_TOP;
    if (ok) {
        memset(data, 0, padded);
        memcpy(data, vag, size);
        ok = upload(data, padded, spu_free);
    }
    free(data);
    free(vag);
    if (!ok)
        return -1;
    address[num_samples] = spu_free;
    spu_free += padded;
    return num_samples++;
}

static void ps2_level(int voice, int gain, int pan)
{
    const int v = gain * VOLUME / WAVE_GAIN_MAX;
    put(FJSPU_PARAM, SD_VOICE(CORE, voice) | SD_VPARAM_VOLL, (uint32_t)(pan <= 64 ? v : v * (127 - pan) / 63));
    put(FJSPU_PARAM, SD_VOICE(CORE, voice) | SD_VPARAM_VOLR, (uint32_t)(pan >= 64 ? v : v * pan / 64));
}

static void ps2_rate(int voice, uint32_t rate)
{
    uint32_t pitch = (uint32_t)(((uint64_t)rate * 4096 + 24000) / 48000);
    put(FJSPU_PARAM, SD_VOICE(CORE, voice) | SD_VPARAM_PITCH, pitch > 0x3FFF ? 0x3FFF : pitch);
}

static void ps2_start(int voice, int sample, uint32_t rate, int gain, int pan)
{
    ps2_level(voice, gain, pan);
    ps2_rate(voice, rate);
    put(FJSPU_ADDR, SD_VOICE(CORE, voice) | SD_VADDR_SSA, address[sample]);
    put(FJSPU_SWITCH, CORE | SD_SWITCH_KON, 1u << voice);
}

static void ps2_stop(int voice)
{
    ps2_level(voice, 0, 64);
}

static const wave_out out = { VOICES, ps2_sample, ps2_start, ps2_level, ps2_rate, ps2_stop, flush };

static bool load_module(void)
{
    if (loaded)
        return true;
    /* SDL's audio brings libsd, which the module needs, and starts the chip. */
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO))
        return false;
    SifInitRpc(0);
    SifInitIopHeap();
    SifLoadFileInit();
    sbv_patch_enable_lmb();
    int result = 0;
    if (SifExecModuleBuffer(fjspu_irx, size_fjspu_irx, 0, NULL, &result) < 0 || result == 1 /* not resident */)
        return false;
    for (int tries = 0; tries < 100; tries++) {
        if (sceSifBindRpc(&spu, FJSPU_SERVER, 0) < 0)
            return false;
        if (spu.server)
            return loaded = true;
        for (volatile int i = 0; i < 100000; i++)
            ;
    }
    return false;
}

const wave_out *wave_chip_open(void)
{
    if (!load_module())
        return NULL;
    num_samples = 0;
    spu_free = SPU_BASE;
    batched = 0;
    for (int i = 0; i < VOICES; i++) {
        ps2_level(i, 0, 64);
        /* The envelopes are the player's: the chip's goes straight to the top and stays. (The slowest decay:
           the fastest takes a step, to half, before it sees that the sustain level is the top.) */
        put(FJSPU_PARAM, SD_VOICE(CORE, i) | SD_VPARAM_ADSR1, 0x00FF);
        put(FJSPU_PARAM, SD_VOICE(CORE, i) | SD_VPARAM_ADSR2, 0x1FC0);
    }
    put(FJSPU_SWITCH, CORE | SD_SWITCH_VMIXL, 0xFFFFFF);
    put(FJSPU_SWITCH, CORE | SD_SWITCH_VMIXR, 0xFFFFFF);
    put(FJSPU_PARAM, CORE | SD_PARAM_MVOLL, VOLUME);
    put(FJSPU_PARAM, CORE | SD_PARAM_MVOLR, VOLUME);
    flush();
    return &out;
}

void wave_chip_close(void)
{
    for (int i = 0; i < VOICES; i++)
        ps2_stop(i);
    put(FJSPU_SWITCH, CORE | SD_SWITCH_KOFF, 0xFFFFFF);
    flush();
}
