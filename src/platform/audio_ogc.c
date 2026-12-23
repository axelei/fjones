/* The Wii's (and GameCube's) part of audio_mixed.h: the audio DMA, two buffers in turn, filled by a
   thread that the DMA's interrupt wakes (the mixer takes locks, which an interrupt can't). */

#include <gccore.h>
#include <ogc/semaphore.h>
#include <stdlib.h>
#include <string.h>

#include "audio_mixed.h"

#define OUT_FRAMES 1024
#define OUT_BYTES  (OUT_FRAMES * 4)

static void (*render)(int16_t *stereo, int frames);
static int16_t out_mem[2][OUT_FRAMES * 2] __attribute__((aligned(32)));
static int playing;
static lwp_t thread;
static sem_t wanted;
static volatile bool running;

void *audio_out_new_lock(void)
{
    mutex_t *m = malloc(sizeof *m);
    if (m && LWP_MutexInit(m, false) != 0) {
        free(m);
        m = NULL;
    }
    return m;
}

void audio_out_lock(void *lock)
{
    LWP_MutexLock(*(mutex_t *)lock);
}

void audio_out_unlock(void *lock)
{
    LWP_MutexUnlock(*(mutex_t *)lock);
}

/* A buffer has started: the other one, filled last time round, goes in the queue behind it. */
static void dma_done(void)
{
    playing ^= 1;
    AUDIO_InitDMA((u32)out_mem[playing], OUT_BYTES);
    LWP_SemPost(wanted);
}

static void *audio_thread(void *arg)
{
    (void)arg;
    while (running) {
        LWP_SemWait(wanted);
        if (!running)
            break;
        int16_t *out = out_mem[playing ^ 1];
        render(out, OUT_FRAMES);
        for (int i = 0; i < OUT_FRAMES * 2; i += 2) { /* the hardware takes the right one first */
            int16_t l = out[i];
            out[i] = out[i + 1];
            out[i + 1] = l;
        }
        DCFlushRange(out, OUT_BYTES);
    }
    return NULL;
}

bool audio_out_start(void (*fn)(int16_t *stereo, int frames))
{
    render = fn;
    AUDIO_Init(NULL);
    AUDIO_SetDSPSampleRate(AI_SAMPLERATE_48KHZ);
    memset(out_mem, 0, sizeof out_mem);
    DCFlushRange(out_mem, sizeof out_mem);
    playing = 0;
    if (LWP_SemInit(&wanted, 0, 2) != 0)
        return false;
    running = true;
    if (LWP_CreateThread(&thread, audio_thread, NULL, NULL, 0x10000, 80) != 0) {
        running = false;
        LWP_SemDestroy(wanted);
        return false;
    }
    AUDIO_RegisterDMACallback(dma_done);
    AUDIO_InitDMA((u32)out_mem[0], OUT_BYTES);
    AUDIO_StartDMA();
    return true;
}

void audio_out_stop(void)
{
    AUDIO_StopDMA();
    AUDIO_RegisterDMACallback(NULL);
    running = false;
    LWP_SemPost(wanted);
    LWP_JoinThread(thread, NULL);
    LWP_SemDestroy(wanted);
}
