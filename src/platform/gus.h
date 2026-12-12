#ifndef FJ_GUS_H
#define FJ_GUS_H

/*
 * The Gravis Ultrasound (GF1), driven by port writes alone: no IRQ and no DMA
 * channel. The music (mus_gus.c) has voices 0-15, the effects (snd_gus.c)
 * voices 16-23.
 */

#include <stdbool.h>
#include <stdint.h>

#define GUS_MUSIC_VOICES 16
#define GUS_SFX_VOICES   8
#define GUS_VOICES       (GUS_MUSIC_VOICES + GUS_SFX_VOICES)
#define GUS_VOLUME_MAX   4095 /* volumes are logarithmic: 256 units = 6 dB */

/* The card ULTRASND names answers and has memory; looked for once. */
bool gus_detect(void);
uint32_t gus_memory(void); /* bytes on the card */
/* The music and the effects each open it once. */
void gus_open(void);
void gus_close(void);

/* Writes 8-bit samples into the card: `flip` is 0x80 for unsigned ones. */
void gus_write(uint32_t addr, const uint8_t *data, uint32_t n, uint8_t flip);
/* Reads one back. */
uint8_t gus_read(uint32_t addr);

/* The frequency value that plays samples of this rate. */
unsigned gus_frequency(uint32_t rate);
/* The volume of a linear gain, 65536 being full. */
int gus_linear(uint32_t gain);

/* Plays from `start`; with `loop`, goes round from end back to loop_start
   (end - loop_start is the loop's length), else stops at end, holding the
   sample there. The three are in sixteenths of a byte. pan: 0 left .. 15
   right. */
void gus_voice_start(int v, uint32_t start, uint32_t loop_start, uint32_t end, bool loop,
                     unsigned frequency, int pan, int volume);
/* Slides to the volume in a few ms, so that it doesn't click. */
void gus_voice_volume(int v, int volume);
void gus_voice_frequency(int v, unsigned frequency);
void gus_voice_pan(int v, int pan);
void gus_voice_stop(int v);
bool gus_voice_playing(int v);

#endif
