/* The Wii's (and GameCube's) part of audio_mixed.h: a voice of ASND, two buffers in turn, filled by a
   thread that the voice's callback wakes (the mixer takes locks, which an interrupt can't). The other
   voices are the music's, where it plays on them (wave_ogc.c). */

#include <asndlib.h>
#include <gccore.h>
#include <ogc/semaphore.h>
#include <stdlib.h>
#include <string.h>

#include "audio_mixed.h"

#define OUT_FRAMES 1024
#define OUT_BYTES  (OUT_FRAMES * 4)
#define STREAM     0 /* the voice */

static int users; /* of ASND: the stream and the music */

bool ogc_asnd_up(void)
{
    if (!users++) {
        AUDIO_Init(NULL);
        ASND_Init();
        ASND_Pause(0);
    }
    return true;
}

void ogc_asnd_down(void)
{
    if (!--users)
        ASND_End();
}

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

/* The voice has room for a buffer behind the one it plays: the one filled last time round. */
static void wants_more(s32 voice)
{
    if (ASND_AddVoice(voice, out_mem[playing ^ 1], OUT_BYTES) == SND_OK) {
        playing ^= 1;
        LWP_SemPost(wanted);
    }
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
        DCFlushRange(out, OUT_BYTES);
    }
    return NULL;
}

bool audio_out_start(void (*fn)(int16_t *stereo, int frames))
{
    render = fn;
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
    ogc_asnd_up();
    ASND_SetVoice(STREAM, VOICE_STEREO_16BIT, SW_OUT_RATE, 0, out_mem[0], OUT_BYTES, MAX_VOLUME, MAX_VOLUME,
                  wants_more);
    return true;
}

void audio_out_stop(void)
{
    ASND_StopVoice(STREAM);
    ogc_asnd_down();
    running = false;
    LWP_SemPost(wanted);
    LWP_JoinThread(thread, NULL);
    LWP_SemDestroy(wanted);
}
