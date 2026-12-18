#ifndef FJ_SND_DOS_H
#define FJ_SND_DOS_H

/* The DOS sound effect drivers, one per kind of card (snd_dos.c picks). */

#include "platform.h"

/* Kept in the settings file: never renumber. */
enum { SND_DOS_SB = 1, SND_DOS_GUS = 2, SND_DOS_SPEAKER = 3, SND_DOS_WSS = 4, SND_DOS_PAS = 5 };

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
    /* For a card that plays by interrupts: how many there have been since it
       opened (plat_sound_open waits to hear some), and, if the IRQ may have
       been guessed wrong, a way to the next one to try (NULL when there are
       no more). */
    unsigned (*interrupts)(void);
    bool (*next_irq)(void);
} snd_dos_driver_t;

extern const snd_dos_driver_t snd_sb, snd_gus, snd_wss, snd_pas, snd_speaker;

#endif
