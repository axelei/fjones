#ifndef FJ_MUS_WAVE_H
#define FJ_MUS_WAVE_H

/*
 * MUS_WAVE, music on the console's sound chip: the clock and the lock (mus_wave.c) round the player
 * (wave_synth.h) and the chip's driver (wave_*.c, one for each console).
 */

#include <stdbool.h>
#include <stdint.h>

#include "wave_synth.h"

bool mus_wave_available(void);
bool mus_wave_open(void);
void mus_wave_close(void);
void mus_wave_lock(void);
void mus_wave_unlock(void);
/* Called with the lock held, as plat_music_send is. */
void mus_wave_send(uint8_t status, uint8_t d1, uint8_t d2);

/* The console's part: its chip, ready for samples (NULL if it cannot be had); and given back. */
const wave_out *wave_chip_open(void);
void wave_chip_close(void);

#endif
