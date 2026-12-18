#include "net_sim.h"

#include <stdlib.h>
#include <string.h>

#include "net_chan.h"

#define MAX_ENDPOINTS 40

typedef struct packet_s {
    struct packet_s *next;
    uint32_t deliver_at;
    uint8_t from;
    int length;
    uint8_t data[NET_MAX_PACKET];
} sim_packet_t;

typedef struct {
    net_transport_t tr;
    netsim_t *sim;
    int id;
    bool used;
    sim_packet_t *inbox; /* sorted by delivery time */
    int latency, jitter, loss, dup;
} endpoint_t;

struct netsim_s {
    endpoint_t ep[MAX_ENDPOINTS];
    uint32_t now;
    uint32_t rng;
    unsigned sent, lost;
};

static netsim_t *clock_owner;

static uint32_t sim_clock(void)
{
    return clock_owner ? clock_owner->now : 0;
}

static unsigned rnd(netsim_t *s)
{
    s->rng = s->rng * 1664525u + 1013904223u;
    return s->rng >> 8;
}

netsim_t *netsim_create(unsigned seed)
{
    netsim_t *s = calloc(1, sizeof *s);
    if (s)
        s->rng = seed * 2654435761u + 1;
    return s;
}

void netsim_destroy(netsim_t *s)
{
    if (!s)
        return;
    for (int i = 0; i < MAX_ENDPOINTS; i++)
        while (s->ep[i].inbox) {
            sim_packet_t *p = s->ep[i].inbox;
            s->ep[i].inbox = p->next;
            free(p);
        }
    if (clock_owner == s) {
        clock_owner = NULL;
        net_set_clock(NULL);
    }
    free(s);
}

void netsim_set_link(netsim_t *s, int endpoint, int latency_ms, int jitter_ms, int loss_percent,
                     int dup_percent)
{
    endpoint_t *e = &s->ep[endpoint];
    e->latency = latency_ms;
    e->jitter = jitter_ms;
    e->loss = loss_percent;
    e->dup = dup_percent;
}

static void deliver(endpoint_t *to, int from, const void *data, int len, uint32_t at)
{
    sim_packet_t *p = malloc(sizeof *p);
    if (!p)
        return;
    p->deliver_at = at;
    p->from = (uint8_t)from;
    p->length = len;
    memcpy(p->data, data, (size_t)len);
    sim_packet_t **pp = &to->inbox;
    while (*pp && (int32_t)((*pp)->deliver_at - at) <= 0)
        pp = &(*pp)->next;
    p->next = *pp;
    *pp = p;
}

static bool sim_send(net_transport_t *t, const net_addr_t *to, const void *data, int len)
{
    endpoint_t *from = t->priv;
    netsim_t *s = from->sim;
    if (to->len != 1 || to->b[0] >= MAX_ENDPOINTS || len > t->mtu || len > NET_MAX_PACKET)
        return false;
    endpoint_t *dest = &s->ep[to->b[0]];
    if (!dest->used)
        return true; /* nobody there: it is lost, as it would be */
    /* The link is the client's end of it. */
    const endpoint_t *link = from->id != 0 ? from : dest;
    s->sent++;
    if ((int)(rnd(s) % 100) < link->loss) {
        s->lost++;
        return true;
    }
    int copies = (int)(rnd(s) % 100) < link->dup ? 2 : 1;
    for (int i = 0; i < copies; i++) {
        int delay = link->latency + (link->jitter > 0 ? (int)(rnd(s) % (unsigned)(link->jitter + 1)) : 0);
        deliver(dest, from->id, data, len, s->now + (uint32_t)delay);
    }
    return true;
}

static int sim_recv(net_transport_t *t, net_addr_t *from, void *buf, int size)
{
    endpoint_t *e = t->priv;
    sim_packet_t *p = e->inbox;
    if (!p || (int32_t)(p->deliver_at - e->sim->now) > 0)
        return 0;
    e->inbox = p->next;
    int n = p->length < size ? p->length : size;
    memcpy(buf, p->data, (size_t)n);
    from->len = 1;
    from->b[0] = p->from;
    free(p);
    return n;
}

net_transport_t *netsim_endpoint(netsim_t *s, int endpoint, int mtu)
{
    if (endpoint < 0 || endpoint >= MAX_ENDPOINTS)
        return NULL;
    endpoint_t *e = &s->ep[endpoint];
    if (!e->used) {
        e->used = true;
        e->sim = s;
        e->id = endpoint;
        e->tr.name = "simulated";
        e->tr.mtu = mtu > 0 && mtu < NET_MAX_PACKET ? mtu : NET_MAX_PACKET;
        e->tr.default_rate = 100000;
        e->tr.max_peers = MAX_ENDPOINTS;
        e->tr.send = sim_send;
        e->tr.recv = sim_recv;
        e->tr.priv = e;
    }
    return &e->tr;
}

net_addr_t netsim_addr(int endpoint)
{
    net_addr_t a;
    memset(&a, 0, sizeof a);
    a.len = 1;
    a.b[0] = (uint8_t)endpoint;
    return a;
}

void netsim_use_clock(netsim_t *s)
{
    clock_owner = s;
    net_set_clock(sim_clock);
}

void netsim_advance(netsim_t *s, uint32_t ms)
{
    s->now += ms;
}

uint32_t netsim_time(const netsim_t *s)
{
    return s->now;
}

void netsim_stats(const netsim_t *s, unsigned *sent, unsigned *lost)
{
    *sent = s->sent;
    *lost = s->lost;
}
