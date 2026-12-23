/* The PS4's part of audio_mixed.h: a thread that renders a buffer and hands it to the system's port, which
   holds it up until it wants the next. */

#include <orbis/AudioOut.h>
#include <orbis/UserService.h>
#include <orbis/libkernel.h>
#include <stdlib.h>

#include "audio_mixed.h"

#define OUT_FRAMES 256 /* the system takes this many at a time, or a multiple */

static void (*render)(int16_t *stereo, int frames);
static int16_t out_mem[2][OUT_FRAMES * 2];
static int32_t port;
static OrbisPthread thread;
static volatile bool running;

void *audio_out_new_lock(void)
{
    OrbisPthreadMutex *m = calloc(1, sizeof *m);
    if (m && scePthreadMutexInit(m, NULL, "fj_audio") != 0) {
        free(m);
        m = NULL;
    }
    return m;
}

void audio_out_lock(void *lock)
{
    scePthreadMutexLock(lock);
}

void audio_out_unlock(void *lock)
{
    scePthreadMutexUnlock(lock);
}

static void *audio_thread(void *arg)
{
    (void)arg;
    for (int i = 0; running; i ^= 1) { /* two buffers: the one handed over is read while the next is made */
        render(out_mem[i], OUT_FRAMES);
        sceAudioOutOutput(port, out_mem[i]);
    }
    sceAudioOutOutput(port, NULL); /* (until the last one is out) */
    return NULL;
}

bool audio_out_start(void (*fn)(int16_t *stereo, int frames))
{
    render = fn;
    sceAudioOutInit(); /* (an error the second time round, which is fine) */
    port = sceAudioOutOpen(ORBIS_USER_SERVICE_USER_ID_SYSTEM, ORBIS_AUDIO_OUT_PORT_TYPE_MAIN, 0, OUT_FRAMES,
                           SW_OUT_RATE, ORBIS_AUDIO_OUT_PARAM_FORMAT_S16_STEREO);
    if (port < 0)
        return false;
    running = true;
    if (scePthreadCreate(&thread, NULL, audio_thread, NULL, "fj_audio") != 0) {
        running = false;
        sceAudioOutClose(port);
        return false;
    }
    return true;
}

void audio_out_stop(void)
{
    running = false;
    scePthreadJoin(thread, NULL);
    sceAudioOutClose(port);
}
