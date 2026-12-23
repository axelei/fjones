/*
 * Sound effects output on the Switch and the Wii: the game's own mixer (sound.c) makes 16-bit audio at the chosen rate,
 * and audio_mixed.c mixes it with the music and plays it at 48 kHz.
 */
#include "audio_mixed.h"
#include "platform.h"
#include "sound.h"

static sw_source_t *source;
static sound_format_t format;

static void fill(int16_t *out, int frames)
{
    int16_t tmp[512 * 2];
    while (frames > 0) {
        int n = frames < 512 ? frames : 512;
        sound_mix(tmp, n, &format);
        for (int i = 0; i < n; i++) {
            out[0] = tmp[format.stereo ? i * 2 : i];
            out[1] = tmp[format.stereo ? i * 2 + 1 : i];
            out += 2;
        }
        frames -= n;
    }
}

int plat_sound_detect(plat_sound_caps_t *list, int max)
{
    if (max < 1 || !sw_audio_usable())
        return 0;
    list->id = 1;
    list->name[0] = '\0';
    list->max_rate_mono = 48000;
    list->max_rate_stereo = 48000;
    list->voices = 0;
    list->tones = false;
    return 1;
}

bool plat_sound_open(int id, int rate, bool stereo)
{
    (void)id;
    format = (sound_format_t){ rate, stereo, true };
    source = sw_audio_add(fill, rate);
    return source != NULL;
}

void plat_sound_close(void)
{
    sw_audio_remove(source);
    source = NULL;
}

bool plat_sound_room(uint32_t length, int count)
{
    (void)length, (void)count;
    return false;
}

bool plat_sound_keep(int sample, const uint8_t *data, uint32_t length, int rate)
{
    (void)sample, (void)data, (void)length, (void)rate;
    return false;
}

void plat_sound_play(int voice, int sample, const uint8_t *data, uint32_t length, int rate, int vol_l, int vol_r)
{
    (void)voice, (void)sample, (void)data, (void)length, (void)rate, (void)vol_l, (void)vol_r;
}

void plat_sound_stop(int voice)
{
    (void)voice;
}

void plat_sound_volume(int voice, int vol_l, int vol_r)
{
    (void)voice, (void)vol_l, (void)vol_r;
}

bool plat_sound_playing(int voice)
{
    (void)voice;
    return false;
}

void plat_sound_lock(void)
{
    if (source)
        sw_audio_lock(source);
}

void plat_sound_unlock(void)
{
    if (source)
        sw_audio_unlock(source);
}

void plat_sound_lock_memory(const void *p, size_t size)
{
    (void)p, (void)size;
}
