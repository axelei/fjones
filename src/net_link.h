#ifndef FJ_NET_LINK_H
#define FJ_NET_LINK_H

/* The transport this platform plays over (UDP; IPX on DOS), so the game does not care which. */

#ifdef FJ_PLATFORM_DOS
#include "net_ipx.h"
#include "net_serial.h"
/* Which way it goes: 0 IPX, 1..4 a null-modem cable on that COM port (two players); set from the menu. */
int net_link_com(void); /* (the menu setting) */
int net_link_baud(void);  /* (the setting: 0 is the best the port has) */
#define net_link_open(port, local) (net_link_com() ? net_serial_open(net_link_com(), net_link_baud()) : net_ipx_open((port), (local)))
#define net_link_close(t)          ((t) && (t)->name[0] == 's' ? net_serial_close(t) : net_ipx_close(t))
bool net_link_resolve(const char *text, unsigned default_port, net_addr_t *out);
void net_link_format(const net_addr_t *a, char *buf, int size);
#elif defined(__EMSCRIPTEN__)
#include "net_ws.h"
/* The browser: only a guest, over a WebSocket (platform/net_wsc.c). */
net_transport_t *net_wsc_open(void);
void net_wsc_close(net_transport_t *t);
bool net_wsc_resolve(const char *text, unsigned default_port, net_addr_t *out);
void net_wsc_format(const net_addr_t *a, char *buf, int size);
#define net_link_open(port, local)  ((void)(port), (void)(local), net_wsc_open())
#define net_link_close(t)           net_wsc_close(t)
#define net_link_resolve(s, p, out) net_wsc_resolve((s), (p), (out))
#define net_link_format(a, buf, n)  net_wsc_format((a), (buf), (n))
#else
#include "net_udp.h"
#include "net_ws.h"
#define net_link_open(port, local)  net_udp_open((port), (local))
/* net_link_close is in net_ws.c: it closes a host's WebSocket listener too */
#define net_link_resolve(s, p, out) net_udp_resolve((s), (p), (out))
#define net_link_format(a, buf, n)  net_udp_format((a), (buf), (n))
#endif

#endif
