#if !defined(_WIN32) && !defined(__APPLE__)
#define _POSIX_C_SOURCE 200112L /* (-std=c99 hides the sockets API) */
#define _DEFAULT_SOURCE 1
#endif
#include "net_upnp.h"

#if (defined(_WIN32) || defined(__linux__) || defined(__APPLE__) || defined(__FreeBSD__) || defined(__OpenBSD__) || \
     defined(__NetBSD__)) &&                                                                                        \
    !defined(__EMSCRIPTEN__) && !defined(FJ_PLATFORM_PS3) && !defined(FJ_PLATFORM_PS4) && !defined(FJ_PLATFORM_DC) && \
    !defined(HW_RVL) && !defined(HW_DOL)

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "net_transport.h" /* net_now */

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET sock_t;
typedef int socklen_type;
#define SOCK_BAD INVALID_SOCKET
#define sock_close closesocket
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int sock_t;
typedef socklen_t socklen_type;
#define SOCK_BAD (-1)
#define sock_close close
#endif
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

#define SEARCH_MS   6000  /* for a router to answer the search */
#define ASK_MS      2500  /* and between one asking and the next: some miss or ignore a few */
#define ANSWER_MS   4000  /* for it to answer a request */
#define LEASE_S     3600  /* a mapping ends by itself: a game that crashed leaves no port open for long */
#define RENEW_MS    (30 * 60 * 1000)
#define REPLY_MAX   (48 * 1024)
#define DESCRIPTION "Frankie Jones 3D"

typedef enum { STEP_NONE, STEP_SEARCH, STEP_DESCRIPTION, STEP_ADDRESS, STEP_CHECK_UDP, STEP_ADD_UDP, STEP_CHECK_TCP, STEP_ADD_TCP, STEP_OPEN } step_t;

static struct {
    step_t step;
    upnp_state_t state;
    unsigned udp_port, tcp_port;
    sock_t s;               /* the search's, or the request's */
    uint32_t since;         /* when the step began */
    uint32_t asked;         /* when the search was last sent */
    bool sent, permanent, mapped_udp, mapped_tcp;
    char host[16];          /* the router */
    unsigned port;
    char path[256];         /* the description's, then the service's control address */
    char service[64];       /* its type */
    char local[16];         /* this machine, as the router sees it */
    char external[16];
    char address[24];
    char *reply;            /* REPLY_MAX + 1 */
    int got;
    char request[1600];
    int request_len, request_sent;
} u = { .s = SOCK_BAD };

static void drop_socket(void)
{
    if (u.s != SOCK_BAD)
        sock_close(u.s);
    u.s = SOCK_BAD;
}

static int status_of(void);

static void finish(upnp_state_t how)
{
    if (how == UPNP_FAILED) { /* (for a player's report: which step, and what the router said; no addresses) */
        const char *code = u.reply && u.got ? strstr(u.reply, "<errorCode>") : NULL;
        fprintf(stderr, "upnp: failed at step %d (%d bytes back, HTTP %d, error %d)\n", (int)u.step, u.got,
                u.got ? status_of() : 0, code ? atoi(code + 11) : 0);
    }
    drop_socket();
    u.step = STEP_NONE;
    u.state = how;
    if (how == UPNP_FAILED && u.external[0]) { /* (the router is there and said no) */
        u.state = UPNP_REFUSED;
        snprintf(u.address, sizeof u.address, "%s:%u", u.external, u.udp_port);
    }
}

static bool set_nonblocking(sock_t s)
{
#ifdef _WIN32
    u_long on = 1;
    return ioctlsocket(s, FIONBIO, &on) == 0;
#else
    return fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK) == 0;
#endif
}

/* Ready to be read (or written) now, or within `ms`. */
static bool ready(sock_t s, bool writing, int ms)
{
    fd_set set, bad;
    FD_ZERO(&set);
    FD_ZERO(&bad);
    FD_SET(s, &set);
    FD_SET(s, &bad);
    struct timeval tv = { ms / 1000, (ms % 1000) * 1000 };
    return select((int)s + 1, writing ? NULL : &set, writing ? &set : NULL, &bad, &tv) > 0;
}

/* An address of a home network (or this machine): all a router may be at. */
static bool private_address(uint32_t a)
{
    return a >> 24 == 10 || a >> 24 == 127 || a >> 20 == 0xAC1 || a >> 16 == 0xC0A8 || a >> 16 == 0xA9FE;
}

/* One that the internet cannot reach: private, or a provider's shared one (100.64/10). */
static bool unreachable_address(const char *text)
{
    uint32_t a = ntohl(inet_addr(text));
    return !a || a == 0xFFFFFFFFu || private_address(a) || a >> 22 == 0x191;
}

/* --- finding the router ------------------------------------------------------ */

static void send_search(void)
{
    struct sockaddr_in to;
    memset(&to, 0, sizeof to);
    to.sin_family = AF_INET;
    to.sin_addr.s_addr = inet_addr("239.255.255.250");
    to.sin_port = htons(1900);
    const char *test = getenv("FJ_UPNP_GATEWAY"); /* (the tests' own router: "127.0.0.1:port") */
    if (test) {
        char ip[16];
        unsigned port;
        if (sscanf(test, "%15[0-9.]:%u", ip, &port) == 2) {
            to.sin_addr.s_addr = inet_addr(ip);
            to.sin_port = htons((unsigned short)port);
        }
    }
    static const char ask[] = "M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 2\r\n"
                              "ST: urn:schemas-upnp-org:device:InternetGatewayDevice:1\r\n\r\n";
    sendto(u.s, ask, (int)sizeof ask - 1, 0, (struct sockaddr *)&to, sizeof to);
}

/* "http://1.2.3.4:5/path" (or a path alone, on the same router) into host, port and path. The router must be
   `from` itself: an answer may not send the game off to another machine. */
static bool take_url(const char *url, uint32_t from)
{
    if (url[0] == '/') {
        snprintf(u.path, sizeof u.path, "%s", url);
        return true;
    }
    char host[16];
    unsigned port = 80;
    if (strncmp(url, "http://", 7) != 0)
        return false;
    url += 7;
    size_t n = strspn(url, "0123456789.");
    if (!n || n >= sizeof host)
        return false;
    memcpy(host, url, n);
    host[n] = 0;
    url += n;
    if (*url == ':') {
        port = (unsigned)strtoul(url + 1, (char **)&url, 10);
        if (!port || port > 65535)
            return false;
    }
    if (inet_addr(host) != htonl(from))
        return false;
    snprintf(u.host, sizeof u.host, "%s", host);
    u.port = port;
    snprintf(u.path, sizeof u.path, "%s", *url ? url : "/");
    return true;
}

static const char *find_nocase(const char *text, const char *what)
{
    size_t n = strlen(what);
    for (; *text; text++) {
        size_t i = 0;
        while (i < n && text[i] && (text[i] | 32) == (what[i] | 32))
            i++;
        if (i == n)
            return text;
    }
    return NULL;
}

static bool search_answered(void)
{
    char buf[1024];
    struct sockaddr_in from;
    socklen_type len = sizeof from;
    int n = (int)recvfrom(u.s, buf, sizeof buf - 1, 0, (struct sockaddr *)&from, &len);
    if (n <= 0)
        return false;
    buf[n] = 0;
    uint32_t who = ntohl(from.sin_addr.s_addr);
    const char *at = find_nocase(buf, "\nlocation:");
    if (!at || !private_address(who))
        return false;
    at += 10;
    at += strspn(at, " \t");
    char url[300];
    size_t end = strcspn(at, "\r\n \t");
    if (!end || end >= sizeof url)
        return false;
    memcpy(url, at, end);
    url[end] = 0;
    return url[0] != '/' && take_url(url, who);
}

/* --- asking it ---------------------------------------------------------------- */

static bool connect_router(void)
{
    drop_socket();
    u.s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (u.s == SOCK_BAD || !set_nonblocking(u.s))
        return false;
#ifdef SO_NOSIGPIPE
    int on = 1;
    setsockopt(u.s, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof on);
#endif
    struct sockaddr_in to;
    memset(&to, 0, sizeof to);
    to.sin_family = AF_INET;
    to.sin_addr.s_addr = inet_addr(u.host);
    to.sin_port = htons((unsigned short)u.port);
    connect(u.s, (struct sockaddr *)&to, sizeof to); /* (goes on by itself: ready to write when done) */
    u.got = u.request_len = u.request_sent = 0;
    u.sent = false;
    u.since = net_now();
    return true;
}

/* The request of a step, once connected (a SOAP one names this machine's own address, known only then). */
static void build_request(step_t step)
{
    if (step == STEP_DESCRIPTION) {
        u.request_len = snprintf(u.request, sizeof u.request, "GET %s HTTP/1.0\r\nHost: %s:%u\r\n\r\n", u.path,
                                 u.host, u.port);
        return;
    }
    const char *action = "GetExternalIPAddress";
    char args[512] = "";
    if (step == STEP_CHECK_UDP || step == STEP_CHECK_TCP) {
        action = "GetSpecificPortMappingEntry";
        snprintf(args, sizeof args,
                 "<NewRemoteHost></NewRemoteHost><NewExternalPort>%u</NewExternalPort><NewProtocol>%s</NewProtocol>",
                 step == STEP_CHECK_UDP ? u.udp_port : u.tcp_port, step == STEP_CHECK_UDP ? "UDP" : "TCP");
    } else if (step != STEP_ADDRESS) {
        bool udp = step == STEP_ADD_UDP;
        unsigned port = udp ? u.udp_port : u.tcp_port;
        action = "AddPortMapping";
        snprintf(args, sizeof args,
                 "<NewRemoteHost></NewRemoteHost><NewExternalPort>%u</NewExternalPort><NewProtocol>%s</NewProtocol>"
                 "<NewInternalPort>%u</NewInternalPort><NewInternalClient>%s</NewInternalClient>"
                 "<NewEnabled>1</NewEnabled><NewPortMappingDescription>" DESCRIPTION "</NewPortMappingDescription>"
                 "<NewLeaseDuration>%u</NewLeaseDuration>",
                 port, udp ? "UDP" : "TCP", port, u.local, u.permanent ? 0u : (unsigned)LEASE_S);
    }
    char body[1024];
    int n = snprintf(body, sizeof body,
                     "<?xml version=\"1.0\"?><s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
                     "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body><u:%s xmlns:u=\"%s\">%s</u:%s>"
                     "</s:Body></s:Envelope>",
                     action, u.service, args, action);
    u.request_len = snprintf(u.request, sizeof u.request,
                             "POST %s HTTP/1.0\r\nHost: %s:%u\r\nContent-Type: text/xml; charset=\"utf-8\"\r\n"
                             "SOAPAction: \"%s#%s\"\r\nContent-Length: %d\r\n\r\n%s",
                             u.path, u.host, u.port, u.service, action, n, body);
    if (u.request_len >= (int)sizeof u.request)
        u.request_len = (int)sizeof u.request - 1;
}

/* Whether the whole answer is here: the router has closed, or its Content-Length has arrived. */
static bool reply_complete(void)
{
    const char *body = strstr(u.reply, "\r\n\r\n");
    const char *len = find_nocase(u.reply, "\ncontent-length:");
    return body && len && len < body && u.got - (int)(body + 4 - u.reply) >= atoi(len + 16);
}

/* 1: the answer is in u.reply; 0: not yet; -1: none is coming. `wait_ms` is how long it may wait here. */
static int exchange(step_t step, int wait_ms)
{
    if (net_now() - u.since > ANSWER_MS)
        return -1;
    if (!u.sent) {
        if (!ready(u.s, true, wait_ms))
            return 0;
        int err = 0;
        socklen_type el = sizeof err;
        if (getsockopt(u.s, SOL_SOCKET, SO_ERROR, (char *)&err, &el) != 0 || err)
            return -1;
        if (!u.request_len) {
            struct sockaddr_in me;
            socklen_type ml = sizeof me;
            if (getsockname(u.s, (struct sockaddr *)&me, &ml) != 0)
                return -1;
            snprintf(u.local, sizeof u.local, "%s", inet_ntoa(me.sin_addr));
            build_request(step);
        }
        int n = (int)send(u.s, u.request + u.request_sent, u.request_len - u.request_sent, MSG_NOSIGNAL);
        if (n <= 0)
            return -1;
        u.request_sent += n;
        u.sent = u.request_sent == u.request_len;
        return 0;
    }
    while (ready(u.s, false, wait_ms)) {
        int n = (int)recv(u.s, u.reply + u.got, REPLY_MAX - u.got, 0);
        if (n < 0)
            return -1;
        u.got += n;
        u.reply[u.got] = 0;
        if (!n || u.got >= REPLY_MAX || reply_complete())
            return u.got ? 1 : -1;
    }
    return 0;
}

/* The text between <tag> and </tag> from `from` on, before `end` (NULL: no limit). */
static bool tag(const char *from, const char *end, const char *name, char *out, size_t size)
{
    char open[64];
    snprintf(open, sizeof open, "<%s>", name);
    const char *a = strstr(from, open);
    if (!a || (end && a >= end))
        return false;
    a += strlen(open);
    const char *b = strchr(a, '<');
    if (!b || (size_t)(b - a) >= size)
        return false;
    memcpy(out, a, (size_t)(b - a));
    out[b - a] = 0;
    return true;
}

/* The service that maps ports, in the router's description: its type and where it is asked. */
static bool read_description(void)
{
    for (const char *s = u.reply; (s = strstr(s, "<service>")) != NULL; s++) {
        const char *end = strstr(s, "</service>");
        char type[64], control[256];
        if (!end || !tag(s, end, "serviceType", type, sizeof type) || !tag(s, end, "controlURL", control, sizeof control))
            continue;
        if (!strstr(type, ":service:WANIPConnection:") && !strstr(type, ":service:WANPPPConnection:"))
            continue;
        if (strpbrk(type, "\"\r\n") || strpbrk(control, " \r\n"))
            return false;
        snprintf(u.service, sizeof u.service, "%s", type);
        if (control[0] != '/' && strncmp(control, "http://", 7) != 0) {
            snprintf(u.path, sizeof u.path, "/%.250s", control);
            return true;
        }
        return take_url(control, ntohl(inet_addr(u.host)));
    }
    return false;
}

static int status_of(void)
{
    const char *sp = strchr(u.reply, ' ');
    return strncmp(u.reply, "HTTP/", 5) == 0 && sp ? atoi(sp + 1) : 0;
}

static void begin(step_t step)
{
    u.step = step;
    if (!connect_router())
        finish(UPNP_FAILED);
}

static void opened(void)
{
    drop_socket();
    u.step = STEP_OPEN;
    u.state = UPNP_OPEN;
    u.since = net_now();
    snprintf(u.address, sizeof u.address, "%s:%u", u.external, u.udp_port);
}

static void answered(void)
{
    int status = status_of();
    switch (u.step) {
    case STEP_DESCRIPTION:
        if (status != 200 || !read_description())
            finish(UPNP_FAILED);
        else
            begin(STEP_ADDRESS);
        break;
    case STEP_ADDRESS:
        if (status != 200 || !tag(u.reply, NULL, "NewExternalIPAddress", u.external, sizeof u.external))
            finish(UPNP_FAILED);
        else if (unreachable_address(u.external))
            finish(UPNP_SHARED);
        else
            begin(STEP_CHECK_UDP);
        break;
    case STEP_CHECK_UDP:
    case STEP_CHECK_TCP: {
        /* A port already forwarded by someone else (by hand, say) is left as it is: it is neither written over
           nor taken away when the game ends. */
        bool udp = u.step == STEP_CHECK_UDP;
        char client[16] = "", name[64] = "", inside[8] = "";
        tag(u.reply, NULL, "NewInternalClient", client, sizeof client);
        tag(u.reply, NULL, "NewPortMappingDescription", name, sizeof name);
        tag(u.reply, NULL, "NewInternalPort", inside, sizeof inside);
        bool here = strcmp(client, u.local) == 0;
        if (status != 200 || !client[0] || (here && strcmp(name, DESCRIPTION) == 0)) { /* free, or ours */
            begin(udp ? STEP_ADD_UDP : STEP_ADD_TCP);
        } else if (!udp) {
            opened();
        } else if (here && (!atoi(inside) || (unsigned)atoi(inside) == u.udp_port)) {
            opened(); /* (theirs, and it leads here) */
        } else {
            finish(UPNP_FAILED);
        }
        break;
    }
    case STEP_ADD_UDP:
    case STEP_ADD_TCP: {
        char code[8] = "";
        tag(u.reply, NULL, "errorCode", code, sizeof code);
        if (status != 200 && !u.permanent && atoi(code) == 725) { /* (a router that only makes lasting ones) */
            u.permanent = true;
            begin(u.step);
            break;
        }
        if (u.step == STEP_ADD_UDP) {
            if (status != 200) {
                finish(UPNP_FAILED);
                break;
            }
            u.mapped_udp = true;
            if (u.tcp_port)
                begin(STEP_CHECK_TCP);
            else
                opened();
        } else {
            u.mapped_tcp = status == 200; /* (without it browsers cannot join from outside; the rest can) */
            opened();
        }
        break;
    }
    default:
        break;
    }
}

bool upnp_available(void)
{
    return true;
}

upnp_state_t upnp_state(void)
{
    return u.state;
}

const char *upnp_address(void)
{
    return u.state == UPNP_OPEN || u.state == UPNP_REFUSED ? u.address : "";
}

void upnp_start(unsigned udp_port, unsigned tcp_port)
{
    static bool registered;
    upnp_stop();
#ifdef _WIN32
    WSADATA wd;
    if (WSAStartup(MAKEWORD(2, 2), &wd) != 0)
        return;
#endif
    if (!registered) { /* (however the game is left) */
        registered = true;
        atexit(upnp_stop);
    }
    u.udp_port = udp_port;
    u.tcp_port = tcp_port;
    u.state = UPNP_FAILED;
    u.reply = malloc(REPLY_MAX + 1);
    u.s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (!u.reply || u.s == SOCK_BAD || !set_nonblocking(u.s)) {
        drop_socket();
        return;
    }
    u.state = UPNP_WORKING;
    u.step = STEP_SEARCH;
    u.since = u.asked = net_now();
    send_search();
}

void upnp_poll(void)
{
    switch (u.step) {
    case STEP_NONE:
        break;
    case STEP_SEARCH:
        if (search_answered()) {
            begin(STEP_DESCRIPTION);
        } else if (net_now() - u.since > SEARCH_MS) {
            finish(UPNP_FAILED);
        } else if (net_now() - u.asked > ASK_MS) {
            u.asked = net_now();
            send_search();
        }
        break;
    case STEP_OPEN:
        if (!u.permanent && net_now() - u.since > RENEW_MS)
            begin(STEP_CHECK_UDP); /* (the state stays open while it is asked again) */
        break;
    default: {
        int r = exchange(u.step, 0);
        if (r < 0)
            finish(UPNP_FAILED);
        else if (r > 0)
            answered();
        break;
    }
    }
}

/* Takes a mapping away again, waiting a second at most: the game is leaving. */
static void delete_mapping(bool udp)
{
    if (!connect_router())
        return;
    u.since = net_now() - (ANSWER_MS - 1000);
    char body[768];
    int n = snprintf(body, sizeof body,
                     "<?xml version=\"1.0\"?><s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
                     "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body><u:DeletePortMapping "
                     "xmlns:u=\"%s\"><NewRemoteHost></NewRemoteHost><NewExternalPort>%u</NewExternalPort><NewProtocol>%s"
                     "</NewProtocol></u:DeletePortMapping></s:Body></s:Envelope>",
                     u.service, udp ? u.udp_port : u.tcp_port, udp ? "UDP" : "TCP");
    u.request_len = snprintf(u.request, sizeof u.request,
                             "POST %s HTTP/1.0\r\nHost: %s:%u\r\nContent-Type: text/xml; charset=\"utf-8\"\r\n"
                             "SOAPAction: \"%s#DeletePortMapping\"\r\nContent-Length: %d\r\n\r\n%s",
                             u.path, u.host, u.port, u.service, n, body);
    while (exchange(STEP_NONE, 50) == 0) {
    }
}

void upnp_stop(void)
{
    if (u.reply) {
        if (u.mapped_udp)
            delete_mapping(true);
        if (u.mapped_tcp)
            delete_mapping(false);
    }
    drop_socket();
    free(u.reply);
    memset(&u, 0, sizeof u);
    u.s = SOCK_BAD;
}

#else

bool upnp_available(void) { return false; }
void upnp_start(unsigned udp_port, unsigned tcp_port) { (void)udp_port, (void)tcp_port; }
void upnp_poll(void) {}
upnp_state_t upnp_state(void) { return UPNP_OFF; }
const char *upnp_address(void) { return ""; }
void upnp_stop(void) {}

#endif
