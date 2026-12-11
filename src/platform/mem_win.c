/* The program's memory on Windows, for the tests (tools/test_game.py). */

#include <windows.h>
#include <psapi.h>

unsigned long mem_win_private_kb(void)
{
    PROCESS_MEMORY_COUNTERS_EX counters;
    counters.cb = sizeof counters;
    if (!GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS *)&counters,
                              sizeof counters))
        return 0;
    return (unsigned long)(counters.PrivateUsage / 1024);
}
