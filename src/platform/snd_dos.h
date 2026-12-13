#ifndef FJ_SND_DOS_H
#define FJ_SND_DOS_H

/* The DOS sound effect drivers, one per kind of card (snd_dos.c picks). */

#include "platform.h"

/* Kept in the settings file: never renumber. */
enum { SND_DOS_SB = 1, SND_DOS_GUS = 2, SND_DOS_SPEAKER = 3, SND_DOS_WSS = 4 };

typedef struct {
    int id;
    /* Looks for the card; fills in all of caps but the id. */
    bool (*detect)(plat_sound_caps_t *caps);
    bool (*open)(int rate, bool stereo);
    void (*close)(void);
    /* For a card that mixes by itself (platform.h); NULL otherwise. */
    bool (*room)(uint32_t length, int count);
    bool (*keep)(int sample, const uint8_t *data, uint32_t length, int rate);
    void (*play)(int voice, int sample, const uint8_t *data, uint32_t length, int rate, int vol_l,
                 int vol_r);
    void (*stop)(int voice);
    void (*volume)(int voice, int vol_l, int vol_r);
    bool (*playing)(int voice);
} snd_dos_driver_t;

extern const snd_dos_driver_t snd_sb, snd_gus, snd_wss, snd_speaker;

#endif
