/* The RTC's periodic interrupt on DOS (clock_dos.h). All program memory is
   locked (see plat_dos.c), so the handlers and what they read stay put. */

#include "clock_dos.h"

#include <dos.h>
#include <dpmi.h>
#include <go32.h>
#include <pc.h>
#include <stddef.h>
#include <stdint.h>

#define RTC_VECTOR 0x70
#define RTC_RATE   8 /* 32768 >> (8 - 1) = 256 Hz */
#define CLIENTS    2

static _go32_dpmi_seginfo old_rtc, new_rtc;
static bool installed;
static uint8_t old_rtc_a, old_rtc_b, old_pic2;
static void (*volatile clients[CLIENTS])(void);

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

static void handler(void)
{
    cmos_read(0x0C); /* acknowledge, or it won't interrupt again */
    for (int i = 0; i < CLIENTS; i++)
        if (clients[i])
            clients[i]();
    outportb(0xA0, 0x20);
    outportb(0x20, 0x20);
}

static bool start(void)
{
    _go32_dpmi_get_protected_mode_interrupt_vector(RTC_VECTOR, &old_rtc);
    new_rtc.pm_offset = (unsigned long)handler;
    new_rtc.pm_selector = _go32_my_cs();
    if (_go32_dpmi_allocate_iret_wrapper(&new_rtc) != 0)
        return false;
    int was = disable();
    _go32_dpmi_set_protected_mode_interrupt_vector(RTC_VECTOR, &new_rtc);
    old_rtc_a = cmos_read(0x0A);
    old_rtc_b = cmos_read(0x0B);
    cmos_write(0x0A, (uint8_t)((old_rtc_a & 0xF0) | RTC_RATE));
    cmos_write(0x0B, (uint8_t)(old_rtc_b | 0x40)); /* periodic interrupt on */
    cmos_read(0x0C);
    outportb(0x70, 0x0D); /* NMI back on */
    old_pic2 = inportb(0xA1);
    outportb(0xA1, (uint8_t)(old_pic2 & ~0x01));           /* IRQ 8 */
    outportb(0x21, (uint8_t)(inportb(0x21) & ~0x04));      /* the cascade, IRQ 2 */
    if (was)
        enable();
    installed = true;
    return true;
}

static void stop(void)
{
    int was = disable();
    cmos_write(0x0B, old_rtc_b);
    cmos_write(0x0A, old_rtc_a);
    cmos_read(0x0C);
    outportb(0x70, 0x0D);
    outportb(0xA1, (uint8_t)((inportb(0xA1) & ~0x01) | (old_pic2 & 0x01)));
    _go32_dpmi_set_protected_mode_interrupt_vector(RTC_VECTOR, &old_rtc);
    if (was)
        enable();
    _go32_dpmi_free_iret_wrapper(&new_rtc);
    installed = false;
}

bool dos_clock_add(void (*fn)(void))
{
    for (int i = 0; i < CLIENTS; i++)
        if (!clients[i]) {
            clients[i] = fn;
            if (installed || start())
                return true;
            clients[i] = NULL;
            return false;
        }
    return false;
}

void dos_clock_remove(void (*fn)(void))
{
    bool used = false;
    for (int i = 0; i < CLIENTS; i++) {
        if (clients[i] == fn)
            clients[i] = NULL;
        used = used || clients[i];
    }
    if (!used && installed)
        stop();
}

void dos_clock_shutdown(void)
{
    for (int i = 0; i < CLIENTS; i++)
        clients[i] = NULL;
    if (installed)
        stop();
    outportb(0x61, (uint8_t)(inportb(0x61) & ~3));
}
