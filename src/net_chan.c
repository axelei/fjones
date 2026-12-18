#include "net_chan.h"

#include <string.h>

#include "platform.h"

#define SEQ_MASK 0x3FFFFFFFu
#define BIT31 0x80000000u
#define BIT30 0x40000000u

static uint32_t (*clock_fn)(void);

void net_set_clock(uint32_t (*clock)(void))
{
    clock_fn = clock;
}

uint32_t net_now(void)
{
    return clock_fn ? clock_fn() : plat_ticks_ms();
}

void netchan_init(netchan_t *c, net_transport_t *tr, const net_addr_t *addr, bool is_client,
                  unsigned qport)
{
    memset(c, 0, sizeof *c);
    c->tr = tr;
    c->addr = *addr;
    c->is_client = is_client;
    c->qport = qport;
    c->rate = tr->default_rate > 0 ? tr->default_rate : 8000;
    c->max_packet = tr->mtu < NET_MAX_PACKET ? tr->mtu : NET_MAX_PACKET;
    int header = (is_client ? NET_HEADER_CLIENT : NET_HEADER_SERVER) + 2;
    c->max_reliable = c->max_packet - header - 32;
    if (c->max_reliable > NET_MAX_RELIABLE)
        c->max_reliable = NET_MAX_RELIABLE;
    if (c->max_reliable < 16)
        c->max_reliable = 16;
    msg_init(&c->message, c->message_buf, c->max_reliable);
    c->last_received = net_now();
}

bool netchan_can_send(const netchan_t *c)
{
    return (int32_t)(net_now() - c->clear_time) >= 0;
}

int netchan_reliable_space(const netchan_t *c)
{
    return c->message.maxsize - c->message.cursize;
}

bool netchan_transmit(netchan_t *c, const void *unreliable, int length)
{
    uint8_t packet[NET_MAX_PACKET];
    netmsg_t out;
    msg_init(&out, packet, c->max_packet);

    /* A lot is sent when new, and again once a later packet of theirs has come and still
       does not say they took it. */
    bool send_reliable = false;
    if (c->reliable_length > 0 && c->incoming_acknowledged > c->last_reliable_sequence &&
        c->incoming_reliable_acknowledged != c->reliable_sequence)
        send_reliable = true;
    if (c->reliable_length == 0 && c->message.cursize > 0) {
        memcpy(c->reliable_buf, c->message_buf, (size_t)c->message.cursize);
        c->reliable_length = c->message.cursize;
        c->message.cursize = 0;
        c->reliable_sequence ^= 1;
        send_reliable = true;
    }

    uint32_t w1 = (c->outgoing_sequence & SEQ_MASK) | (send_reliable ? BIT31 : 0) |
                  (c->reliable_sequence ? BIT30 : 0);
    uint32_t w2 = (c->incoming_sequence & SEQ_MASK) | (c->incoming_reliable_sequence ? BIT31 : 0);
    c->outgoing_sequence++;
    msg_write_u32(&out, w1);
    msg_write_u32(&out, w2);
    if (c->is_client)
        msg_write_u16(&out, c->qport);
    if (send_reliable) {
        msg_write_u16(&out, (unsigned)c->reliable_length);
        msg_write_bytes(&out, c->reliable_buf, c->reliable_length);
        c->last_reliable_sequence = c->outgoing_sequence;
    }
    if (unreliable && length > 0 && out.cursize + length <= out.maxsize)
        msg_write_bytes(&out, unreliable, length);
    if (out.overflowed)
        return false;

    bool ok = c->tr->send(c->tr, &c->addr, packet, out.cursize);
    uint32_t now = net_now();
    /* The rate: the next packet may go when this one has been carried. A long pause lets it
       go at once, but does not save up a burst. */
    if ((int32_t)(c->clear_time - now) < 0)
        c->clear_time = now;
    c->clear_time += (uint32_t)((int64_t)(out.cursize + 28) * 1000 / (c->rate > 0 ? c->rate : 1));
    c->packets_out++;
    c->bytes_out += (uint32_t)out.cursize;
    return ok;
}

bool netchan_process(netchan_t *c, const void *packet, int length, netmsg_t *payload)
{
    netmsg_t in;
    msg_init_read(&in, packet, length);
    uint32_t w1 = msg_read_u32(&in);
    uint32_t w2 = msg_read_u32(&in);
    if (!c->is_client)
        (void)msg_read_u16(&in); /* a client's packets have its qport: the caller has matched it */
    if (in.badread)
        return false;

    bool has_reliable = (w1 & BIT31) != 0;
    int parity = (w1 & BIT30) != 0;
    uint32_t sequence = w1 & SEQ_MASK;
    uint32_t ack = w2 & SEQ_MASK;
    int reliable_ack = (w2 & BIT31) != 0;

    /* (the numbers are 30 bits and wrap: "newer" means at most a quarter of the range ahead) */
    int32_t ahead = (int32_t)((sequence - c->incoming_sequence) << 2) >> 2;
    if (ahead <= 0)
        return false; /* old, or a repeat */
    if (ahead > 1)
        c->dropped_in += (uint32_t)(ahead - 1);

    /* Our lot has been taken if they say so for its parity. */
    if (c->reliable_length > 0 && reliable_ack == c->reliable_sequence)
        c->reliable_length = 0;
    c->incoming_sequence = sequence;
    c->incoming_acknowledged = ack;
    c->incoming_reliable_acknowledged = reliable_ack;
    c->last_received = net_now();
    c->packets_in++;
    c->bytes_in += (uint32_t)length;

    /* Their lot is for us unless it is one we took before. */
    int skip = 0;
    if (has_reliable) {
        int lot = (int)msg_read_u16(&in);
        if (in.badread || in.cursize - in.readcount < lot)
            return false;
        if (parity == c->incoming_reliable_sequence) { /* the parity of the one before: a repeat */
            skip = lot;
        } else {
            c->incoming_reliable_sequence = parity;
        }
    }
    if (skip)
        in.readcount += skip;
    /* The caller reads the commands from here. */
    msg_init_read(payload, in.data + in.readcount, in.cursize - in.readcount);
    return true;
}

bool net_send_oob(net_transport_t *tr, const net_addr_t *to, const void *data, int length)
{
    uint8_t packet[NET_MAX_PACKET];
    if (length < 0 || length + 4 > (int)sizeof packet || length + 4 > tr->mtu)
        return false;
    packet[0] = packet[1] = packet[2] = packet[3] = 0xFF;
    memcpy(packet + 4, data, (size_t)length);
    return tr->send(tr, to, packet, length + 4);
}

bool net_is_oob(const void *packet, int length)
{
    const uint8_t *p = packet;
    return length >= 4 && p[0] == 0xFF && p[1] == 0xFF && p[2] == 0xFF && p[3] == 0xFF;
}
