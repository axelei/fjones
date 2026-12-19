#ifndef FJ_NET_SIM_H
#define FJ_NET_SIM_H

/*
 * A pretend network inside the program, for the tests: endpoints that send each other
 * packets, with a delay, jitter, loss and repeats that can be set for each link, on a clock the
 * test advances by hand. Endpoint 0 is the server; the others are clients. An endpoint's
 * address is one byte, its number.
 */

#include "net_transport.h"

typedef struct netsim_s netsim_t;

netsim_t *netsim_create(unsigned seed);
void netsim_destroy(netsim_t *s);
/* A client's link (both ways): one-way delay and jitter in ms, percent lost and repeated. */
void netsim_set_link(netsim_t *s, int endpoint, int latency_ms, int jitter_ms, int loss_percent,
                     int dup_percent);
/* The endpoint's transport (made on the first call). */
net_transport_t *netsim_endpoint(netsim_t *s, int endpoint, int mtu);
/* The address that reaches an endpoint. */
net_addr_t netsim_addr(int endpoint);
/* The pretend clock: net_now() follows it once netsim_use_clock has been called. */
void netsim_use_clock(netsim_t *s);
void netsim_advance(netsim_t *s, uint32_t ms);
uint32_t netsim_time(const netsim_t *s);
/* Totals: packets sent, and lost on purpose. */
void netsim_stats(const netsim_t *s, unsigned *sent, unsigned *lost);

#endif
