#ifndef FJ_NET_LINK_H
#define FJ_NET_LINK_H

/* The transport this platform plays over (UDP; IPX on DOS), so the game does not care which. */

#ifdef FJ_PLATFORM_DOS
#include "net_ipx.h"
#define net_link_open(port, local)  net_ipx_open((port), (local))
#define net_link_close(t)           net_ipx_close(t)
#define net_link_resolve(s, p, out) net_ipx_resolve((s), (p), (out))
#define net_link_format(a, buf, n)  net_ipx_format((a), (buf), (n))
#else
#include "net_udp.h"
#define net_link_open(port, local)  net_udp_open((port), (local))
#define net_link_close(t)           net_udp_close(t)
#define net_link_resolve(s, p, out) net_udp_resolve((s), (p), (out))
#define net_link_format(a, buf, n)  net_udp_format((a), (buf), (n))
#endif

#endif
