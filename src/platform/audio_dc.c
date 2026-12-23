/* The Dreamcast's part of audio_mixed.h: a stream of the sound chip's, fed by a thread that asks it now and
   then whether it wants more. */

#include <dc/sound/stream.h>
#include <kos/mutex.h>
#include <kos/thread.h>
#include <stdlib.h>

#include "audio_mixed.h"

#define RING_BYTES 8192 /* a channel's share of the chip's memory: some 40 ms */
#define OUT_FRAMES 256  /* rendered at a time */

static void (*render)(int16_t *stereo, int frames);
static int16_t out_mem[RING_BYTES] __attribute__((aligned(32))); /* (the most the stream asks for, and more) */
static snd_stream_hnd_t stream = SND_STREAM_INVALID;
static kthread_t *thread;
static volatile bool running;

void *audio_out_new_lock(void)
{
    mutex_t *m = malloc(sizeof *m);
    if (m && mutex_init(m, MUTEX_TYPE_NORMAL) != 0) {
        free(m);
        m = NULL;
    }
    return m;
}

void audio_out_lock(void *lock)
{
    mutex_lock(lock);
}

void audio_out_unlock(void *lock)
{
    mutex_unlock(lock);
}

/* The stream's asking, in bytes of 16-bit stereo. */
static void *more(snd_stream_hnd_t hnd, int wanted, int *given)
{
    (void)hnd;
    if (wanted > (int)sizeof out_mem)
        wanted = (int)sizeof out_mem;
    int frames = wanted / 4;
    for (int at = 0; at < frames; at += OUT_FRAMES)
        render(out_mem + at * 2, frames - at < OUT_FRAMES ? frames - at : OUT_FRAMES);
    *given = frames * 4;
    return out_mem;
}

static void *audio_thread(void *arg)
{
    (void)arg;
    while (running) {
        snd_stream_poll(stream);
        thd_sleep(5);
    }
    return NULL;
}

bool audio_out_start(void (*fn)(int16_t *stereo, int frames))
{
    render = fn;
    if (snd_stream_init() < 0)
        return false;
    stream = snd_stream_alloc(more, RING_BYTES);
    if (stream == SND_STREAM_INVALID) {
        snd_stream_shutdown();
        return false;
    }
    snd_stream_start(stream, SW_OUT_RATE, 1);
    running = true;
    thread = thd_create(false, audio_thread, NULL);
    if (!thread) {
        running = false;
        audio_out_stop();
        return false;
    }
    return true;
}

void audio_out_stop(void)
{
    running = false;
    if (thread)
        thd_join(thread, NULL);
    thread = NULL;
    snd_stream_stop(stream);
    snd_stream_destroy(stream);
    snd_stream_shutdown();
}
