/* Is DirectInput healthy on this machine? Asking it to start walks every HID device for its name,
   and a device that never answers hangs the caller for good (seen with stale USB entries and a
   headset's runtime). So the question goes to a thread that is given a few seconds; a thread still
   stuck after that is left behind, harmlessly, and the game goes without DirectInput. */

#include <windows.h>

static BOOL CALLBACK each(const void *inst, LPVOID ref)
{
    (void)inst;
    (void)ref;
    return TRUE; /* (go on to the next) */
}

static DWORD WINAPI probe(LPVOID arg)
{
    /* IID_IDirectInput8W, spelt out so no DirectInput header is needed */
    static const GUID iid = { 0xBF798031, 0x483A, 0x4DA2, { 0xAA, 0x99, 0x5D, 0x64, 0xED, 0x36, 0x97, 0x00 } };
    typedef HRESULT(WINAPI * create_fn)(HINSTANCE, DWORD, REFIID, LPVOID *, LPUNKNOWN);
    (void)arg;
    HMODULE lib = LoadLibraryA("dinput8.dll");
    if (!lib)
        return 0;
    create_fn create = (create_fn)(void *)GetProcAddress(lib, "DirectInput8Create");
    if (create) {
        void **di = NULL;
        if (create(GetModuleHandleA(NULL), 0x0800, &iid, (LPVOID *)&di, NULL) == S_OK && di) {
            /* what SDL does next: list the pads (this is where a HID device that won't answer holds it) */
            typedef HRESULT(WINAPI * enum_fn)(void *, DWORD, BOOL(CALLBACK *)(const void *, LPVOID), LPVOID, DWORD);
            ((enum_fn)(*(void ***)di)[4])(di, 4 /* DI8DEVCLASS_GAMECTRL */, each, NULL, 1 /* DIEDFL_ATTACHEDONLY */);
            typedef ULONG(WINAPI * release_fn)(void *);
            ((release_fn)(*(void ***)di)[2])(di);
        }
    }
    return 0;
}

/* 1 if DirectInput answered in time (or isn't there to ask), 0 if it hangs. */
int dinput_win_ok(unsigned ms)
{
    HANDLE t = CreateThread(NULL, 0, probe, NULL, 0, NULL);
    if (!t)
        return 1;
    DWORD r = WaitForSingleObject(t, ms);
    CloseHandle(t);
    return r == WAIT_OBJECT_0;
}
