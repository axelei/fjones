/* The PS3's part of audio_mixed.h: a thread that fills the system's ring of blocks, the one after that which
   is being played. The system's samples are floating point, at 48 kHz. */

#include <audio/audio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mutex.h>
#include <sys/thread.h>
#include <unistd.h>

#include "audio_mixed.h"

#define BLOCKS 8

static void (*render)(int16_t *stereo, int frames);
static u32 port;
static audioPortConfig config;
static sys_ppu_thread_t thread;
static volatile bool running;

void *audio_out_new_lock(void)
{
    sys_mutex_t *m = malloc(sizeof *m);
    sys_mutex_attr_t attr;
    sysMutexAttrInitialize(attr);
    if (m && sysMutexCreate(m, &attr) != 0) {
        free(m);
        m = NULL;
    }
    return m;
}

void audio_out_lock(void *lock)
{
    sysMutexLock(*(sys_mutex_t *)lock, 0);
}

void audio_out_unlock(void *lock)
{
    sysMutexUnlock(*(sys_mutex_t *)lock);
}

static void audio_thread(void *arg)
{
    (void)arg;
    static int16_t pcm[AUDIO_BLOCK_SAMPLES * 2];
    const volatile u64 *playing = (const volatile u64 *)(u64)config.readIndex;
    float *ring = (float *)(u64)config.audioDataStart;
    u64 filled = ~(u64)0;
    while (running) {
        u64 next = (*playing + 1) % BLOCKS;
        if (next == filled) {
            usleep(1000);
            continue;
        }
        render(pcm, AUDIO_BLOCK_SAMPLES);
        float *out = ring + next * AUDIO_BLOCK_SAMPLES * 2;
        for (int i = 0; i < AUDIO_BLOCK_SAMPLES * 2; i++)
            out[i] = pcm[i] / 32768.0f;
        filled = next;
    }
    sysThreadExit(0);
}

bool audio_out_start(void (*fn)(int16_t *stereo, int frames))
{
    render = fn;
    if (audioInit() != 0)
        return false;
    audioPortParam params;
    memset(&params, 0, sizeof params);
    params.numChannels = AUDIO_PORT_2CH;
    params.numBlocks = AUDIO_BLOCK_8;
    params.level = 1.0f;
    if (audioPortOpen(&params, &port) != 0 || audioGetPortConfig(port, &config) != 0 || audioPortStart(port) != 0) {
        audioQuit();
        return false;
    }
    running = true;
    static char name[] = "fj_audio";
    if (sysThreadCreate(&thread, audio_thread, NULL, 500, 0x10000, THREAD_JOINABLE, name) != 0) {
        running = false;
        audio_out_stop();
        return false;
    }
    return true;
}

void audio_out_stop(void)
{
    if (running) {
        running = false;
        u64 result;
        sysThreadJoin(thread, &result);
    }
    audioPortStop(port);
    audioPortClose(port);
    audioQuit();
}
