/*
 * Sound effects on a Sound Blaster, playing what sound.c mixes.
 *
 * The card is found through the BLASTER variable (A220 I7 D1 H5); an IRQ or
 * DMA channel it doesn't give is asked of the card (SB16) or found by trying
 * them. What the card can do comes from its DSP version:
 *
 *   1.xx  Sound Blaster 1.0/1.5   8-bit mono, up to 22 kHz, one block at a time
 *   2.00  Sound Blaster 1.5/2.0   8-bit mono, up to 22 kHz, auto-init DMA
 *   2.01+ Sound Blaster 2.0       8-bit mono, up to 44 kHz (high speed)
 *   3.xx  Sound Blaster Pro       8-bit, mono up to 44 kHz, stereo up to 22 kHz
 *   4.xx  Sound Blaster 16 / AWE  16-bit (8-bit without a 16-bit DMA
 *                                 channel), mono or stereo up to 44 kHz
 *
 * A DMA buffer in conventional memory is played over and over in two
 * halves; at the end of each half the card interrupts and the half just
 * played is mixed again. All program memory is locked (plat_dos.c), so
 * the interrupt can use anything.
 */

#include "snd_dos.h"
#include "sound.h"

#include <dos.h>
#include <dpmi.h>
#include <go32.h>
#include <pc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/farptr.h>
#include <sys/movedata.h>
#include <time.h>

static unsigned sb_port;
static int sb_irq, sb_dma8, sb_dma16;
static int dsp_major, dsp_minor;

/* Playing */
static sound_format_t format;
static bool opened, bits16, single_cycle, high_speed;
static int dma_chan;
static unsigned long buf_linear;   /* DMA buffer: two halves */
static unsigned half_bytes, half_frames;
static int dos_selector;
static volatile int half;          /* the half the card plays now */
static volatile bool priming, primed;
static uint8_t mixbuf[8192];       /* one half, mixed before copying */
static _go32_dpmi_seginfo old_isr, new_isr;
static uint8_t old_mask;
static uint8_t old_mixer_0e;

/* --- the BLASTER variable ------------------------------------------------------------- */

/* The value after `key` (hex for A, decimal for I, D, H), or `def`. */
static int blaster(char key, int def, int base)
{
    const char *env = getenv("BLASTER");
    for (const char *p = env; p && *p; p++) {
        if ((*p == key || *p == key + 32) && (p == env || p[-1] == ' ' || p[-1] == '\t')) {
            int v = 0, digits = 0;
            for (p++; *p && *p != ' ' && *p != '\t'; p++) {
                int c = *p;
                int d = c >= '0' && c <= '9' ? c - '0'
                      : base == 16 && c >= 'a' && c <= 'f' ? c - 'a' + 10
                      : base == 16 && c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
                if (d < 0)
                    break;
                v = v * base + d;
                digits++;
            }
            return digits ? v : def;
        }
    }
    return def;
}

/* --- the DSP --------------------------------------------------------------------------- */

static bool dsp_write(uint8_t v)
{
    for (long i = 0; i < 65536; i++)
        if (!(inportb(sb_port + 0xC) & 0x80)) {
            outportb(sb_port + 0xC, v);
            return true;
        }
    return false;
}

static int dsp_read(void)
{
    for (long i = 0; i < 65536; i++)
        if (inportb(sb_port + 0xE) & 0x80)
            return inportb(sb_port + 0xA);
    return -1;
}

static bool dsp_reset(void)
{
    outportb(sb_port + 6, 1);
    for (int i = 0; i < 32; i++) /* at least 3 us */
        inportb(sb_port + 6);
    outportb(sb_port + 6, 0);
    uclock_t end = uclock() + UCLOCKS_PER_SEC / 10;
    while (uclock() < end)
        if ((inportb(sb_port + 0xE) & 0x80) && inportb(sb_port + 0xA) == 0xAA)
            return true;
    return false;
}

static void mixer_write(uint8_t reg, uint8_t v)
{
    outportb(sb_port + 4, reg);
    outportb(sb_port + 5, v);
}

static uint8_t mixer_read(uint8_t reg)
{
    outportb(sb_port + 4, reg);
    return inportb(sb_port + 5);
}

/* --- DMA ------------------------------------------------------------------------------- */

/* Programs a DMA channel to read `bytes` from `linear` (auto-init: over
   and over). */
static void dma_start(int ch, unsigned long linear, unsigned bytes, bool auto_init)
{
    uint8_t mode = (uint8_t)(0x48 | (auto_init ? 0x10 : 0)); /* single, read */
    if (ch < 4) {
        static const uint8_t page[4] = { 0x87, 0x83, 0x81, 0x82 };
        unsigned count = bytes - 1;
        outportb(0x0A, (uint8_t)(0x04 | ch));
        outportb(0x0C, 0);
        outportb(0x0B, (uint8_t)(mode | ch));
        outportb(ch * 2, (uint8_t)linear);
        outportb(ch * 2, (uint8_t)(linear >> 8));
        outportb(page[ch], (uint8_t)(linear >> 16));
        outportb(ch * 2 + 1, (uint8_t)count);
        outportb(ch * 2 + 1, (uint8_t)(count >> 8));
        outportb(0x0A, (uint8_t)ch);
    } else {
        static const uint8_t page[4] = { 0, 0x8B, 0x89, 0x8A };
        int c = ch - 4;
        unsigned words = bytes / 2 - 1;
        unsigned offset = (unsigned)(linear >> 1);
        outportb(0xD4, (uint8_t)(0x04 | c));
        outportb(0xD8, 0);
        outportb(0xD6, (uint8_t)(mode | c));
        outportb(0xC0 + c * 4, (uint8_t)offset);
        outportb(0xC0 + c * 4, (uint8_t)(offset >> 8));
        outportb(page[c], (uint8_t)((linear >> 16) & 0xFE));
        outportb(0xC2 + c * 4, (uint8_t)words);
        outportb(0xC2 + c * 4, (uint8_t)(words >> 8));
        outportb(0xD4, (uint8_t)c);
    }
}

static void dma_stop(int ch)
{
    if (ch < 4)
        outportb(0x0A, (uint8_t)(0x04 | ch));
    else
        outportb(0xD4, (uint8_t)(0x04 | (ch - 4)));
}

/* --- finding the IRQ and DMA channel --------------------------------------------------- */

/* The IRQ lines a card may use, as bits of the two interrupt controllers'
   request registers: IRQ 5 and 7 on the first, 9 and 10 on the second. */
#define PROBE_MASK1 0xA0
#define PROBE_MASK2 0x06
#define PROBE_BYTES 32

/* Lines asking for service now, the second controller's in the high byte. */
static unsigned irq_requests(void)
{
    outportb(0x20, 0x0A); /* read the request register */
    outportb(0xA0, 0x0A);
    return (unsigned)(inportb(0x20) & PROBE_MASK1) | (unsigned)(inportb(0xA0) & PROBE_MASK2) << 8;
}

static void wait_us(unsigned us)
{
    uclock_t end = uclock() + (uclock_t)us * UCLOCKS_PER_SEC / 1000000;
    while (uclock() < end)
        ;
}

static bool alloc_buffer(unsigned bytes);

/* Plays a few silent samples on each 8-bit DMA channel in turn (or on
   `*dma`, if known): the transfer only ends on the card's own channel, and
   then its interrupt line shows which IRQ it has. The interrupts are
   masked meanwhile, so no handler is needed. */
static void sb_probe(int *irq, int *dma)
{
    static const int channels[] = { 1, 3, 0 };
    bits16 = false;
    if (!alloc_buffer(PROBE_BYTES))
        return;
    for (int i = 0; i < PROBE_BYTES; i++)
        _farpokeb(_dos_ds, buf_linear + i, 0x80);
    uint8_t mask1 = inportb(0x21), mask2 = inportb(0xA1);
    outportb(0x21, (uint8_t)(mask1 | PROBE_MASK1));
    outportb(0xA1, (uint8_t)(mask2 | PROBE_MASK2));
    for (int i = 0; i < 3; i++) {
        int ch = *dma >= 0 ? *dma : channels[i];
        if (!dsp_reset())
            break;
        dsp_write(0xD3); /* speaker off */
        unsigned before = irq_requests();
        dma_start(ch, buf_linear, PROBE_BYTES, false);
        dsp_write(0x40); /* 8000 Hz */
        dsp_write(256 - 125);
        dsp_write(0x14);
        dsp_write(PROBE_BYTES - 1);
        dsp_write(0);
        unsigned seen = 0;
        uclock_t end = uclock() + UCLOCKS_PER_SEC / 50;
        while (!seen && uclock() < end)
            seen = irq_requests() & ~before;
        inportb(sb_port + 0xE); /* acknowledge */
        dma_stop(ch);
        wait_us(10);
        if (seen) {
            *irq = seen & 0x20 ? 5 : seen & 0x80 ? 7 : seen & 0x200 ? 9 : 10;
            *dma = ch;
            break;
        }
        if (*dma >= 0)
            break;
    }
    dsp_reset();
    outportb(0x21, mask1);
    outportb(0xA1, mask2);
    __dpmi_free_dos_memory(dos_selector);
}

/* Fills in what BLASTER didn't say (-1). */
static void sb_find_settings(void)
{
    if (dsp_major >= 4) { /* an SB16 keeps its settings in the mixer */
        uint8_t i = mixer_read(0x80), d = mixer_read(0x81);
        if (sb_irq < 0 && i != 0xFF)
            sb_irq = i & 2 ? 5 : i & 4 ? 7 : i & 1 ? 9 : i & 8 ? 10 : -1;
        if (sb_dma8 < 0 && d != 0xFF)
            sb_dma8 = d & 2 ? 1 : d & 8 ? 3 : d & 1 ? 0 : -1;
        if (sb_dma16 < 0 && d != 0xFF)
            sb_dma16 = d & 0x20 ? 5 : d & 0x40 ? 6 : d & 0x80 ? 7 : -1;
    }
    if (sb_irq < 0 || sb_dma8 < 0) {
        int irq = sb_irq, dma = sb_dma8;
        sb_probe(&irq, &dma);
        if (sb_irq < 0)
            sb_irq = irq;
        if (sb_dma8 < 0)
            sb_dma8 = dma;
    }
    /* Nothing answered: the usual settings. */
    if (sb_irq < 0)
        sb_irq = 7;
    if (sb_dma8 < 0)
        sb_dma8 = 1;
}

/* --- the interrupt --------------------------------------------------------------------- */

static void start_block(void)
{
    /* DSP 1.xx: one block at a time, restarted at each interrupt. */
    unsigned len = half_bytes - 1;
    dsp_write(0x14);
    dsp_write((uint8_t)len);
    dsp_write((uint8_t)(len >> 8));
}

static void fill_half(int which)
{
    sound_mix(mixbuf, (int)half_frames, &format);
    movedata(_my_ds(), (unsigned)mixbuf, _dos_ds, buf_linear + (unsigned long)which * half_bytes,
             half_bytes);
}

static void sb_isr(void)
{
    if (priming) {
        primed = true;
    } else {
        if (single_cycle)
            start_block(); /* first, to keep the gap short */
        /* The card has moved on to the other half: mix the one it played. */
        int done = half;
        half ^= 1;
        fill_half(done);
    }
    inportb(sb_port + (bits16 ? 0xF : 0xE)); /* acknowledge */
    if (sb_irq >= 8)
        outportb(0xA0, 0x20);
    outportb(0x20, 0x20);
}

static int irq_vector(void)
{
    return sb_irq < 8 ? 8 + sb_irq : 0x70 + sb_irq - 8;
}

static unsigned pic_port(void)
{
    return sb_irq < 8 ? 0x21 : 0xA1;
}

static bool install_isr(void)
{
    _go32_dpmi_get_protected_mode_interrupt_vector(irq_vector(), &old_isr);
    new_isr.pm_offset = (unsigned long)sb_isr;
    new_isr.pm_selector = _go32_my_cs();
    if (_go32_dpmi_allocate_iret_wrapper(&new_isr) != 0)
        return false;
    disable();
    _go32_dpmi_set_protected_mode_interrupt_vector(irq_vector(), &new_isr);
    old_mask = inportb(pic_port());
    outportb(pic_port(), (uint8_t)(old_mask & ~(1 << (sb_irq & 7))));
    if (sb_irq >= 8)
        outportb(0x21, (uint8_t)(inportb(0x21) & ~0x04)); /* the cascade */
    enable();
    return true;
}

static void remove_isr(void)
{
    disable();
    uint8_t m = inportb(pic_port());
    outportb(pic_port(), (uint8_t)((m & ~(1 << (sb_irq & 7))) | (old_mask & (1 << (sb_irq & 7)))));
    _go32_dpmi_set_protected_mode_interrupt_vector(irq_vector(), &old_isr);
    enable();
    _go32_dpmi_free_iret_wrapper(&new_isr);
}

/* --- the driver ------------------------------------------------------------------------ */

static bool sb_detect(plat_sound_caps_t *caps)
{
    sb_port = (unsigned)blaster('A', 0x220, 16);
    sb_irq = blaster('I', -1, 10);
    sb_dma8 = blaster('D', -1, 10);
    sb_dma16 = blaster('H', -1, 10);
    if (!dsp_reset() || !dsp_write(0xE1))
        return false;
    dsp_major = dsp_read();
    dsp_minor = dsp_read();
    if (dsp_major < 1)
        return false;
    sb_find_settings();
    if (sb_irq == 2)
        sb_irq = 9;
    if (sb_irq < 2 || sb_irq > 15 || sb_dma8 < 0 || sb_dma8 > 3)
        return false;
    if (sb_dma16 < 5 || sb_dma16 > 7)
        sb_dma16 = -1;
    if (dsp_major == 1) {
        snprintf(caps->name, sizeof caps->name, "SB 1.0");
        caps->max_rate_mono = 22050;
        caps->max_rate_stereo = 0;
    } else if (dsp_major == 2) {
        snprintf(caps->name, sizeof caps->name, "SB 2.0");
        caps->max_rate_mono = dsp_minor >= 1 ? 44100 : 22050; /* 2.01: high speed */
        caps->max_rate_stereo = 0;
    } else if (dsp_major == 3) {
        snprintf(caps->name, sizeof caps->name, dsp_minor >= 1 ? "SB PRO 2" : "SB PRO");
        caps->max_rate_mono = 44100;
        caps->max_rate_stereo = 22050;
    } else {
        snprintf(caps->name, sizeof caps->name, "SB16");
        caps->max_rate_mono = 44100;
        caps->max_rate_stereo = 44100;
    }
    return true;
}

/* Conventional memory for `bytes` of DMA buffer that doesn't cross a 64 KB
   (8-bit DMA) or 128 KB (16-bit) boundary. */
static bool alloc_buffer(unsigned bytes)
{
    unsigned long boundary = bits16 ? 0x20000ul : 0x10000ul;
    int seg = __dpmi_allocate_dos_memory((int)((bytes * 2 + 15) / 16), &dos_selector);
    if (seg < 0)
        return false;
    unsigned long lin = (unsigned long)seg * 16;
    if ((lin & ~(boundary - 1)) != ((lin + bytes - 1) & ~(boundary - 1)))
        lin = (lin + bytes - 1) & ~(boundary - 1); /* the next boundary, still inside */
    buf_linear = lin;
    return true;
}

static bool sb_open(int rate, bool stereo)
{
    if (opened || !dsp_reset())
        return false;
    int nch = stereo ? 2 : 1;
    if (dsp_major < 3)
        stereo = false, nch = 1;
    bits16 = dsp_major >= 4 && sb_dma16 >= 5;
    dma_chan = bits16 ? sb_dma16 : sb_dma8;
    single_cycle = dsp_major == 1;
    high_speed = false;

    /* The rate as the card will play it. */
    int actual = rate;
    uint8_t tc = 0;
    if (dsp_major < 4) {
        tc = (uint8_t)(256 - 1000000 / (nch * rate));
        actual = 1000000 / (256 - tc) / nch;
        high_speed = nch * rate > 22050 + 1000;
    }
    format = (sound_format_t){ actual, stereo, bits16 };

    /* About 1/50 s per half. */
    half_frames = (unsigned)(actual / 50) & ~31u;
    if (half_frames < 64)
        half_frames = 64;
    half_bytes = half_frames * (unsigned)nch * (bits16 ? 2 : 1);
    if (half_bytes > sizeof mixbuf)
        return false;
    if (!alloc_buffer(half_bytes * 2))
        return false;
    if (!install_isr()) {
        __dpmi_free_dos_memory(dos_selector);
        return false;
    }

    if (dsp_major == 3) {
        old_mixer_0e = mixer_read(0x0E);
        /* Stereo bit, and the output filter off (it would muffle stereo). */
        mixer_write(0x0E, (uint8_t)(stereo ? (old_mixer_0e | 0x22) : (old_mixer_0e & ~0x02)));
        if (stereo) {
            /* The SB Pro starts stereo on the wrong side unless a single
               silent byte goes out first. */
            _farpokeb(_dos_ds, buf_linear, 0x80);
            primed = false;
            priming = true;
            dma_start(dma_chan, buf_linear, 1, false);
            dsp_write(0x14);
            dsp_write(0);
            dsp_write(0);
            uclock_t end = uclock() + UCLOCKS_PER_SEC / 10;
            while (!primed && uclock() < end)
                ;
            priming = false;
        }
    }

    half = 0;
    fill_half(0);
    fill_half(1);
    dma_start(dma_chan, buf_linear, half_bytes * 2, true);

    if (dsp_major < 4)
        dsp_write(0xD1); /* speaker on */
    if (dsp_major >= 4) {
        unsigned samples = half_frames * (unsigned)nch - 1;
        dsp_write(0x41); /* output rate */
        dsp_write((uint8_t)(actual >> 8));
        dsp_write((uint8_t)actual);
        if (bits16) {
            dsp_write(0xB6); /* 16-bit, auto-init, FIFO on */
            dsp_write(stereo ? 0x30 : 0x10); /* signed */
        } else {
            dsp_write(0xC6); /* 8-bit, auto-init, FIFO on */
            dsp_write(stereo ? 0x20 : 0x00); /* unsigned */
        }
        dsp_write((uint8_t)samples);
        dsp_write((uint8_t)(samples >> 8));
    } else {
        unsigned len = half_bytes - 1;
        dsp_write(0x40); /* time constant */
        dsp_write(tc);
        if (single_cycle) {
            start_block();
        } else {
            dsp_write(0x48); /* block size */
            dsp_write((uint8_t)len);
            dsp_write((uint8_t)(len >> 8));
            dsp_write(high_speed ? 0x90 : 0x1C); /* auto-init, high speed or not */
        }
    }
    opened = true;
    return true;
}

static void sb_close(void)
{
    if (!opened)
        return;
    if (dsp_major >= 4) {
        dsp_write(bits16 ? 0xD5 : 0xD0); /* pause */
        dsp_write(bits16 ? 0xD9 : 0xDA); /* end auto-init */
    } else if (!high_speed) {
        dsp_write(0xD0);
    }
    dsp_reset(); /* the only way out of high-speed mode */
    if (dsp_major < 4)
        dsp_write(0xD3); /* speaker off */
    if (dsp_major == 3)
        mixer_write(0x0E, old_mixer_0e);
    dma_stop(dma_chan);
    remove_isr();
    __dpmi_free_dos_memory(dos_selector);
    opened = false;
}

/* sound.c does its mixing: the card only plays it. */
const snd_dos_driver_t snd_sb = {
    .id = SND_DOS_SB, .detect = sb_detect, .open = sb_open, .close = sb_close,
};
