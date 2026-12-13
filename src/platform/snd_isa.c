/* DMA, interrupts and mixing for the DOS sound drivers (snd_isa.h). All
   program memory is locked (plat_dos.c), so the interrupts can use
   anything. */

#include "snd_isa.h"

#include <dos.h>
#include <pc.h>
#include <sys/movedata.h>
#include <time.h>

static uint8_t mixbuf[ISA_BLOCK_MAX]; /* one block, mixed before copying */

void isa_wait_us(unsigned us)
{
    uclock_t end = uclock() + (uclock_t)us * UCLOCKS_PER_SEC / 1000000;
    while (uclock() < end)
        ;
}

unsigned long isa_dma_alloc(unsigned bytes, unsigned long boundary, int *selector)
{
    int seg = __dpmi_allocate_dos_memory((int)((bytes * 2 + 15) / 16), selector);
    if (seg < 0)
        return 0;
    unsigned long lin = (unsigned long)seg * 16;
    if ((lin & ~(boundary - 1)) != ((lin + bytes - 1) & ~(boundary - 1)))
        lin = (lin + bytes - 1) & ~(boundary - 1); /* the next boundary, still inside */
    return lin;
}

void isa_dma_start(int ch, unsigned long linear, unsigned bytes, bool auto_init)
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

void isa_dma_stop(int ch)
{
    if (ch < 4)
        outportb(0x0A, (uint8_t)(0x04 | ch));
    else
        outportb(0xD4, (uint8_t)(0x04 | (ch - 4)));
}

unsigned isa_irq_requests(unsigned lines)
{
    outportb(0x20, 0x0A); /* read the request register */
    outportb(0xA0, 0x0A);
    return (inportb(0x20) | (unsigned)inportb(0xA0) << 8) & lines;
}

static int vector(int irq)
{
    return irq < 8 ? 8 + irq : 0x70 + irq - 8;
}

static unsigned pic_port(int irq)
{
    return irq < 8 ? 0x21 : 0xA1;
}

bool isa_irq_install(isa_irq *h, int irq, void (*isr)(void))
{
    h->irq = irq;
    _go32_dpmi_get_protected_mode_interrupt_vector(vector(irq), &h->old_isr);
    h->new_isr.pm_offset = (unsigned long)isr;
    h->new_isr.pm_selector = _go32_my_cs();
    if (_go32_dpmi_allocate_iret_wrapper(&h->new_isr) != 0)
        return false;
    disable();
    _go32_dpmi_set_protected_mode_interrupt_vector(vector(irq), &h->new_isr);
    h->old_mask = inportb(pic_port(irq));
    outportb(pic_port(irq), (uint8_t)(h->old_mask & ~(1 << (irq & 7))));
    if (irq >= 8)
        outportb(0x21, (uint8_t)(inportb(0x21) & ~0x04)); /* the cascade */
    enable();
    return true;
}

void isa_irq_remove(isa_irq *h)
{
    int bit = 1 << (h->irq & 7);
    disable();
    uint8_t m = inportb(pic_port(h->irq));
    outportb(pic_port(h->irq), (uint8_t)((m & ~bit) | (h->old_mask & bit)));
    _go32_dpmi_set_protected_mode_interrupt_vector(vector(h->irq), &h->old_isr);
    enable();
    _go32_dpmi_free_iret_wrapper(&h->new_isr);
}

void isa_irq_end(int irq)
{
    if (irq >= 8)
        outportb(0xA0, 0x20);
    outportb(0x20, 0x20);
}

void isa_fill(unsigned long linear, int frames, unsigned bytes, const sound_format_t *format)
{
    sound_mix(mixbuf, frames, format);
    movedata(_my_ds(), (unsigned)mixbuf, _dos_ds, linear, bytes);
}
