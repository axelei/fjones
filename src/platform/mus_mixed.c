/*
 * Music output on the Switch and the Wii (audio_mixed.c plays it):
 *
 *   MUS_SOUNDFONT  TinySoundFont rendering TIMGM6MB.SF2 (next to the program); the song advances inside the
 *                  fill function, so timing is sample-exact.
 *   MUS_OPL3       emulated FM chips (emu8950), as in mus_sdl3.c, with the DMXOPL instruments.
 *   MUS_OPL2
 */

#include <stdio.h>
#include <string.h>

#include "audio_mixed.h"
#include "music.h"
#include "opl_synth.h"
#include "platform.h"
#include "platform/caps.h"
#ifdef FJ_WAVE_NAME
#include "mus_wave.h"
#endif
#include "third_party/emu8950.h"

/* FJ_NO_SOUNDFONT: a console without the memory for one. */
#ifndef FJ_NO_SOUNDFONT
#define TSF_IMPLEMENTATION
#include "third_party/tsf.h"
#endif

#define SOUNDFONT "TIMGM6MB.SF2"
#define RATE      44100
#define BLOCK     64
#define GAIN_DB   3.0f

static int device = MUS_NONE;
static sw_source_t *source;

#ifndef FJ_NO_SOUNDFONT
/* --- TinySoundFont ------------------------------------------------------------------ */

static tsf *synth;
static uint64_t frac_us;

static void sf_fill(int16_t *out, int frames)
{
    while (frames > 0) {
        int n = frames < BLOCK ? frames : BLOCK;
        frac_us += (uint64_t)n * 1000000u;
        music_advance((uint32_t)(frac_us / RATE));
        frac_us %= RATE;
        tsf_render_short(synth, out, n, 0);
        out += n * 2;
        frames -= n;
    }
}

static bool open_soundfont(void)
{
    char path[1024];
    snprintf(path, sizeof path, "%smods/%s", plat_base_dir(), SOUNDFONT); /* a player's own */
    synth = tsf_load_filename(path);
    if (!synth) {
        snprintf(path, sizeof path, "%s%s", plat_base_dir(), SOUNDFONT);
        synth = tsf_load_filename(path);
    }
    if (!synth)
        return false;
    tsf_set_output(synth, TSF_STEREO_INTERLEAVED, RATE, GAIN_DB);
    tsf_set_max_voices(synth, 96);
    tsf_channel_set_bank_preset(synth, 9, 128, 0);
    frac_us = 0;
    source = sw_audio_add(sf_fill, RATE);
    if (!source) {
        tsf_close(synth);
        synth = NULL;
        return false;
    }
    return true;
}

static void close_soundfont(void)
{
    sw_audio_remove(source);
    source = NULL;
    tsf_close(synth);
    synth = NULL;
}

static void soundfont_send(uint8_t status, uint8_t d1, uint8_t d2)
{
    int ch = status & 15;
    switch (status & 0xF0) {
    case 0x80:
        tsf_channel_note_off(synth, ch, d1);
        break;
    case 0x90:
        tsf_channel_note_on(synth, ch, d1, d2 / 127.0f);
        break;
    case 0xB0:
        tsf_channel_midi_control(synth, ch, d1, d2);
        break;
    case 0xC0:
        tsf_channel_set_presetnumber(synth, ch, d1, ch == 9);
        break;
    case 0xE0:
        tsf_channel_set_pitchwheel(synth, ch, d1 | d2 << 7);
        break;
    }
}
#endif

/* --- Emulated FM chips ---------------------------------------------------------------- */

#define OPL_RATE  49716
#define OPL_CLOCK 3579545
#define OPL_GAIN(stereo) ((stereo) ? 2 : 4)

static OPL *emu[2];
static bool fm_stereo;
static uint64_t fm_frac_us;

static void fm_sample(int32_t s[2])
{
    int32_t b[2];
    OPL_calcStereo(emu[0], s);
    if (fm_stereo) {
        OPL_calcStereo(emu[1], b);
        s[0] += b[0];
        s[1] += b[1];
    }
}

static void fm_write(unsigned reg, uint8_t val)
{
    OPL *chip = emu[(reg >> 8) & 1];
    unsigned r = reg & 0xFF;
    if (r >= 0xC0 && r <= 0xC8 && fm_stereo)
        OPL_setPan(chip, r - 0xC0, (uint8_t)(((val >> 4) & 1) << 1 | ((val >> 5) & 1)));
    if (reg == 0x105)
        return;
    OPL_writeReg(chip, r, val);
    if (fm_stereo && reg < 0x100 && (r == 0x01 || r == 0x08 || r == 0xBD))
        OPL_writeReg(emu[1], r, val);
}

static void fm_fill(int16_t *out, int frames)
{
    while (frames > 0) {
        int n = frames < BLOCK ? frames : BLOCK;
        fm_frac_us += (uint64_t)n * 1000000u;
        music_advance((uint32_t)(fm_frac_us / OPL_RATE));
        fm_frac_us %= OPL_RATE;
        for (int i = 0; i < n; i++) {
            int32_t a[2];
            fm_sample(a);
            for (int c = 0; c < 2; c++) {
                a[c] *= OPL_GAIN(fm_stereo);
                out[2 * i + c] = (int16_t)(a[c] > 32767 ? 32767 : a[c] < -32768 ? -32768 : a[c]);
            }
        }
        out += n * 2;
        frames -= n;
    }
}

static void close_chips(void)
{
    for (int i = 0; i < 2; i++) {
        if (emu[i])
            OPL_delete(emu[i]);
        emu[i] = NULL;
    }
}

static bool open_fm(bool stereo)
{
    if (!opl_synth_load())
        return false;
    fm_stereo = stereo;
    for (int i = 0; i < (stereo ? 2 : 1); i++) {
        emu[i] = OPL_new(OPL_CLOCK, OPL_RATE);
        if (!emu[i]) {
            close_chips();
            return false;
        }
        OPL_setChipType(emu[i], 2);
        OPL_reset(emu[i]);
    }
    opl_synth_start(stereo, fm_write);
    fm_frac_us = 0;
    source = sw_audio_add(fm_fill, OPL_RATE);
    if (!source) {
        close_chips();
        return false;
    }
    return true;
}

static void close_fm(void)
{
    sw_audio_remove(source);
    source = NULL;
    close_chips();
}

/* --- the interface ------------------------------------------------------------------- */

bool plat_music_available(int d)
{
#ifdef FJ_WAVE_NAME
    if (d == MUS_WAVE)
        return mus_wave_available();
#endif
    if (!sw_audio_usable())
        return false;
    if (d == MUS_OPL3 || d == MUS_OPL2)
        return opl_synth_load();
#ifndef FJ_NO_SOUNDFONT
    if (d == MUS_SOUNDFONT) {
        char path[1024];
        snprintf(path, sizeof path, "%s%s", plat_base_dir(), SOUNDFONT);
        FILE *f = fopen(path, "rb");
        if (!f)
            return false;
        fclose(f);
        return true;
    }
#endif
    return false;
}

bool plat_music_open(int d)
{
    bool ok = false;
#ifdef FJ_WAVE_NAME
    if (d == MUS_WAVE)
        ok = mus_wave_open();
#endif
#ifndef FJ_NO_SOUNDFONT
    if (d == MUS_SOUNDFONT)
        ok = open_soundfont();
#endif
    if (d == MUS_OPL3 || d == MUS_OPL2)
        ok = open_fm(d == MUS_OPL3);
    device = ok ? d : MUS_NONE;
    return ok;
}

void plat_music_close(void)
{
#ifdef FJ_WAVE_NAME
    if (device == MUS_WAVE)
        mus_wave_close();
#endif
#ifndef FJ_NO_SOUNDFONT
    if (device == MUS_SOUNDFONT)
        close_soundfont();
#endif
    if (device == MUS_OPL3 || device == MUS_OPL2)
        close_fm();
    device = MUS_NONE;
}

void plat_music_lock(void)
{
#ifdef FJ_WAVE_NAME
    if (device == MUS_WAVE)
        mus_wave_lock();
#endif
    if (source)
        sw_audio_lock(source);
}

void plat_music_unlock(void)
{
#ifdef FJ_WAVE_NAME
    if (device == MUS_WAVE)
        mus_wave_unlock();
#endif
    if (source)
        sw_audio_unlock(source);
}

void plat_music_send(uint8_t status, uint8_t d1, uint8_t d2)
{
#ifdef FJ_WAVE_NAME
    if (device == MUS_WAVE)
        mus_wave_send(status, d1, d2);
#endif
#ifndef FJ_NO_SOUNDFONT
    if (device == MUS_SOUNDFONT)
        soundfont_send(status, d1, d2);
#endif
    if (device == MUS_OPL3 || device == MUS_OPL2)
        opl_synth_send(status, d1, d2);
}

void plat_music_lock_memory(const void *p, size_t size)
{
    (void)p;
    (void)size;
}
