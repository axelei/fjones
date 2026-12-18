/*
 * Sound effects on a Media Vision Pro Audio Spectrum 16 (and the 16D, and the
 * cards of that family, such as the Pro Audio Studio 16), playing what
 * sound.c mixes: 8-bit stereo or mono up to 44 kHz, or 16-bit where the card's
 * DMA channel is a 16-bit one (5 to 7).
 *
 * The card is looked for at the addresses it can have (388h, 384h, 38Ch,
 * 288h). It has to have been set up before the game starts, which is what
 * its DOS driver (MVSOUND.SYS) does: that is where the IRQ and DMA channel
 * come from, read back from the card's own registers. A PAS+ (the first of
 * them) has no PCM of this kind and is not taken.
 *
 * Every register of the card is at a 16-bit port, the address it would have
 * at 388h plus the difference to where the card is. The ones used, and the
 * order of using them, are those of the Linux OSS driver (pas2_card.c and
 * pas2_pcm.c, Hannu Savolainen, GPL-2.0), the only description of them to
 * hand: the sample rate is a timer counting down from 1193180 Hz, a second
 * timer counts the samples of a half buffer and makes the interrupt.
 *
 * Not yet tried on a card, nor in an emulator (none of those at hand has one).
 */

#include "snd_dos.h"
#include "snd_isa.h"

#include <dos.h>
#include <pc.h>
#include <stdlib.h>
#include <string.h>
#include <sys/farptr.h>
#include <time.h>

/* The registers, as at base 388h. */
enum {
    R_INT_STATUS = 0x0B89,   /* read: what interrupted; write it back to clear */
    R_FILTER     = 0x0B8A,   /* the anti-aliasing filter, mute (20h), the timers' gates (40h, 80h) */
    R_INT_MASK   = 0x0B8B,   /* write: what may interrupt (08h: the sample counter); read: board id */
    R_RATE       = 0x1388,   /* the sample rate timer's counter */
    R_COUNT      = 0x1389,   /* the sample counter's counter */
    R_TIMER_CTL  = 0x138B,
    R_PCM        = 0x0F8A,   /* 40h: running, 10h: playing, 20h: mono */
    R_SYSCONF_2  = 0x8389,   /* 04h: 16-bit samples */
    R_DMA        = 0xF389,   /* the DMA channel, as the card names it */
    R_IRQ        = 0xF38A,   /* the interrupt line, as the card names it */
    R_MODEL      = 0xFF88
};
#define INT_PCM    0x08
#define PCM_RUN    0x40
#define PCM_PLAY   0x10
#define PCM_MONO   0x20
#define FILTER_ON  0x20 /* not muted */
#define TIMER_CLOCK 1193180L

static unsigned shift; /* where the card is, from 388h */
static int irq, dma;
static bool opened, bits16;
static sound_format_t format;
static isa_irq irq_line;
static unsigned long buf_linear;
static unsigned half_bytes, half_frames;
static int dos_selector;
static volatile int half;
static volatile unsigned isr_count;

static uint8_t rd(unsigned reg)
{
    return inportb((unsigned short)(reg + shift));
}

static void wr(unsigned reg, uint8_t v)
{
    outportb((unsigned short)(reg + shift), v);
}

/* What the card's registers say, as lines and channels. */
static int irq_of(int code)
{
    static const int lines[] = { -1, 9, 3, 4, 5, 6, 7, 10, 11, 12, 14, 15 };
    return code >= 1 && code <= 11 ? lines[code] : -1;
}

static int dma_of(int code)
{
    static const int channels[] = { -1, 1, 2, 3, 0, 5, 6, 7 };
    return code >= 1 && code <= 7 ? channels[code] : -1;
}

/* The anti-aliasing filter's bits for a rate (values of Media Vision's SDK). */
static uint8_t filter_for(int ticks_per_second)
{
    if (ticks_per_second >= 2 * 17897)
        return 0x01;
    if (ticks_per_second >= 2 * 15909)
        return 0x02;
    if (ticks_per_second >= 2 * 11931)
        return 0x09;
    if (ticks_per_second >= 2 * 8948)
        return 0x11;
    if (ticks_per_second >= 2 * 5965)
        return 0x19;
    return 0x04;
}

static bool pas_at(unsigned base)
{
    shift = base - 0x388;
    const uint8_t id = rd(R_INT_MASK);
    if (id == 0xFF) /* nothing answers */
        return false;
    /* The revision bits of a PAS16 can't be changed; an older card's can. */
    wr(R_INT_MASK, id ^ 0xE0);
    const uint8_t again = rd(R_INT_MASK);
    wr(R_INT_MASK, id);
    if (again != id)
        return false;
    const uint8_t model = rd(R_MODEL); /* 3: PAS16, 4: PAS16D */
    return model == 3 || model == 4;
}

static bool pas_detect(plat_sound_caps_t *caps)
{
    static const unsigned bases[] = { 0x388, 0x384, 0x38C, 0x288 };
    bool found = false;
    for (int i = 0; i < 4 && !found; i++)
        found = pas_at(bases[i]);
    if (!found)
        return false;
    irq = irq_of(rd(R_IRQ) & 0x0F);
    dma = dma_of(rd(R_DMA) & 0x07);
    if (irq < 0 || dma < 0) /* not set up by its driver */
        return false;
    strcpy(caps->name, "PAS16");
    caps->max_rate_mono = 44100;
    caps->max_rate_stereo = 44100;
    return true;
}

static void fill_half(int which)
{
    isa_fill(buf_linear + (unsigned long)which * half_bytes, (int)half_frames, half_bytes, &format);
}

static unsigned pas_interrupts(void)
{
    return isr_count;
}

static void pas_isr(void)
{
    const uint8_t status = rd(R_INT_STATUS);
    wr(R_INT_STATUS, status); /* clears them */
    if (status & INT_PCM) {
        isr_count++;
        /* The card has moved on to the other half: mix the one it played. */
        int done = half;
        half ^= 1;
        fill_half(done);
    }
    isa_irq_end(irq);
}

static void pcm_stop(void)
{
    wr(R_PCM, rd(R_PCM) & ~PCM_RUN);
    wr(R_INT_MASK, 0);
    wr(R_FILTER, rd(R_FILTER) & ~0xC0);
}

static bool pas_open(int rate, bool stereo)
{
    if (opened)
        return false;
    const int nch = stereo ? 2 : 1;
    bits16 = dma >= 5; /* a 16-bit channel moves words, so the samples are words */
    /* The timer gives every sample (not every frame) its tick. */
    long divisor = (TIMER_CLOCK + (long)rate * nch / 2) / ((long)rate * nch);
    if (divisor < 2)
        divisor = 2;
    const int actual = (int)(TIMER_CLOCK / divisor / nch);
    format = (sound_format_t){ actual, stereo, bits16 };
    /* About 1/50 s per half. */
    half_frames = (unsigned)(actual / 50) & ~31u;
    if (half_frames < 64)
        half_frames = 64;
    half_bytes = half_frames * (unsigned)nch * (bits16 ? 2u : 1u);
    if (half_bytes > ISA_BLOCK_MAX)
        return false;
    buf_linear = isa_dma_alloc(half_bytes * 2, bits16 ? 0x20000ul : 0x10000ul, &dos_selector);
    if (!buf_linear)
        return false;
    if (!isa_irq_install(&irq_line, irq, pas_isr)) {
        __dpmi_free_dos_memory(dos_selector);
        return false;
    }

    wr(R_INT_MASK, 0);
    wr(R_PCM, rd(R_PCM) & ~PCM_RUN);
    /* The sample rate timer: counter 0, both bytes, rate generator. */
    wr(R_FILTER, (uint8_t)(FILTER_ON | filter_for(actual * nch)));
    wr(R_TIMER_CTL, 0x34);
    wr(R_RATE, (uint8_t)divisor);
    wr(R_RATE, (uint8_t)(divisor >> 8));
    wr(R_SYSCONF_2, (uint8_t)((rd(R_SYSCONF_2) & ~0x04) | (bits16 ? 0x04 : 0)));
    wr(R_PCM, (uint8_t)(((rd(R_PCM) & ~(PCM_RUN | PCM_MONO)) | 0x80 | 0x08 | 0x01 | PCM_PLAY) |
                        (stereo ? 0 : PCM_MONO)));
    /* The sample counter: counter 1, rate generator, the samples of a half buffer. */
    const unsigned ticks = half_frames * (unsigned)nch;
    wr(R_FILTER, rd(R_FILTER) & ~0x80);
    wr(R_TIMER_CTL, 0x74);
    wr(R_COUNT, (uint8_t)ticks);
    wr(R_COUNT, (uint8_t)(ticks >> 8));
    wr(R_FILTER, rd(R_FILTER) | 0x80);

    half = 0;
    isr_count = 0;
    fill_half(0);
    fill_half(1);
    isa_dma_start(dma, buf_linear, half_bytes * 2, true);
    wr(R_INT_STATUS, INT_PCM); /* no old interrupt waits */
    wr(R_INT_MASK, INT_PCM);
    wr(R_FILTER, rd(R_FILTER) | 0xC0);
    wr(R_PCM, rd(R_PCM) | PCM_RUN);
    opened = true;
    return true;
}

static void pas_close(void)
{
    if (!opened)
        return;
    pcm_stop();
    isa_dma_stop(dma);
    isa_irq_remove(&irq_line);
    wr(R_SYSCONF_2, (uint8_t)(rd(R_SYSCONF_2) & ~0x04)); /* 8-bit samples, as it was */
    __dpmi_free_dos_memory(dos_selector);
    opened = false;
}

/* sound.c does its mixing: the card only plays it. */
const snd_dos_driver_t snd_pas = {
    .id = SND_DOS_PAS, .detect = pas_detect, .open = pas_open, .close = pas_close,
    .interrupts = pas_interrupts,
};
