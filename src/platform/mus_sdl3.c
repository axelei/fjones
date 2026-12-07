/*
 * Music output with SDL3 (Windows, Linux, macOS):
 *
 *   MUS_MIDI       Windows only: the system's MIDI synth (the MIDI mapper,
 *                  normally the Microsoft GS Wavetable Synth), fed from a
 *                  timer thread every 2 ms.
 *   MUS_SOUNDFONT  TinySoundFont rendering TIMGM6MB.SF2 (next to the
 *                  program) into an SDL audio stream; the song advances
 *                  inside the audio callback, so timing is sample-exact.
 */

#include <SDL3/SDL.h>

#include "music.h"
#include "platform.h"

#define TSF_IMPLEMENTATION
#include "third_party/tsf.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#endif

#define SOUNDFONT  "TIMGM6MB.SF2"
#define RATE       44100
#define BLOCK      64    /* frames rendered between sequencer steps */
#define GAIN_DB    3.0f

static int device = MUS_NONE;

/* --- TinySoundFont ------------------------------------------------------------------ */

static tsf *synth;
static SDL_AudioStream *stream;
static uint64_t frac_us; /* microseconds * RATE not yet passed to the sequencer */

static void SDLCALL audio_callback(void *userdata, SDL_AudioStream *s, int additional, int total)
{
    (void)userdata;
    (void)total;
    float buf[BLOCK * 2];
    int frames = additional / (int)sizeof buf[0] / 2;
    while (frames > 0) {
        int n = frames < BLOCK ? frames : BLOCK;
        /* The stream's lock is held during the callback: that is the music
           lock for this device. */
        frac_us += (uint64_t)n * 1000000u;
        music_advance((uint32_t)(frac_us / RATE));
        frac_us %= RATE;
        tsf_render_float(synth, buf, n, 0);
        SDL_PutAudioStreamData(s, buf, n * 2 * (int)sizeof buf[0]);
        frames -= n;
    }
}

static bool open_soundfont(void)
{
    char path[1024];
    SDL_snprintf(path, sizeof path, "%s%s", plat_base_dir(), SOUNDFONT);
    synth = tsf_load_filename(path);
    if (!synth)
        return false;
    tsf_set_output(synth, TSF_STEREO_INTERLEAVED, RATE, GAIN_DB);
    tsf_set_max_voices(synth, 96);
    tsf_channel_set_bank_preset(synth, 9, 128, 0);
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        tsf_close(synth);
        synth = NULL;
        return false;
    }
    SDL_AudioSpec spec = { SDL_AUDIO_F32, 2, RATE };
    stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, audio_callback, NULL);
    if (!stream) {
        tsf_close(synth);
        synth = NULL;
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
        return false;
    }
    frac_us = 0;
    SDL_ResumeAudioStreamDevice(stream);
    return true;
}

static void close_soundfont(void)
{
    SDL_DestroyAudioStream(stream);
    stream = NULL;
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
    tsf_close(synth);
    synth = NULL;
}

static void soundfont_send(uint8_t status, uint8_t d1, uint8_t d2)
{
    int ch = status & 15;
    switch (status & 0xF0) {
    case 0x80:
        tsf_channel_note_off(synth, ch, d1);
        break;
    case 0x90:
        tsf_channel_note_on(synth, ch, d1, d2 / 127.0f);
        break;
    case 0xB0:
        tsf_channel_midi_control(synth, ch, d1, d2);
        break;
    case 0xC0:
        tsf_channel_set_presetnumber(synth, ch, d1, ch == 9);
        break;
    case 0xE0:
        tsf_channel_set_pitchwheel(synth, ch, d1 | d2 << 7);
        break;
    }
}

/* --- Windows MIDI -------------------------------------------------------------------- */

#ifdef _WIN32
static HMIDIOUT midi_out;
static SDL_Thread *thread;
static SDL_Mutex *mutex;
static SDL_AtomicInt quit_thread;

static int SDLCALL midi_thread(void *data)
{
    (void)data;
    uint64_t last = SDL_GetTicksNS();
    uint64_t frac = 0;
    while (!SDL_GetAtomicInt(&quit_thread)) {
        SDL_DelayPrecise(2000000);
        uint64_t now = SDL_GetTicksNS();
        frac += now - last;
        last = now;
        SDL_LockMutex(mutex);
        music_advance((uint32_t)(frac / 1000));
        SDL_UnlockMutex(mutex);
        frac %= 1000;
    }
    return 0;
}

static bool open_midi(void)
{
    if (midiOutGetNumDevs() == 0 ||
        midiOutOpen(&midi_out, MIDI_MAPPER, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR)
        return false;
    mutex = SDL_CreateMutex();
    SDL_SetAtomicInt(&quit_thread, 0);
    thread = mutex ? SDL_CreateThread(midi_thread, "music", NULL) : NULL;
    if (!thread) {
        SDL_DestroyMutex(mutex);
        mutex = NULL;
        midiOutClose(midi_out);
        return false;
    }
    return true;
}

static void close_midi(void)
{
    SDL_SetAtomicInt(&quit_thread, 1);
    SDL_WaitThread(thread, NULL);
    thread = NULL;
    SDL_DestroyMutex(mutex);
    mutex = NULL;
    midiOutReset(midi_out);
    midiOutClose(midi_out);
}
#endif

/* --- the interface ------------------------------------------------------------------- */

bool plat_music_available(int d)
{
#ifdef _WIN32
    if (d == MUS_MIDI)
        return midiOutGetNumDevs() > 0;
#endif
    if (d == MUS_SOUNDFONT) {
        char path[1024];
        SDL_snprintf(path, sizeof path, "%s%s", plat_base_dir(), SOUNDFONT);
        SDL_PathInfo info;
        return SDL_GetPathInfo(path, &info);
    }
    return false;
}

bool plat_music_open(int d)
{
    bool ok = false;
#ifdef _WIN32
    if (d == MUS_MIDI)
        ok = open_midi();
#endif
    if (d == MUS_SOUNDFONT)
        ok = open_soundfont();
    device = ok ? d : MUS_NONE;
    return ok;
}

void plat_music_close(void)
{
#ifdef _WIN32
    if (device == MUS_MIDI)
        close_midi();
#endif
    if (device == MUS_SOUNDFONT)
        close_soundfont();
    device = MUS_NONE;
}

void plat_music_lock(void)
{
#ifdef _WIN32
    if (device == MUS_MIDI)
        SDL_LockMutex(mutex);
#endif
    if (device == MUS_SOUNDFONT)
        SDL_LockAudioStream(stream);
}

void plat_music_unlock(void)
{
#ifdef _WIN32
    if (device == MUS_MIDI)
        SDL_UnlockMutex(mutex);
#endif
    if (device == MUS_SOUNDFONT)
        SDL_UnlockAudioStream(stream);
}

void plat_music_send(uint8_t status, uint8_t d1, uint8_t d2)
{
#ifdef _WIN32
    if (device == MUS_MIDI) {
        midiOutShortMsg(midi_out, (DWORD)status | (DWORD)d1 << 8 | (DWORD)d2 << 16);
        return;
    }
#endif
    if (device == MUS_SOUNDFONT)
        soundfont_send(status, d1, d2);
}

void plat_music_lock_memory(const void *p, size_t size)
{
    (void)p;
    (void)size;
}
