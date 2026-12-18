#ifndef FJ_NET_LINK_H
#define FJ_NET_LINK_H

/* The transport this platform plays over (UDP; IPX on DOS), so the game does not care which. */

#ifdef FJ_PLATFORM_DOS
#include "net_ipx.h"
#include "net_serial.h"
/* Which way it goes: 0 IPX, 1..4 a null-modem cable on that COM port (two players); set from the menu. */
int net_link_com(void); /* (the menu setting) */
#define NET_LINK_BAUD 115200
#define net_link_open(port, local) (net_link_com() ? net_serial_open(net_link_com(), NET_LINK_BAUD) : net_ipx_open((port), (local)))
#define net_link_close(t)          ((t) && (t)->name[0] == 's' ? net_serial_close(t) : net_ipx_close(t))
bool net_link_resolve(const char *text, unsigned default_port, net_addr_t *out);
void net_link_format(const net_addr_t *a, char *buf, int size);
#else
#include "net_udp.h"
#define net_link_open(port, local)  net_udp_open((port), (local))
#define net_link_close(t)           net_udp_close(t)
#define net_link_resolve(s, p, out) net_udp_resolve((s), (p), (out))
#define net_link_format(a, buf, n)  net_udp_format((a), (buf), (n))
#endif

#endif
