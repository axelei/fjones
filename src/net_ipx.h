#ifndef FJ_NET_IPX_H
#define FJ_NET_IPX_H

/*
 * The transport over IPX, for DOS (DOSBox's IPX tunnelling, a Novell driver, or a packet-driver
 * shim over Ethernet): what DOS games used on a LAN. An address is 4 bytes of network, 6 of node
 * and 2 of socket, as IPX has them. Everything is in DOS memory below 1 MB, which IPX can see:
 * a few receive buffers always posted and a few for sending, allocated when the game opens.
 */

#include "net_transport.h"

/* Is an IPX driver loaded? */
bool net_ipx_available(void);
/* Opens a socket: `port` != 0 is the game's own socket (a host: where guests find it), 0 any (a guest).
   NULL if there is no driver, or no memory or sockets. `local_only` is not meaningful here. */
net_transport_t *net_ipx_open(unsigned port, bool local_only);
void net_ipx_close(net_transport_t *t);
/* "AABBCCDDEEFF" (a node on this network), "NNNNNNNN.AABBCCDDEEFF" (network and node). */
bool net_ipx_resolve(const char *text, unsigned default_port, net_addr_t *out);
void net_ipx_format(const net_addr_t *a, char *buf, int size);

#endif
