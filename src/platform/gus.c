/*
 * The Gravis Ultrasound card (gus.h). The port comes from the ULTRASND
 * variable (220,1,1,11,7: port, DMA, DMA, IRQ, IRQ), which the card's
 * installer sets.
 */

#include "gus.h"

#include <dos.h>
#include <pc.h>
#include <stdlib.h>
#include <time.h>

static unsigned base;
static uint32_t memory;
static int users;

#define PORT_MIX    (base + 0x000)
#define PORT_VOICE  (base + 0x102)
#define PORT_REG    (base + 0x103)
#define PORT_DATA16 (base + 0x104)
#define PORT_DATA8  (base + 0x105)
#define PORT_DRAM   (base + 0x107)

enum { /* registers; adding 80h reads the voice ones */
    V_CONTROL = 0x00, V_FREQUENCY = 0x01, V_START_HI = 0x02, V_END_HI = 0x04,
    V_RAMP_RATE = 0x06, V_RAMP_START = 0x07, V_RAMP_END = 0x08, V_VOLUME = 0x09,
    V_ADDR_HI = 0x0A, V_PAN = 0x0C, V_RAMP_CONTROL = 0x0D, ACTIVE_VOICES = 0x0E,
    DMA_CONTROL = 0x41, DRAM_LO = 0x43, DRAM_HI = 0x44, TIMER_CONTROL = 0x45,
    SAMPLING_CONTROL = 0x49, RESET = 0x4C,
};

static int volumes[32]; /* where each voice's volume is heading */

static void reg8(uint8_t reg, uint8_t v)
{
    outportb(PORT_REG, reg);
    outportb(PORT_DATA8, v);
}

static void reg16(uint8_t reg, uint16_t v)
{
    outportb(PORT_REG, reg);
    outportw(PORT_DATA16, v);
}

static uint8_t read8(uint8_t reg)
{
    outportb(PORT_REG, reg);
    return inportb(PORT_DATA8);
}

/* The chip needs a moment between some writes. */
static void settle(void)
{
    for (int i = 0; i < 7; i++)
        inportb(PORT_DRAM);
}

/* The voice control registers are taken surely only when written twice. */
static void control(uint8_t reg, uint8_t v)
{
    reg8(reg, v);
    settle();
    reg8(reg, v);
}

static void wait_ms(unsigned ms)
{
    uclock_t end = uclock() + (uclock_t)ms * UCLOCKS_PER_SEC / 1000;
    while (uclock() < end)
        ;
}

/* A voice's address, in sixteenths of a byte: 13 bits of the byte in one
   register, 7 and the fraction in the next. */
static void address(uint8_t hi_reg, uint32_t addr)
{
    reg16(hi_reg, (uint16_t)((addr >> 11) & 0x1FFF));
    reg16((uint8_t)(hi_reg + 1), (uint16_t)(addr << 5));
}

static void poke(uint32_t addr, uint8_t v)
{
    reg16(DRAM_LO, (uint16_t)addr);
    reg8(DRAM_HI, (uint8_t)(addr >> 16));
    outportb(PORT_DRAM, v);
}

static uint8_t peek(uint32_t addr)
{
    reg16(DRAM_LO, (uint16_t)addr);
    reg8(DRAM_HI, (uint8_t)(addr >> 16));
    return inportb(PORT_DRAM);
}

static void reset(void)
{
    int was = disable();
    reg8(RESET, 0x00);
    wait_ms(2);
    reg8(RESET, 0x01);
    wait_ms(2);
    reg8(DMA_CONTROL, 0);
    reg8(TIMER_CONTROL, 0);
    reg8(SAMPLING_CONTROL, 0);
    /* How many voices play sets the output rate (25.7 kHz for 24). */
    reg8(ACTIVE_VOICES, 0xC0 | (GUS_VOICES - 1));
    for (int v = 0; v < 32; v++) {
        outportb(PORT_VOICE, (uint8_t)v);
        control(V_CONTROL, 0x03);
        control(V_RAMP_CONTROL, 0x03);
        reg16(V_VOLUME, 0);
        volumes[v] = 0;
    }
    reg8(RESET, 0x03); /* running, output on, no interrupts */
    outportb(PORT_MIX, 0x09); /* line in off, output on */
    if (was)
        enable();
}

/* The card has 256 KB to 1 MB: each quarter that holds its own byte is there. */
static uint32_t measure(void)
{
    uint32_t n = 0;
    int was = disable();
    for (int i = 0; i < 4; i++) {
        uint32_t a = (uint32_t)i << 18;
        poke(a, (uint8_t)(0x55 ^ i));
        settle();
        if (peek(a) != (uint8_t)(0x55 ^ i) || (i && peek(0) != 0x55))
            break;
        n = a + (1u << 18);
    }
    if (was)
        enable();
    return n;
}

bool gus_detect(void)
{
    static int found = -1;
    if (found >= 0)
        return found;
    found = 0;
    const char *env = getenv("ULTRASND");
    base = env ? (unsigned)strtoul(env, NULL, 16) : 0;
    if (base < 0x200 || base > 0x280)
        return false;
    reset();
    memory = measure();
    found = memory != 0;
    return found;
}

uint32_t gus_memory(void)
{
    return memory;
}

void gus_open(void)
{
    if (users++ == 0)
        reset();
}

void gus_close(void)
{
    if (users > 0 && --users == 0)
        reset();
}

void gus_write(uint32_t addr, const uint8_t *data, uint32_t n, uint8_t flip)
{
    while (n) {
        /* A few at a time: the music interrupts, and selects registers too. */
        uint32_t k = 0x10000 - (addr & 0xFFFF);
        if (k > 64)
            k = 64;
        if (k > n)
            k = n;
        int was = disable();
        reg8(DRAM_HI, (uint8_t)(addr >> 16));
        outportb(PORT_REG, DRAM_LO);
        for (uint32_t i = 0; i < k; i++) {
            outportw(PORT_DATA16, (uint16_t)(addr + i));
            outportb(PORT_DRAM, data[i] ^ flip);
        }
        if (was)
            enable();
        addr += k;
        data += k;
        n -= k;
    }
}

uint8_t gus_read(uint32_t addr)
{
    int was = disable();
    uint8_t v = peek(addr);
    if (was)
        enable();
    return v;
}

unsigned gus_frequency(uint32_t rate)
{
    /* One sample every 1.6197 us for each active voice. */
    static const uint32_t out = 1000000000u / (1620 * GUS_VOICES);
    uint32_t f = (rate * 512 + out / 2) / out;
    return (f > 0x7FFF ? 0x7FFF : f) << 1;
}

int gus_linear(uint32_t gain)
{
    /* 4 bits of exponent and 8 of mantissa; full is 511 << 15. */
    uint32_t a = (uint32_t)(((uint64_t)(gain > 65536 ? 65536 : gain) * (511u << 15)) >> 16);
    if (a < 256)
        return 0;
    int e = 31 - __builtin_clz(a) - 8;
    return (e << 8) | (int)((a >> e) & 255);
}

/* Interrupts off and voice v selected. */
static void set_volume(int v, int volume)
{
    volume = volume < 0 ? 0 : volume > GUS_VOLUME_MAX ? GUS_VOLUME_MAX : volume;
    int from = volumes[v];
    if (volume == from)
        return;
    volumes[v] = volume;
    int lo = from < volume ? from : volume, hi = from < volume ? volume : from;
    control(V_RAMP_CONTROL, 0x03);
    if ((lo >> 4) == (hi >> 4)) { /* too small a step for a ramp */
        reg16(V_VOLUME, (uint16_t)(volume << 4));
        return;
    }
    reg8(V_RAMP_RATE, 0x3F);
    reg8(V_RAMP_START, (uint8_t)(lo >> 4));
    reg8(V_RAMP_END, (uint8_t)(hi >> 4));
    control(V_RAMP_CONTROL, volume < from ? 0x40 : 0x00);
}

void gus_voice_start(int v, uint32_t start, uint32_t loop_start, uint32_t end, bool loop,
                     unsigned frequency, int pan, int volume)
{
    int was = disable();
    outportb(PORT_VOICE, (uint8_t)v);
    control(V_CONTROL, 0x03);
    control(V_RAMP_CONTROL, 0x03);
    reg16(V_VOLUME, 0);
    volumes[v] = 0;
    address(V_START_HI, loop ? loop_start : start);
    address(V_END_HI, end);
    address(V_ADDR_HI, start);
    reg16(V_FREQUENCY, (uint16_t)frequency);
    reg8(V_PAN, (uint8_t)pan);
    control(V_CONTROL, loop ? 0x08 : 0x00);
    set_volume(v, volume);
    if (was)
        enable();
}

void gus_voice_volume(int v, int volume)
{
    int was = disable();
    outportb(PORT_VOICE, (uint8_t)v);
    set_volume(v, volume);
    if (was)
        enable();
}

void gus_voice_frequency(int v, unsigned frequency)
{
    int was = disable();
    outportb(PORT_VOICE, (uint8_t)v);
    reg16(V_FREQUENCY, (uint16_t)frequency);
    if (was)
        enable();
}

void gus_voice_pan(int v, int pan)
{
    int was = disable();
    outportb(PORT_VOICE, (uint8_t)v);
    reg8(V_PAN, (uint8_t)pan);
    if (was)
        enable();
}

void gus_voice_stop(int v)
{
    int was = disable();
    outportb(PORT_VOICE, (uint8_t)v);
    control(V_RAMP_CONTROL, 0x03);
    reg16(V_VOLUME, 0);
    volumes[v] = 0;
    control(V_CONTROL, 0x03);
    if (was)
        enable();
}

bool gus_voice_playing(int v)
{
    int was = disable();
    outportb(PORT_VOICE, (uint8_t)v);
    bool playing = !(read8(0x80 | V_CONTROL) & 0x03);
    if (was)
        enable();
    return playing;
}
