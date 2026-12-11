/*
 * Crash reports on Linux, macOS, the BSDs and Android. A fatal signal (a bad
 * pointer, an illegal instruction, a division by zero, an abort) appends the
 * signal, the address and the chain of calls to fjones-crash.log in the saved
 * games folder and says so in a message box. Each address is given as
 * module+offset: with the same executable, "addr2line -f -e fjones 0xoffset"
 * names the function (a position-independent program counts from its start).
 */

#define _GNU_SOURCE /* dladdr, which -std=c99 hides */
#define _DARWIN_C_SOURCE

#include "crash.h"

#include "platform.h"

#include <SDL3/SDL.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <unwind.h>
#ifdef __ANDROID__
#include <android/log.h>
#endif

static char log_path[1024];
static void (*describe_game)(char *buf, size_t size);
static int log_fd = -1;
static volatile sig_atomic_t crashed;
static char stack_memory[64 * 1024]; /* for the handler, if the stack itself ran out */

static void out(const char *format, ...)
{
    char line[1200];
    va_list args;
    va_start(args, format);
    vsnprintf(line, sizeof line, format, args);
    va_end(args);
    if (log_fd >= 0 && write(log_fd, line, strlen(line)) < 0)
        return;
    fputs(line, stderr);
#ifdef __ANDROID__
    __android_log_write(ANDROID_LOG_FATAL, "fjones", line);
#endif
}

static void out_address(uintptr_t address)
{
    Dl_info info;
    if (dladdr((void *)address, &info) && info.dli_fname) {
        const char *name = strrchr(info.dli_fname, '/');
        name = name ? name + 1 : info.dli_fname;
        if (info.dli_sname)
            out("  %s+0x%lx (%s+0x%lx)\n", name,
                (unsigned long)(address - (uintptr_t)info.dli_fbase), info.dli_sname,
                (unsigned long)(address - (uintptr_t)info.dli_saddr));
        else
            out("  %s+0x%lx\n", name, (unsigned long)(address - (uintptr_t)info.dli_fbase));
    } else {
        out("  %p\n", (void *)address);
    }
}

static _Unwind_Reason_Code step(struct _Unwind_Context *context, void *arg)
{
    int *count = arg;
    uintptr_t ip = (uintptr_t)_Unwind_GetIP(context);
    if (!ip || *count >= 40)
        return _URC_END_OF_STACK;
    (*count)++;
    out_address(ip);
    return _URC_NO_REASON;
}

static const char *signal_name(int sig)
{
    switch (sig) {
    case SIGSEGV: return "SIGSEGV (bad memory access)";
    case SIGBUS:  return "SIGBUS (bad memory access)";
    case SIGILL:  return "SIGILL (illegal instruction)";
    case SIGFPE:  return "SIGFPE (arithmetic error)";
    case SIGABRT: return "SIGABRT (abort)";
    default:      return "signal";
    }
}

static void on_signal(int sig, siginfo_t *info, void *context)
{
    (void)context;
    /* A crash while reporting a crash is left to the system. */
    if (crashed) {
        signal(sig, SIG_DFL);
        raise(sig);
        return;
    }
    crashed = 1;
    log_fd = open(log_path, O_WRONLY | O_CREAT | O_APPEND, 0644);
    time_t now = time(NULL);
    struct tm t;
    localtime_r(&now, &t);
    out("---- %04d-%02d-%02d %02d:%02d:%02d, Frankie Jones 3D " FJ_VERSION
        " (built " __DATE__ " " __TIME__ ")\n",
        t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec);
    out("%s\n", signal_name(sig));
    if (info && (sig == SIGSEGV || sig == SIGBUS || sig == SIGILL || sig == SIGFPE))
        out("At address %p\n", info->si_addr);
    out("Calls, innermost first:\n");
    int count = 0;
    _Unwind_Backtrace(step, &count);
    if (describe_game) {
        char line[256] = "";
        describe_game(line, sizeof line);
        out("Game: %s\n", line);
    }
    out("\n");
    bool logged = log_fd >= 0;
    if (logged)
        close(log_fd);

#ifndef __ANDROID__
    char message[1400];
    snprintf(message, sizeof message,
             logged ? "Sorry, the game has crashed (%s).\n\nThe details were written to:\n%s"
                    : "Sorry, the game has crashed (%s).\n\nThe details could not be written to:\n%s",
             signal_name(sig), log_path);
    if (!getenv("FJ_TEST")) /* a test run (tools/test_game.py) has no one to click it away */
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Frankie Jones 3D", message, NULL);
#endif
    /* The handler was set to be used once: when it returns, the signal comes
       again and ends the program as it would have been ended (a core dump,
       the system's crash report). */
}

void crash_install(void (*describe)(char *buf, size_t size))
{
    snprintf(log_path, sizeof log_path, "%sfjones-crash.log", plat_save_dir());
    describe_game = describe;
    stack_t stack = { .ss_sp = stack_memory, .ss_size = sizeof stack_memory };
    sigaltstack(&stack, NULL);
    struct sigaction action;
    memset(&action, 0, sizeof action);
    action.sa_sigaction = on_signal;
    action.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_RESETHAND | SA_NODEFER;
    sigemptyset(&action.sa_mask);
    static const int signals[] = { SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT };
    for (unsigned i = 0; i < sizeof signals / sizeof *signals; i++)
        sigaction(signals[i], &action, NULL);
}
