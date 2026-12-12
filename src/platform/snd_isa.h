#ifndef FJ_SND_ISA_H
#define FJ_SND_ISA_H

/* What the DOS drivers of cards that play by DMA share: the DMA buffer and
   channel, the interrupt line and the block that is mixed into it. Only one
   of them is open at a time. */

#include <dpmi.h>
#include <go32.h>
#include <stdbool.h>
#include <stdint.h>

#include "sound.h"

/* Waits at least this long. */
void isa_wait_us(unsigned us);

/* Conventional memory for `bytes` of DMA buffer that doesn't cross a multiple
   of `boundary` (0x10000 for DMA channels 0-3, 0x20000 for 5-7). Returns its
   linear address, or 0. */
unsigned long isa_dma_alloc(unsigned bytes, unsigned long boundary, int *selector);
/* Programs a DMA channel to read `bytes` from `linear` (auto-init: over and
   over). */
void isa_dma_start(int ch, unsigned long linear, unsigned bytes, bool auto_init);
void isa_dma_stop(int ch);

/* The interrupt lines in `lines` (bit n: IRQ n) that are asking for service. */
unsigned isa_irq_requests(unsigned lines);

typedef struct {
    int irq;
    uint8_t old_mask;
    _go32_dpmi_seginfo old_isr, new_isr;
} isa_irq;

/* Puts `isr` on the line and unmasks it. */
bool isa_irq_install(isa_irq *h, int irq, void (*isr)(void));
void isa_irq_remove(isa_irq *h);
/* End of interrupt, at the end of the handler. */
void isa_irq_end(int irq);

/* Mixes `frames` frames and copies them to `linear`, `bytes` long (at most
   ISA_BLOCK_MAX). */
#define ISA_BLOCK_MAX 8192
void isa_fill(unsigned long linear, int frames, unsigned bytes, const sound_format_t *format);

#endif
