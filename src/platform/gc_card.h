#ifndef FJ_GC_CARD_H
#define FJ_GC_CARD_H

#include <stdbool.h>

/* Makes the settings, the scores and the saved games on a memory card (slot A, else B) readable and writable
   as "card:/NAME". False with no card to use. */
bool gc_card_mount(void);

#endif
