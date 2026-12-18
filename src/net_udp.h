#ifndef FJ_NET_UDP_H
#define FJ_NET_UDP_H

/* The transport over UDP (IPv4), for the desktop and Android; other platforms have their own
   (or none yet: net_udp_open then fails). Addresses are 4 bytes of IP and 2 of port. */

#include "net_transport.h"

/* Opens a socket on `port` (0: any, for a guest). `local_only`: reachable from this machine alone
   (the tests: the firewall does not ask about those). NULL if it cannot. */
net_transport_t *net_udp_open(unsigned port, bool local_only);
void net_udp_close(net_transport_t *t);
/* "host", "host:port", "1.2.3.4:27960": false if it does not resolve. */
bool net_udp_resolve(const char *text, unsigned default_port, net_addr_t *out);
/* "1.2.3.4:5" */
void net_udp_format(const net_addr_t *a, char *buf, int size);
/* The port the socket is bound to. */
unsigned net_udp_port(const net_transport_t *t);

#endif
