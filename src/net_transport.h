#ifndef FJ_NET_TRANSPORT_H
#define FJ_NET_TRANSPORT_H

/*
 * What the network code needs from a way of carrying packets between machines:
 * UDP sockets, IPX, a serial cable, or the simulated network the tests use. Packets
 * are small, may be lost, repeated or arrive out of order; the code above (net_chan.c)
 * does not care which transport it is on.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Where a packet comes from or goes to: opaque bytes (an IPv4 address and port, an IPX
   node and socket, "the other end of the cable"), compared as they are. */
typedef struct {
    uint8_t len;
    uint8_t b[20];
} net_addr_t;

static inline bool net_addr_equal(const net_addr_t *a, const net_addr_t *b)
{
    if (a->len != b->len)
        return false;
    for (int i = 0; i < a->len; i++)
        if (a->b[i] != b->b[i])
            return false;
    return true;
}

typedef struct net_transport_s {
    const char *name;
    int mtu;           /* the biggest packet it carries */
    int default_rate;  /* bytes a second to send to one peer, unless told otherwise */
    int max_peers;     /* how many other machines it can talk to at once (a cable: 1) */
    bool (*send)(struct net_transport_s *t, const net_addr_t *to, const void *data, int len);
    /* The next packet waiting: its length (0: none). Longer than `size` is cut. */
    int (*recv)(struct net_transport_s *t, net_addr_t *from, void *buf, int size);
    /* Says it to every machine that may be listening, if the medium can (NULL: it cannot). */
    bool (*broadcast)(struct net_transport_s *t, const void *data, int len);
    void *priv;
} net_transport_t;

/* Milliseconds, steadily: the platform's clock, unless a test has put in its own. */
uint32_t net_now(void);
void net_set_clock(uint32_t (*clock)(void));

#endif
