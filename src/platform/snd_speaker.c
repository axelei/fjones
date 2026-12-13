/*
 * Sound effects on the PC speaker, for a PC with no sound card: one tune at
 * a time, played on the PIT's channel 2. It can't play the sounds, so it is
 * given a tune for each that matters (data/sounds/pcspeaker.txt), and runs
 * beside the music of an FM or MIDI device.
 *
 * A tune is a list of steps, "from-to:ms": a tone that slides from one pitch
 * to the other ("440:50" holds one, "0:30" rests), or with a "~" in front,
 * noise: a new pitch in that range at every beat of the clock.
 */

#include "snd_dos.h"

#include <dos.h>
#include <pc.h>
#include <stdlib.h>
#include <string.h>

#include "clock_dos.h"

#define PIT_HZ  1193182
#define SAMPLES 128  /* sample numbers there can be */
#define STEPS   1024 /* in all the tunes together */

typedef struct {
    uint16_t from, to; /* Hz; 0 is silence */
    uint16_t beats;
    uint8_t noise;
} step;

static step steps[STEPS];
static int num_steps;
static struct {
    uint16_t first, count;
} tunes[SAMPLES];

/* What is playing (read by the interrupt). */
static volatile bool playing;
static const step *at, *end;
static unsigned beat, divisor;
static uint32_t noise_state = 0x2545F491u;

static void quiet(void)
{
    if (divisor)
        outportb(0x61, (uint8_t)(inportb(0x61) & ~3));
    divisor = 0;
}

static void tone(unsigned hz)
{
    unsigned d = hz >= 20 ? PIT_HZ / hz : 0;
    if (!d) {
        quiet();
        return;
    }
    if (d == divisor)
        return;
    /* The mode is set once a note: setting it again would start the wave
       anew. A new count alone takes over at the wave's next half. */
    if (!divisor)
        outportb(0x43, 0xB6); /* channel 2, square wave */
    outportb(0x42, (uint8_t)d);
    outportb(0x42, (uint8_t)(d >> 8));
    if (!divisor)
        outportb(0x61, (uint8_t)(inportb(0x61) | 3));
    divisor = d;
}

static void tick(void)
{
    if (!playing)
        return;
    if (beat >= at->beats) {
        beat = 0;
        if (++at >= end) {
            quiet();
            playing = false;
            return;
        }
    }
    if (at->noise) {
        noise_state = noise_state * 1103515245u + 12345u;
        tone(at->from + (noise_state >> 16) % (at->to - at->from + 1));
    } else {
        tone((unsigned)(at->from + (at->to - at->from) * (int)beat / at->beats));
    }
    beat++;
}

static bool speaker_detect(plat_sound_caps_t *caps)
{
    strcpy(caps->name, "SPEAKER"); /* every PC has one */
    caps->max_rate_mono = 11025;
    caps->max_rate_stereo = 0;
    caps->voices = 1;
    caps->tones = true;
    return true;
}

static bool speaker_open(int rate, bool stereo)
{
    (void)rate;
    (void)stereo;
    playing = false;
    num_steps = 0;
    memset(tunes, 0, sizeof tunes);
    return dos_clock_add(tick);
}

static void speaker_stop(int voice)
{
    (void)voice;
    int was = disable();
    playing = false;
    quiet();
    if (was)
        enable();
}

static void speaker_close(void)
{
    speaker_stop(0);
    dos_clock_remove(tick);
}

static bool speaker_room(uint32_t length, int count)
{
    (void)length;
    (void)count;
    return true; /* it keeps no samples */
}

/* One number of a step, and the character that has to follow it. */
static bool number(const char **p, char after, long *v)
{
    char *q;
    *v = strtol(*p, &q, 10);
    if (q == *p || *v < 0 || *v > 20000 || (after && *q != after))
        return false;
    *p = after ? q + 1 : q;
    return true;
}

/* data: the tune's text. */
static bool speaker_keep(int sample, const uint8_t *data, uint32_t length, int rate)
{
    (void)rate;
    char text[256];
    if (sample <= 0 || sample >= SAMPLES || !data || length >= sizeof text)
        return false;
    memcpy(text, data, length);
    text[length] = '\0';
    int first = num_steps;
    for (const char *p = text;;) {
        while (*p == ' ' || *p == '\t' || *p == '\r')
            p++;
        if (!*p)
            break;
        step s = { 0 };
        if (*p == '~') {
            s.noise = 1;
            p++;
        }
        long from, to, ms;
        const char *q = p;
        if (number(&q, '-', &from)) {
            p = q;
            if (!number(&p, ':', &to))
                return false;
        } else {
            if (!number(&p, ':', &from))
                return false;
            to = from;
        }
        if (!number(&p, 0, &ms) || num_steps >= STEPS || (s.noise && to < from))
            return false;
        long beats = ms * DOS_CLOCK_HZ / 1000;
        s.from = (uint16_t)from;
        s.to = (uint16_t)to;
        s.beats = (uint16_t)(beats < 1 ? 1 : beats);
        steps[num_steps++] = s;
    }
    if (num_steps == first)
        return false;
    tunes[sample].first = (uint16_t)first;
    tunes[sample].count = (uint16_t)(num_steps - first);
    return true;
}

static void speaker_play(int voice, int sample, const uint8_t *data, uint32_t length, int rate,
                         int vol_l, int vol_r)
{
    (void)voice;
    (void)data;
    (void)length;
    (void)rate;
    (void)vol_l;
    (void)vol_r;
    if (sample <= 0 || sample >= SAMPLES || !tunes[sample].count)
        return;
    int was = disable();
    at = &steps[tunes[sample].first];
    end = at + tunes[sample].count;
    beat = 0;
    playing = true;
    tick(); /* starts at once */
    if (was)
        enable();
}

static void speaker_volume(int voice, int vol_l, int vol_r)
{
    (void)voice;
    (void)vol_l;
    (void)vol_r;
}

static bool speaker_playing(int voice)
{
    (void)voice;
    return playing;
}

const snd_dos_driver_t snd_speaker = {
    .id = SND_DOS_SPEAKER,
    .detect = speaker_detect,
    .open = speaker_open,
    .close = speaker_close,
    .room = speaker_room,
    .keep = speaker_keep,
    .play = speaker_play,
    .stop = speaker_stop,
    .volume = speaker_volume,
    .playing = speaker_playing,
};
