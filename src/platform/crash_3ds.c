/*
 * Crash reports on the 3DS. A CPU exception writes the registers to
 * fjones-crash.log in the game's folder, then hands over to the system's own
 * error screen. Addresses are plain: with the same fjones.elf,
 * "arm-none-eabi-addr2line -f -e fjones.elf 0xpc" names the function.
 */

#include "crash.h"

#include "platform.h"

#include <3ds/errf.h>
#include <3ds/thread.h>
#include <3ds/types.h>
#include <stdio.h>
#include <string.h>

static char log_path[300];
static void (*describe_game)(char *buf, size_t size);
static ERRF_ExceptionData exception_data;
static u64 handler_stack[1024]; /* 8 KB, for the handler: the program's own may be gone */

static const char *kind(ERRF_ExceptionType t)
{
    return t == ERRF_EXCEPTION_PREFETCH_ABORT ? "prefetch abort"
         : t == ERRF_EXCEPTION_DATA_ABORT     ? "data abort"
         : t == ERRF_EXCEPTION_UNDEFINED      ? "undefined instruction"
                                              : "floating point exception";
}

static void on_exception(ERRF_ExceptionInfo *info, CpuRegisters *regs)
{
    FILE *f = fopen(log_path, "a");
    if (f) {
        fprintf(f, "---- Frankie Jones 3D " FJ_VERSION " (built " __DATE__ " " __TIME__ ")\n");
        fprintf(f, "Exception: %s (fsr 0x%08lx, far 0x%08lx)\n", kind(info->type),
                (unsigned long)info->fsr, (unsigned long)info->far);
        fprintf(f, "PC 0x%08lx  LR 0x%08lx  SP 0x%08lx  CPSR 0x%08lx\n", (unsigned long)regs->pc,
                (unsigned long)regs->lr, (unsigned long)regs->sp, (unsigned long)regs->cpsr);
        for (int i = 0; i < 13; i++)
            fprintf(f, "r%d 0x%08lx%s", i, (unsigned long)regs->r[i], i % 4 == 3 ? "\n" : "  ");
        fprintf(f, "\nCalls, innermost first (words on the stack that look like code):\n");
        const u32 *sp = (const u32 *)regs->sp;
        int found = 0;
        /* Only what is in the page the stack pointer is in: that is mapped. */
        int words = (int)((0x1000 - ((u32)sp & 0xFFF)) / 4);
        for (int i = 0; i < words && i < 256 && found < 24; i++) {
            u32 w = sp[i];
            if (w >= 0x00100000 && w < 0x00800000) { /* where the program is loaded */
                fprintf(f, "  0x%08lx\n", (unsigned long)w);
                found++;
            }
        }
        if (describe_game) {
            char line[256] = "";
            describe_game(line, sizeof line);
            fprintf(f, "Game: %s\n", line);
        }
        fprintf(f, "\n");
        fclose(f);
    }
    ERRF_ExceptionHandler(info, regs); /* the system's screen; does not return */
}

void crash_install(void (*describe)(char *buf, size_t size))
{
    snprintf(log_path, sizeof log_path, "%sfjones-crash.log", plat_save_dir());
    describe_game = describe;
    threadOnException(on_exception, handler_stack + 1024, &exception_data);
}
