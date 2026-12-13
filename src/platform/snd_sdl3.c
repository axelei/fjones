/*
 * Sound effects output with SDL3 (Windows, Linux, macOS): the game's own
 * mixer (sound.c) fills an SDL audio stream in 16-bit at the chosen rate,
 * mono or stereo; SDL converts that to whatever the system plays.
 */

#include <SDL3/SDL.h>

#include "platform.h"
#include "sound.h"

static SDL_AudioStream *stream;
static sound_format_t format;

#ifdef __3DS__
#include <3ds/types.h>
#include <3ds/ndsp/ndsp.h>
#include <3ds/services/apt.h>
#endif

bool sdl_audio_usable(void)
{
#ifdef __3DS__
    /* The DSP needs its firmware dumped to sdmc:/3ds/dspfirm.cdc. Without it
       SDL must not even try: its driver closes what never opened, and from
       then on the next open claims to work, gives silence and hangs when
       closed, on exit. */
    static int usable = -1;
    if (usable < 0) {
        usable = ndspInit() >= 0;
        if (usable)
            ndspExit();
        else
            SDL_Log("No sound: no DSP firmware (sdmc:/3ds/dspfirm.cdc)");
    }
    return usable;
#else
    return true;
#endif
}

static void SDLCALL callback(void *userdata, SDL_AudioStream *s, int additional, int total)
{
    (void)userdata;
    (void)total;
    int16_t buf[512 * 2];
    int frame_bytes = (format.stereo ? 2 : 1) * (int)sizeof buf[0];
    int frames = additional / frame_bytes;
    while (frames > 0) {
        int n = frames < 512 ? frames : 512;
        /* The stream's lock is held here: it is the sound lock. */
        sound_mix(buf, n, &format);
        SDL_PutAudioStreamData(s, buf, n * frame_bytes);
        frames -= n;
    }
}

void sdl_audio_opened(void)
{
#ifdef __3DS__
    /* On a New 3DS SDL runs its audio thread on the second core, and asks
       for 30% of it. The FM chip alone takes more than that: everything
       came out at half speed. 80% is the most an application may have. */
    APT_SetAppCpuTimeLimit(80);
#endif
}

int plat_sound_detect(plat_sound_caps_t *list, int max)
{
    if (max < 1 || !sdl_audio_usable() || !SDL_InitSubSystem(SDL_INIT_AUDIO))
        return 0;
    int count = 0;
    SDL_AudioDeviceID *devs = SDL_GetAudioPlaybackDevices(&count);
    SDL_free(devs);
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
    if (count <= 0)
        return 0;
    list->id = 1;
    list->name[0] = '\0'; /* no name: the options just say ON */
    list->max_rate_mono = 44100;
    list->max_rate_stereo = 44100;
    list->voices = 0;
    return 1;
}

bool plat_sound_open(int id, int rate, bool stereo)
{
    (void)id; /* there is only the one */
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO))
        return false;
    format = (sound_format_t){ rate, stereo, true };
    SDL_AudioSpec spec = { SDL_AUDIO_S16, stereo ? 2 : 1, rate };
    stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, callback, NULL);
    if (!stream) {
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
        return false;
    }
    sdl_audio_opened();
    SDL_ResumeAudioStreamDevice(stream);
    return true;
}

/* SDL takes what sound_mix() mixes: there are no voices of its own. */
bool plat_sound_room(uint32_t length, int count)
{
    (void)length, (void)count;
    return false;
}

bool plat_sound_keep(int sample, const uint8_t *data, uint32_t length, int rate)
{
    (void)sample, (void)data, (void)length, (void)rate;
    return false;
}

void plat_sound_play(int voice, int sample, const uint8_t *data, uint32_t length, int rate,
                     int vol_l, int vol_r)
{
    (void)voice, (void)sample, (void)data, (void)length, (void)rate, (void)vol_l, (void)vol_r;
}

void plat_sound_stop(int voice)
{
    (void)voice;
}

void plat_sound_volume(int voice, int vol_l, int vol_r)
{
    (void)voice, (void)vol_l, (void)vol_r;
}

bool plat_sound_playing(int voice)
{
    (void)voice;
    return false;
}

void plat_sound_close(void)
{
    if (!stream)
        return;
    SDL_DestroyAudioStream(stream);
    stream = NULL;
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
}

void plat_sound_lock(void)
{
    if (stream)
        SDL_LockAudioStream(stream);
}

void plat_sound_unlock(void)
{
    if (stream)
        SDL_UnlockAudioStream(stream);
}

void plat_sound_lock_memory(const void *p, size_t size)
{
    (void)p;
    (void)size;
}
