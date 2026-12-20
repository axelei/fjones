#include "audio_switch.h"

#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>

#define OUT_RATE   48000
#define OUT_FRAMES 1024            /* one buffer: 4096 bytes, as the audio service wants */
#define NUM_BUFS   3
#define MAX_SOURCES 2
#define SRC_FRAMES 512

struct sw_source {
    bool used;
    sw_fill_fn fill;
    int rate;
    Mutex lock;
    int16_t buf[SRC_FRAMES * 2];
    int have, pos;            /* frames made / the one being passed */
    uint32_t frac;            /* 16.16: how far between pos and pos + 1 */
    int16_t prev[2];
};

static sw_source_t sources[MAX_SOURCES];
static Mutex list_lock;
static bool list_lock_made;
static Thread thread;
static volatile bool running, inited;
static AudioOutBuffer out_bufs[NUM_BUFS];
static int16_t *out_mem[NUM_BUFS];

bool sw_audio_usable(void)
{
    return true;
}

/* One frame of the source at the output rate (linear between its frames). */
static void next_frame(sw_source_t *s, int *l, int *r)
{
    uint32_t step = (uint32_t)(((uint64_t)s->rate << 16) / OUT_RATE);
    if (s->pos >= s->have) { /* the next block */
        mutexLock(&s->lock);
        s->fill(s->buf, SRC_FRAMES);
        mutexUnlock(&s->lock);
        s->have = SRC_FRAMES;
        s->pos = 0;
    }
    int nl = s->buf[s->pos * 2], nr = s->buf[s->pos * 2 + 1];
    *l = s->prev[0] + (int)(((int64_t)(nl - s->prev[0]) * (int64_t)s->frac) >> 16);
    *r = s->prev[1] + (int)(((int64_t)(nr - s->prev[1]) * (int64_t)s->frac) >> 16);
    s->frac += step;
    while (s->frac >= 0x10000) {
        s->frac -= 0x10000;
        s->prev[0] = (int16_t)nl;
        s->prev[1] = (int16_t)nr;
        s->pos++;
        if (s->pos >= s->have)
            break; /* (the rest of this step is taken from the next block) */
    }
}

static void render(int16_t *out)
{
    mutexLock(&list_lock);
    for (int i = 0; i < OUT_FRAMES; i++) {
        int l = 0, r = 0;
        for (int k = 0; k < MAX_SOURCES; k++) {
            if (!sources[k].used)
                continue;
            int a, b;
            next_frame(&sources[k], &a, &b);
            l += a;
            r += b;
        }
        out[i * 2] = (int16_t)(l > 32767 ? 32767 : l < -32768 ? -32768 : l);
        out[i * 2 + 1] = (int16_t)(r > 32767 ? 32767 : r < -32768 ? -32768 : r);
    }
    mutexUnlock(&list_lock);
}

static void audio_thread(void *arg)
{
    (void)arg;
    while (running) {
        AudioOutBuffer *released = NULL;
        u32 count = 0;
        audoutWaitPlayFinish(&released, &count, 100000000ULL);
        while (running && released) {
            render((int16_t *)released->buffer);
            audoutAppendAudioOutBuffer(released);
            released = released->next;
        }
    }
}

static bool start(void)
{
    if (!list_lock_made) {
        mutexInit(&list_lock);
        list_lock_made = true;
    }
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
    inited = true;
    return true;
}

static void stop(void)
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
    inited = false;
}

sw_source_t *sw_audio_add(sw_fill_fn fill, int rate)
{
    if (!inited && !start())
        return NULL;
    mutexLock(&list_lock);
    sw_source_t *s = NULL;
    for (int k = 0; k < MAX_SOURCES && !s; k++)
        if (!sources[k].used)
            s = &sources[k];
    if (s) {
        memset(s, 0, sizeof *s);
        mutexInit(&s->lock);
        s->fill = fill;
        s->rate = rate;
        s->used = true;
    }
    mutexUnlock(&list_lock);
    return s;
}

void sw_audio_remove(sw_source_t *s)
{
    if (!s)
        return;
    mutexLock(&list_lock);
    s->used = false;
    bool any = false;
    for (int k = 0; k < MAX_SOURCES; k++)
        any |= sources[k].used;
    mutexUnlock(&list_lock);
    if (!any && inited)
        stop();
}

void sw_audio_lock(sw_source_t *s)
{
    mutexLock(&s->lock);
}

void sw_audio_unlock(sw_source_t *s)
{
    mutexUnlock(&s->lock);
}
