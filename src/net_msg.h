#ifndef FJ_NET_MSG_H
#define FJ_NET_MSG_H

/*
 * Network messages: a buffer that values are written to and read from in a fixed
 * byte order (little endian, whatever the machine), as in QuakeWorld's MSG_*.
 * Writing past the end sets `overflowed` and drops the value; reading past the
 * end sets `badread` and gives 0.
 */

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint8_t *data;
    int maxsize, cursize, readcount;
    bool overflowed, badread;
} netmsg_t;

void msg_init(netmsg_t *m, void *buffer, int size);
void msg_clear(netmsg_t *m);
/* A message that has `size` bytes to read, for reading. */
void msg_init_read(netmsg_t *m, const void *buffer, int size);

void msg_write_u8(netmsg_t *m, unsigned v);
void msg_write_u16(netmsg_t *m, unsigned v);
void msg_write_u32(netmsg_t *m, uint32_t v);
void msg_write_s8(netmsg_t *m, int v);
void msg_write_s16(netmsg_t *m, int v);
void msg_write_s32(netmsg_t *m, int32_t v);
/* Small numbers in few bytes: 7 bits a byte, the high bit saying more follow. The signed
   one folds the sign into the lowest bit, so that small negatives are small too. */
void msg_write_uvar(netmsg_t *m, uint32_t v);
void msg_write_svar(netmsg_t *m, int32_t v);
void msg_write_bytes(netmsg_t *m, const void *p, int n);
/* A string, with its zero. */
void msg_write_string(netmsg_t *m, const char *s);

unsigned msg_read_u8(netmsg_t *m);
unsigned msg_peek_u8(netmsg_t *m); /* the next byte, without taking it */
unsigned msg_read_u16(netmsg_t *m);
uint32_t msg_read_u32(netmsg_t *m);
int msg_read_s8(netmsg_t *m);
int msg_read_s16(netmsg_t *m);
int32_t msg_read_s32(netmsg_t *m);
uint32_t msg_read_uvar(netmsg_t *m);
int32_t msg_read_svar(netmsg_t *m);
void msg_read_bytes(netmsg_t *m, void *p, int n);
/* Reads a string into out (size bytes, always ended); the rest of a long one is skipped. */
void msg_read_string(netmsg_t *m, char *out, int size);
/* How much is left to read. */
static inline int msg_left(const netmsg_t *m) { return m->cursize - m->readcount; }

#endif
