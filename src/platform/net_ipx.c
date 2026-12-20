#include "net_ipx.h"

#include <dpmi.h>
#include <go32.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/movedata.h>

#define IPX_SOCKET   0x6F66 /* the game's socket (a host listens here; the guest's broadcast asks here) */
#define HEADER       30
#define MAX_DATA     546    /* an IPX packet is 576 bytes with its header */
#define NUM_RECV     8
#define NUM_SEND     4
#define NUM_SLOTS    (NUM_RECV + NUM_SEND)
#define SLOT_SIZE    640    /* an ECB (42 bytes), then the packet, from 48 */
#define PACKET_AT    48
#define SCRATCH_AT   (NUM_SLOTS * SLOT_SIZE) /* 12 bytes for a request, 6 for an answer, 10 for our address */
#define BLOCK_BYTES  (SCRATCH_AT + 64)

/* ECB: the fields we use (offsets). */
#define ECB_INUSE    8
#define ECB_CODE     9
#define ECB_SOCKET   10
#define ECB_IMMEDIATE 28
#define ECB_FRAGS    34
#define ECB_FRAG0    36 /* offset, segment, size */

typedef struct {
    net_transport_t tr;
    bool open;
    uint16_t entry_seg, entry_off;
    int dos_seg, dos_sel;
    unsigned socket; /* ours, as a number */
    uint8_t own_net[4], own_node[6];
    int next_recv, next_send;
} ipx_t;

static ipx_t ipx;
static FILE *dbg; /* FJ_IPX_DEBUG=1: what the driver says, in FJIPX.LOG */
static bool slot_used[NUM_SEND];
static unsigned sent_ok, sent_bad, recv_ok, recv_bad, last_bad_code, sent_total;

static unsigned swap16(unsigned v)
{
    return ((v & 255) << 8) | (v >> 8);
}

static unsigned long slot_linear(int slot)
{
    return (unsigned long)ipx.dos_seg * 16 + (unsigned long)slot * SLOT_SIZE;
}

static void call(int fn, __dpmi_regs *r)
{
    r->x.bx = (unsigned short)fn;
    r->x.cs = ipx.entry_seg;
    r->x.ip = ipx.entry_off;
    r->x.ss = 0;
    r->x.sp = 0;
    __dpmi_simulate_real_mode_procedure_retf(r);
}

static bool entry_point(uint16_t *seg, uint16_t *off)
{
    __dpmi_regs r;
    memset(&r, 0, sizeof r);
    r.x.ax = 0x7A00;
    __dpmi_int(0x2F, &r);
    if (r.h.al != 0xFF)
        return false;
    *seg = r.x.es;
    *off = r.x.di;
    return true;
}

bool net_ipx_available(void)
{
    uint16_t s, o;
    return entry_point(&s, &o);
}

static void put16(uint8_t *p, unsigned v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

/* (Re)posts a receive buffer. */
static void listen_on(int slot)
{
    uint8_t ecb[42];
    memset(ecb, 0, sizeof ecb);
    put16(ecb + ECB_SOCKET, swap16(ipx.socket));
    put16(ecb + ECB_FRAGS, 1);
    put16(ecb + ECB_FRAG0, (unsigned)(slot * SLOT_SIZE + PACKET_AT));
    put16(ecb + ECB_FRAG0 + 2, (unsigned)ipx.dos_seg);
    put16(ecb + ECB_FRAG0 + 4, HEADER + MAX_DATA);
    dosmemput(ecb, sizeof ecb, slot_linear(slot));
    __dpmi_regs r;
    memset(&r, 0, sizeof r);
    r.x.es = (unsigned short)ipx.dos_seg;
    r.x.si = (unsigned short)(slot * SLOT_SIZE);
    call(4, &r);
}

static bool ipx_send(net_transport_t *t, const net_addr_t *to, const void *data, int len)
{
    (void)t;
    if (!ipx.open || to->len != 12 || len > MAX_DATA || len < 0)
        return false;
    int slot = -1;
    for (int k = 0; k < NUM_SEND; k++) {
        int s = NUM_RECV + (ipx.next_send + k) % NUM_SEND;
        uint8_t st[2];
        dosmemget(slot_linear(s) + ECB_INUSE, 2, st);
        uint8_t busy = st[0];
        if (!busy) {
            if (slot_used[s - NUM_RECV]) { /* how its last send ended */
                if (st[1] == 0)
                    sent_ok++;
                else {
                    sent_bad++;
                    last_bad_code = st[1];
                }
            }
            slot = s;
            ipx.next_send = (ipx.next_send + k + 1) % NUM_SEND;
            break;
        }
    }
    if (slot < 0)
        return false; /* all four still on their way: this one is lost (the game expects that) */

    /* Who it goes to on the wire: a node on our own network directly; another network, by the router. */
    uint8_t immediate[6];
    bool broadcast = true;
    for (int i = 0; i < 6; i++)
        broadcast = broadcast && to->b[4 + i] == 0xFF;
    bool local = (to->b[0] | to->b[1] | to->b[2] | to->b[3]) == 0 || memcmp(to->b, ipx.own_net, 4) == 0;
    if (broadcast || local) {
        memcpy(immediate, to->b + 4, 6);
    } else {
        uint8_t req[12];
        memcpy(req, to->b, 12);
        dosmemput(req, 12, (unsigned long)ipx.dos_seg * 16 + SCRATCH_AT);
        __dpmi_regs r;
        memset(&r, 0, sizeof r);
        r.x.es = (unsigned short)ipx.dos_seg;
        r.x.si = SCRATCH_AT;
        r.x.di = SCRATCH_AT + 12;
        call(2, &r);
        if (r.h.al != 0)
            return false; /* no route */
        dosmemget((unsigned long)ipx.dos_seg * 16 + SCRATCH_AT + 12, 6, immediate);
    }

    uint8_t pkt[HEADER + MAX_DATA];
    memset(pkt, 0, HEADER);
    pkt[0] = pkt[1] = 0xFF;
    pkt[2] = (uint8_t)((HEADER + len) >> 8);
    pkt[3] = (uint8_t)(HEADER + len);
    pkt[5] = 4; /* a packet exchange packet */
    memcpy(pkt + 6, to->b, 12);
    memcpy(pkt + HEADER, data, (size_t)len);
    dosmemput(pkt, (size_t)(HEADER + len), slot_linear(slot) + PACKET_AT);

    uint8_t ecb[42];
    memset(ecb, 0, sizeof ecb);
    put16(ecb + ECB_SOCKET, swap16(ipx.socket));
    memcpy(ecb + ECB_IMMEDIATE, immediate, 6);
    put16(ecb + ECB_FRAGS, 1);
    put16(ecb + ECB_FRAG0, (unsigned)(slot * SLOT_SIZE + PACKET_AT));
    put16(ecb + ECB_FRAG0 + 2, (unsigned)ipx.dos_seg);
    put16(ecb + ECB_FRAG0 + 4, (unsigned)(HEADER + len));
    dosmemput(ecb, sizeof ecb, slot_linear(slot));
    __dpmi_regs r;
    memset(&r, 0, sizeof r);
    r.x.es = (unsigned short)ipx.dos_seg;
    r.x.si = (unsigned short)(slot * SLOT_SIZE);
    call(3, &r);
    slot_used[slot - NUM_RECV] = true;
    sent_total++;
    return true;
}

static bool ipx_broadcast(net_transport_t *t, const void *data, int len)
{
    net_addr_t to;
    memset(&to, 0, sizeof to);
    to.len = 12;
    memset(to.b + 4, 0xFF, 6);
    to.b[10] = (uint8_t)(IPX_SOCKET >> 8); /* (the socket goes on the wire big-endian) */
    to.b[11] = (uint8_t)IPX_SOCKET;
    return ipx_send(t, &to, data, len);
}

static unsigned polls;

static int ipx_recv(net_transport_t *t, net_addr_t *from, void *buf, int size)
{
    (void)t;
    polls++;
    if (!ipx.open)
        return 0;
    for (int k = 0; k < NUM_RECV; k++) {
        int slot = (ipx.next_recv + k) % NUM_RECV;
        uint8_t st[2];
        dosmemget(slot_linear(slot) + ECB_INUSE, 2, st);
        if (st[0])
            continue; /* still waiting for a packet */
        ipx.next_recv = (slot + 1) % NUM_RECV;
        int n = 0;
        if (st[1] != 0)
            recv_bad++;
        else
            recv_ok++;
        if (st[1] == 0) {
            uint8_t pkt[HEADER + MAX_DATA];
            dosmemget(slot_linear(slot) + PACKET_AT, sizeof pkt, pkt);
            int total = (pkt[2] << 8) | pkt[3];
            n = total - HEADER;
            if (n < 0 || n > MAX_DATA)
                n = 0;
            if (n > size)
                n = size;
            /* our own broadcast comes back to us on some drivers: not for us to read */
            bool mine = memcmp(pkt + 18, ipx.own_net, 4) == 0 && memcmp(pkt + 22, ipx.own_node, 6) == 0 &&
                        ((pkt[28] << 8) | pkt[29]) == (int)ipx.socket;
            if (n > 0 && !mine) {
                memcpy(buf, pkt + HEADER, (size_t)n);
                from->len = 12;
                memcpy(from->b, pkt + 18, 12);
            } else {
                n = 0;
            }
        }
        listen_on(slot);
        if (n > 0)
            return n;
    }
    return 0;
}

net_transport_t *net_ipx_open(unsigned port, bool local_only)
{
    (void)local_only;
    if (ipx.open)
        return NULL;
    memset(&ipx, 0, sizeof ipx);
    if (!entry_point(&ipx.entry_seg, &ipx.entry_off))
        return NULL;
    int sel = 0;
    int seg = __dpmi_allocate_dos_memory((BLOCK_BYTES + 15) / 16, &sel);
    if (seg < 0)
        return NULL;
    ipx.dos_seg = seg;
    ipx.dos_sel = sel;
    __dpmi_regs r;
    memset(&r, 0, sizeof r);
    r.h.al = 0xFF; /* until closed */
    r.x.dx = (unsigned short)(port ? swap16(IPX_SOCKET) : 0);
    call(0, &r);
    if (r.h.al != 0) {
        __dpmi_free_dos_memory(sel);
        return NULL;
    }
    ipx.socket = swap16(r.x.dx);
    memset(&r, 0, sizeof r);
    r.x.es = (unsigned short)seg;
    r.x.si = SCRATCH_AT + 18;
    call(9, &r);
    uint8_t own[10];
    dosmemget((unsigned long)seg * 16 + SCRATCH_AT + 18, 10, own);
    memcpy(ipx.own_net, own, 4);
    memcpy(ipx.own_node, own + 4, 6);
    ipx.open = true;
    for (int s = 0; s < NUM_RECV; s++)
        listen_on(s);
    if (getenv("FJ_IPX_DEBUG") && !dbg) {
        dbg = fopen("FJIPX.LOG", "a");
        if (dbg) {
            fprintf(dbg, "open: socket %04X, address %02X%02X%02X%02X.%02X%02X%02X%02X%02X%02X, entry %04X:%04X, dos memory %04X\n",
                    ipx.socket, ipx.own_net[0], ipx.own_net[1], ipx.own_net[2], ipx.own_net[3], ipx.own_node[0],
                    ipx.own_node[1], ipx.own_node[2], ipx.own_node[3], ipx.own_node[4], ipx.own_node[5], ipx.entry_seg,
                    ipx.entry_off, ipx.dos_seg);
            fflush(dbg);
        }
    }
    ipx.tr.name = "IPX";
    ipx.tr.mtu = HEADER + MAX_DATA - HEADER; /* the data a packet carries */
    ipx.tr.default_rate = 12000;
    ipx.tr.max_peers = 16;
    ipx.tr.send = ipx_send;
    ipx.tr.recv = ipx_recv;
    ipx.tr.broadcast = ipx_broadcast;
    ipx.tr.priv = &ipx;
    return &ipx.tr;
}

void net_ipx_close(net_transport_t *t)
{
    if (!t || !ipx.open)
        return;
    __dpmi_regs r;
    for (int s = 0; s < NUM_RECV; s++) { /* the buffers back from the driver, before their memory goes */
        memset(&r, 0, sizeof r);
        r.x.es = (unsigned short)ipx.dos_seg;
        r.x.si = (unsigned short)(s * SLOT_SIZE);
        call(6, &r);
    }
    memset(&r, 0, sizeof r);
    r.x.dx = (unsigned short)swap16(ipx.socket);
    call(1, &r);
    __dpmi_free_dos_memory(ipx.dos_sel);
    ipx.open = false;
    if (dbg) {
        fprintf(dbg, "sent %u (%u ended well, %u badly, last code %02X), received %u, %u receive buffers with an error, polled %u times\n", sent_total,
                sent_ok, sent_bad, last_bad_code, recv_ok, recv_bad, polls);
        fclose(dbg);
        dbg = NULL;
    }
}

static int hex_digit(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

static bool hex_bytes(const char *s, int count, uint8_t *out)
{
    for (int i = 0; i < count; i++) {
        int h = hex_digit(s[2 * i]), l = h < 0 ? -1 : hex_digit(s[2 * i + 1]);
        if (h < 0 || l < 0)
            return false;
        out[i] = (uint8_t)(h * 16 + l);
    }
    return true;
}

bool net_ipx_resolve(const char *text, unsigned default_port, net_addr_t *out)
{
    (void)default_port;
    size_t n = strlen(text);
    memset(out, 0, sizeof *out);
    out->len = 12;
    out->b[10] = (uint8_t)(IPX_SOCKET >> 8);
    out->b[11] = (uint8_t)IPX_SOCKET;
    if (n == 12)
        return hex_bytes(text, 6, out->b + 4);
    if (n == 21 && text[8] == '.')
        return hex_bytes(text, 4, out->b) && hex_bytes(text + 9, 6, out->b + 4);
    return false;
}

void net_ipx_format(const net_addr_t *a, char *buf, int size)
{
    if (a->len != 12) {
        snprintf(buf, (size_t)size, "?");
        return;
    }
    snprintf(buf, (size_t)size, "%02X%02X%02X%02X.%02X%02X%02X%02X%02X%02X", a->b[0], a->b[1], a->b[2], a->b[3], a->b[4],
             a->b[5], a->b[6], a->b[7], a->b[8], a->b[9]);
}
