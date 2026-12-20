#ifndef FJ_AUDIO_SWITCH_H
#define FJ_AUDIO_SWITCH_H
/*
 * The Switch plays one stream of 16-bit stereo at 48 kHz. Sound effects and music each make their own
 * (at their own rates); this mixes them and does the rate conversion, in a thread of its own.
 */
#include <stdbool.h>
#include <stdint.h>

typedef struct sw_source sw_source_t;

/* Makes `frames` frames of 16-bit stereo (left, right) at the source's rate. Called with the source's lock held. */
typedef void (*sw_fill_fn)(int16_t *stereo, int frames);

/* Adds a source (the audio system starts with the first and stops with the last). NULL if the audio cannot be opened. */
sw_source_t *sw_audio_add(sw_fill_fn fill, int rate);
void sw_audio_remove(sw_source_t *s);
/* What a source's own code takes while it changes what its fill function uses. */
void sw_audio_lock(sw_source_t *s);
void sw_audio_unlock(sw_source_t *s);
bool sw_audio_usable(void);

#endif
