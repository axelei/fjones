#ifndef FJ_MUS_DOS_H
#define FJ_MUS_DOS_H

/* What mus_dos.c shares with the music drivers in files of their own. */

#include <stdbool.h>
#include <stdint.h>

/* The state of the 16 MIDI channels. */
typedef struct {
    uint8_t program, volume, expression, pan;
    bool sustain;
    int bend; /* 1/32 semitones */
} midi_chan;

extern midi_chan mus_chans[16];

/* The EMU8000's volume curves (awedrv), in steps of 0.375 dB. */
int mus_attenuation(int volume, int velocity, int expression, int zone);

/* mus_gus.c */
bool mus_gus_open(void);
void mus_gus_close(void);
void mus_gus_send(uint8_t status, uint8_t d1, uint8_t d2);
void mus_gus_tick(void); /* from the music's clock, 256 times a second */
/* The card memory the music's samples take, whether or not they are there. */
uint32_t mus_gus_reserve(void);

/* mus_mt32.c: `out` writes a byte to the MPU-401. */
void mus_mt32_setup(void (*out)(uint8_t));
void mus_mt32_reset(void (*out)(uint8_t));
void mus_mt32_send(void (*out)(uint8_t), uint8_t status, uint8_t d1, uint8_t d2);

#endif
