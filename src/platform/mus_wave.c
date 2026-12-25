/*
 * The music's clock for the consoles' sound chips (mus_wave.h): a thread that moves the song and the
 * envelopes on a few milliseconds at a time. It does very little: the chip makes the sound.
 */

#include "mus_wave.h"

#include "music.h"
#include "pak.h"
#include "platform.h"

#if defined(FJ_PLATFORM_DC)
#include <kos/mutex.h>
#include <kos/thread.h>
#elif defined(GEKKO)
#include <gccore.h>
#include <ogc/lwp.h>
#include <ogc/mutex.h>
#else
#include <SDL3/SDL.h>
#if defined(__PS2__)
#include <kernel.h>
#elif defined(__3DS__)
#include <3ds/types.h> /* not <3ds.h>: its key names are the game's too */
#include <3ds/svc.h>
#elif defined(__PSP__)
#include <pspthreadman.h>
#endif
#endif

#define NAP_MS 4

static volatile bool running;

#if defined(FJ_PLATFORM_DC)
static mutex_t lock = MUTEX_INITIALIZER;
static kthread_t *thread;

void mus_wave_lock(void) { mutex_lock(&lock); }
void mus_wave_unlock(void) { mutex_unlock(&lock); }
static void nap(void) { thd_sleep(NAP_MS); }
#elif defined(GEKKO)
static mutex_t lock = LWP_MUTEX_NULL;
static lwp_t thread = LWP_THREAD_NULL;

void mus_wave_lock(void) { LWP_MutexLock(lock); }
void mus_wave_unlock(void) { LWP_MutexUnlock(lock); }
static void nap(void) { plat_sleep_ms(NAP_MS); }
#else
static SDL_Mutex *lock;
static SDL_Thread *thread;

void mus_wave_lock(void) { SDL_LockMutex(lock); }
void mus_wave_unlock(void) { SDL_UnlockMutex(lock); }
static void nap(void) { SDL_Delay(NAP_MS); }
#endif

static void keep_time(void)
{
    uint32_t last = plat_ticks_ms();
    while (running) {
        nap();
        const uint32_t now = plat_ticks_ms();
        uint32_t ms = now - last;
        last = now;
        if (ms > 100) /* (held up, as by a loading: not to play it all at once) */
            ms = 100;
        mus_wave_lock();
        music_advance(ms * 1000);
        wave_synth_advance(ms * 1000);
        mus_wave_unlock();
    }
}

/* Above the game's own thread, so that drawing does not delay the notes. */
#if defined(FJ_PLATFORM_DC)
static void *body(void *arg)
{
    (void)arg;
    keep_time();
    return NULL;
}

static bool start_thread(void)
{
    thread = thd_create(false, body, NULL);
    if (thread)
        thd_set_prio(thread, PRIO_DEFAULT - 1);
    return thread != NULL;
}

static void join_thread(void)
{
    thd_join(thread, NULL);
}
#elif defined(GEKKO)
static void *body(void *arg)
{
    (void)arg;
    keep_time();
    return NULL;
}

static bool start_thread(void)
{
    if (lock == LWP_MUTEX_NULL && LWP_MutexInit(&lock, false) != 0)
        return false;
    return LWP_CreateThread(&thread, body, NULL, NULL, 16 * 1024, 80) == 0;
}

static void join_thread(void)
{
    LWP_JoinThread(thread, NULL);
    thread = LWP_THREAD_NULL;
}
#else
static int SDLCALL body(void *arg)
{
    (void)arg;
#if defined(__PS2__)
    ChangeThreadPriority(GetThreadId(), 48);
#elif defined(__3DS__)
    svcSetThreadPriority(CUR_THREAD_HANDLE, 0x2F);
#elif defined(__PSP__)
    sceKernelChangeThreadPriority(0, 0x12);
#endif
    keep_time();
    return 0;
}

static bool start_thread(void)
{
    if (!lock && !(lock = SDL_CreateMutex()))
        return false;
    thread = SDL_CreateThread(body, "music", NULL);
    return thread != NULL;
}

static void join_thread(void)
{
    SDL_WaitThread(thread, NULL);
    thread = NULL;
}
#endif

bool mus_wave_available(void)
{
    return pak_find("music/awe32.bnk") >= 0;
}

bool mus_wave_open(void)
{
    const wave_out *chip = wave_chip_open();
    if (!chip)
        return false;
    running = true;
    if (!wave_synth_load(chip) || !start_thread()) {
        running = false;
        wave_synth_unload();
        wave_chip_close();
        return false;
    }
    return true;
}

void mus_wave_close(void)
{
    running = false;
    join_thread();
    wave_synth_unload();
    wave_chip_close();
}

void mus_wave_send(uint8_t status, uint8_t d1, uint8_t d2)
{
    wave_synth_send(status, d1, d2);
}
