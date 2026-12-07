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

bool plat_sound_detect(plat_sound_caps_t *caps)
{
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO))
        return false;
    int count = 0;
    SDL_AudioDeviceID *devs = SDL_GetAudioPlaybackDevices(&count);
    SDL_free(devs);
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
    if (count <= 0)
        return false;
    caps->name[0] = '\0'; /* no name: the options just say ON */
    caps->max_rate_mono = 44100;
    caps->max_rate_stereo = 44100;
    return true;
}

bool plat_sound_open(int rate, bool stereo)
{
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO))
        return false;
    format = (sound_format_t){ rate, stereo, true };
    SDL_AudioSpec spec = { SDL_AUDIO_S16, stereo ? 2 : 1, rate };
    stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, callback, NULL);
    if (!stream) {
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
        return false;
    }
    SDL_ResumeAudioStreamDevice(stream);
    return true;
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
