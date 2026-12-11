/* Crash reports (Windows): a crash writes fjones-crash.log in the saved
   games folder and says so in a message box, instead of the program just
   disappearing. */
#ifndef FJ_CRASH_H
#define FJ_CRASH_H

#include <stddef.h>

/* Call after plat_init. describe writes a line about what the game was doing. */
void crash_install(void (*describe)(char *buf, size_t size));

#endif
