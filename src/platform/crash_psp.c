/*
 * Crash reports on the PSP. An exception writes the registers and the chain
 * of calls to fjones-crash.log in the game's folder and shows them on the
 * screen until a button is pressed. Addresses are given as module+offset: with
 * the same fjones.prx, "psp-addr2line -f -e fjones.prx 0xoffset" names the
 * function (the module is loaded at an address of its own each time).
 */

#include "crash.h"

#include "platform.h"

#include <pspctrl.h>
#include <pspdebug.h>
#include <pspkernel.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static char log_path[300];
static void (*describe_game)(char *buf, size_t size);
static FILE *log_file;

static void out(const char *format, ...)
{
    char line[300];
    va_list args;
    va_start(args, format);
    vsnprintf(line, sizeof line, format, args);
    va_end(args);
    if (log_file)
        fputs(line, log_file);
    pspDebugScreenPrintf("%s", line);
}

static unsigned module_base;

static void out_address(const char *label, unsigned address)
{
    if (module_base && address >= module_base)
        out("%smodule+0x%x\n", label, address - module_base);
    else
        out("%s0x%08x\n", label, address);
}

static void on_exception(PspDebugRegBlock *r)
{
    pspDebugScreenInit();
    log_file = fopen(log_path, "a");
    /* The module's own start, to count the addresses from. */
    SceUID id = sceKernelGetModuleIdByAddress((void *)r->epc);
    SceKernelModuleInfo info;
    memset(&info, 0, sizeof info);
    info.size = sizeof info;
    if (id >= 0 && sceKernelQueryModuleInfo(id, &info) >= 0)
        module_base = info.text_addr;
    out("---- Frankie Jones 3D " FJ_VERSION " (built " __DATE__ " " __TIME__ ")\n");
    out("Sorry, the game has crashed (exception, cause 0x%08x).\n", r->cause);
    out_address("At ", r->epc);
    out("Bad address 0x%08x, status 0x%08x\n", r->badvaddr, r->status);
    out_address("RA ", r->r[31]);
    out("SP 0x%08x\n", r->r[29]);
    PspDebugStackTrace trace[16];
    int n = pspDebugGetStackTrace2(r, trace, 16);
    out("Calls, innermost first:\n");
    for (int i = 0; i < n; i++)
        out_address("  ", trace[i].call_addr);
    if (describe_game) {
        char line[200] = "";
        describe_game(line, sizeof line);
        out("Game: %s\n", line);
    }
    out("\nWritten to %s\nPress any button.\n", log_file ? log_path : "(nowhere: it could not be written)");
    if (log_file) {
        fputs("\n", log_file);
        fclose(log_file);
    }
    sceCtrlSetSamplingCycle(0);
    sceCtrlSetSamplingMode(PSP_CTRL_MODE_DIGITAL);
    SceCtrlData pad;
    sceKernelDelayThread(500 * 1000);
    do {
        sceKernelDelayThread(20 * 1000);
        sceCtrlReadBufferPositive(&pad, 1);
    } while (!pad.Buttons);
    sceKernelExitGame();
}

void crash_install(void (*describe)(char *buf, size_t size))
{
    snprintf(log_path, sizeof log_path, "%sfjones-crash.log", plat_save_dir());
    describe_game = describe;
    pspDebugInstallErrorHandler(on_exception);
}
