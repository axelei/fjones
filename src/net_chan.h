#ifndef FJ_NET_CHAN_H
#define FJ_NET_CHAN_H

/*
 * A channel between two machines, as QuakeWorld's netchan: each packet has a sequence number
 * and says which of the other side's it has seen last, so each side knows what got lost;
 * what is sent "unreliably" (the game's frames, the player's moves) is simply not repeated;
 * what is sent "reliably" (the level to load, messages) is held, one lot at a time, and sent
 * again with every packet until the other side says it came. A rate keeps the packets
 * within what the line carries.
 *
 * Packet: u32 sequence (bit 31: the packet carries a reliable lot, bit 30: that lot's parity,
 * which alternates from one lot to the next, the rest: the number), u32 acknowledge (bit 31:
 * the parity of the last reliable lot received, the rest: the last packet seen), then, from a
 * client, u16 qport (to tell clients behind one address apart), then, if there is a lot, u16
 * length and the lot, then the rest. The lot and the rest are both runs of commands. A lot
 * whose parity is not the one expected is one already taken: it is skipped. A packet starting
 * with 0xFFFFFFFF is outside any channel ("out of band"): connecting.
 */

#include "net_msg.h"
#include "net_transport.h"

#define NET_HEADER_SERVER 8   /* packets the server sends (not counting a lot's length) */
#define NET_HEADER_CLIENT 10  /* packets a client sends */
#define NET_MAX_PACKET 1400
#define NET_MAX_RELIABLE 480
#define NET_OOB 0xFFFFFFFFu

typedef struct {
    net_transport_t *tr;
    net_addr_t addr;        /* the other end */
    bool is_client;         /* this end is a client */
    unsigned qport;

    uint32_t incoming_sequence;       /* the last packet of theirs that came */
    uint32_t incoming_acknowledged;   /* the last of ours they have seen */
    int incoming_reliable_acknowledged; /* the parity of the last of our lots they took */
    int incoming_reliable_sequence;     /* the parity of the last lot of theirs we took */
    uint32_t outgoing_sequence;
    int reliable_sequence;              /* the parity of the lot on its way (or the last sent) */
    uint32_t last_reliable_sequence;    /* the packet it last went in */

    netmsg_t message;                 /* reliable data waiting to go */
    uint8_t message_buf[NET_MAX_RELIABLE];
    uint8_t reliable_buf[NET_MAX_RELIABLE]; /* the lot on its way */
    int reliable_length;
    int max_reliable;

    uint32_t last_received;   /* when a packet last came (net_now) */
    uint32_t clear_time;      /* when the rate lets the next one go */
    int rate;                 /* bytes a second */
    int max_packet;

    uint32_t packets_out, bytes_out, packets_in, bytes_in, dropped_in;
} netchan_t;

void netchan_init(netchan_t *c, net_transport_t *tr, const net_addr_t *addr, bool is_client,
                  unsigned qport);
/* Does the rate let a packet go now? */
bool netchan_can_send(const netchan_t *c);
/* Room left for reliable data to send (while none is on its way, else too little to count). */
int netchan_reliable_space(const netchan_t *c);
/* Sends a packet: the reliable lot (new or again) and `unreliable` after it, as much as fits
   (what does not is left out). False if the packet could not be sent. */
bool netchan_transmit(netchan_t *c, const void *unreliable, int length);
/* A packet from the other end (its first four bytes are not NET_OOB): false if it is old
   or a repeat. On true, `payload` holds what follows the header, reliable lot first. */
bool netchan_process(netchan_t *c, const void *packet, int length, netmsg_t *payload);
/* Sends a packet outside the channel. */
bool net_send_oob(net_transport_t *tr, const net_addr_t *to, const void *data, int length);
/* Is the packet out of band? */
bool net_is_oob(const void *packet, int length);

#endif
