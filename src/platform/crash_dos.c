/*
 * Crash reports on DOS (DJGPP). A fatal signal (a bad pointer, an illegal
 * instruction, a division by zero, an abort) puts the registers and the chain
 * of calls in FJCRASH.LOG next to FJONES.EXE, gives back the text screen and
 * keyboard, says so, and lets DJGPP print its own report too. With the same
 * FJONES.EXE, "addr2line -f -e FJONES.EXE 0xeip" (or symify) names the
 * function. The chain of calls follows the frame pointers: with the optimiser
 * on, the frames in the middle can be missing.
 */

#include "crash.h"

#include "platform.h"

#include <setjmp.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/exceptn.h>
#include <time.h>

static char log_path[300];
static void (*describe_game)(char *buf, size_t size);
static volatile int crashed;

static const char *signal_name(int sig)
{
    switch (sig) {
    case SIGSEGV: return "SIGSEGV (bad memory access)";
    case SIGILL:  return "SIGILL (illegal instruction)";
    case SIGFPE:  return "SIGFPE (arithmetic error)";
    case SIGABRT: return "SIGABRT (abort)";
    default:      return "signal";
    }
}

static void on_signal(int sig)
{
    if (!crashed) {
        crashed = 1;
        FILE *f = fopen(log_path, "a");
        if (f) {
            time_t now = time(NULL);
            struct tm *t = localtime(&now);
            if (t)
                fprintf(f, "---- %04d-%02d-%02d %02d:%02d:%02d, Frankie Jones 3D " FJ_VERSION
                           " (built " __DATE__ " " __TIME__ ")\n",
                        t->tm_year + 1900, t->tm_mon + 1, t->tm_mday, t->tm_hour, t->tm_min,
                        t->tm_sec);
            fprintf(f, "%s\n", signal_name(sig));
            if (__djgpp_exception_state_ptr) {
                const struct __jmp_buf *s = &__djgpp_exception_state[0];
                fprintf(f, "EIP %08lx  ESP %08lx  EBP %08lx  EFLAGS %08lx\n", s->__eip, s->__esp,
                        s->__ebp, s->__eflags);
                fprintf(f, "EAX %08lx  EBX %08lx  ECX %08lx  EDX %08lx\n", s->__eax, s->__ebx,
                        s->__ecx, s->__edx);
                fprintf(f, "ESI %08lx  EDI %08lx  CS %04x  DS %04x  SS %04x\n", s->__esi, s->__edi,
                        s->__cs, s->__ds, s->__ss);
                fprintf(f, "Calls, innermost first:\n  %08lx\n", s->__eip);
                fflush(f);
                /* The frame pointers, as long as they climb the stack sensibly. */
                unsigned long esp = s->__esp, ebp = s->__ebp;
                for (int i = 0; i < 24; i++) {
                    if (ebp < esp || ebp - esp > 0x100000 || (ebp & 3))
                        break;
                    unsigned long ret = ((unsigned long *)ebp)[1], next = ((unsigned long *)ebp)[0];
                    if (ret < 0x1000)
                        break;
                    fprintf(f, "  %08lx\n", ret);
                    fflush(f);
                    if (next <= ebp)
                        break;
                    ebp = next;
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
        /* The cards stopped, the text screen and the keyboard back, then the message. */
        plat_hardware_stop();
        plat_shutdown();
        printf("\nSorry, the game has crashed (%s).\n\nThe details were written to:\n%s\n\n",
               signal_name(sig), log_path);
        fflush(stdout);
    }
    /* DJGPP's own report follows, and the program ends. */
    signal(sig, SIG_DFL);
    raise(sig);
}

void crash_install(void (*describe)(char *buf, size_t size))
{
    snprintf(log_path, sizeof log_path, "%sFJCRASH.LOG", plat_save_dir());
    describe_game = describe;
    signal(SIGSEGV, on_signal);
    signal(SIGILL, on_signal);
    signal(SIGFPE, on_signal);
    signal(SIGABRT, on_signal);
}
