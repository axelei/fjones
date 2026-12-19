#ifndef FJ_NET_WS_H
#define FJ_NET_WS_H

/*
 * WebSocket guests for a host: browsers cannot send UDP, so the web build joins over a WebSocket (TCP).
 * The host keeps listening on its UDP socket as always and also on a TCP port that speaks just enough of
 * RFC 6455 for a browser (the upgrade, binary frames, ping and close); each message is one packet of the
 * game's own protocol. The two are joined as one transport, so nothing above knows the difference: a web
 * guest's address is 4 bytes (a marker, its slot and a number that tells it from a later guest in the slot).
 */

#include "net_transport.h"

#define NET_WS_PORT 27961

/* Wraps `udp` (which it then owns) with a listener on `tcp_port`. NULL if the port cannot be had: the
   caller goes on with `udp` alone. `local_only`: loopback only (the tests). */
net_transport_t *net_ws_wrap(net_transport_t *udp, unsigned tcp_port, bool local_only);
/* Closes a transport made by net_ws_wrap, or any other. */
#ifndef __EMSCRIPTEN__
void net_link_close(net_transport_t *t);
#endif

/* The helpers a test of the handshake can use. */
void net_ws_accept_key(const char *key, char *out, int size);

#endif
