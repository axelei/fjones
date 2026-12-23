/* Is DirectInput healthy on this machine? Asking it to list the pads walks every HID device for its
   name, and a device that never answers holds the caller for good, in the driver, where not even
   killing the thread helps: the process then stays after its window is closed (seen with stale USB
   entries and a headset's runtime). So the question goes to a child process (this program with
   -dinputprobe) that is given a few seconds. If it hasn't answered, the child is abandoned (it may
   linger as a process of its own until the driver lets go), DirectInput is left out, and the
   verdict is kept in a file so the next starts don't ask again. Delete the file to ask again. */

#include <stdio.h>
#include <windows.h>

static BOOL CALLBACK each(const void *inst, LPVOID ref)
{
    (void)inst;
    (void)ref;
    return TRUE; /* (go on to the next) */
}

/* The child: starts DirectInput and lists the pads, as SDL will. */
void dinput_win_probe(void)
{
    /* IID_IDirectInput8W, spelt out so no DirectInput header is needed */
    static const GUID iid = { 0xBF798031, 0x483A, 0x4DA2, { 0xAA, 0x99, 0x5D, 0x64, 0xED, 0x36, 0x97, 0x00 } };
    typedef HRESULT(WINAPI * create_fn)(HINSTANCE, DWORD, REFIID, LPVOID *, LPUNKNOWN);
    HMODULE lib = LoadLibraryA("dinput8.dll");
    if (!lib)
        return;
    create_fn create = (create_fn)(void *)GetProcAddress(lib, "DirectInput8Create");
    if (!create)
        return;
    void **di = NULL;
    if (create(GetModuleHandleA(NULL), 0x0800, &iid, (LPVOID *)&di, NULL) != S_OK || !di)
        return;
    typedef HRESULT(WINAPI * enum_fn)(void *, DWORD, BOOL(CALLBACK *)(const void *, LPVOID), LPVOID, DWORD);
    ((enum_fn)(*(void ***)di)[4])(di, 4 /* DI8DEVCLASS_GAMECTRL */, each, NULL, 1 /* DIEDFL_ATTACHEDONLY */);
    typedef ULONG(WINAPI * release_fn)(void *);
    ((release_fn)(*(void ***)di)[2])(di);
}

/* 1 if DirectInput answered in time (or couldn't be asked), 0 if it hangs. `verdict` is the file
   that keeps a "hangs". */
int dinput_win_ok(unsigned ms, const char *verdict)
{
    if (GetFileAttributesA(verdict) != INVALID_FILE_ATTRIBUTES)
        return 0;
    char exe[MAX_PATH], cmd[MAX_PATH + 32];
    if (!GetModuleFileNameA(NULL, exe, sizeof exe))
        return 1;
    snprintf(cmd, sizeof cmd, "\"%s\" -dinputprobe", exe);
    STARTUPINFOA si;
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    PROCESS_INFORMATION pi;
    if (!CreateProcessA(NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi))
        return 1;
    DWORD r = WaitForSingleObject(pi.hProcess, ms);
    if (r != WAIT_OBJECT_0)
        TerminateProcess(pi.hProcess, 1);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    if (r == WAIT_OBJECT_0)
        return 1;
    FILE *f = fopen(verdict, "w");
    if (f) {
        fputs("DirectInput did not answer in time on this machine, so it is left out.\nDelete this file to try it again.\n", f);
        fclose(f);
    }
    return 0;
}
