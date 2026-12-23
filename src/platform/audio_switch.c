/* The Switch's part of audio_mixed.h: libnx's audout, fed from a thread. */

#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>

#include "audio_mixed.h"

#define OUT_FRAMES 1024 /* one buffer: 4096 bytes, as the audio service wants */
#define NUM_BUFS   3

static void (*render)(int16_t *stereo, int frames);
static Thread thread;
static volatile bool running;
static AudioOutBuffer out_bufs[NUM_BUFS];
static int16_t *out_mem[NUM_BUFS];

void *audio_out_new_lock(void)
{
    Mutex *m = malloc(sizeof *m);
    if (m)
        mutexInit(m);
    return m;
}

void audio_out_lock(void *lock)
{
    mutexLock(lock);
}

void audio_out_unlock(void *lock)
{
    mutexUnlock(lock);
}

static void audio_thread(void *arg)
{
    (void)arg;
    while (running) {
        AudioOutBuffer *released = NULL;
        u32 count = 0;
        audoutWaitPlayFinish(&released, &count, 100000000ULL);
        while (running && released) {
            render((int16_t *)released->buffer, OUT_FRAMES);
            audoutAppendAudioOutBuffer(released);
            released = released->next;
        }
    }
}

bool audio_out_start(void (*fn)(int16_t *stereo, int frames))
{
    render = fn;
    if (R_FAILED(audoutInitialize())) {
        fprintf(stderr, "audio: audoutInitialize failed\n");
        return false;
    }
    fprintf(stderr, "audio: started\n");
    if (R_FAILED(audoutStartAudioOut())) {
        audoutExit();
        return false;
    }
    for (int i = 0; i < NUM_BUFS; i++) {
        out_mem[i] = memalign(0x1000, OUT_FRAMES * 4);
        if (!out_mem[i])
            return false;
        memset(out_mem[i], 0, OUT_FRAMES * 4);
        memset(&out_bufs[i], 0, sizeof out_bufs[i]);
        out_bufs[i].buffer = out_mem[i];
        out_bufs[i].buffer_size = OUT_FRAMES * 4;
        out_bufs[i].data_size = OUT_FRAMES * 4;
        out_bufs[i].data_offset = 0;
        audoutAppendAudioOutBuffer(&out_bufs[i]);
    }
    running = true;
    if (R_FAILED(threadCreate(&thread, audio_thread, NULL, NULL, 0x10000, 0x2B, -2))) {
        running = false;
        return false;
    }
    threadStart(&thread);
    return true;
}

void audio_out_stop(void)
{
    running = false;
    threadWaitForExit(&thread);
    threadClose(&thread);
    audoutStopAudioOut();
    audoutExit();
    for (int i = 0; i < NUM_BUFS; i++) {
        free(out_mem[i]);
        out_mem[i] = NULL;
    }
}
