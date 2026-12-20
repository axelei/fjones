#include "net_serial.h"

#include <dos.h>
#include <dpmi.h>
#include <go32.h>
#include <pc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RING     2048
#define MTU      512
#define END      0xC0
#define ESC      0xDB
#define ESC_END  0xDC
#define ESC_ESC  0xDD

static const unsigned short ports[4] = { 0x3F8, 0x2F8, 0x3E8, 0x2E8 };
static const unsigned char irqs[4] = { 4, 3, 4, 3 };

typedef struct {
    net_transport_t tr;
    bool open;
    int base, irq, vector;
    unsigned char old_ier, old_lcr, old_mcr, old_dll, old_dlm, old_pic;
    _go32_dpmi_seginfo old_isr, new_isr;
    volatile unsigned rx_head, rx_tail, tx_head, tx_tail;
    unsigned char rx[RING], tx[RING];
    /* the frame being taken apart */
    unsigned char frame[MTU + 4];
    int frame_len;
    bool escaped, overflow;
    unsigned dropped_crc, got, sent;
} serial_t;

static serial_t ser;

static unsigned short crc16(const unsigned char *p, int n)
{
    unsigned crc = 0xFFFF;
    while (n--) {
        crc ^= (unsigned)*p++ << 8;
        for (int i = 0; i < 8; i++)
            crc = crc & 0x8000 ? (crc << 1) ^ 0x1021 : crc << 1;
    }
    return (unsigned short)crc;
}

/* Everything between these two is what the interrupt runs, and is locked in memory with the data it touches
   (a page fault in an interrupt is the end of the machine). */
static void isr_code_start(void) { __asm__ __volatile__("nop"); }

/* Gives the UART what is waiting to go: up to 16 bytes (the FIFO). Interrupts are off, or in the handler. */
static void feed(void)
{
    for (int n = 0; n < 16 && ser.tx_tail != ser.tx_head && (inportb(ser.base + 5) & 0x20); n++) {
        outportb(ser.base, ser.tx[ser.tx_tail]);
        ser.tx_tail = (ser.tx_tail + 1) % RING;
    }
}

static void handler(void)
{
    for (int guard = 0; guard < 64; guard++) {
        unsigned char iir = inportb(ser.base + 2);
        if (iir & 1)
            break; /* nothing more to do */
        switch (iir & 6) {
        case 4: /* bytes received (and the FIFO's time-out: 12) */
        case 12:
            while (inportb(ser.base + 5) & 1) {
                unsigned char c = inportb(ser.base);
                unsigned next = (ser.rx_head + 1) % RING;
                if (next != ser.rx_tail) {
                    ser.rx[ser.rx_head] = c;
                    ser.rx_head = next;
                }
            }
            break;
        case 2: /* the transmitter wants more */
            feed();
            break;
        case 6: /* a line error: read it away */
            (void)inportb(ser.base + 5);
            break;
        default: /* 0: the modem lines changed */
            (void)inportb(ser.base + 6);
            break;
        }
    }
    outportb(0x20, 0x20);
}

static void isr_code_end(void) { __asm__ __volatile__("nop; nop"); }

bool net_serial_present(int com)
{
    if (com < 1 || com > 4)
        return false;
    int base = ports[com - 1];
    unsigned char was = inportb(base + 7);
    outportb(base + 7, 0x5A);
    bool ok = inportb(base + 7) == 0x5A;
    outportb(base + 7, 0xA5);
    ok = ok && inportb(base + 7) == 0xA5;
    outportb(base + 7, was);
    if (!ok) { /* an 8250 has no scratch register (86Box's default one): its line control and interrupt enable registers do read back */
        unsigned char lcr = inportb(base + 3), ier = inportb(base + 1);
        outportb(base + 3, 0x1B);
        outportb(base + 1, 0x05);
        ok = inportb(base + 3) == 0x1B && inportb(base + 1) == 0x05;
        outportb(base + 1, ier);
        outportb(base + 3, lcr);
    }
    return ok;
}

/* Puts a byte into the transmit ring, escaped; false if the ring is full (the frame is then abandoned). */
static bool put_byte(unsigned char c)
{
    unsigned next = (ser.tx_head + 1) % RING;
    if (next == ser.tx_tail)
        return false;
    ser.tx[ser.tx_head] = c;
    ser.tx_head = next;
    return true;
}

static bool put_escaped(unsigned char c)
{
    if (c == END)
        return put_byte(ESC) && put_byte(ESC_END);
    if (c == ESC)
        return put_byte(ESC) && put_byte(ESC_ESC);
    return put_byte(c);
}

static bool serial_send(net_transport_t *t, const net_addr_t *to, const void *data, int len)
{
    (void)t;
    (void)to;
    if (!ser.open || len < 0 || len > MTU)
        return false;
    /* room for the worst case, or none of it goes (a half frame would only cost the other end a CRC error) */
    unsigned used = (ser.tx_head + RING - ser.tx_tail) % RING;
    if (used + 2 * (unsigned)len + 8 > RING)
        return false;
    unsigned short crc = crc16(data, len);
    int was = disable();
    unsigned head = ser.tx_head; /* (to take back if it did not fit: it was checked, but be sure) */
    bool ok = put_byte(END);
    const unsigned char *p = data;
    for (int i = 0; ok && i < len; i++)
        ok = put_escaped(p[i]);
    ok = ok && put_escaped((unsigned char)(crc >> 8)) && put_escaped((unsigned char)crc) && put_byte(END);
    if (!ok)
        ser.tx_head = head;
    else
        ser.sent++;
    /* start it going (when the transmitter is idle, no interrupt comes by itself) */
    feed();
    if (was)
        enable();
    return ok;
}

static bool serial_broadcast(net_transport_t *t, const void *data, int len)
{
    return serial_send(t, NULL, data, len); /* (there is only one other end) */
}

static int serial_recv(net_transport_t *t, net_addr_t *from, void *buf, int size)
{
    (void)t;
    if (!ser.open)
        return 0;
    while (ser.rx_tail != ser.rx_head) {
        unsigned char c = ser.rx[ser.rx_tail];
        ser.rx_tail = (ser.rx_tail + 1) % RING; /* (one writer, one reader: no lock) */
        if (c == END) {
            int n = ser.frame_len;
            bool good = n >= 3 && !ser.overflow && !ser.escaped;
            ser.frame_len = 0;
            ser.escaped = ser.overflow = false;
            if (!good) {
                if (n > 0)
                    ser.dropped_crc++;
                continue;
            }
            unsigned short crc = (unsigned short)((ser.frame[n - 2] << 8) | ser.frame[n - 1]);
            if (crc != crc16(ser.frame, n - 2)) {
                ser.dropped_crc++;
                continue;
            }
            n -= 2;
            if (n > size)
                n = size;
            memcpy(buf, ser.frame, (size_t)n);
            from->len = 1;
            from->b[0] = 1;
            ser.got++;
            return n;
        }
        if (c == ESC) {
            ser.escaped = true;
            continue;
        }
        if (ser.escaped) {
            c = c == ESC_END ? END : c == ESC_ESC ? ESC : c;
            ser.escaped = false;
        }
        if (ser.frame_len < (int)sizeof ser.frame)
            ser.frame[ser.frame_len++] = c;
        else
            ser.overflow = true;
    }
    return 0;
}

net_transport_t *net_serial_open(int com, int baud)
{
    const bool automatic = baud == 0;
    if (automatic)
        baud = 115200;
    if (ser.open || !net_serial_present(com) || baud < 1200 || baud > 115200)
        return NULL;
    memset(&ser, 0, sizeof ser);
    int base = ports[com - 1];
    /* A UART without the 16550's FIFO (an 8250 or 16450: 86Box's default one is an 8250) interrupts for every byte and
       loses them at 115200 baud: such a port is run at 19200, which it keeps up with. */
    outportb(base + 2, 0x01);
    bool fifo = (inportb(base + 2) & 0xC0) == 0xC0;
    outportb(base + 2, 0x00);
    if (!fifo && automatic)
        baud = 19200; /* (the other PC must be run at the same: -baud 19200) */
    ser.base = base;
    ser.irq = irqs[com - 1];
    ser.vector = 8 + ser.irq;
    { /* (the compiler may place the functions in any order: from the lowest of them to past the highest) */
        unsigned long fn[4] = { (unsigned long)isr_code_start, (unsigned long)isr_code_end, (unsigned long)feed,
                                (unsigned long)handler };
        unsigned long lo = fn[0], hi = fn[0];
        for (int i = 1; i < 4; i++) {
            if (fn[i] < lo) lo = fn[i];
            if (fn[i] > hi) hi = fn[i];
        }
        _go32_dpmi_lock_code((void *)lo, hi - lo + 1024);
    }
    _go32_dpmi_lock_data(&ser, sizeof ser);
    int was = disable();
    ser.old_ier = inportb(base + 1);
    ser.old_lcr = inportb(base + 3);
    ser.old_mcr = inportb(base + 4);
    outportb(base + 3, (unsigned char)(ser.old_lcr | 0x80));
    ser.old_dll = inportb(base);
    ser.old_dlm = inportb(base + 1);
    unsigned div = 115200u / (unsigned)baud;
    outportb(base, (unsigned char)div);
    outportb(base + 1, (unsigned char)(div >> 8));
    outportb(base + 3, 0x03); /* 8 data bits, no parity, 1 stop; the divisor latch closed */
    outportb(base + 2, 0xC7); /* FIFOs on, cleared, interrupt at 14 bytes (the time-out gets the rest) */
    while (inportb(base + 5) & 1)
        (void)inportb(base); /* whatever was waiting */
    (void)inportb(base + 6);
    _go32_dpmi_get_protected_mode_interrupt_vector(ser.vector, &ser.old_isr);
    ser.new_isr.pm_offset = (unsigned long)handler;
    ser.new_isr.pm_selector = _go32_my_cs();
    if (_go32_dpmi_allocate_iret_wrapper(&ser.new_isr) != 0) {
        outportb(base + 3, (unsigned char)(ser.old_lcr | 0x80));
        outportb(base, ser.old_dll);
        outportb(base + 1, ser.old_dlm);
        outportb(base + 3, ser.old_lcr);
        outportb(base + 1, ser.old_ier);
        if (was)
            enable();
        return NULL;
    }
    _go32_dpmi_set_protected_mode_interrupt_vector(ser.vector, &ser.new_isr);
    ser.old_pic = inportb(0x21);
    outportb(0x21, (unsigned char)(ser.old_pic & ~(1 << ser.irq)));
    outportb(base + 4, 0x0B);       /* DTR, RTS and OUT2 (which lets the UART's interrupt through) */
    outportb(base + 1, 0x03);       /* interrupt on received data and on the transmitter empty */
    ser.open = true;
    if (was)
        enable();
    ser.tr.name = "serial";
    ser.tr.mtu = MTU;
    ser.tr.default_rate = baud / 14; /* a byte is ten bits, and some go twice with the escapes */
    if (getenv("FJ_NET_BAUD") && atoi(getenv("FJ_NET_BAUD")) >= 1200) /* (tests: the speed the game keeps to, as of a slower cable) */
        ser.tr.default_rate = atoi(getenv("FJ_NET_BAUD")) / 14;
    ser.tr.max_peers = 1;
    ser.tr.send = serial_send;
    ser.tr.recv = serial_recv;
    ser.tr.broadcast = serial_broadcast;
    ser.tr.priv = &ser;
    return &ser.tr;
}

void net_serial_close(net_transport_t *t)
{
    if (!t || !ser.open)
        return;
    if (getenv("FJ_IPX_DEBUG")) {
        FILE *f = fopen("FJSER.LOG", "a");
        if (f) {
            fprintf(f, "serial: sent %u frames, got %u, %u bad\n", ser.sent, ser.got, ser.dropped_crc);
            fclose(f);
        }
    }
    int was = disable();
    outportb(ser.base + 1, 0);
    outportb(ser.base + 4, ser.old_mcr);
    outportb(0x21, (unsigned char)((inportb(0x21) & ~(1 << ser.irq)) | (ser.old_pic & (1 << ser.irq))));
    _go32_dpmi_set_protected_mode_interrupt_vector(ser.vector, &ser.old_isr);
    _go32_dpmi_free_iret_wrapper(&ser.new_isr);
    outportb(ser.base + 3, (unsigned char)(ser.old_lcr | 0x80));
    outportb(ser.base, ser.old_dll);
    outportb(ser.base + 1, ser.old_dlm);
    outportb(ser.base + 3, ser.old_lcr);
    outportb(ser.base + 1, ser.old_ier);
    ser.open = false;
    if (was)
        enable();
}
