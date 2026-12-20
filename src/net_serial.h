#ifndef FJ_NET_SERIAL_H
#define FJ_NET_SERIAL_H

/*
 * The transport over a serial cable (a null modem between two PCs' COM ports), for DOS: two
 * players, one at each end. Packets go as frames (SLIP: 0xC0 ends one, 0xDB escapes) with a CRC-16 each, so
 * line noise costs a packet, never a wrong one. The UART (a 16550 is assumed, 8250 works) is run by its
 * interrupt: bytes come into and go out of rings of 2 KB, because at 115200 baud a packet takes
 * tens of milliseconds to go and the FIFO holds 16 bytes.
 */

#include "net_transport.h"

/* COM1..COM4 (the usual ports and IRQs) at `baud`; NULL if it is not there or the ring does not fit. */
net_transport_t *net_serial_open(int com, int baud); /* baud 0: 115200, or 19200 on a port without a FIFO */
void net_serial_close(net_transport_t *t);
/* Is there a UART at that COM port? (A scratch register that keeps what is written.) */
bool net_serial_present(int com);

#endif
