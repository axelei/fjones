/*
 * Sound effects on a Windows Sound System card, or one with such a mode (an
 * AD1848 or CS4231 codec at 530h, 604h, E80h or F40h), playing what sound.c
 * mixes: 16-bit, mono or stereo up to 44 kHz.
 *
 * No environment variable says where these cards are, so the addresses are
 * tried. Microsoft's own board (version 4 at base+3) takes its IRQ and DMA
 * channel from a register; the others were set up before the game started.
 * Either way the two are then found by playing a few silent samples.
 *
 * The codec's registers are reached through an index at base+4 and data at
 * base+5; base+6 is the interrupt's status.
 */

#include "snd_dos.h"
#include "snd_isa.h"

#include <dos.h>
#include <pc.h>
#include <stdlib.h>
#include <string.h>
#include <sys/farptr.h>
#include <time.h>

#define MCE  0x40 /* in the index: the format registers can change */
#define INIT 0x80 /* the codec is busy */

/* Codec registers. */
enum {
    R_LEFT_DAC = 6, R_RIGHT_DAC, R_FORMAT, R_INTERFACE, R_PIN, R_TEST, R_MISC,
    R_COUNT_HI = 14, R_COUNT_LO
};
#define PLAY   0x01 /* interface: play, */
#define SINGLE 0x04 /* on one DMA channel */

static unsigned base;
static int irq, dma = -1;
static isa_irq irq_line;
static sound_format_t format;
static bool opened;
static unsigned long buf_linear; /* DMA buffer: two halves */
static unsigned half_bytes, half_frames;
static int dos_selector;
static volatile int half;

static bool wait_ready(void)
{
    uclock_t end = uclock() + UCLOCKS_PER_SEC / 4;
    while (inportb(base + 4) & INIT)
        if (uclock() > end)
            return false;
    return true;
}

static void codec_write(int reg, uint8_t v)
{
    outportb(base + 4, (uint8_t)reg);
    outportb(base + 5, v);
}

static uint8_t codec_read(int reg)
{
    outportb(base + 4, (uint8_t)reg);
    return inportb(base + 5);
}

/* The sample format can only change in MCE mode, after which the codec may
   calibrate itself for a while. */
static void set_format(uint8_t v)
{
    wait_ready();
    codec_write(MCE | R_INTERFACE, SINGLE); /* no calibration, not playing */
    codec_write(MCE | R_FORMAT, v);
    inportb(base + 5);
    wait_ready();
    outportb(base + 4, R_TEST);
    isa_wait_us(1000);
    uclock_t end = uclock() + UCLOCKS_PER_SEC / 4;
    while ((codec_read(R_TEST) & 0x20) && uclock() < end) /* calibrating */
        ;
}

/* Plays `frames` frames a block, with an interrupt at the end of each. */
static void start(unsigned frames)
{
    codec_write(R_PIN, 0x02); /* interrupt on */
    codec_write(R_COUNT_LO, (uint8_t)(frames - 1));
    codec_write(R_COUNT_HI, (uint8_t)((frames - 1) >> 8));
    outportb(base + 6, 0);
    codec_write(R_INTERFACE, SINGLE | PLAY);
}

static void stop(void)
{
    codec_write(R_INTERFACE, SINGLE);
    codec_write(R_PIN, 0x00);
    outportb(base + 6, 0);
}

static bool codec_present(void)
{
    if (inportb(base + 4) == 0xFF || !wait_ready() || (codec_read(R_MISC) & 0x0F) != 0x0A)
        return false;
    codec_write(R_COUNT_LO, 0x45);
    codec_write(R_COUNT_HI, 0xAA);
    return codec_read(R_COUNT_LO) == 0x45 && codec_read(R_COUNT_HI) == 0xAA;
}

/* The IRQ lines a card may use (bit n: IRQ n): 5, 7, 9, 10 and 11. */
#define PROBE_LINES 0x0EA0
#define PROBE_BYTES 64

/* Plays a little silence on each DMA channel in turn: it only ends on the
   card's own, and then its interrupt line shows which IRQ it has. The lines
   are masked meanwhile, so no handler is needed. */
static bool probe(int first_dma)
{
    static const int channels[] = { -1, 1, 0, 3 };
    buf_linear = isa_dma_alloc(PROBE_BYTES, 0x10000ul, &dos_selector);
    if (!buf_linear)
        return false;
    for (int i = 0; i < PROBE_BYTES; i++)
        _farpokeb(_dos_ds, buf_linear + i, 0);
    uint8_t mask1 = inportb(0x21), mask2 = inportb(0xA1);
    outportb(0x21, (uint8_t)(mask1 | (PROBE_LINES & 0xFF)));
    outportb(0xA1, (uint8_t)(mask2 | PROBE_LINES >> 8));
    bool found = false;
    set_format(0x40 | 0x03); /* 16-bit mono, 11025 Hz */
    for (int i = 0; i < 4 && !found; i++) {
        int ch = i ? channels[i] : first_dma;
        if (ch < 0)
            continue;
        stop();
        unsigned before = isa_irq_requests(PROBE_LINES), seen = 0;
        isa_dma_start(ch, buf_linear, PROBE_BYTES, false);
        start(PROBE_BYTES / 2);
        uclock_t end = uclock() + UCLOCKS_PER_SEC / 20;
        while (!(seen && (inportb(base + 6) & 1)) && uclock() < end)
            seen |= isa_irq_requests(PROBE_LINES) & ~before;
        bool done = inportb(base + 6) & 1;
        stop();
        isa_dma_stop(ch);
        isa_wait_us(10);
        if (done && seen) {
            irq = seen & 0x20 ? 5 : seen & 0x80 ? 7 : seen & 0x200 ? 9 : seen & 0x400 ? 10 : 11;
            dma = ch;
            found = true;
        }
    }
    outportb(0x21, mask1);
    outportb(0xA1, mask2);
    __dpmi_free_dos_memory(dos_selector);
    return found;
}

static bool wss_detect(plat_sound_caps_t *caps)
{
    static const unsigned bases[] = { 0x530, 0x604, 0xE80, 0xF40 };
    base = 0;
    for (int i = 0; i < 4 && !base; i++) {
        base = bases[i];
        if (!codec_present())
            base = 0;
    }
    if (!base)
        return false;
    int want = -1;
    if ((inportb(base + 3) & 0x3F) == 0x04) {
        /* Microsoft's board: we choose. IRQ 9 (10h), DMA 1 (2), or DMA 0
           (1) if a Sound Blaster mode has channel 1. */
        const char *blaster = getenv("BLASTER");
        want = blaster && strstr(blaster, "D1") ? 0 : 1;
        outportb(base, (uint8_t)(0x10 | (want == 0 ? 1 : 2)));
    }
    if (!probe(want))
        return false;
    strcpy(caps->name, "WSS");
    caps->max_rate_mono = 44100;
    caps->max_rate_stereo = 44100;
    return true;
}

static void fill_half(int which)
{
    isa_fill(buf_linear + (unsigned long)which * half_bytes, (int)half_frames, half_bytes, &format);
}

static volatile unsigned isr_count;

static unsigned wss_interrupts(void)
{
    return isr_count;
}

static void wss_isr(void)
{
    isr_count++;
    outportb(base + 6, 0); /* acknowledge */
    /* The card has moved on to the other half: mix the one it played. */
    int done = half;
    half ^= 1;
    fill_half(done);
    isa_irq_end(irq);
}

static bool wss_open(int rate, bool stereo)
{
    if (opened)
        return false;
    /* The codec's divisors of its 16.9 MHz crystal. */
    uint8_t divisor = rate >= 33000 ? 0x0B : rate >= 16500 ? 0x07 : 0x03;
    int actual = rate >= 33000 ? 44100 : rate >= 16500 ? 22050 : 11025;
    format = (sound_format_t){ actual, stereo, true };
    /* About 1/50 s per half. */
    half_frames = (unsigned)(actual / 50) & ~31u;
    half_bytes = half_frames * (stereo ? 4 : 2);
    if (half_bytes > ISA_BLOCK_MAX)
        return false;
    buf_linear = isa_dma_alloc(half_bytes * 2, 0x10000ul, &dos_selector);
    if (!buf_linear)
        return false;
    if (!isa_irq_install(&irq_line, irq, wss_isr)) {
        __dpmi_free_dos_memory(dos_selector);
        return false;
    }
    stop();
    set_format((uint8_t)(0x40 | (stereo ? 0x10 : 0) | divisor));
    codec_write(R_LEFT_DAC, 0x00); /* full volume, not muted */
    codec_write(R_RIGHT_DAC, 0x00);
    half = 0;
    fill_half(0);
    fill_half(1);
    isa_dma_start(dma, buf_linear, half_bytes * 2, true);
    start(half_frames);
    opened = true;
    return true;
}

static void wss_close(void)
{
    if (!opened)
        return;
    codec_write(R_LEFT_DAC, 0x80); /* muted */
    codec_write(R_RIGHT_DAC, 0x80);
    stop();
    isa_dma_stop(dma);
    isa_irq_remove(&irq_line);
    __dpmi_free_dos_memory(dos_selector);
    opened = false;
}

/* sound.c does its mixing: the card only plays it. */
const snd_dos_driver_t snd_wss = {
    .id = SND_DOS_WSS, .detect = wss_detect, .open = wss_open, .close = wss_close,
    .interrupts = wss_interrupts,
};
