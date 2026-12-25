#ifndef FJ_MUSIC_H
#define FJ_MUSIC_H

/*
 * Music: General MIDI songs (music/<name>.mid in DATA.PAK) played through
 * whatever the system has:
 *
 *   Windows        the system's MIDI synth (Microsoft GS Wavetable), else
 *                  the SoundFont synth
 *   Linux, macOS   the SoundFont synth: TinySoundFont with TIMGM6MB.SF2
 *                  from the game's folder
 *   DOS            AWE32/AWE64 (EMU8000, with a sample bank uploaded to
 *                  the card), OPL3 or OPL2 (FM, with the DMXOPL instrument
 *                  bank), or an MPU-401 port (any General MIDI device)
 *
 * This file parses the songs and sequences them; the platform code drives
 * the sequencer from its own clock (an audio callback, a timer thread or
 * the timer interrupt) and turns the MIDI messages into sound.
 */

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    MUS_AUTO,      /* the best available */
    MUS_NONE,
    MUS_MIDI,      /* the system's MIDI synth (Windows) */
    MUS_SOUNDFONT, /* TinySoundFont */
    MUS_AWE32,
    MUS_OPL3,
    MUS_OPL2,
    MUS_MPU401,
    MUS_OPL2LPT,   /* an FM chip on the printer port (DOS) */
    MUS_OPL3LPT,
    MUS_GUS,       /* a Gravis Ultrasound (DOS) */
    MUS_MT32,      /* a Roland MT-32 on the MPU-401 (DOS) */
    MUS_WAVE,      /* the sample bank on the console's sound chip (wave_synth.h) */
    NUM_MUSIC_DEVICES
} music_device;

#define MUSIC_VOLUME_MAX 15

/* Opens a device (MUS_AUTO picks one). Call after plat_init. */
void music_init(music_device device, int volume);
void music_shutdown(void);
/* Switches device; the song playing carries on on the new one. */
void music_set_device(music_device device);
/* The device chosen, as music_init/music_set_device got it, and the one
   actually playing (MUS_NONE if none could be opened). */
music_device music_device_chosen(void);
music_device music_device_playing(void);
/* Whether a device can be picked on this system (shown in the options). */
bool music_device_offered(music_device device);

/* Plays music/<name>.mid, looping. Does nothing if that song is already
   playing. */
void music_play(const char *name);
void music_stop(void);
void music_set_volume(int volume); /* 0..MUSIC_VOLUME_MAX */

/* --- for the platform code ---------------------------------------------------------- */

/* Advances the song by `us` microseconds, sending the MIDI messages that
   fall due through plat_music_send(). Called with the music lock held (or
   from the timer interrupt on DOS). */
void music_advance(uint32_t us);

#endif
