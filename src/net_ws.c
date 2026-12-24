#if !defined(_WIN32) && !defined(__APPLE__) && !defined(__vita__) && !defined(__PSP__) && !defined(__3DS__) && !defined(__SWITCH__)
#define _POSIX_C_SOURCE 200112L /* (-std=c99 hides the sockets API) */
#define _DEFAULT_SOURCE 1
#endif
#include "net_ws.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "net_udp.h"
#include "net_chan.h" /* net_now */

#if defined(_WIN32)
#define FJ_HAVE_WS 1
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET sock_t;
#define SOCK_BAD INVALID_SOCKET
#define sock_close closesocket
#define SEND_FLAGS 0
#elif (defined(__unix__) || defined(__APPLE__)) && !defined(FJ_PLATFORM_DOS) && !defined(__EMSCRIPTEN__) && \
    !defined(__vita__) && !defined(__PSP__) && !defined(__3DS__) && !defined(__SWITCH__) && !defined(FJ_PLATFORM_PS3) && !defined(FJ_PLATFORM_PS4) && !defined(FJ_PLATFORM_DC)
#define FJ_HAVE_WS 1
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int sock_t;
#define SOCK_BAD (-1)
#define sock_close close
#ifdef MSG_NOSIGNAL
#define SEND_FLAGS MSG_NOSIGNAL
#else
#define SEND_FLAGS 0
#endif
#endif

#ifndef INADDR_LOOPBACK
#define INADDR_LOOPBACK 0x7F000001UL /* (FreeBSD hides it behind the POSIX level asked for above) */
#endif

#ifndef FJ_HAVE_WS

net_transport_t *net_ws_wrap(net_transport_t *udp, unsigned tcp_port, bool local_only)
{
    (void)udp;
    (void)tcp_port;
    (void)local_only;
    return NULL;
}

#ifndef __EMSCRIPTEN__
void net_link_close(net_transport_t *t)
{
    net_udp_close(t);
}
#endif

void net_ws_accept_key(const char *key, char *out, int size)
{
    (void)key;
    if (size > 0)
        out[0] = '\0';
}

#else

/* --- SHA-1 and base64, for the handshake ---------------------------------------------------------- */

typedef struct {
    uint32_t h[5];
    uint64_t length;
    uint8_t block[64];
    int used;
} sha1_t;

static uint32_t rol(uint32_t v, int n)
{
    return (v << n) | (v >> (32 - n));
}

static void sha1_block(sha1_t *s, const uint8_t *p)
{
    uint32_t w[80];
    for (int i = 0; i < 16; i++)
        w[i] = (uint32_t)p[i * 4] << 24 | (uint32_t)p[i * 4 + 1] << 16 | (uint32_t)p[i * 4 + 2] << 8 | p[i * 4 + 3];
    for (int i = 16; i < 80; i++)
        w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    uint32_t a = s->h[0], b = s->h[1], c = s->h[2], d = s->h[3], e = s->h[4];
    for (int i = 0; i < 80; i++) {
        uint32_t f, k;
        if (i < 20) {
            f = (b & c) | (~b & d);
            k = 0x5A827999;
        } else if (i < 40) {
            f = b ^ c ^ d;
            k = 0x6ED9EBA1;
        } else if (i < 60) {
            f = (b & c) | (b & d) | (c & d);
            k = 0x8F1BBCDC;
        } else {
            f = b ^ c ^ d;
            k = 0xCA62C1D6;
        }
        uint32_t t = rol(a, 5) + f + e + k + w[i];
        e = d;
        d = c;
        c = rol(b, 30);
        b = a;
        a = t;
    }
    s->h[0] += a;
    s->h[1] += b;
    s->h[2] += c;
    s->h[3] += d;
    s->h[4] += e;
}

static void sha1_init(sha1_t *s)
{
    s->h[0] = 0x67452301;
    s->h[1] = 0xEFCDAB89;
    s->h[2] = 0x98BADCFE;
    s->h[3] = 0x10325476;
    s->h[4] = 0xC3D2E1F0;
    s->length = 0;
    s->used = 0;
}

static void sha1_add(sha1_t *s, const void *data, size_t n)
{
    const uint8_t *p = data;
    s->length += n;
    while (n--) {
        s->block[s->used++] = *p++;
        if (s->used == 64) {
            sha1_block(s, s->block);
            s->used = 0;
        }
    }
}

static void sha1_end(sha1_t *s, uint8_t out[20])
{
    uint64_t bits = s->length * 8;
    uint8_t pad = 0x80;
    sha1_add(s, &pad, 1);
    pad = 0;
    while (s->used != 56)
        sha1_add(s, &pad, 1);
    uint8_t len[8];
    for (int i = 0; i < 8; i++)
        len[i] = (uint8_t)(bits >> (56 - 8 * i));
    sha1_add(s, len, 8);
    for (int i = 0; i < 5; i++) {
        out[i * 4] = (uint8_t)(s->h[i] >> 24);
        out[i * 4 + 1] = (uint8_t)(s->h[i] >> 16);
        out[i * 4 + 2] = (uint8_t)(s->h[i] >> 8);
        out[i * 4 + 3] = (uint8_t)s->h[i];
    }
}

static void base64(const uint8_t *in, int n, char *out)
{
    static const char tab[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    int o = 0;
    for (int i = 0; i < n; i += 3) {
        uint32_t v = (uint32_t)in[i] << 16 | (i + 1 < n ? (uint32_t)in[i + 1] << 8 : 0) | (i + 2 < n ? in[i + 2] : 0);
        out[o++] = tab[v >> 18 & 63];
        out[o++] = tab[v >> 12 & 63];
        out[o++] = i + 1 < n ? tab[v >> 6 & 63] : '=';
        out[o++] = i + 2 < n ? tab[v & 63] : '=';
    }
    out[o] = '\0';
}

void net_ws_accept_key(const char *key, char *out, int size)
{
    static const char guid[] = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
    sha1_t s;
    uint8_t digest[20];
    sha1_init(&s);
    sha1_add(&s, key, strlen(key));
    sha1_add(&s, guid, strlen(guid));
    sha1_end(&s, digest);
    char b[32];
    base64(digest, 20, b);
    snprintf(out, (size_t)size, "%s", b);
}

/* --- the clients ---------------------------------------------------------------------------------- */

#define MAX_WS     16
#define IN_BYTES   4096
#define OUT_BYTES  16384
#define WS_MARK    0xFE
#define MTU        1200
#define ADDR_LEN   8     /* mark, slot, generation, 0, then the browser's IPv4 address */
#define HELLO_MS   5000  /* to finish the handshake */
#define SILENT_MS  75000 /* with nothing at all from it (a guest loading a level is quiet a while) */
#define PER_HOST   8     /* connections from one address: the rest are for others */

typedef struct {
    sock_t s;
    bool used, open; /* open: the handshake is done */
    uint8_t gen;
    uint8_t ip[4];
    uint32_t since, heard; /* when it connected, and when it last sent anything */
    int in_len;
    uint8_t in[IN_BYTES];
    int out_len;
    uint8_t out[OUT_BYTES];
} ws_client_t;

typedef struct {
    net_transport_t tr;
    net_transport_t *udp;
    sock_t listener;
    ws_client_t c[MAX_WS];
    uint8_t next_gen;
} ws_t;

static void set_nonblocking(sock_t s)
{
#ifdef _WIN32
    u_long nb = 1;
    ioctlsocket(s, FIONBIO, &nb);
#else
    fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK);
#endif
}

static void drop_client(ws_client_t *c)
{
    if (c->used)
        sock_close(c->s);
    c->used = c->open = false;
    c->in_len = c->out_len = 0;
}

static void flush(ws_client_t *c)
{
    while (c->out_len > 0) {
        int n = (int)send(c->s, (const char *)c->out, c->out_len, SEND_FLAGS);
        if (n <= 0) {
#ifdef _WIN32
            bool again = WSAGetLastError() == WSAEWOULDBLOCK;
#else
            bool again = errno == EAGAIN || errno == EWOULDBLOCK;
#endif
            if (!again)
                drop_client(c);
            return;
        }
        memmove(c->out, c->out + n, (size_t)(c->out_len - n));
        c->out_len -= n;
    }
}

/* Queues bytes; false if they do not fit (a whole frame goes or none: a half one breaks the stream). */
static bool queue(ws_client_t *c, const void *data, int len)
{
    if (c->out_len + len > OUT_BYTES)
        return false;
    memcpy(c->out + c->out_len, data, (size_t)len);
    c->out_len += len;
    return true;
}

static bool send_frame(ws_client_t *c, int opcode, const void *data, int len)
{
    uint8_t head[4];
    int h = 0;
    head[h++] = (uint8_t)(0x80 | opcode);
    if (len < 126) {
        head[h++] = (uint8_t)len;
    } else {
        head[h++] = 126;
        head[h++] = (uint8_t)(len >> 8);
        head[h++] = (uint8_t)len;
    }
    if (c->out_len + h + len > OUT_BYTES)
        return false;
    queue(c, head, h);
    queue(c, data, len);
    flush(c);
    return c->used;
}

static int ieq_n(const char *a, const char *b, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        char x = a[i], y = b[i];
        if (x >= 'A' && x <= 'Z')
            x = (char)(x + 32);
        if (y >= 'A' && y <= 'Z')
            y = (char)(y + 32);
        if (x != y)
            return 1;
    }
    return 0;
}

static const char *find_header(const char *req, const char *name, char *out, int size)
{
    size_t n = strlen(name);
    for (const char *p = req; *p; p++) {
        if ((p == req || p[-1] == '\n') && ieq_n(p, name, n) == 0 && p[n] == ':') {
            p += n + 1;
            while (*p == ' ')
                p++;
            int i = 0;
            while (*p && *p != '\r' && *p != '\n' && i < size - 1)
                out[i++] = *p++;
            out[i] = '\0';
            return out;
        }
    }
    return NULL;
}

/* The upgrade request: answered, and the client is open. False if it is not one (it is dropped). */
static bool handshake(ws_client_t *c)
{
    c->in[c->in_len] = '\0';
    char *end = strstr((char *)c->in, "\r\n\r\n");
    if (!end)
        return c->in_len < IN_BYTES - 1; /* more to come (or too long) */
    char key[96], upgrade[32];
    if (!find_header((char *)c->in, "Sec-WebSocket-Key", key, sizeof key) ||
        !find_header((char *)c->in, "Upgrade", upgrade, sizeof upgrade) || ieq_n(upgrade, "websocket", 9) != 0) {
        static const char bad[] = "HTTP/1.1 400 Bad Request\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
        queue(c, bad, (int)sizeof bad - 1);
        flush(c);
        drop_client(c);
        return false;
    }
    char accept[40], reply[256];
    net_ws_accept_key(key, accept, sizeof accept);
    int n = snprintf(reply, sizeof reply,
                     "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                     "Sec-WebSocket-Accept: %s\r\n\r\n", accept);
    queue(c, reply, n);
    int used = (int)(end + 4 - (char *)c->in);
    memmove(c->in, c->in + used, (size_t)(c->in_len - used));
    c->in_len -= used;
    c->open = true;
    flush(c);
    return c->used;
}

/* The next whole message in what has come, copied to buf (its length), -1 if there is none yet. Pings are
   answered, a close ends the client. */
static int next_message(ws_client_t *c, void *buf, int size)
{
    for (;;) {
        if (c->in_len < 2)
            return -1;
        int opcode = c->in[0] & 15, fin = c->in[0] & 0x80, masked = c->in[1] & 0x80;
        unsigned len = c->in[1] & 0x7F;
        int h = 2;
        if (len == 127 || !masked || !fin) {
            drop_client(c); /* (a frame of 64 KB, an unmasked one from a browser, or a split message: not for this) */
            return -1;
        }
        if (len == 126) {
            if (c->in_len < 4)
                return -1;
            len = (unsigned)(c->in[2] << 8 | c->in[3]);
            h = 4;
        }
        if (len > (unsigned)(IN_BYTES - 8)) {
            drop_client(c);
            return -1;
        }
        if (c->in_len < h + 4 + (int)len)
            return -1;
        const uint8_t *mask = c->in + h, *data = c->in + h + 4;
        uint8_t payload[IN_BYTES];
        for (unsigned i = 0; i < len; i++)
            payload[i] = data[i] ^ mask[i & 3];
        int total = h + 4 + (int)len;
        memmove(c->in, c->in + total, (size_t)(c->in_len - total));
        c->in_len -= total;
        if (opcode == 2) { /* binary: a packet */
            int n = (int)len < size ? (int)len : size;
            memcpy(buf, payload, (size_t)n);
            return n;
        }
        if (opcode == 9)
            send_frame(c, 10, payload, (int)len);
        else if (opcode == 8) {
            send_frame(c, 8, payload, (int)len < 2 ? 0 : 2);
            drop_client(c);
            return -1;
        }
        /* text, pong: ignored */
    }
}

static void addr_of(const ws_t *w, int i, net_addr_t *a)
{
    memset(a, 0, sizeof *a);
    a->len = ADDR_LEN;
    a->b[0] = WS_MARK;
    a->b[1] = (uint8_t)i;
    a->b[2] = w->c[i].gen;
    memcpy(a->b + 4, w->c[i].ip, 4);
}

static int ws_recv(net_transport_t *t, net_addr_t *from, void *buf, int size)
{
    ws_t *w = (ws_t *)t;
    int n = w->udp->recv(w->udp, from, buf, size);
    if (n > 0)
        return n;
    /* a new browser? */
    for (;;) {
        struct sockaddr_in peer;
        memset(&peer, 0, sizeof peer);
#ifdef _WIN32
        int peer_len = sizeof peer;
#else
        socklen_t peer_len = sizeof peer;
#endif
        sock_t s = accept(w->listener, (struct sockaddr *)&peer, &peer_len);
        if (s == SOCK_BAD)
            break;
        int slot = -1, same = 0;
        for (int i = 0; i < MAX_WS; i++)
            if (!w->c[i].used)
                slot = slot < 0 ? i : slot;
            else
                same += memcmp(w->c[i].ip, &peer.sin_addr, 4) == 0;
        if (slot < 0 || same >= PER_HOST) {
            sock_close(s);
            continue;
        }
        set_nonblocking(s);
        int on = 1;
        setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char *)&on, sizeof on);
        ws_client_t *c = &w->c[slot];
        memset(c, 0, sizeof *c);
        c->s = s;
        c->used = true;
        c->gen = ++w->next_gen;
        memcpy(c->ip, &peer.sin_addr, 4);
        c->since = c->heard = net_now();
    }
    for (int i = 0; i < MAX_WS; i++) {
        ws_client_t *c = &w->c[i];
        if (!c->used)
            continue;
        flush(c);
        if (!c->used)
            continue;
        int got = (int)recv(c->s, (char *)c->in + c->in_len, IN_BYTES - 1 - c->in_len, 0);
        if (got > 0) {
            c->heard = net_now();
            c->in_len += got;
        } else if (got == 0) {
            drop_client(c);
            continue;
        } else {
#ifdef _WIN32
            bool again = WSAGetLastError() == WSAEWOULDBLOCK;
#else
            bool again = errno == EAGAIN || errno == EWOULDBLOCK;
#endif
            if (!again) {
                drop_client(c);
                continue;
            }
        }
        if (!c->open && c->in_len > 0 && !handshake(c))
            continue;
        if (net_now() - (c->open ? c->heard : c->since) > (c->open ? SILENT_MS : HELLO_MS)) {
            drop_client(c);
            continue;
        }
        if (c->open) {
            int m = next_message(c, buf, size);
            if (m >= 0) {
                addr_of(w, i, from);
                return m;
            }
        }
    }
    return 0;
}

static bool ws_send(net_transport_t *t, const net_addr_t *to, const void *data, int len)
{
    ws_t *w = (ws_t *)t;
    if (to->len == ADDR_LEN && to->b[0] == WS_MARK) {
        int i = to->b[1];
        if (i >= MAX_WS || !w->c[i].used || !w->c[i].open || w->c[i].gen != to->b[2] || len > MTU)
            return false;
        return send_frame(&w->c[i], 2, data, len);
    }
    return w->udp->send(w->udp, to, data, len);
}

static bool ws_broadcast(net_transport_t *t, const void *data, int len)
{
    ws_t *w = (ws_t *)t;
    return w->udp->broadcast ? w->udp->broadcast(w->udp, data, len) : false;
}

net_transport_t *net_ws_wrap(net_transport_t *udp, unsigned tcp_port, bool local_only)
{
    sock_t s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == SOCK_BAD)
        return NULL;
#ifndef _WIN32
    int on = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char *)&on, sizeof on);
#endif
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = htonl(local_only ? INADDR_LOOPBACK : INADDR_ANY);
    sa.sin_port = htons((unsigned short)tcp_port);
    if (bind(s, (struct sockaddr *)&sa, sizeof sa) != 0 || listen(s, 8) != 0) {
        sock_close(s);
        return NULL;
    }
    set_nonblocking(s);
    ws_t *w = calloc(1, sizeof *w);
    if (!w) {
        sock_close(s);
        return NULL;
    }
    w->listener = s;
    w->udp = udp;
    w->tr = *udp;
    w->tr.name = "UDP+WS";
    w->tr.mtu = MTU < udp->mtu ? MTU : udp->mtu;
    w->tr.max_peers = udp->max_peers;
    w->tr.send = ws_send;
    w->tr.recv = ws_recv;
    w->tr.broadcast = ws_broadcast;
    w->tr.priv = w;
    return &w->tr;
}

void net_link_close(net_transport_t *t)
{
    if (!t)
        return;
    if (t->name && strcmp(t->name, "UDP+WS") == 0) {
        ws_t *w = (ws_t *)t;
        for (int i = 0; i < MAX_WS; i++)
            drop_client(&w->c[i]);
        sock_close(w->listener);
        net_udp_close(w->udp);
        free(w);
        return;
    }
    net_udp_close(t);
}

#endif
