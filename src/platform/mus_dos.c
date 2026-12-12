/*
 * Music output on DOS.
 *
 *   MUS_AWE32   the EMU8000 of an AWE32/AWE64: our sample bank
 *               (music/awe32.bnk) is uploaded to the card's RAM and the
 *               32 voices are driven directly. A card without the RAM for it plays
 *               Creative's own instruments from the card's ROM, set up by
 *               the user's SYNTHGM.SBK (awe_sbk.c).
 *   MUS_OPL3    FM synthesis on an OPL3 (18 voices) or
 *   MUS_OPL2    an OPL2 (9 voices), with the DMXOPL instrument bank
 *               (music/genmidi.op2, the DMX "GENMIDI" format).
 *   MUS_MPU401  MIDI bytes to an MPU-401 in UART mode, for any General MIDI
 *               device (Sound Canvas, wavetable daughterboard, ...).
 *   MUS_GUS     a Gravis Ultrasound, with the AWE32's bank (mus_gus.c).
 *   MUS_OPL2LPT an OPL2 or OPL3 on the printer port (OPL2LPT, OPL3LPT).
 *   MUS_OPL3LPT They can't be detected: the OPLLPT variable names the port.
 *
 * Ports come from the BLASTER variable (A220 P330 E620 ...) or the usual
 * defaults. The song is advanced by the real-time clock's periodic
 * interrupt (IRQ 8) at 256 Hz, which leaves the PIT, the BIOS clock and
 * uclock() alone. All program memory is locked (see plat_dos.c), so the
 * interrupt can touch anything.
 */

#include "gus.h"
#include "awe_bank.h"
#include "mus_dos.h"
#include "music.h"
#include "opl_synth.h"
#include "pak.h"
#include "platform.h"

#include <dos.h>
#include <dpmi.h>
#include <go32.h>
#include <math.h>
#include <pc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/farptr.h>
#include <time.h>

static int device = MUS_NONE;
static int lock_depth;

static void (*send_fn)(uint8_t status, uint8_t d1, uint8_t d2);
static void (*tick_fn)(void); /* more to do 256 times a second */

/* --- BLASTER ------------------------------------------------------------------------- */

/* The hex value after `key` in BLASTER (A220 P330 E620), or `def`. */
static unsigned blaster(char key, unsigned def)
{
    const char *env = getenv("BLASTER");
    for (const char *p = env; p && *p; p++) {
        if ((*p == key || *p == key + 32) && (p == env || p[-1] == ' ')) {
            unsigned v = 0;
            for (p++; *p && *p != ' '; p++) {
                int c = *p;
                int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10
                      : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
                if (d < 0)
                    break;
                v = v * 16 + (unsigned)d;
            }
            return v;
        }
    }
    return def;
}

static void wait_ms(unsigned ms)
{
    uclock_t end = uclock() + (uclock_t)ms * UCLOCKS_PER_SEC / 1000;
    while (uclock() < end)
        ;
}

/* --- the clock: RTC periodic interrupt ----------------------------------------------- */

#define RTC_VECTOR 0x70
#define RTC_RATE   8   /* 32768 >> (8 - 1) = 256 Hz */
#define RTC_HZ     256

static _go32_dpmi_seginfo old_rtc, new_rtc;
static bool rtc_installed;
static uint8_t old_rtc_a, old_rtc_b, old_pic1, old_pic2;
static uint32_t rtc_frac;

static uint8_t cmos_read(uint8_t reg)
{
    outportb(0x70, (uint8_t)(0x80 | reg)); /* bit 7: NMI off while we're here */
    return inportb(0x71);
}

static void cmos_write(uint8_t reg, uint8_t v)
{
    outportb(0x70, (uint8_t)(0x80 | reg));
    outportb(0x71, v);
}

static void rtc_handler(void)
{
    cmos_read(0x0C); /* acknowledge, or it won't interrupt again */
    if (lock_depth == 0) {
        /* 1e6 / 256 = 3906.25 us: carry the quarters. */
        rtc_frac += 15625;
        music_advance(rtc_frac / 4);
        rtc_frac %= 4;
        if (tick_fn)
            tick_fn();
    }
    outportb(0xA0, 0x20);
    outportb(0x20, 0x20);
}

static bool start_clock(void)
{
    _go32_dpmi_get_protected_mode_interrupt_vector(RTC_VECTOR, &old_rtc);
    new_rtc.pm_offset = (unsigned long)rtc_handler;
    new_rtc.pm_selector = _go32_my_cs();
    if (_go32_dpmi_allocate_iret_wrapper(&new_rtc) != 0)
        return false;
    disable();
    _go32_dpmi_set_protected_mode_interrupt_vector(RTC_VECTOR, &new_rtc);
    old_rtc_a = cmos_read(0x0A);
    old_rtc_b = cmos_read(0x0B);
    cmos_write(0x0A, (uint8_t)((old_rtc_a & 0xF0) | RTC_RATE));
    cmos_write(0x0B, (uint8_t)(old_rtc_b | 0x40)); /* periodic interrupt on */
    cmos_read(0x0C);
    outportb(0x70, 0x0D); /* NMI back on */
    old_pic1 = inportb(0x21);
    old_pic2 = inportb(0xA1);
    outportb(0xA1, (uint8_t)(old_pic2 & ~0x01)); /* IRQ 8 */
    outportb(0x21, (uint8_t)(old_pic1 & ~0x04)); /* the cascade, IRQ 2 */
    enable();
    rtc_installed = true;
    return true;
}

static void stop_clock(void)
{
    if (!rtc_installed)
        return;
    disable();
    cmos_write(0x0B, old_rtc_b);
    cmos_write(0x0A, old_rtc_a);
    cmos_read(0x0C);
    outportb(0x70, 0x0D);
    outportb(0xA1, (uint8_t)((inportb(0xA1) & ~0x01) | (old_pic2 & 0x01)));
    _go32_dpmi_set_protected_mode_interrupt_vector(RTC_VECTOR, &old_rtc);
    enable();
    _go32_dpmi_free_iret_wrapper(&new_rtc);
    rtc_installed = false;
}

/* --- MPU-401 -------------------------------------------------------------------------- */

static unsigned mpu_port;

static bool mpu_ready(void)
{
    for (long i = 0; i < 100000; i++)
        if (!(inportb(mpu_port + 1) & 0x40))
            return true;
    return false;
}

/* Sends a command and waits up to 50 ms for its acknowledgement. */
static bool mpu_command(uint8_t cmd)
{
    if (!mpu_ready())
        return false;
    outportb(mpu_port + 1, cmd);
    uclock_t end = uclock() + UCLOCKS_PER_SEC / 20;
    while (uclock() < end)
        if (!(inportb(mpu_port + 1) & 0x80) && inportb(mpu_port) == 0xFE)
            return true;
    return false;
}

static void mpu_byte(uint8_t b)
{
    if (mpu_ready())
        outportb(mpu_port, b);
}

static void mpu_send(uint8_t status, uint8_t d1, uint8_t d2)
{
    uint8_t kind = status & 0xF0;
    mpu_byte(status);
    mpu_byte(d1);
    if (kind != 0xC0 && kind != 0xD0)
        mpu_byte(d2);
}

static bool mpu_open(void)
{
    mpu_port = blaster('P', 0x330);
    /* Nothing there reads as FFh. */
    if (inportb(mpu_port + 1) == 0xFF || !mpu_ready())
        return false;
    /* Reset (not acknowledged if it was in UART mode already, and some
       clones never acknowledge), then UART mode. The player chose this
       device, so a missing acknowledgement isn't taken as no device. */
    if (!mpu_command(0xFF))
        mpu_command(0xFF);
    mpu_command(0x3F);
    send_fn = mpu_send;
    return true;
}

static void mpu_close(void)
{
    mpu_command(0xFF);
}

/* The state of the 16 MIDI channels, for the voices below. */
midi_chan mus_chans[16];
#define chans mus_chans
static uint32_t voice_clock;

/* --- OPL2 / OPL3 ---------------------------------------------------------------------- */

/* The FM player itself is in opl_synth.c; this is the sound card's chip. */

#define OPL_PORT 0x388

static bool opl3;

static void opl_write(unsigned reg, uint8_t val)
{
    unsigned port = OPL_PORT + ((reg & 0x100) ? 2 : 0);
    outportb(port, (uint8_t)reg);
    for (int i = opl3 ? 2 : 6; i > 0; i--)
        inportb(OPL_PORT);
    outportb(port + 1, val);
    for (int i = opl3 ? 2 : 35; i > 0; i--)
        inportb(OPL_PORT);
}

/* Is there an OPL at 388h? Sets opl3 if it is an OPL3. */
static bool opl_detect(bool *is_opl3)
{
    opl3 = false;
    opl_write(0x04, 0x60);
    opl_write(0x04, 0x80);
    uint8_t s1 = inportb(OPL_PORT);
    opl_write(0x02, 0xFF);
    opl_write(0x04, 0x21);
    for (int i = 0; i < 200; i++)
        inportb(OPL_PORT); /* > 80 us */
    uint8_t s2 = inportb(OPL_PORT);
    opl_write(0x04, 0x60);
    opl_write(0x04, 0x80);
    if ((s1 & 0xE0) != 0 || (s2 & 0xE0) != 0xC0)
        return false;
    *is_opl3 = (s1 & 0x06) == 0;
    return true;
}

/* A real SB16 or AWE32 starts with the FM chip turned down in its mixer.
   While the FM plays the music, its volume there is turned all the way up;
   the music volume option does the rest. */
#define MIXER_FM_LEFT 0x34 /* the right one follows */
#define MIXER_FM_FULL 0xF8

static int fm_before[2] = { -1, -1 };

static void fm_volume(bool loud)
{
    /* Only a card that says it is one (T6 and up) has these registers. */
    if (blaster('T', 0) < 6)
        return;
    unsigned port = blaster('A', 0x220) + 4;
    for (int i = 0; i < 2; i++) {
        disable();
        outportb(port, (uint8_t)(MIXER_FM_LEFT + i));
        if (loud) {
            fm_before[i] = inportb(port + 1);
            outportb(port + 1, MIXER_FM_FULL);
        } else if (fm_before[i] >= 0) {
            outportb(port + 1, (uint8_t)fm_before[i]);
            fm_before[i] = -1;
        }
        enable();
    }
}

static bool opl_open(bool want_opl3)
{
    bool is3;
    if (!opl_detect(&is3) || (want_opl3 && !is3))
        return false;
    if (!opl_synth_load())
        return false;
    /* An OPL3 is put in the mode asked for, whatever it was left in: in
       OPL3 mode, notes played the OPL2 way come out silent. */
    opl3 = is3;
    if (is3)
        opl_write(0x105, want_opl3 ? 1 : 0);
    opl3 = want_opl3;
    opl_synth_start(want_opl3, opl_write);
    fm_volume(true);
    send_fn = opl_synth_send;
    return true;
}

static void opl_close(void)
{
    opl_synth_silence();
    if (opl3)
        opl_write(0x105, 0);
    fm_volume(false);
}

/* --- OPL2LPT / OPL3LPT ---------------------------------------------------------------- */

/* The chip hangs from the printer port: a byte goes on the data lines and a
   pulse of INIT writes it, STROBE and SELECT saying whether it is a register
   number (and in which of the OPL3's two banks) or a value. The sequences
   are those of pdewacht's ADLiPT. */

static unsigned lpt_port;

/* The port the OPLLPT variable names (1 to 3), 0 if it isn't set or the
   machine has no such port. It has to be asked for: whatever else is on the
   port, a printer say, would take the music as its own. */
static unsigned lpt_find(void)
{
    const char *env = getenv("OPLLPT");
    if (!env || env[0] < '1' || env[0] > '3')
        return 0;
    return _farpeekw(_dos_ds, 0x408 + 2 * (unsigned)(env[0] - '1')); /* the BIOS's list */
}

static void lpt_latch(uint8_t lines)
{
    outportb(lpt_port + 2, lines);
    outportb(lpt_port + 2, lines ^ 0x04); /* INIT low: write */
    outportb(lpt_port + 2, lines);
}

/* Each read of the port takes about a microsecond. */
static void lpt_wait(int reads)
{
    while (reads--)
        inportb(lpt_port + 2);
}

static void lpt_write(unsigned reg, uint8_t val)
{
    outportb(lpt_port, (uint8_t)reg);
    lpt_latch((reg & 0x100) ? 0x05 : 0x0D);
    lpt_wait(6); /* 3.3 us */
    outportb(lpt_port, val);
    lpt_latch(0x0C);
    lpt_wait(opl3 ? 6 : 35); /* an OPL2 needs 23 us here */
}

static bool lpt_open(bool want_opl3)
{
    lpt_port = lpt_find();
    if (!lpt_port || !opl_synth_load())
        return false;
    opl3 = want_opl3;
    if (opl3) {
        lpt_write(0x105, 1); /* OPL3 mode */
        lpt_write(0x104, 0); /* no four-operator voices */
    }
    opl_synth_start(want_opl3, lpt_write);
    send_fn = opl_synth_send;
    return true;
}

static void lpt_close(void)
{
    opl_synth_silence();
    if (opl3)
        lpt_write(0x105, 0);
}

/* --- AWE32 / EMU8000 ------------------------------------------------------------------ */

#define EMU_VOICES      30          /* 30 and 31 refresh the sample RAM */
#define EMU_DRAM_OFFSET 0x200000u   /* word address of the card's RAM */

static unsigned emu_base;

#define EMU_DATA0 (emu_base)
#define EMU_DATA1 (emu_base + 0x400)
#define EMU_DATA2 (emu_base + 0x402)
#define EMU_DATA3 (emu_base + 0x800)
#define EMU_PTR   (emu_base + 0x802)
#define CMD(reg, ch) ((unsigned)(((reg) << 5) | (ch)))

static void emu_w(unsigned port, unsigned cmd, unsigned val)
{
    outportw(EMU_PTR, (unsigned short)cmd);
    outportw(port, (unsigned short)val);
}

static void emu_dw(unsigned port, unsigned cmd, uint32_t val)
{
    outportw(EMU_PTR, (unsigned short)cmd);
    outportw(port, (unsigned short)val);
    outportw(port + 2, (unsigned short)(val >> 16));
}

static unsigned emu_r(unsigned port, unsigned cmd)
{
    outportw(EMU_PTR, (unsigned short)cmd);
    return inportw(port);
}

static uint32_t emu_rdw(unsigned port, unsigned cmd)
{
    outportw(EMU_PTR, (unsigned short)cmd);
    uint32_t lo = inportw(port);
    return lo | (uint32_t)inportw(port + 2) << 16;
}

/* Registers (EMU8000 Programmer's Guide; port, register, channel). */
#define CPF(ch, v)     emu_dw(EMU_DATA0, CMD(0, ch), v)
#define PTRX(ch, v)    emu_dw(EMU_DATA0, CMD(1, ch), v)
#define CVCF(ch, v)    emu_dw(EMU_DATA0, CMD(2, ch), v)
#define VTFT(ch, v)    emu_dw(EMU_DATA0, CMD(3, ch), v)
#define R0080(ch, v)   emu_dw(EMU_DATA0, CMD(4, ch), v)
#define R00A0(ch, v)   emu_dw(EMU_DATA0, CMD(5, ch), v)
#define PSST(ch, v)    emu_dw(EMU_DATA0, CMD(6, ch), v)
#define CSL(ch, v)     emu_dw(EMU_DATA0, CMD(7, ch), v)
#define CCCA(ch, v)    emu_dw(EMU_DATA1, CMD(0, ch), v)
#define HWCF4(v)       emu_dw(EMU_DATA1, CMD(1, 9), v)
#define HWCF5(v)       emu_dw(EMU_DATA1, CMD(1, 10), v)
#define HWCF6(v)       emu_dw(EMU_DATA1, CMD(1, 13), v)
#define SMALR(v)       emu_dw(EMU_DATA1, CMD(1, 20), v)
#define SMARR(v)       emu_dw(EMU_DATA1, CMD(1, 21), v)
#define SMALW(v)       emu_dw(EMU_DATA1, CMD(1, 22), v)
#define SMARW(v)       emu_dw(EMU_DATA1, CMD(1, 23), v)
#define SMLD(v)        emu_w(EMU_DATA1, CMD(1, 26), v)
#define HWCF1(v)       emu_w(EMU_DATA1, CMD(1, 29), v)
#define HWCF2(v)       emu_w(EMU_DATA1, CMD(1, 30), v)
#define HWCF3(v)       emu_w(EMU_DATA1, CMD(1, 31), v)
#define INIT1(ch, v)   emu_w(EMU_DATA1, CMD(2, ch), v)
#define INIT2(ch, v)   emu_w(EMU_DATA2, CMD(2, ch), v)
#define INIT3(ch, v)   emu_w(EMU_DATA1, CMD(3, ch), v)
#define INIT4(ch, v)   emu_w(EMU_DATA2, CMD(3, ch), v)
#define ENVVOL(ch, v)  emu_w(EMU_DATA1, CMD(4, ch), v)
#define DCYSUSV(ch, v) emu_w(EMU_DATA1, CMD(5, ch), v)
#define ENVVAL(ch, v)  emu_w(EMU_DATA1, CMD(6, ch), v)
#define DCYSUS(ch, v)  emu_w(EMU_DATA1, CMD(7, ch), v)
#define ATKHLDV(ch, v) emu_w(EMU_DATA2, CMD(4, ch), v)
#define LFO1VAL(ch, v) emu_w(EMU_DATA2, CMD(5, ch), v)
#define ATKHLD(ch, v)  emu_w(EMU_DATA2, CMD(6, ch), v)
#define LFO2VAL(ch, v) emu_w(EMU_DATA2, CMD(7, ch), v)
#define IP(ch, v)      emu_w(EMU_DATA3, CMD(0, ch), v)
#define IFATN(ch, v)   emu_w(EMU_DATA3, CMD(1, ch), v)
#define PEFE(ch, v)    emu_w(EMU_DATA3, CMD(2, ch), v)
#define FMMOD(ch, v)   emu_w(EMU_DATA3, CMD(3, ch), v)
#define TREMFRQ(ch, v) emu_w(EMU_DATA3, CMD(4, ch), v)
#define FM2FRQ2(ch, v) emu_w(EMU_DATA3, CMD(5, ch), v)
#define HWCF1_R()      emu_r(EMU_DATA1, CMD(1, 29))
#define HWCF2_R()      emu_r(EMU_DATA1, CMD(1, 30))
#define SMALW_R()      emu_rdw(EMU_DATA1, CMD(1, 22))
#define SMALR_R()      emu_rdw(EMU_DATA1, CMD(1, 20))
#define SMLD_R()       emu_r(EMU_DATA1, CMD(1, 26))
#define CVCF_R(ch)     emu_rdw(EMU_DATA0, CMD(2, ch))

/* Effect engine start-up values, from Creative's AWE32 Developer
   Information Pack (as used by every AWE driver). */
static const uint16_t init1[128] = {
    0x03ff, 0x0030, 0x07ff, 0x0130, 0x0bff, 0x0230, 0x0fff, 0x0330,
    0x13ff, 0x0430, 0x17ff, 0x0530, 0x1bff, 0x0630, 0x1fff, 0x0730,
    0x23ff, 0x0830, 0x27ff, 0x0930, 0x2bff, 0x0a30, 0x2fff, 0x0b30,
    0x33ff, 0x0c30, 0x37ff, 0x0d30, 0x3bff, 0x0e30, 0x3fff, 0x0f30,
    0x43ff, 0x0030, 0x47ff, 0x0130, 0x4bff, 0x0230, 0x4fff, 0x0330,
    0x53ff, 0x0430, 0x57ff, 0x0530, 0x5bff, 0x0630, 0x5fff, 0x0730,
    0x63ff, 0x0830, 0x67ff, 0x0930, 0x6bff, 0x0a30, 0x6fff, 0x0b30,
    0x73ff, 0x0c30, 0x77ff, 0x0d30, 0x7bff, 0x0e30, 0x7fff, 0x0f30,
    0x83ff, 0x0030, 0x87ff, 0x0130, 0x8bff, 0x0230, 0x8fff, 0x0330,
    0x93ff, 0x0430, 0x97ff, 0x0530, 0x9bff, 0x0630, 0x9fff, 0x0730,
    0xa3ff, 0x0830, 0xa7ff, 0x0930, 0xabff, 0x0a30, 0xafff, 0x0b30,
    0xb3ff, 0x0c30, 0xb7ff, 0x0d30, 0xbbff, 0x0e30, 0xbfff, 0x0f30,
    0xc3ff, 0x0030, 0xc7ff, 0x0130, 0xcbff, 0x0230, 0xcfff, 0x0330,
    0xd3ff, 0x0430, 0xd7ff, 0x0530, 0xdbff, 0x0630, 0xdfff, 0x0730,
    0xe3ff, 0x0830, 0xe7ff, 0x0930, 0xebff, 0x0a30, 0xefff, 0x0b30,
    0xf3ff, 0x0c30, 0xf7ff, 0x0d30, 0xfbff, 0x0e30, 0xffff, 0x0f30,
};
static const uint16_t init2[128] = {
    0x03ff, 0x8030, 0x07ff, 0x8130, 0x0bff, 0x8230, 0x0fff, 0x8330,
    0x13ff, 0x8430, 0x17ff, 0x8530, 0x1bff, 0x8630, 0x1fff, 0x8730,
    0x23ff, 0x8830, 0x27ff, 0x8930, 0x2bff, 0x8a30, 0x2fff, 0x8b30,
    0x33ff, 0x8c30, 0x37ff, 0x8d30, 0x3bff, 0x8e30, 0x3fff, 0x8f30,
    0x43ff, 0x8030, 0x47ff, 0x8130, 0x4bff, 0x8230, 0x4fff, 0x8330,
    0x53ff, 0x8430, 0x57ff, 0x8530, 0x5bff, 0x8630, 0x5fff, 0x8730,
    0x63ff, 0x8830, 0x67ff, 0x8930, 0x6bff, 0x8a30, 0x6fff, 0x8b30,
    0x73ff, 0x8c30, 0x77ff, 0x8d30, 0x7bff, 0x8e30, 0x7fff, 0x8f30,
    0x83ff, 0x8030, 0x87ff, 0x8130, 0x8bff, 0x8230, 0x8fff, 0x8330,
    0x93ff, 0x8430, 0x97ff, 0x8530, 0x9bff, 0x8630, 0x9fff, 0x8730,
    0xa3ff, 0x8830, 0xa7ff, 0x8930, 0xabff, 0x8a30, 0xafff, 0x8b30,
    0xb3ff, 0x8c30, 0xb7ff, 0x8d30, 0xbbff, 0x8e30, 0xbfff, 0x8f30,
    0xc3ff, 0x8030, 0xc7ff, 0x8130, 0xcbff, 0x8230, 0xcfff, 0x8330,
    0xd3ff, 0x8430, 0xd7ff, 0x8530, 0xdbff, 0x8630, 0xdfff, 0x8730,
    0xe3ff, 0x8830, 0xe7ff, 0x8930, 0xebff, 0x8a30, 0xefff, 0x8b30,
    0xf3ff, 0x8c30, 0xf7ff, 0x8d30, 0xfbff, 0x8e30, 0xffff, 0x8f30,
};
static const uint16_t init3[128] = {
    0x0C10, 0x8470, 0x14FE, 0xB488, 0x167F, 0xA470, 0x18E7, 0x84B5,
    0x1B6E, 0x842A, 0x1F1D, 0x852A, 0x0DA3, 0x8F7C, 0x167E, 0xF254,
    0x0000, 0x842A, 0x0001, 0x852A, 0x18E6, 0x8BAA, 0x1B6D, 0xF234,
    0x229F, 0x8429, 0x2746, 0x8529, 0x1F1C, 0x86E7, 0x229E, 0xF224,
    0x0DA4, 0x8429, 0x2C29, 0x8529, 0x2745, 0x87F6, 0x2C28, 0xF254,
    0x383B, 0x8428, 0x320F, 0x8528, 0x320E, 0x8F02, 0x1341, 0xF264,
    0x3EB6, 0x8428, 0x3EB9, 0x8528, 0x383A, 0x8FA9, 0x3EB5, 0xF294,
    0x3EB7, 0x8474, 0x3EBA, 0x8575, 0x3EB8, 0xC4C3, 0x3EBB, 0xC5C3,
    0x0000, 0xA404, 0x0001, 0xA504, 0x141F, 0x8671, 0x14FD, 0x8287,
    0x3EBC, 0xE610, 0x3EC8, 0x8C7B, 0x031A, 0x87E6, 0x3EC8, 0x86F7,
    0x3EC0, 0x821E, 0x3EBE, 0xD208, 0x3EBD, 0x821F, 0x3ECA, 0x8386,
    0x3EC1, 0x8C03, 0x3EC9, 0x831E, 0x3ECA, 0x8C4C, 0x3EBF, 0x8C55,
    0x3EC9, 0xC208, 0x3EC4, 0xBC84, 0x3EC8, 0x8EAD, 0x3EC8, 0xD308,
    0x3EC2, 0x8F7E, 0x3ECB, 0x8219, 0x3ECB, 0xD26E, 0x3EC5, 0x831F,
    0x3EC6, 0xC308, 0x3EC3, 0xB2FF, 0x3EC9, 0x8265, 0x3EC9, 0x8319,
    0x1342, 0xD36E, 0x3EC7, 0xB3FF, 0x0000, 0x8365, 0x1420, 0x9570,
};
static const uint16_t init4[128] = {
    0x0C10, 0x8470, 0x14FE, 0xB488, 0x167F, 0xA470, 0x18E7, 0x84B5,
    0x1B6E, 0x842A, 0x1F1D, 0x852A, 0x0DA3, 0x0F7C, 0x167E, 0x7254,
    0x0000, 0x842A, 0x0001, 0x852A, 0x18E6, 0x0BAA, 0x1B6D, 0x7234,
    0x229F, 0x8429, 0x2746, 0x8529, 0x1F1C, 0x06E7, 0x229E, 0x7224,
    0x0DA4, 0x8429, 0x2C29, 0x8529, 0x2745, 0x07F6, 0x2C28, 0x7254,
    0x383B, 0x8428, 0x320F, 0x8528, 0x320E, 0x0F02, 0x1341, 0x7264,
    0x3EB6, 0x8428, 0x3EB9, 0x8528, 0x383A, 0x0FA9, 0x3EB5, 0x7294,
    0x3EB7, 0x8474, 0x3EBA, 0x8575, 0x3EB8, 0x44C3, 0x3EBB, 0x45C3,
    0x0000, 0xA404, 0x0001, 0xA504, 0x141F, 0x0671, 0x14FD, 0x0287,
    0x3EBC, 0xE610, 0x3EC8, 0x0C7B, 0x031A, 0x07E6, 0x3EC8, 0x86F7,
    0x3EC0, 0x821E, 0x3EBE, 0xD208, 0x3EBD, 0x021F, 0x3ECA, 0x0386,
    0x3EC1, 0x0C03, 0x3EC9, 0x031E, 0x3ECA, 0x8C4C, 0x3EBF, 0x0C55,
    0x3EC9, 0xC208, 0x3EC4, 0xBC84, 0x3EC8, 0x0EAD, 0x3EC8, 0xD308,
    0x3EC2, 0x8F7E, 0x3ECB, 0x0219, 0x3ECB, 0xD26E, 0x3EC5, 0x031F,
    0x3EC6, 0xC308, 0x3EC3, 0x32FF, 0x3EC9, 0x0265, 0x3EC9, 0x8319,
    0x1342, 0xD36E, 0x3EC7, 0x33FF, 0x0000, 0x8365, 0x1420, 0x9570,
};

/* Volume tables of the AWE drivers: channel volume and velocity to
   attenuation, and expression. */
static const uint8_t voltab1[128] = {
    0x63, 0x63, 0x63, 0x63, 0x63, 0x63, 0x63, 0x63, 0x63, 0x63, 0x63, 0x2b, 0x29, 0x28, 0x27, 0x26,
    0x25, 0x24, 0x23, 0x22, 0x21, 0x20, 0x1f, 0x1e, 0x1e, 0x1d, 0x1c, 0x1b, 0x1b, 0x1a, 0x19, 0x19,
    0x18, 0x17, 0x17, 0x16, 0x16, 0x15, 0x15, 0x14, 0x14, 0x13, 0x13, 0x13, 0x12, 0x12, 0x11, 0x11,
    0x11, 0x10, 0x10, 0x10, 0x0f, 0x0f, 0x0f, 0x0e, 0x0e, 0x0e, 0x0e, 0x0d, 0x0d, 0x0d, 0x0c, 0x0c,
    0x0c, 0x0c, 0x0c, 0x0b, 0x0b, 0x0b, 0x0b, 0x0a, 0x0a, 0x0a, 0x0a, 0x09, 0x09, 0x09, 0x09, 0x09,
    0x08, 0x08, 0x08, 0x08, 0x08, 0x07, 0x07, 0x07, 0x07, 0x06, 0x06, 0x06, 0x06, 0x06, 0x05, 0x05,
    0x05, 0x05, 0x05, 0x04, 0x04, 0x04, 0x04, 0x04, 0x03, 0x03, 0x03, 0x03, 0x03, 0x02, 0x02, 0x02,
    0x02, 0x02, 0x02, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};
static const uint8_t voltab2[128] = {
    0x32, 0x31, 0x30, 0x2f, 0x2e, 0x2d, 0x2c, 0x2b, 0x2a, 0x2a, 0x29, 0x28, 0x27, 0x26, 0x25, 0x24,
    0x24, 0x23, 0x22, 0x21, 0x21, 0x20, 0x1f, 0x1e, 0x1e, 0x1d, 0x1c, 0x1c, 0x1b, 0x1a, 0x1a, 0x19,
    0x19, 0x18, 0x18, 0x17, 0x16, 0x16, 0x15, 0x15, 0x14, 0x14, 0x13, 0x13, 0x13, 0x12, 0x12, 0x11,
    0x11, 0x10, 0x10, 0x10, 0x0f, 0x0f, 0x0f, 0x0e, 0x0e, 0x0e, 0x0d, 0x0d, 0x0d, 0x0c, 0x0c, 0x0c,
    0x0b, 0x0b, 0x0b, 0x0b, 0x0a, 0x0a, 0x0a, 0x0a, 0x09, 0x09, 0x09, 0x09, 0x09, 0x08, 0x08, 0x08,
    0x08, 0x08, 0x07, 0x07, 0x07, 0x07, 0x07, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x05, 0x05, 0x05,
    0x05, 0x05, 0x05, 0x05, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03,
    0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x01, 0x01, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00,
};
static const uint8_t expressiontab[128] = {
    0x7f, 0x6c, 0x62, 0x5a, 0x54, 0x50, 0x4b, 0x48, 0x45, 0x42, 0x40, 0x3d, 0x3b, 0x39, 0x38, 0x36,
    0x34, 0x33, 0x31, 0x30, 0x2f, 0x2d, 0x2c, 0x2b, 0x2a, 0x29, 0x28, 0x27, 0x26, 0x25, 0x24, 0x24,
    0x23, 0x22, 0x21, 0x21, 0x20, 0x1f, 0x1e, 0x1e, 0x1d, 0x1d, 0x1c, 0x1b, 0x1b, 0x1a, 0x1a, 0x19,
    0x18, 0x18, 0x17, 0x17, 0x16, 0x16, 0x15, 0x15, 0x15, 0x14, 0x14, 0x13, 0x13, 0x12, 0x12, 0x11,
    0x11, 0x11, 0x10, 0x10, 0x0f, 0x0f, 0x0f, 0x0e, 0x0e, 0x0e, 0x0d, 0x0d, 0x0d, 0x0c, 0x0c, 0x0c,
    0x0b, 0x0b, 0x0b, 0x0a, 0x0a, 0x0a, 0x09, 0x09, 0x09, 0x09, 0x08, 0x08, 0x08, 0x07, 0x07, 0x07,
    0x07, 0x06, 0x06, 0x06, 0x06, 0x05, 0x05, 0x05, 0x04, 0x04, 0x04, 0x04, 0x04, 0x03, 0x03, 0x03,
    0x03, 0x02, 0x02, 0x02, 0x02, 0x01, 0x01, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

typedef struct {
    int8_t ch;
    uint8_t key, vel;
    bool on, held, used;
    const awe_zone *z;
    uint32_t age;
} awe_voice;

static awe_preset *awe_presets;
static awe_zone *awe_zones;
static int awe_num_presets;
static awe_voice awe_voices[EMU_VOICES];

static bool emu_detect(void)
{
    emu_base = blaster('E', 0x620);
    HWCF1(0x0059);
    HWCF2(0x0020);
    HWCF3(0x0000);
    return (HWCF1_R() & 0x007E) == 0x0058 && (HWCF2_R() & 0x0003) == 0x0003;
}

static void emu_send_array(const uint16_t *data)
{
    for (int i = 0; i < 32; i++)
        INIT1(i, data[i]);
    for (int i = 0; i < 32; i++)
        INIT2(i, data[32 + i]);
    for (int i = 0; i < 32; i++)
        INIT3(i, data[64 + i]);
    for (int i = 0; i < 32; i++)
        INIT4(i, data[96 + i]);
}

/* Channels 30 and 31 keep the sample RAM refreshed (and carry the OPL's
   output through the effects). */
static void emu_init_fm(void)
{
    DCYSUSV(30, 0x80);
    PSST(30, 0xFFFFFFE0);
    CSL(30, 0x00FFFFE8);
    PTRX(30, 0);
    CPF(30, 0);
    CCCA(30, 0x00FFFFE3);
    DCYSUSV(31, 0x80);
    PSST(31, 0x00FFFFF0);
    CSL(31, 0x00FFFFF8);
    PTRX(31, 0);
    CPF(31, 0x8000);
    CCCA(31, 0x00FFFFF3);
    emu_w(EMU_DATA0, CMD(1, 30), 0);
    for (long i = 0; i < 200000 && !(inportw(EMU_PTR) & 0x1000); i++)
        ;
    for (long i = 0; i < 200000 && (inportw(EMU_PTR) & 0x1000); i++)
        ;
    emu_w(EMU_DATA0, CMD(1, 30), 0x4828);
    outportb(EMU_PTR, 0x3C);
    outportb(EMU_DATA1, 0);
    VTFT(30, 0x8000FFFF);
    VTFT(31, 0x8000FFFF);
}

static void emu_init(void)
{
    HWCF1(0x0059);
    HWCF2(0x0020);
    HWCF3(0x0000); /* audio off while setting up */
    for (int ch = 0; ch < 32; ch++)
        DCYSUSV(ch, 0x80); /* envelopes off */
    for (int ch = 0; ch < 32; ch++) {
        ENVVOL(ch, 0);
        ENVVAL(ch, 0);
        DCYSUS(ch, 0);
        ATKHLDV(ch, 0);
        LFO1VAL(ch, 0);
        ATKHLD(ch, 0);
        LFO2VAL(ch, 0);
        IP(ch, 0);
        IFATN(ch, 0);
        PEFE(ch, 0);
        FMMOD(ch, 0);
        TREMFRQ(ch, 0);
        FM2FRQ2(ch, 0);
        PTRX(ch, 0);
        VTFT(ch, 0);
        PSST(ch, 0);
        CSL(ch, 0);
        CCCA(ch, 0);
    }
    for (int ch = 0; ch < 32; ch++) {
        CPF(ch, 0);
        CVCF(ch, 0);
    }
    SMALR(0);
    SMARR(0);
    SMALW(0);
    SMARW(0);
    emu_send_array(init1);
    wait_ms(24); /* 1024 sample clocks */
    emu_send_array(init2);
    emu_send_array(init3);
    HWCF4(0);
    HWCF5(0x83);
    HWCF6(0x8000);
    emu_send_array(init4);
    emu_init_fm();
    for (int ch = 0; ch < EMU_VOICES; ch++)
        DCYSUSV(ch, 0x807F);
    HWCF3(0x0004); /* audio on */
}

static void emu_wait_write(void)
{
    for (long i = 0; i < 100000 && (SMALW_R() & 0x80000000u); i++)
        ;
}

/* Copies the samples into the card's RAM, through all 30 voices opened
   as write channels. False if the RAM isn't there. */
/* Puts a voice in sample RAM access mode (write, or read), or back. */
static void emu_dma_chan(int ch, int mode) /* 1 write, 0 read, -1 close */
{
    if (mode < 0) {
        CCCA(ch, 0);
        DCYSUSV(ch, 0x807F);
        return;
    }
    DCYSUSV(ch, 0x80);
    VTFT(ch, 0);
    CVCF(ch, 0);
    PTRX(ch, 0x40000000);
    CPF(ch, 0x40000000);
    PSST(ch, 0);
    CSL(ch, 0);
    CCCA(ch, mode ? 0x06000000 : 0x04000000);
}

#define RAM_MARK_STEP 0x8000u /* words */

/* Where the i-th mark of a test for `words` words goes: every 64 KB, and
   the last word. */
static uint32_t ram_mark(uint32_t i, uint32_t words)
{
    uint32_t at = i * RAM_MARK_STEP;
    return EMU_DRAM_OFFSET + (at < words ? at : words - 1);
}

/* Does the card's RAM take `words` words? Many AWE cards have 512 KB, some
   have none. An address past the end may wrap round to a lower one, so
   marks all the way up are written first and then all read back. */
static bool emu_ram_holds(uint32_t words)
{
    uint32_t n = (words - 1) / RAM_MARK_STEP + 2;
    emu_dma_chan(0, 1);
    emu_dma_chan(1, 0);
    for (uint32_t i = 0; i < n; i++) {
        emu_wait_write();
        SMALW(ram_mark(i, words));
        SMLD((uint16_t)(0xA5B9 + i * 0x0101));
    }
    emu_init_fm(); /* the Linux driver found it must be here */
    emu_wait_write();
    bool ok = true;
    for (uint32_t i = 0; i < n && ok; i++) {
        SMALR(ram_mark(i, words));
        SMLD_R(); /* stale */
        ok = SMLD_R() == (uint16_t)(0xA5B9 + i * 0x0101);
    }
    emu_dma_chan(0, -1);
    emu_dma_chan(1, -1);
    return ok;
}

/* Copies the samples into the card's RAM. */
static void emu_upload(const int16_t *words, uint32_t count)
{
    /* All 30 voices as write channels, the fastest way in. */
    for (int ch = 0; ch < EMU_VOICES; ch++)
        emu_dma_chan(ch, 1);
    uint32_t addr = EMU_DRAM_OFFSET;
    for (uint32_t i = 0; i < count; i++, addr++) {
        /* The chip sometimes drops words when left to step on its own,
           so the address is set every time (as other drivers do). */
        if ((i & 15) == 0)
            emu_wait_write();
        SMALW(addr);
        SMLD((uint16_t)words[i]);
    }
    emu_wait_write();
    for (int ch = 0; ch < EMU_VOICES; ch++)
        emu_dma_chan(ch, -1);
    emu_init_fm();
}

#define BANK        "music/awe32.bnk"
#define BANK_HEADER 16

/* Our bank's header: presets, zones and sample words. */
static bool bank_header(int *np, int *nz, uint32_t *words)
{
    uint8_t h[BANK_HEADER];
    int index = pak_find(BANK);
    if (index < 0 || pak_entry_size(index) < BANK_HEADER ||
        !pak_read_part(index, 0, BANK_HEADER, h) || memcmp(h, "FJAWE1", 6) != 0)
        return false;
    *np = h[8] | h[9] << 8;
    *nz = h[10] | h[11] << 8;
    *words = (uint32_t)(h[12] | h[13] << 8 | h[14] << 16 | (uint32_t)h[15] << 24);
    return *np > 0 && *words > 0 && *words <= 262000 &&
           pak_entry_size(index) >= BANK_HEADER + (uint32_t)*np * 6 + (uint32_t)*nz * 36 + *words * 2;
}

/* Creative's General MIDI instruments, which use the card's ROM: beside the
   game, or where their installer put them (SOUND=C:\SB16). NULL if the file
   is nowhere. */
static FILE *open_synthgm(void)
{
    FILE *f = fopen("SYNTHGM.SBK", "rb");
    const char *sound = getenv("SOUND");
    if (!f && sound) {
        char path[128];
        snprintf(path, sizeof path, "%s\\SFBANK\\SYNTHGM.SBK", sound);
        f = fopen(path, "rb");
    }
    return f ? f : fopen("C:\\SB16\\SFBANK\\SYNTHGM.SBK", "rb");
}

/* For a card that can't take our bank: the programs it holds, played with
   the ROM's samples. */
static bool emu_load_rom(int np)
{
    FILE *f = open_synthgm();
    if (!f)
        return false;
    long size = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
    uint8_t *file = size > 0 && size <= 256 * 1024 && fseek(f, 0, SEEK_SET) == 0 ? malloc(size) : NULL;
    if (file && fread(file, 1, size, f) != (size_t)size) {
        free(file);
        file = NULL;
    }
    fclose(f);
    int index = pak_find(BANK);
    uint8_t *table = file ? malloc(np * 6) : NULL;
    awe_preset *wanted = table ? malloc(np * sizeof *wanted) : NULL;
    bool ok = wanted && pak_read_part(index, BANK_HEADER, np * 6, table);
    if (ok) {
        for (int i = 0; i < np; i++)
            wanted[i] = (awe_preset){ table[i * 6], table[i * 6 + 1], 0, 0 };
        int nz;
        ok = awe_sbk_convert(file, (uint32_t)size, wanted, np, &awe_presets, &awe_num_presets,
                             &awe_zones, &nz);
    }
    free(wanted);
    free(table);
    free(file);
    return ok;
}

/* Our bank into the card's RAM. */
static bool emu_load_ram(int np, int nz, uint32_t nw)
{
    uint32_t size;
    uint8_t *data = pak_load(BANK, &size);
    if (!data)
        return false;
    awe_presets = malloc(np * sizeof *awe_presets);
    awe_zones = malloc(nz * sizeof *awe_zones);
    if (!awe_presets || !awe_zones) {
        free(awe_presets);
        free(awe_zones);
        awe_presets = NULL;
        awe_zones = NULL;
        free(data);
        return false;
    }
    const uint8_t *p = data + BANK_HEADER;
    for (int i = 0; i < np; i++, p += 6)
        awe_presets[i] = (awe_preset){ p[0], p[1], (uint16_t)(p[2] | p[3] << 8),
                                       (uint16_t)(p[4] | p[5] << 8) };
    for (int i = 0; i < nz; i++, p += 36) {
        awe_zone *z = &awe_zones[i];
        memcpy(z, p, 8);
        z->tune = (int16_t)(p[8] | p[9] << 8);
        z->rate_offset = (int16_t)(p[10] | p[11] << 8);
        uint32_t a[4];
        for (int k = 0; k < 4; k++)
            a[k] = (uint32_t)(p[12 + k * 4] | p[13 + k * 4] << 8 | p[14 + k * 4] << 16 |
                              (uint32_t)p[15 + k * 4] << 24) + EMU_DRAM_OFFSET;
        z->start = a[0];
        z->end = a[1];
        z->loop_start = a[2];
        z->loop_end = a[3];
        z->volatkhld = (uint16_t)(p[28] | p[29] << 8);
        z->voldcysus = (uint16_t)(p[30] | p[31] << 8);
        z->volrelease = (uint16_t)(p[32] | p[33] << 8);
        z->excl = (uint16_t)(p[34] | p[35] << 8);
        /* Attack values of 0x80 and up are 0x7F to the chip. */
        if ((z->volatkhld & 0xFF) >= 0x80)
            z->volatkhld = (uint16_t)((z->volatkhld & 0xFF00) | 0x7F);
        awe_zone_plain(z);
    }
    awe_num_presets = np;
    emu_upload((const int16_t *)p, nw);
    free(data);
    return true;
}

/* Can this card play: does our bank fit, or are the ROM's instruments there
   to be had? Sets the chip up to find out. */
static bool emu_usable(void)
{
    int np, nz;
    uint32_t nw;
    if (!emu_detect() || !bank_header(&np, &nz, &nw))
        return false;
    emu_init();
    if (emu_ram_holds(nw))
        return true;
    FILE *f = open_synthgm();
    if (f)
        fclose(f);
    return f != NULL;
}

static bool emu_load_bank(void)
{
    int np, nz;
    uint32_t nw;
    if (!bank_header(&np, &nz, &nw))
        return false;
    return emu_ram_holds(nw) ? emu_load_ram(np, nz, nw) : emu_load_rom(np);
}

static const awe_preset *awe_find(int ch)
{
    int bank = ch == 9 ? 128 : 0, prog = ch == 9 ? 0 : chans[ch].program;
    for (int i = 0; i < awe_num_presets; i++)
        if (awe_presets[i].bank == bank && awe_presets[i].program == prog)
            return &awe_presets[i];
    /* A program the songs don't use: the first one rather than silence. */
    return ch == 9 ? NULL : &awe_presets[0];
}

int mus_attenuation(int volume, int velocity, int expression, int zone)
{
    int vol = voltab1[volume] + voltab2[velocity];
    vol = vol * 8 / 3 + zone;
    vol += ((0x100 - vol) * expressiontab[expression]) / 128;
    return vol < 0 ? 0 : vol > 255 ? 255 : vol;
}

static int awe_atten(const awe_voice *v)
{
    const midi_chan *c = &chans[v->ch];
    return mus_attenuation(c->volume, v->vel, c->expression, v->z->atten);
}

static int awe_pitch(const awe_voice *v)
{
    int off = (v->key - v->z->root) * v->z->scale * 4096 / 1200 + v->z->tune * 4096 / 1200;
    off += chans[v->ch].bend * 4096 / (12 * 32); /* bend in 1/32 semitones */
    off += 0xE000 + v->z->rate_offset;
    return off < 0 ? 0 : off > 0xFFFF ? 0xFFFF : off;
}

static void awe_release(awe_voice *v, int ch)
{
    DCYSUS(ch, v->z->modrelease);
    DCYSUSV(ch, v->z->volrelease);
    v->on = false;
    v->held = false;
    v->age = ++voice_clock;
}

static int awe_alloc(void)
{
    int best = -1, best_rank = 4;
    uint32_t best_age = 0;
    for (int i = 0; i < EMU_VOICES; i++) {
        const awe_voice *v = &awe_voices[i];
        int rank;
        if (!v->used)
            rank = 0;
        else if (!v->on)
            rank = (CVCF_R(i) >> 16) == 0 ? 0 : 1; /* faded out: free */
        else
            rank = 2;
        if (rank < best_rank || (rank == best_rank && v->age < best_age)) {
            best = i;
            best_rank = rank;
            best_age = v->age;
        }
    }
    return best;
}

static void awe_start(int ch, uint8_t key, uint8_t vel, const awe_zone *z)
{
    int i = awe_alloc();
    awe_voice *v = &awe_voices[i];
    /* Exclusive class (open/closed hi-hat): cut the others of the class. */
    if (z->excl)
        for (int k = 0; k < EMU_VOICES; k++)
            if (awe_voices[k].on && awe_voices[k].ch == ch && awe_voices[k].z->excl == z->excl)
                awe_release(&awe_voices[k], k);
    v->ch = (int8_t)ch;
    v->key = key;
    v->vel = vel;
    v->z = z;
    v->on = v->used = true;
    v->held = false;
    v->age = ++voice_clock;

    /* Silent and idle first. */
    DCYSUSV(i, 0x0080);
    VTFT(i, 0x0000FFFF);
    CVCF(i, 0x0000FFFF);
    PTRX(i, 0);
    CPF(i, 0);
    int pitch = awe_pitch(v);
    IP(i, (unsigned)pitch);
    ENVVAL(i, z->moddelay);
    ATKHLD(i, z->modatkhld);
    DCYSUS(i, z->moddcysus);
    ENVVOL(i, z->voldelay);
    ATKHLDV(i, z->volatkhld);
    IFATN(i, (unsigned)(z->cutoff << 8 | awe_atten(v)));
    PEFE(i, z->pefe);
    LFO1VAL(i, z->lfo1delay);
    LFO2VAL(i, z->lfo2delay);
    FMMOD(i, z->fmmod);
    TREMFRQ(i, z->tremfrq);
    FM2FRQ2(i, z->fm2frq2);
    /* Pan: 0 right .. 255 left. */
    int pan = chans[ch].pan - 64 + z->pan - 64;
    pan = 127 - pan * 2;
    pan = pan < 0 ? 0 : pan > 255 ? 255 : pan;
    PSST(i, (uint32_t)pan << 24 | (z->loop_start - 1));
    CSL(i, z->loop_end - 1);
    CCCA(i, (uint32_t)z->q << 28 | (z->start - 1));
    R00A0(i, 0);
    R0080(i, 0);
    VTFT(i, (uint32_t)z->cutoff << 8); /* volume target 0, the filter's */
    CVCF(i, (uint32_t)z->cutoff << 8);
    /* Pitch target, then go. */
    uint32_t pt = 1u << (pitch >> 12);
    if (pitch & 0x800)
        pt += (pt * 0x102e) / 0x2710;
    if (pitch & 0x400)
        pt += (pt * 0x764) / 0x2710;
    if (pitch & 0x200)
        pt += (pt * 0x389) / 0x2710;
    pt += pt >> 1;
    if (pt > 0xFFFF)
        pt = 0xFFFF;
    unsigned aux = pan == 0 ? 0xFF : (unsigned)(-pan) & 0xFF;
    PTRX(i, pt << 16 | aux);
    CPF(i, pt << 16);
    DCYSUSV(i, z->voldcysus);
}

static void awe_send(uint8_t status, uint8_t d1, uint8_t d2)
{
    int ch = status & 15;
    midi_chan *c = &chans[ch];
    switch (status & 0xF0) {
    case 0x90: {
        const awe_preset *pr = awe_find(ch);
        if (!pr)
            return;
        for (int z = pr->first; z < pr->first + pr->count; z++) {
            const awe_zone *zn = &awe_zones[z];
            if (d1 >= zn->key_lo && d1 <= zn->key_hi && d2 >= zn->vel_lo && d2 <= zn->vel_hi)
                awe_start(ch, d1, d2, zn);
        }
        break;
    }
    case 0x80:
        for (int i = 0; i < EMU_VOICES; i++) {
            awe_voice *v = &awe_voices[i];
            if (v->on && v->ch == ch && v->key == d1) {
                if (c->sustain)
                    v->held = true;
                else
                    awe_release(v, i);
            }
        }
        break;
    case 0xC0:
        c->program = d1;
        break;
    case 0xE0:
        c->bend = ((d1 | d2 << 7) - 8192) / 128;
        for (int i = 0; i < EMU_VOICES; i++)
            if (awe_voices[i].on && awe_voices[i].ch == ch)
                IP(i, (unsigned)awe_pitch(&awe_voices[i]));
        break;
    case 0xB0:
        switch (d1) {
        case 7:
        case 11:
            if (d1 == 7)
                c->volume = d2;
            else
                c->expression = d2;
            for (int i = 0; i < EMU_VOICES; i++)
                if (awe_voices[i].on && awe_voices[i].ch == ch)
                    IFATN(i, (unsigned)(awe_voices[i].z->cutoff << 8 | awe_atten(&awe_voices[i])));
            break;
        case 10:
            c->pan = d2;
            break;
        case 64:
            c->sustain = d2 >= 64;
            if (!c->sustain)
                for (int i = 0; i < EMU_VOICES; i++)
                    if (awe_voices[i].held && awe_voices[i].ch == ch)
                        awe_release(&awe_voices[i], i);
            break;
        case 120:
            for (int i = 0; i < EMU_VOICES; i++)
                if (awe_voices[i].used && awe_voices[i].ch == ch) {
                    DCYSUSV(i, 0x807F);
                    awe_voices[i].on = awe_voices[i].held = false;
                }
            break;
        case 123:
            for (int i = 0; i < EMU_VOICES; i++)
                if (awe_voices[i].on && awe_voices[i].ch == ch)
                    awe_release(&awe_voices[i], i);
            break;
        case 121:
            c->expression = 127;
            c->sustain = false;
            c->bend = 0;
            break;
        }
        break;
    }
}

static bool awe_open(void)
{
    if (!emu_detect())
        return false;
    emu_init();
    if (!awe_presets && !emu_load_bank())
        return false;
    memset(awe_voices, 0, sizeof awe_voices);
    send_fn = awe_send;
    return true;
}

static void awe_close(void)
{
    for (int i = 0; i < EMU_VOICES; i++)
        DCYSUSV(i, 0x807F);
}

/* --- the interface ------------------------------------------------------------------- */

bool plat_music_available(int d)
{
    /* Probed once, before anything plays (plat_music_open sees to it):
       probing would stop an AWE32, and upset the OPL driver. */
    static int awe = -1, opl = -1;
    bool is3 = false;
    if (awe < 0)
        awe = emu_usable();
    if (opl < 0)
        opl = opl_detect(&is3) ? (is3 ? 3 : 2) : 0;
    switch (d) {
    case MUS_AWE32:
        return awe;
    case MUS_OPL3:
        return opl == 3;
    case MUS_OPL2:
        return opl >= 2;
    case MUS_MPU401:
        return inportb(blaster('P', 0x330) + 1) != 0xFF; /* no card reads FFh */
    case MUS_OPL2LPT:
    case MUS_OPL3LPT:
        return lpt_find() != 0;
    case MUS_GUS:
        return gus_detect();
    default:
        return false;
    }
}

static void reset_chans(void)
{
    for (int i = 0; i < 16; i++)
        chans[i] = (midi_chan){ 0, 100, 127, 64, false, 0 };
}

bool plat_music_open(int d)
{
    bool ok = false;
    plat_music_available(MUS_NONE); /* just the probe */
    reset_chans();
    switch (d) {
    case MUS_AWE32:
        ok = awe_open();
        break;
    case MUS_OPL3:
        ok = opl_open(true);
        break;
    case MUS_OPL2:
        ok = opl_open(false);
        break;
    case MUS_MPU401:
        ok = mpu_open();
        break;
    case MUS_OPL2LPT:
    case MUS_OPL3LPT:
        ok = lpt_open(d == MUS_OPL3LPT);
        break;
    case MUS_GUS:
        ok = mus_gus_open();
        if (ok) {
            send_fn = mus_gus_send;
            tick_fn = mus_gus_tick;
        }
        break;
    }
    if (ok && !start_clock()) {
        device = d;
        plat_music_close();
        ok = false;
    }
    device = ok ? d : MUS_NONE;
    return ok;
}

void plat_music_close(void)
{
    stop_clock();
    tick_fn = NULL;
    switch (device) {
    case MUS_AWE32:
        awe_close();
        break;
    case MUS_OPL3:
    case MUS_OPL2:
        opl_close();
        break;
    case MUS_MPU401:
        mpu_close();
        break;
    case MUS_OPL2LPT:
    case MUS_OPL3LPT:
        lpt_close();
        break;
    case MUS_GUS:
        mus_gus_close();
        break;
    }
    device = MUS_NONE;
    send_fn = NULL;
}

void plat_music_lock(void)
{
    if (lock_depth++ == 0)
        disable();
}

void plat_music_unlock(void)
{
    if (--lock_depth == 0)
        enable();
}

void plat_music_send(uint8_t status, uint8_t d1, uint8_t d2)
{
    if (send_fn)
        send_fn(status, d1, d2);
}

void plat_music_lock_memory(const void *p, size_t size)
{
    /* Everything is locked already (_CRT0_FLAG_LOCK_MEMORY). */
    (void)p;
    (void)size;
}
