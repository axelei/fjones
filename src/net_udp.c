#if !defined(_WIN32) && !defined(__APPLE__) && !defined(__vita__) && !defined(__PSP__) && !defined(__3DS__) && !defined(__SWITCH__) && \
    !defined(HW_RVL) && !defined(HW_DOL) && !defined(FJ_PLATFORM_PS3) && !defined(FJ_PLATFORM_PS4) && !defined(FJ_PLATFORM_DC)
#define _POSIX_C_SOURCE 200112L /* (-std=c99 hides the sockets API) */
#define _DEFAULT_SOURCE 1
#endif
#include "net_udp.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#define FJ_HAVE_UDP 1
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET sock_t;
#define ADDR_SIZE (int)sizeof(struct sockaddr_in)
#define SOCK_BAD INVALID_SOCKET
#define sock_close closesocket
#elif (defined(__unix__) || defined(__APPLE__) || defined(__ANDROID__) || defined(__vita__) || defined(__PSP__) || \
       defined(__3DS__) || defined(__SWITCH__) || defined(HW_RVL) || defined(HW_DOL) || defined(FJ_PLATFORM_PS3) || \
       defined(FJ_PLATFORM_DC) || defined(FJ_PLATFORM_PS4)) && !defined(FJ_PLATFORM_DOS) && !defined(__EMSCRIPTEN__)
#define FJ_HAVE_UDP 1
#if defined(__vita__) || defined(__PSP__) || defined(__3DS__) || defined(__SWITCH__) || defined(HW_RVL) || \
    defined(HW_DOL) || defined(FJ_PLATFORM_PS3) || defined(FJ_PLATFORM_PS4) || defined(FJ_PLATFORM_DC)
#define FJ_HANDHELD 1 /* (a console: its network has to be brought up, and it is given addresses as numbers) */
bool net_hh_start(void); /* platform/net_hh.c */
#endif
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int sock_t;
#define SOCK_BAD (-1)
#define ADDR_SIZE sizeof(struct sockaddr_in)
#ifdef FJ_PLATFORM_PS4
#define BSD_SIN_LEN 1 /* (FreeBSD: an address starts with its length) */
#endif
#ifdef FJ_PLATFORM_PS3
int closesocket(int s); /* (PSL1GHT's libnet) */
#define sock_close closesocket
#else
#define sock_close close
#endif
#ifdef HW_RVL
/* The Wii's sockets are the system's, through libogc's own names: its socket() and the rest belong to another
   network stack, which answers "no such device" there. */
#include <network.h>
#define socket(domain, type, protocol) net_socket(domain, type, 0) /* (it takes no protocol but 0) */
#define bind net_bind
#define sendto net_sendto
#define recvfrom net_recvfrom
#define setsockopt net_setsockopt
#define getsockname net_getsockname
#undef sock_close
#define sock_close net_close
#undef ADDR_SIZE
#define ADDR_SIZE 8 /* (the system's addresses end before the padding) */
#define BSD_SIN_LEN 1
#endif
#ifdef HW_DOL
/* The GameCube's broadband adapter: libogc's own TCP/IP stack (libbba), under its own names too. */
#include <network.h>
#define socket(domain, type, protocol) net_socket(domain, type, 0)
#define bind net_bind
#define sendto net_sendto
#define recvfrom net_recvfrom
#define setsockopt net_setsockopt
#undef sock_close
#define sock_close net_close
#define BSD_SIN_LEN 1
#endif
#endif

#ifndef INADDR_LOOPBACK
#define INADDR_LOOPBACK 0x7F000001UL /* (FreeBSD hides it behind the POSIX level asked for above) */
#endif

#ifdef FJ_HAVE_UDP

#if defined(FJ_HANDHELD) && defined(FJ_TEST_DIR)
/* The console test build says why a socket did not open (NETHH.TXT beside it; tools/test_net_hh.py). */
#include <stdarg.h>
#ifdef __PSP__
#include <pspnet_inet.h>
#endif
static void hh_note(const char *fmt, ...)
{
    FILE *f = fopen(FJ_TEST_DIR "NETHH.TXT", "a");
    if (!f)
        return;
    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    fputc('\n', f);
    va_end(ap);
    fclose(f);
}
#else
#ifdef FJ_PLATFORM_PS4 /* (nobody has run it on a console yet: what fails goes in FJLOG.TXT) */
#define hh_note(...) (fprintf(stderr, "net: " __VA_ARGS__), fputc('\n', stderr))
#else
#define hh_note(...) ((void)0)
#endif
#endif

typedef struct {
    net_transport_t tr;
    sock_t s;
    unsigned port;
    bool local_only;
} udp_t;

static bool udp_broadcast(net_transport_t *t, const void *data, int len)
{
    udp_t *u = (udp_t *)t;
    int on = 1;
    setsockopt(u->s, SOL_SOCKET, SO_BROADCAST, (const char *)&on, sizeof on);
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
#ifdef BSD_SIN_LEN
    sa.sin_len = ADDR_SIZE;
#endif
    sa.sin_addr.s_addr = htonl(u->local_only ? INADDR_LOOPBACK : INADDR_BROADCAST); /* (a test asks the machine itself) */
    sa.sin_port = htons(24700);
    return sendto(u->s, (const char *)data, len, 0, (struct sockaddr *)&sa, ADDR_SIZE) == len;
}

static bool udp_send(net_transport_t *t, const net_addr_t *to, const void *data, int len)
{
    udp_t *u = (udp_t *)t;
    if (to->len != 6)
        return false;
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
#ifdef BSD_SIN_LEN
    sa.sin_len = ADDR_SIZE;
#endif
    memcpy(&sa.sin_addr, to->b, 4);
    memcpy(&sa.sin_port, to->b + 4, 2);
    int sent = (int)sendto(u->s, (const char *)data, len, 0, (struct sockaddr *)&sa, ADDR_SIZE);
#ifdef FJ_HANDHELD
    static int notes;
    if (notes < 4) { /* the first few, for tools/test_net_hh.py */
        notes++;
#ifdef __PSP__
        hh_note("sendto %d.%d.%d.%d:%u, %d bytes: %d, errno %d, inet errno 0x%x", to->b[0], to->b[1], to->b[2], to->b[3],
                to->b[4] << 8 | to->b[5], len, sent, errno, (unsigned)sceNetInetGetErrno());
#else
        hh_note("sendto %d.%d.%d.%d:%u, %d bytes: %d, errno %d", to->b[0], to->b[1], to->b[2], to->b[3],
                to->b[4] << 8 | to->b[5], len, sent, errno);
#endif
    }
#endif
    return sent == len;
}

/* For tests on real sockets: FJ_NET_LOSS=percent drops that share of what arrives, FJ_NET_DELAY=ms (plus up to a
   quarter of it, at random) holds it back, so a pair of programs on one machine see a bad line. */
#define HELD_MAX 128
typedef struct {
    uint32_t due;
    net_addr_t from;
    int len;
    uint8_t data[1400];
} held_t;
static held_t *held;
static int num_held, impair_loss = -1, impair_delay, impair_fuzz;
static uint32_t impair_rng = 12345;

static unsigned impair_rand(void)
{
    impair_rng = impair_rng * 1664525u + 1013904223u;
    return impair_rng >> 8;
}

static int udp_recv_raw(net_transport_t *t, net_addr_t *from, void *buf, int size);

static int udp_recv(net_transport_t *t, net_addr_t *from, void *buf, int size)
{
    if (impair_loss < 0) {
        const char *l = getenv("FJ_NET_LOSS"), *d = getenv("FJ_NET_DELAY");
        impair_loss = l ? atoi(l) : 0;
        impair_delay = d ? atoi(d) : 0;
        impair_fuzz = getenv("FJ_NET_FUZZ") ? atoi(getenv("FJ_NET_FUZZ")) : 0; /* % of packets damaged (tests) */
        impair_rng += (uint32_t)(size_t)t;
    }
    if (!impair_loss && !impair_delay && !impair_fuzz)
        return udp_recv_raw(t, from, buf, size);
    uint32_t now = net_now();
    for (;;) { /* take in what has come */
        uint8_t tmp[1400];
        net_addr_t f;
        int n = udp_recv_raw(t, &f, tmp, sizeof tmp);
        if (n <= 0)
            break;
        if ((int)(impair_rand() % 100) < impair_loss)
            continue;
        if ((int)(impair_rand() % 100) < impair_fuzz) { /* a damaged packet: bytes changed, cut short, or noise */
            unsigned how = impair_rand() % 4;
            if (how == 0)
                n = 1 + (int)(impair_rand() % (unsigned)n);
            else if (how == 1)
                for (unsigned k = impair_rand() % 64; k < (unsigned)n; k += 1 + impair_rand() % 64)
                    tmp[k] = (uint8_t)impair_rand();
            else if (how == 2)
                for (int k = 0; k < n; k++)
                    tmp[k] = (uint8_t)impair_rand();
            else
                for (unsigned k = 0; k <= impair_rand() % 4; k++)
                    tmp[impair_rand() % (unsigned)n] ^= (uint8_t)(1u << (impair_rand() % 8));
        }
        if (!held)
            held = calloc(HELD_MAX, sizeof *held);
        if (!held || num_held == HELD_MAX)
            continue;
        held_t *h = &held[num_held++];
        h->due = now + (uint32_t)(impair_delay ? impair_delay + (int)(impair_rand() % (unsigned)(impair_delay / 4 + 1)) : 0);
        h->from = f;
        h->len = n;
        memcpy(h->data, tmp, (size_t)n);
    }
    for (int i = 0; i < num_held; i++) /* the oldest that is due (they may pass each other: a jittery line) */
        if ((int32_t)(now - held[i].due) >= 0) {
            int n = held[i].len < size ? held[i].len : size;
            *from = held[i].from;
            memcpy(buf, held[i].data, (size_t)n);
            held[i] = held[--num_held];
            return n;
        }
    return 0;
}

static int udp_recv_raw(net_transport_t *t, net_addr_t *from, void *buf, int size)
{
    udp_t *u = (udp_t *)t;
    struct sockaddr_in sa;
#ifdef _WIN32
    int sl = sizeof sa;
#else
    socklen_t sl = sizeof sa;
#endif
#ifdef __PSP__
    const int flags = MSG_DONTWAIT; /* (on top of the socket's own non-blocking mode: an emulator may not honour that) */
#elif defined(HW_DOL)
    const int flags = 0x40; /* MSG_DONTWAIT (the header hides it from -std=c99) */
#elif defined(FJ_PLATFORM_PS4)
    const int flags = 0x80; /* MSG_DONTWAIT as FreeBSD has it (the toolchain's header gives Linux's number) */
#else
    const int flags = 0;
#endif
#ifdef HW_RVL
    sa.sin_len = 8; /* (read by the system, not only filled in) */
    sl = 8;
#endif
    static int calls;
    if (calls < 3)
        hh_note("recvfrom call %d: going in", calls);
    int n = (int)recvfrom(u->s, (char *)buf, size, flags, (struct sockaddr *)&sa, &sl);
    if (calls < 3)
        hh_note("recvfrom call %d: %d, errno %d", calls, n, errno);
    calls++;
    if (n <= 0 || n > size)
        return 0; /* nothing waiting (or an ICMP "port unreachable" on Windows: ignored; PPSSPP answers a socket with nothing waiting with a number far over the size) */
    from->len = 6;
    memcpy(from->b, &sa.sin_addr, 4);
    memcpy(from->b + 4, &sa.sin_port, 2);
    return n;
}

net_transport_t *net_udp_open(unsigned port, bool local_only)
{
#ifdef _WIN32
    static bool started;
    if (!started) {
        WSADATA wd;
        if (WSAStartup(MAKEWORD(2, 2), &wd) != 0)
            return NULL;
        started = true;
    }
#endif
#ifdef FJ_HANDHELD
    if (!net_hh_start()) {
        hh_note("net_hh_start failed");
        return NULL;
    }
#endif
    sock_t s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
#if defined(HW_RVL) || defined(HW_DOL)
    if (s < 0) { /* (the error, negated: not only -1) */
#else
    if (s == SOCK_BAD) {
#endif
#ifdef __PSP__
        hh_note("socket failed, errno %d, inet errno 0x%x", errno, (unsigned)sceNetInetGetErrno());
#else
        hh_note("socket failed, errno %d", errno);
#endif
        return NULL;
    }
#ifdef _WIN32
    u_long nb = 1;
    ioctlsocket(s, FIONBIO, &nb);
    /* (a reset from a host that has gone must not be taken as an error of the socket) */
    DWORD bytes;
    BOOL off = FALSE;
    WSAIoctl(s, _WSAIOW(IOC_VENDOR, 12), &off, sizeof off, NULL, 0, &bytes, NULL, NULL);
#elif defined(__vita__) || defined(__PSP__) || defined(FJ_PLATFORM_PS3)
    int nb = 1; /* (their libraries have no fcntl for sockets) */
#ifdef FJ_PLATFORM_PS3
    int sr = setsockopt(s, SOL_SOCKET, SO_NBIO, &nb, sizeof nb);
#else
    int sr = setsockopt(s, SOL_SOCKET, SO_NONBLOCK, &nb, sizeof nb);
#endif
    hh_note("setsockopt non-blocking: %d", sr);
#elif defined(HW_RVL)
    net_fcntl(s, F_SETFL, 4); /* (the system's own "don't wait", not the C library's) */
#elif defined(HW_DOL)
    net_fcntl(s, F_SETFL, 04000); /* (the stack's O_NONBLOCK, not the C library's) */
#else
    fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK);
#endif
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = htonl(local_only ? INADDR_LOOPBACK : INADDR_ANY);
    sa.sin_port = htons((unsigned short)port);
#if defined(FJ_PLATFORM_PS4) || defined(HW_DOL)
    sa.sin_len = sizeof sa;
#endif
#ifdef HW_RVL
    sa.sin_len = 8;
    bool needs_bind = port != 0; /* (the system gives a free port by itself when something is first sent) */
#else
    bool needs_bind = true;
#endif
    int br = needs_bind ? bind(s, (struct sockaddr *)&sa, sizeof sa) : 0;
    if (br != 0) {
        hh_note("bind to %s port %u failed: %d, errno %d", local_only ? "loopback" : "any", port, br, errno);
        sock_close(s);
        return NULL;
    }
    hh_note("socket and bind ok, port %u, %s", port, local_only ? "loopback" : "any address");
    udp_t *u = calloc(1, sizeof *u);
    if (!u) {
        sock_close(s);
        return NULL;
    }
    u->s = s;
    u->local_only = local_only;
#ifndef HW_DOL /* (no getsockname there; nothing needs a guest's port) */
    if (port == 0) {
#ifdef _WIN32
        int sl = sizeof sa;
#else
        socklen_t sl = sizeof sa;
#endif
        if (getsockname(s, (struct sockaddr *)&sa, &sl) == 0)
            port = ntohs(sa.sin_port);
    }
#endif
    u->port = port;
    u->tr.name = "UDP";
    u->tr.mtu = 1200; /* below what any path carries unbroken */
    u->tr.default_rate = getenv("FJ_NET_RATE") ? atoi(getenv("FJ_NET_RATE")) : 20000; /* (FJ_NET_RATE: tests of a slow line) */
    u->tr.max_peers = 32;
    u->tr.send = udp_send;
    u->tr.recv = udp_recv;
    u->tr.broadcast = udp_broadcast;
    u->tr.priv = u;
    return &u->tr;
}

void net_udp_close(net_transport_t *t)
{
    if (!t)
        return;
    udp_t *u = (udp_t *)t;
    sock_close(u->s);
    free(u);
}

unsigned net_udp_port(const net_transport_t *t)
{
    return t ? ((const udp_t *)t)->port : 0;
}

bool net_udp_resolve(const char *text, unsigned default_port, net_addr_t *out)
{
    char host[128];
    unsigned port = default_port;
    snprintf(host, sizeof host, "%s", text);
    char *colon = strrchr(host, ':');
    if (colon) {
        *colon = 0;
        port = (unsigned)atoi(colon + 1);
    }
    memset(out, 0, sizeof *out);
    out->len = 6;
    unsigned short np = htons((unsigned short)port);
    memcpy(out->b + 4, &np, 2);
    unsigned q[4];
    char tail;
    if (sscanf(host, "%u.%u.%u.%u%c", &q[0], &q[1], &q[2], &q[3], &tail) == 4 && q[0] < 256 && q[1] < 256 &&
        q[2] < 256 && q[3] < 256) { /* a dotted address needs no lookup (the handhelds have only that) */
        for (int i = 0; i < 4; i++)
            out->b[i] = (uint8_t)q[i];
        return true;
    }
#if defined(__vita__) || defined(__PSP__) || defined(HW_RVL) || defined(HW_DOL) || defined(FJ_PLATFORM_PS3) || defined(FJ_PLATFORM_PS4) || defined(FJ_PLATFORM_DC)
    return false;
#else
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    if (getaddrinfo(host, NULL, &hints, &res) != 0 || !res)
        return false;
    const struct sockaddr_in *sa = (const struct sockaddr_in *)res->ai_addr;
    memcpy(out->b, &sa->sin_addr, 4);
    freeaddrinfo(res);
    return true;
#endif
}

#else /* no UDP here */

net_transport_t *net_udp_open(unsigned port, bool local_only)
{
    (void)port;
    (void)local_only;
    return NULL;
}

void net_udp_close(net_transport_t *t)
{
    (void)t;
}

unsigned net_udp_port(const net_transport_t *t)
{
    (void)t;
    return 0;
}

bool net_udp_resolve(const char *text, unsigned default_port, net_addr_t *out)
{
    (void)text;
    (void)default_port;
    (void)out;
    return false;
}

#endif

void net_udp_format(const net_addr_t *a, char *buf, int size)
{
    if (a->len != 6) {
        snprintf(buf, (size_t)size, "?");
        return;
    }
    snprintf(buf, (size_t)size, "%d.%d.%d.%d:%d", a->b[0], a->b[1], a->b[2], a->b[3], a->b[4] << 8 | a->b[5]);
}
