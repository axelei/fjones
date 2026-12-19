/* Bringing the network up on the handhelds (net_udp.c has the sockets): the console's own steps before the
   BSD calls work. Written from the SDKs' headers; compile-checked only, never run on a device. */

#include "net_udp.h"

#if defined(__3DS__)
#include <3ds.h>
#include <malloc.h>

bool net_hh_start(void)
{
    static bool done, ok;
    if (!done) {
        done = true;
        u32 *buf = memalign(0x1000, 0x40000);
        ok = buf && R_SUCCEEDED(socInit(buf, 0x40000));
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
        ok = sceUtilityLoadNetModule(PSP_NET_MODULE_COMMON) >= 0 && sceUtilityLoadNetModule(PSP_NET_MODULE_INET) >= 0 &&
             pspSdkInetInit() == 0 && sceNetApctlConnect(1) == 0; /* the first saved connection */
        for (int i = 0; ok && i < 300; i++) { /* up to 15 s for an address */
            int state = 0;
            sceNetApctlGetState(&state);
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
