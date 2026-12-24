/* Bringing the network up on the consoles (net_udp.c has the sockets): each one's own steps before the BSD
   calls work. Written from the SDKs' headers. */

#ifdef HW_RVL
#define _DEFAULT_SOURCE 1 /* (usleep: -std=c99 hides it) */
#endif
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

#elif defined(HW_RVL) /* the Wii */
#include <errno.h>
#include <network.h>
#include <unistd.h>

bool net_hh_start(void)
{
    static bool done, ok;
    if (!done) {
        done = true;
        s32 r = -1;
        for (int i = 0; i < 100 && (r = net_init()) == -EAGAIN; i++)
            usleep(100 * 1000);
        hhlog("wii: net_init %d\n", (int)r);
        ok = r >= 0;
    }
    return ok;
}

#elif defined(HW_DOL) /* the GameCube */
#include <network.h>

bool net_hh_start(void)
{
    static bool done, ok;
    if (!done) {
        done = true;
        /* A broadband adapter, with an address by DHCP. Without one this fails, and a game has only bots. */
        char ip[16] = { 0 }, mask[16] = { 0 }, gateway[16] = { 0 };
        s32 r = if_config(ip, mask, gateway, true, 20);
        hhlog("gamecube: if_config %d, address %s\n", (int)r, ip);
        ok = r >= 0;
    }
    return ok;
}

#elif defined(FJ_PLATFORM_DC)
#include <kos/net.h>

bool net_hh_start(void)
{
    static bool done, ok;
    if (!done) {
        done = true;
        /* A broadband adapter (or the LAN one), with its address from the console's settings or by DHCP. */
        int r = net_default_dev ? 0 : net_init(0);
        hhlog("dc: net_init %d, device %p\n", r, (void *)net_default_dev);
        ok = r >= 0 && net_default_dev;
    }
    return ok;
}

#elif defined(FJ_PLATFORM_PS3)
#include <net/net.h>
#include <sysmodule/sysmodule.h>

bool net_hh_start(void)
{
    static bool done, ok;
    if (!done) {
        done = true;
        int a = sysModuleLoad(SYSMODULE_NET), b = netInitialize();
        hhlog("ps3: module %d, netInitialize %d\n", a, b);
        ok = b >= 0;
    }
    return ok;
}

#else

bool net_hh_start(void)
{
    return true;
}

#endif
