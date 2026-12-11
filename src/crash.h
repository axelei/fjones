/* Crash reports (Windows, Linux, macOS, the BSDs, Android, DOS, PSP and 3DS;
   the browser has its own in web/shell.html): a crash writes fjones-crash.log
   (FJCRASH.LOG on DOS) in the saved games folder and says so, instead of the
   program just disappearing. The Vita's system makes its own crash dump. */
#ifndef FJ_CRASH_H
#define FJ_CRASH_H

#include <stddef.h>

/* Call after plat_init. describe writes a line about what the game was doing. */
void crash_install(void (*describe)(char *buf, size_t size));

#endif
