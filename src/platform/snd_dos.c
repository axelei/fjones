/*
 * Sound effects on DOS: finds the cards there are and hands the work to the
 * driver of the one chosen (snd_dos.h).
 */

#include "snd_dos.h"

#include "lang.h"

#include <dos.h>
#include <time.h>

/* Best first: the first one found is the one used unless another is picked.
   A card with a Windows Sound System mode beside its Sound Blaster one is
   16-bit only in the former; a Pro Audio Spectrum 16 has its own mode, which
   is better than the Sound Blaster one it imitates. */
static const snd_dos_driver_t *const drivers[] = { &snd_gus, &snd_wss, &snd_pas, &snd_sb, &snd_speaker };
#define NUM_DRIVERS (int)(sizeof drivers / sizeof drivers[0])

static const snd_dos_driver_t *opened;
static int lock_depth, lock_saved;

/* Looked for once (at startup, for the report): the cards are not asked again. */
int plat_sound_detect(plat_sound_caps_t *list, int max)
{
    static plat_sound_caps_t found[NUM_DRIVERS];
    static int nfound = -1;
    if (nfound < 0) {
        nfound = 0;
        for (int i = 0; plat_probe_hardware() && i < NUM_DRIVERS; i++) {
            found[nfound].voices = 0; /* mixed by sound_mix(), unless the driver says */
            found[nfound].tones = false;
            if (drivers[i]->detect(&found[nfound]))
                found[nfound++].id = drivers[i]->id;
        }
    }
    int n = nfound < max ? nfound : max;
    for (int i = 0; i < n; i++)
        list[i] = found[i];
    return n;
}

/* A card that plays by interrupts: did one come? The buffer's halves last
   about 1/50 s, so a tenth of a second is plenty. */
static bool heard(const snd_dos_driver_t *d)
{
    const unsigned before = d->interrupts();
    const uclock_t end = uclock() + UCLOCKS_PER_SEC / 10;
    while (d->interrupts() == before && uclock() < end)
        ;
    return d->interrupts() != before;
}

bool plat_sound_open(int id, int rate, bool stereo)
{
    for (int i = 0; i < NUM_DRIVERS && !opened; i++) {
        const snd_dos_driver_t *d = drivers[i];
        if (d->id != id || !d->open(rate, stereo))
            continue;
        if (d->interrupts) {
            bool good = heard(d);
            /* Silent: the IRQ may be wrong. Try the others there are. */
            while (!good && d->next_irq && d->next_irq()) {
                plat_detect_log("sound %d: no interrupts, trying the next IRQ", d->id);
                d->close();
                good = d->open(rate, stereo) && heard(d);
            }
            if (!good) {
                plat_detect_log("sound %d: the card gave no interrupts: left off", d->id);
                d->close();
                plat_detect_note(T(TXT_BOOT_NO_IRQ));
                return false;
            }
        }
        plat_detect_log("sound %d: playing at %d Hz, %s", d->id, rate, stereo ? "stereo" : "mono");
        opened = d;
        return true;
    }
    return false;
}

void plat_sound_close(void)
{
    if (opened)
        opened->close();
    opened = NULL;
}

bool plat_sound_room(uint32_t length, int count)
{
    return opened && opened->room && opened->room(length, count);
}

bool plat_sound_keep(int sample, const uint8_t *data, uint32_t length, int rate)
{
    return opened && opened->keep && opened->keep(sample, data, length, rate);
}

void plat_sound_play(int voice, int sample, const uint8_t *data, uint32_t length, int rate,
                     int vol_l, int vol_r)
{
    if (opened && opened->play)
        opened->play(voice, sample, data, length, rate, vol_l, vol_r);
}

void plat_sound_stop(int voice)
{
    if (opened && opened->stop)
        opened->stop(voice);
}

void plat_sound_volume(int voice, int vol_l, int vol_r)
{
    if (opened && opened->volume)
        opened->volume(voice, vol_l, vol_r);
}

bool plat_sound_playing(int voice)
{
    return opened && opened->playing && opened->playing(voice);
}

void plat_sound_lock(void)
{
    int was = disable();
    if (lock_depth++ == 0)
        lock_saved = was;
}

void plat_sound_unlock(void)
{
    if (--lock_depth == 0 && lock_saved)
        enable();
}

void plat_sound_lock_memory(const void *p, size_t size)
{
    /* Everything is locked already (_CRT0_FLAG_LOCK_MEMORY). */
    (void)p;
    (void)size;
}
