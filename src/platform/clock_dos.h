#ifndef FJ_CLOCK_DOS_H
#define FJ_CLOCK_DOS_H

/* The real-time clock's periodic interrupt (IRQ 8), for whoever needs a
   steady beat: the music and the PC speaker. It leaves the PIT, the BIOS
   clock and uclock() alone, and runs only while somebody uses it. */

#include <stdbool.h>

#define DOS_CLOCK_HZ 256

/* Calls fn from the interrupt, DOS_CLOCK_HZ times a second. */
bool dos_clock_add(void (*fn)(void));
void dos_clock_remove(void (*fn)(void));
/* For a crash or the end of the program: stops the interrupt and hushes the
   speaker, whoever was using them. */
void dos_clock_shutdown(void);

#endif
