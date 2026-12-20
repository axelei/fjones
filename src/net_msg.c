#include "net_msg.h"

#include <string.h>

void msg_init(netmsg_t *m, void *buffer, int size)
{
    m->data = buffer;
    m->maxsize = size;
    msg_clear(m);
}

void msg_clear(netmsg_t *m)
{
    m->cursize = 0;
    m->readcount = 0;
    m->overflowed = false;
    m->badread = false;
}

void msg_init_read(netmsg_t *m, const void *buffer, int size)
{
    m->data = (uint8_t *)buffer;
    m->maxsize = size;
    msg_clear(m);
    m->cursize = size;
}

static uint8_t *room(netmsg_t *m, int n)
{
    if (m->overflowed || m->cursize + n > m->maxsize) {
        m->overflowed = true;
        return NULL;
    }
    uint8_t *p = m->data + m->cursize;
    m->cursize += n;
    return p;
}

void msg_write_u8(netmsg_t *m, unsigned v)
{
    uint8_t *p = room(m, 1);
    if (p)
        p[0] = (uint8_t)v;
}

void msg_write_u16(netmsg_t *m, unsigned v)
{
    uint8_t *p = room(m, 2);
    if (p) {
        p[0] = (uint8_t)v;
        p[1] = (uint8_t)(v >> 8);
    }
}

void msg_write_u32(netmsg_t *m, uint32_t v)
{
    uint8_t *p = room(m, 4);
    if (p) {
        p[0] = (uint8_t)v;
        p[1] = (uint8_t)(v >> 8);
        p[2] = (uint8_t)(v >> 16);
        p[3] = (uint8_t)(v >> 24);
    }
}

void msg_write_s8(netmsg_t *m, int v) { msg_write_u8(m, (unsigned)v & 0xFF); }
void msg_write_s16(netmsg_t *m, int v) { msg_write_u16(m, (unsigned)v & 0xFFFF); }
void msg_write_s32(netmsg_t *m, int32_t v) { msg_write_u32(m, (uint32_t)v); }

void msg_write_uvar(netmsg_t *m, uint32_t v)
{
    while (v >= 0x80) {
        msg_write_u8(m, (v & 0x7F) | 0x80);
        v >>= 7;
    }
    msg_write_u8(m, v);
}

void msg_write_svar(netmsg_t *m, int32_t v)
{
    msg_write_uvar(m, ((uint32_t)v << 1) ^ (uint32_t)(v >> 31));
}

void msg_write_bytes(netmsg_t *m, const void *src, int n)
{
    if (n <= 0)
        return;
    uint8_t *p = room(m, n);
    if (p)
        memcpy(p, src, (size_t)n);
}

void msg_write_string(netmsg_t *m, const char *s)
{
    msg_write_bytes(m, s ? s : "", (int)strlen(s ? s : "") + 1);
}

static const uint8_t *take(netmsg_t *m, int n)
{
    if (m->badread || m->readcount + n > m->cursize) {
        m->badread = true;
        return NULL;
    }
    const uint8_t *p = m->data + m->readcount;
    m->readcount += n;
    return p;
}

unsigned msg_read_u8(netmsg_t *m)
{
    const uint8_t *p = take(m, 1);
    return p ? p[0] : 0;
}

unsigned msg_peek_u8(netmsg_t *m)
{
    if (m->readcount >= m->cursize) {
        m->badread = true;
        return 0;
    }
    return m->data[m->readcount];
}

unsigned msg_read_u16(netmsg_t *m)
{
    const uint8_t *p = take(m, 2);
    return p ? (unsigned)p[0] | (unsigned)p[1] << 8 : 0;
}

uint32_t msg_read_u32(netmsg_t *m)
{
    const uint8_t *p = take(m, 4);
    return p ? (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24 : 0;
}

int msg_read_s8(netmsg_t *m) { return (int8_t)msg_read_u8(m); }
int msg_read_s16(netmsg_t *m) { return (int16_t)msg_read_u16(m); }
int32_t msg_read_s32(netmsg_t *m) { return (int32_t)msg_read_u32(m); }

uint32_t msg_read_uvar(netmsg_t *m)
{
    uint32_t v = 0;
    for (int shift = 0; shift < 35; shift += 7) {
        unsigned b = msg_read_u8(m);
        v |= (uint32_t)(b & 0x7F) << shift;
        if (!(b & 0x80) || m->badread)
            return v;
    }
    m->badread = true; /* more than 5 bytes: not a number */
    return 0;
}

int32_t msg_read_svar(netmsg_t *m)
{
    uint32_t u = msg_read_uvar(m);
    return (int32_t)(u >> 1) ^ -(int32_t)(u & 1);
}

void msg_read_bytes(netmsg_t *m, void *dst, int n)
{
    const uint8_t *p = n > 0 ? take(m, n) : NULL;
    if (p)
        memcpy(dst, p, (size_t)n);
    else if (n > 0)
        memset(dst, 0, (size_t)n);
}

void msg_read_string(netmsg_t *m, char *out, int size)
{
    int n = 0;
    for (;;) {
        unsigned c = msg_read_u8(m);
        if (m->badread || c == 0)
            break;
        if (n < size - 1)
            out[n++] = (char)c;
    }
    if (size > 0)
        out[n] = 0;
}
