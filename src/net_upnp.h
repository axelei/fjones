#ifndef FJ_NET_UPNP_H
#define FJ_NET_UPNP_H

/* Asks the router to let the internet reach a hosted game (UPnP: SSDP to find it, SOAP to ask), on the desktop
   and Android; elsewhere there is none and these do nothing. Nothing here waits: upnp_poll takes the next step. */

#include <stdbool.h>

typedef enum {
    UPNP_OFF,     /* not asked for (or not to be had here) */
    UPNP_WORKING, /* looking for the router, or asking it */
    UPNP_OPEN,    /* the port is open: upnp_address says where friends join */
    UPNP_FAILED,  /* no router answered */
    UPNP_REFUSED, /* it would not open the port (upnp_address still says where one forwarded by hand is) */
    UPNP_SHARED,  /* the router's own address is not a public one: opening its port would be no use */
} upnp_state_t;

bool upnp_available(void);
/* Opens `udp_port`, and `tcp_port` too unless it is 0, to this machine. */
void upnp_start(unsigned udp_port, unsigned tcp_port);
void upnp_poll(void);
upnp_state_t upnp_state(void);
/* "203.0.113.7:24700" while open, or refused. */
const char *upnp_address(void);
/* Closes the ports again (waits for the router, a second at most each). */
void upnp_stop(void);

#endif
