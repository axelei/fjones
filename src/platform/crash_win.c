/*
 * Crash reports on Windows. The report gives each address as module+offset:
 * with the same fjones.exe, "addr2line -f -e fjones.exe 0x140000000+offset"
 * or "nm -n" names the function.
 */

#include "crash.h"

#include "platform.h"

#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <windows.h>

#define HEAP_CORRUPTION 0xC0000374u

static wchar_t log_path[1024];
static void (*describe_game)(char *buf, size_t size);
static HANDLE log_file;
static volatile LONG crashed;

static void out(const char *format, ...)
{
    char line[1200];
    va_list args;
    va_start(args, format);
    vsnprintf(line, sizeof line, format, args);
    va_end(args);
    DWORD written;
    WriteFile(log_file, line, (DWORD)strlen(line), &written, NULL);
}

static void out_address(const char *label, uintptr_t address)
{
    HMODULE module;
    char path[MAX_PATH];
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                               GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           (LPCSTR)address, &module) &&
        GetModuleFileNameA(module, path, sizeof path)) {
        const char *name = strrchr(path, '\\');
        out("%s%s+0x%lx\r\n", label, name ? name + 1 : path,
            (unsigned long)(address - (uintptr_t)module));
    } else {
        out("%s%p\r\n", label, (void *)address);
    }
}

static void out_stack(const CONTEXT *context)
{
#if defined(__x86_64__) || defined(_M_X64)
    CONTEXT c = *context;
    out("Calls, innermost first:\r\n");
    for (int i = 0; i < 40 && c.Rip; i++) {
        out_address("  ", (uintptr_t)c.Rip);
        DWORD64 base, frame;
        PRUNTIME_FUNCTION function = RtlLookupFunctionEntry(c.Rip, &base, NULL);
        if (function) {
            PVOID data;
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, c.Rip, function, &c, &data, &frame, NULL);
        } else if (!IsBadReadPtr((void *)(uintptr_t)c.Rsp, 8)) {
            c.Rip = *(DWORD64 *)(uintptr_t)c.Rsp;
            c.Rsp += 8;
        } else {
            break;
        }
    }
#else
    (void)context;
#endif
}

static void report(const EXCEPTION_POINTERS *e)
{
    /* A crash while reporting a crash is left to Windows. */
    if (InterlockedExchange(&crashed, 1))
        return;
    const EXCEPTION_RECORD *r = e->ExceptionRecord;

    log_file = CreateFileW(log_path, FILE_APPEND_DATA, FILE_SHARE_READ, NULL, OPEN_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    bool logged = log_file != INVALID_HANDLE_VALUE;
    if (logged) {
        SYSTEMTIME t;
        GetLocalTime(&t);
        out("---- %04d-%02d-%02d %02d:%02d:%02d, Frankie Jones 3D " FJ_VERSION
            " (built " __DATE__ " " __TIME__ ")\r\n",
            t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
        out("Exception 0x%08lx%s\r\n", (unsigned long)r->ExceptionCode,
            r->ExceptionCode == EXCEPTION_ACCESS_VIOLATION ? " (access violation)"
            : r->ExceptionCode == EXCEPTION_STACK_OVERFLOW ? " (stack overflow)"
            : r->ExceptionCode == HEAP_CORRUPTION ? " (heap corruption)" : "");
        out_address("At ", (uintptr_t)r->ExceptionAddress);
        if (r->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && r->NumberParameters >= 2)
            out("%s address %p\r\n", r->ExceptionInformation[0] ? "Writing" : "Reading",
                (void *)r->ExceptionInformation[1]);
        out_stack(e->ContextRecord);
        if (describe_game) {
            char line[256] = "";
            describe_game(line, sizeof line);
            out("Game: %s\r\n", line);
        }
        out("\r\n");
        CloseHandle(log_file);
    }

    wchar_t message[1400];
    _snwprintf(message, sizeof message / sizeof *message - 1,
               logged ? L"Sorry, the game has crashed (error 0x%08lx).\n\n"
                        L"The details were written to:\n%ls"
                      : L"Sorry, the game has crashed (error 0x%08lx).\n\n"
                        L"The details could not be written to:\n%ls",
               (unsigned long)r->ExceptionCode, log_path);
    message[sizeof message / sizeof *message - 1] = 0;
    /* Give back the mouse, which the game may be holding. */
    ClipCursor(NULL);
    ReleaseCapture();
    while (ShowCursor(TRUE) < 0)
        ;
    /* A test run (tools/test_game.py) has no one to click the box away. */
    if (!GetEnvironmentVariableW(L"FJ_TEST", NULL, 0))
        MessageBoxW(NULL, message, L"Frankie Jones 3D",
                    MB_OK | MB_ICONERROR | MB_TOPMOST | MB_SETFOREGROUND);
}

static LONG WINAPI on_unhandled(EXCEPTION_POINTERS *e)
{
    report(e);
    return EXCEPTION_EXECUTE_HANDLER; /* ends the program */
}

/* Windows ends the program on a damaged heap without asking the unhandled
   exception filter, so that one is caught on its way. */
static LONG WINAPI on_any(EXCEPTION_POINTERS *e)
{
    if (e->ExceptionRecord->ExceptionCode == HEAP_CORRUPTION) {
        report(e);
        TerminateProcess(GetCurrentProcess(), HEAP_CORRUPTION);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

void crash_install(void (*describe)(char *buf, size_t size))
{
    char path[1024];
    snprintf(path, sizeof path, "%sfjones-crash.log", plat_save_dir());
    if (!MultiByteToWideChar(CP_UTF8, 0, path, -1, log_path, sizeof log_path / sizeof *log_path))
        return;
    describe_game = describe;
    SetUnhandledExceptionFilter(on_unhandled);
    AddVectoredExceptionHandler(1, on_any);
}
