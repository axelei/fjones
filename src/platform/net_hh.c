/* Bringing the network up on the handhelds (net_udp.c has the sockets): the console's own steps before the
   BSD calls work. Written from the SDKs' headers; compile-checked only, never run on a device. */

#include "net_udp.h"

#ifdef FJ_TEST_DIR
/* The console test build says how each step went (NETHH.TXT beside it): the emulators say nothing. */
#include <stdarg.h>
#include <stdio.h>
static void hhlog(const char *fmt, ...)
{
    FILE *f = fopen(FJ_TEST_DIR "NETHH.TXT", "a");
    if (!f)
        return;
    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fclose(f);
}
#else
#define hhlog(...) ((void)0)
#endif

#if defined(__3DS__)
#include <3ds.h>
#include <malloc.h>

bool net_hh_start(void)
{
    static bool done, ok;
    if (!done) {
        done = true;
        u32 *buf = memalign(0x1000, 0x40000);
        Result r = buf ? socInit(buf, 0x40000) : -1;
        hhlog("3ds: buffer %p, socInit %08x\n", (void *)buf, (unsigned)r);
        ok = buf && R_SUCCEEDED(r);
    }
    return ok;
}

#elif defined(__SWITCH__)
#include <switch.h>

bool net_hh_start(void)
{
    static bool done, ok;
    if (!done) {
        done = true;
        Result r = socketInitializeDefault();
        hhlog("switch: socketInitializeDefault %08x\n", (unsigned)r);
        ok = R_SUCCEEDED(r);
    }
    return ok;
}

#elif defined(__vita__)
#include <psp2/net/net.h>
#include <psp2/net/netctl.h>
#include <psp2/sysmodule.h>

bool net_hh_start(void)
{
    static bool done, ok;
    static char pool[256 * 1024];
    if (!done) {
        done = true;
        sceSysmoduleLoadModule(SCE_SYSMODULE_NET);
        SceNetInitParam p = { pool, sizeof pool, 0 };
        ok = sceNetInit(&p) >= 0 && sceNetCtlInit() >= 0;
    }
    return ok;
}

#elif defined(__PSP__)
#include <pspkernel.h>
#include <pspnet.h>
#include <pspnet_apctl.h>
#include <pspnet_inet.h>
#include <pspnet_resolver.h>
#include <pspsdk.h>
#include <psputility.h>

bool net_hh_start(void)
{
    static bool done, ok;
    if (!done) {
        done = true;
        int a = sceUtilityLoadNetModule(PSP_NET_MODULE_COMMON), b = sceUtilityLoadNetModule(PSP_NET_MODULE_INET);
        int c = (a >= 0 && b >= 0) ? pspSdkInetInit() : -1;
        int d = c == 0 ? sceNetApctlConnect(1) : -1; /* the first saved connection */
        hhlog("psp: common %08x, inet %08x, inetinit %08x, apctl connect %08x\n", (unsigned)a, (unsigned)b, (unsigned)c, (unsigned)d);
        ok = a >= 0 && b >= 0 && c == 0 && d == 0;
        for (int i = 0; ok && i < 300; i++) { /* up to 15 s for an address */
            int state = 0;
            sceNetApctlGetState(&state);
            if (i % 20 == 0)
                hhlog("psp: apctl state %d\n", state);
            if (state == PSP_NET_APCTL_STATE_GOT_IP)
                return true;
            sceKernelDelayThread(50 * 1000);
        }
        ok = false;
    }
    return ok;
}

#else

bool net_hh_start(void)
{
    return true;
}

#endif
