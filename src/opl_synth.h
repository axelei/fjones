#ifndef FJ_OPL_SYNTH_H
#define FJ_OPL_SYNTH_H

/*
 * A MIDI player for an OPL2 or OPL3 FM chip, with the DMXOPL instrument
 * bank (music/genmidi.op2, in the DMX "GENMIDI" format). It only writes to
 * the chip's registers, through a function it is given: the real chip on a
 * DOS sound card, or an emulation of one (mus_sdl3.c) everywhere else.
 */

#include <stdbool.h>
#include <stdint.h>

typedef void (*opl_write_fn)(unsigned reg, uint8_t val);

/* Reads the instrument bank, once; false if it is missing or damaged. */
bool opl_synth_load(void);
/* Starts playing on a chip that has been put in the mode wanted (an OPL3
   in OPL3 mode, 18 voices, or an OPL2 with 9). */
void opl_synth_start(bool opl3, opl_write_fn write);
/* A MIDI message. */
void opl_synth_send(uint8_t status, uint8_t d1, uint8_t d2);
/* All voices off. */
void opl_synth_silence(void);

#endif
