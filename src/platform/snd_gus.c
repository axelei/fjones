/*
 * Sound effects on a Gravis Ultrasound, which mixes them itself: each sound
 * is put in the card's memory and played on one of its voices. Where they
 * don't all fit beside the music, they stay in RAM too and go to the card as
 * they are wanted, the ones unused longest making room.
 */

#include "gus.h"
#include "mus_dos.h"
#include "snd_dos.h"

#include <stdio.h>
#include <string.h>

#define SLOTS 128               /* sound numbers, 1.. */
#define SPEECH_SIZE (32u << 10) /* the spoken line being said */
#define GUARD 32                /* the card reads a little past the end */

typedef struct {
    uint32_t addr, size; /* size 0: not on the card */
    uint32_t length;
    uint16_t rate;
    unsigned used;
} slot_t;

static slot_t slots[SLOTS];
static uint32_t region, region_end, speech;
static unsigned use_count;
static int playing[GUS_SFX_VOICES]; /* the sound on each voice, -1: speech */

static bool gus_sfx_detect(plat_sound_caps_t *caps)
{
    if (!gus_detect())
        return false;
    snprintf(caps->name, sizeof caps->name, "GUS %uK", (unsigned)(gus_memory() >> 10));
    caps->max_rate_mono = caps->max_rate_stereo = 44100; /* each sound at its own rate */
    caps->voices = GUS_SFX_VOICES;
    return true;
}

static bool gus_sfx_open(int rate, bool stereo)
{
    (void)rate;
    (void)stereo;
    gus_open();
    speech = mus_gus_reserve();
    region = speech + SPEECH_SIZE;
    region_end = gus_memory();
    if (region > region_end)
        region = speech = region_end; /* no room for speech or cache */
    memset(slots, 0, sizeof slots);
    memset(playing, 0, sizeof playing);
    return true;
}

static void gus_sfx_close(void)
{
    for (int v = 0; v < GUS_SFX_VOICES; v++)
        gus_voice_stop(GUS_MUSIC_VOICES + v);
    gus_close();
}

static uint32_t room_for(uint32_t length)
{
    return (length + GUARD + 31) & ~31u;
}

/* Silence past the end of a sound, where the card's interpolation reads. */
static void pad(uint32_t addr)
{
    static const uint8_t quiet[GUARD]; /* signed zeros */
    gus_write(addr, quiet, GUARD, 0);
}

static bool in_use(int sample)
{
    for (int v = 0; v < GUS_SFX_VOICES; v++)
        if (playing[v] == sample && gus_voice_playing(GUS_MUSIC_VOICES + v))
            return true;
    return false;
}

/* The lowest free space of `size` bytes, or 0. */
static uint32_t find_space(uint32_t size)
{
    uint32_t at = region;
    for (;;) {
        if (at + size > region_end)
            return 0;
        uint32_t next = 0;
        for (int i = 1; i < SLOTS; i++)
            if (slots[i].size && at < slots[i].addr + slots[i].size && slots[i].addr < at + size &&
                slots[i].addr + slots[i].size > next)
                next = slots[i].addr + slots[i].size;
        if (!next)
            return at;
        at = next;
    }
}

/* Puts a sound on the card, throwing out others if `evict`. */
static bool place(int sample, const uint8_t *data, uint32_t length, int rate, bool evict)
{
    uint32_t size = room_for(length);
    if (size > region_end - region)
        return false;
    uint32_t at;
    while (!(at = find_space(size))) {
        if (!evict)
            return false;
        int oldest = 0;
        for (int i = 1; i < SLOTS; i++)
            if (slots[i].size && (!oldest || slots[i].used < slots[oldest].used) && !in_use(i))
                oldest = i;
        if (!oldest)
            return false;
        slots[oldest].size = 0;
    }
    gus_write(at, data, length, 0x80);
    pad(at + length);
    slots[sample] = (slot_t){ at, size, length, (uint16_t)rate, ++use_count };
    return true;
}

static bool gus_sfx_room(uint32_t length, int count)
{
    return length + (uint32_t)count * (GUARD + 31) <= region_end - region;
}

static bool gus_sfx_keep(int sample, const uint8_t *data, uint32_t length, int rate)
{
    return sample > 0 && sample < SLOTS && place(sample, data, length, rate, false);
}

/* Puts a spoken line in its place, at half the rate if it is a fine one. */
static uint32_t say(const uint8_t *data, uint32_t length, int *rate)
{
    uint32_t step = *rate > 16000 ? 2 : 1;
    uint32_t len = length / step;
    if (len > SPEECH_SIZE - 2 * GUARD)
        len = SPEECH_SIZE - 2 * GUARD;
    uint8_t block[256];
    for (uint32_t i = 0; i < len; i += sizeof block) {
        uint32_t n = len - i < sizeof block ? len - i : sizeof block;
        for (uint32_t k = 0; k < n; k++) {
            const uint8_t *p = data + (i + k) * step;
            block[k] = step == 2 ? (uint8_t)((p[0] + p[1]) / 2) : p[0];
        }
        gus_write(speech + i, block, n, 0x80);
    }
    pad(speech + len);
    *rate /= (int)step;
    return len;
}

static int pan_of(int vol_l, int vol_r)
{
    int sum = vol_l + vol_r;
    return sum > 0 ? (vol_r * 15 + sum / 2) / sum : 7;
}

/* 192 of 256: a little under full, for the sounds added together. */
static int volume_of(int vol_l, int vol_r)
{
    return gus_linear((uint32_t)(vol_l > vol_r ? vol_l : vol_r) * 192);
}

static void gus_sfx_play(int voice, int sample, const uint8_t *data, uint32_t length, int rate,
                         int vol_l, int vol_r)
{
    if (voice < 0 || voice >= GUS_SFX_VOICES || sample < 0 || sample >= SLOTS)
        return;
    int v = GUS_MUSIC_VOICES + voice;
    gus_voice_stop(v);
    playing[voice] = 0;
    uint32_t addr, len;
    if (!sample) { /* a spoken line: uploaded each time */
        if (!data || region <= speech)
            return;
        len = say(data, length, &rate);
        addr = speech;
    } else {
        slot_t *s = &slots[sample];
        if (!s->size && (!data || !place(sample, data, length, rate, true)))
            return;
        s->used = ++use_count;
        addr = s->addr;
        len = s->length;
        rate = s->rate;
    }
    if (len < 2)
        return;
    /* The end is the first silent sample past the sound: it is held there. */
    gus_voice_start(v, addr << 4, addr << 4, (addr + len) << 4, false, gus_frequency((uint32_t)rate),
                    pan_of(vol_l, vol_r), volume_of(vol_l, vol_r));
    playing[voice] = sample ? sample : -1;
}

static void gus_sfx_stop(int voice)
{
    if (voice >= 0 && voice < GUS_SFX_VOICES) {
        gus_voice_stop(GUS_MUSIC_VOICES + voice);
        playing[voice] = 0;
    }
}

static void gus_sfx_volume(int voice, int vol_l, int vol_r)
{
    if (voice < 0 || voice >= GUS_SFX_VOICES || !playing[voice])
        return;
    gus_voice_pan(GUS_MUSIC_VOICES + voice, pan_of(vol_l, vol_r));
    gus_voice_volume(GUS_MUSIC_VOICES + voice, volume_of(vol_l, vol_r));
}

static bool gus_sfx_playing(int voice)
{
    return voice >= 0 && voice < GUS_SFX_VOICES && gus_voice_playing(GUS_MUSIC_VOICES + voice);
}

const snd_dos_driver_t snd_gus = {
    .id = SND_DOS_GUS, .detect = gus_sfx_detect, .open = gus_sfx_open, .close = gus_sfx_close,
    .room = gus_sfx_room, .keep = gus_sfx_keep, .play = gus_sfx_play, .stop = gus_sfx_stop,
    .volume = gus_sfx_volume, .playing = gus_sfx_playing,
};
