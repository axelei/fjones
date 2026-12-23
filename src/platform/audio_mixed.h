#ifndef FJ_AUDIO_MIXED_H
#define FJ_AUDIO_MIXED_H
/*
 * For the consoles that play one stream of 16-bit stereo at 48 kHz (the Switch, the Wii): sound effects
 * (snd_mixed.c) and music (mus_mixed.c) each make their own, at their own rates, and audio_mixed.c mixes
 * them and does the rate conversion. A console's own audio_*.c has the output and the locks.
 */
#include <stdbool.h>
#include <stdint.h>

#define SW_OUT_RATE 48000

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

/* --- the console's part ----------------------------------------------------------------------- */

/* Starts playing: from a thread of its own it calls render for each buffer it needs. */
bool audio_out_start(void (*render)(int16_t *stereo, int frames));
void audio_out_stop(void);
/* A mutex; made once and kept. */
void *audio_out_new_lock(void);
void audio_out_lock(void *lock);
void audio_out_unlock(void *lock);

#endif
