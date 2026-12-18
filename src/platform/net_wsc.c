/* The transport of the web build: one WebSocket to a host (net_ws.h has the host's end). Browsers cannot
   send UDP, so a web player can join games but not host them. */

#include <emscripten.h>
#include <emscripten/websocket.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "net_link.h"

#define QUEUE  64
#define MTU    1200

typedef struct {
    int len;
    uint8_t data[MTU];
} msg_t;

typedef struct {
    net_transport_t tr;
    EMSCRIPTEN_WEBSOCKET_T ws;
    bool connected, failed;
    msg_t q[QUEUE];
    unsigned head, tail;
} wsc_t;

static wsc_t wsc;

/* Is the page itself on https? Then only wss:// may be opened. */
EM_JS(int, page_is_secure, (void), { return location.protocol === "https:" ? 1 : 0; });

static bool on_open(int type, const EmscriptenWebSocketOpenEvent *e, void *user)
{
    (void)type;
    (void)e;
    ((wsc_t *)user)->connected = true;
    return true;
}

static void lost(wsc_t *w)
{
    w->connected = false;
    w->failed = true;
}

static bool on_close(int type, const EmscriptenWebSocketCloseEvent *e, void *user)
{
    (void)type;
    (void)e;
    lost(user);
    return true;
}

static bool on_error(int type, const EmscriptenWebSocketErrorEvent *e, void *user)
{
    (void)type;
    (void)e;
    lost(user);
    return true;
}

static bool on_message(int type, const EmscriptenWebSocketMessageEvent *e, void *user)
{
    (void)type;
    wsc_t *w = user;
    if (e->isText || e->numBytes > MTU)
        return true;
    unsigned next = (w->head + 1) % QUEUE;
    if (next == w->tail)
        return true; /* full: a lost packet, as on any network */
    memcpy(w->q[w->head].data, e->data, e->numBytes);
    w->q[w->head].len = (int)e->numBytes;
    w->head = next;
    return true;
}

static bool wsc_send(net_transport_t *t, const net_addr_t *to, const void *data, int len)
{
    (void)to;
    wsc_t *w = (wsc_t *)t;
    if (!w->connected || len > MTU)
        return false; /* (the guest asks again until the line is up) */
    return emscripten_websocket_send_binary(w->ws, (void *)data, (uint32_t)len) == EMSCRIPTEN_RESULT_SUCCESS;
}

static int wsc_recv(net_transport_t *t, net_addr_t *from, void *buf, int size)
{
    wsc_t *w = (wsc_t *)t;
    if (w->tail == w->head)
        return 0;
    msg_t *m = &w->q[w->tail];
    w->tail = (w->tail + 1) % QUEUE;
    int n = m->len < size ? m->len : size;
    memcpy(buf, m->data, (size_t)n);
    memset(from, 0, sizeof *from);
    from->len = 1;
    from->b[0] = 1;
    return n;
}

net_transport_t *net_wsc_open(void)
{
    memset(&wsc, 0, sizeof wsc);
    wsc.tr.name = "WebSocket";
    wsc.tr.mtu = MTU;
    wsc.tr.default_rate = 20000;
    wsc.tr.max_peers = 1;
    wsc.tr.send = wsc_send;
    wsc.tr.recv = wsc_recv;
    wsc.tr.priv = &wsc;
    wsc.ws = 0;
    return &wsc.tr;
}

void net_wsc_close(net_transport_t *t)
{
    (void)t;
    if (wsc.ws > 0) {
        emscripten_websocket_close(wsc.ws, 1000, "bye");
        emscripten_websocket_delete(wsc.ws);
    }
    memset(&wsc, 0, sizeof wsc);
}

/* "host", "host:port", "ws://host:port/path" or "wss://host/path". A bare host on an https page is wss on
   port 443 (a reverse proxy in front of the game: see README), on a plain page ws on 27961. The address
   given to the guest is "the other end", and the connection is started here. */
bool net_wsc_resolve(const char *text, unsigned default_port, net_addr_t *out)
{
    (void)default_port;
    char url[256];
    if (!text || !*text)
        return false;
    if (strncmp(text, "ws://", 5) == 0 || strncmp(text, "wss://", 6) == 0)
        snprintf(url, sizeof url, "%s", text);
    else if (page_is_secure())
        snprintf(url, sizeof url, "wss://%s", text);
    else if (strchr(text, ':'))
        snprintf(url, sizeof url, "ws://%s", text);
    else
        snprintf(url, sizeof url, "ws://%s:%d", text, NET_WS_PORT);
    if (page_is_secure() && strncmp(url, "wss://", 6) != 0)
        return false; /* the browser would refuse it anyway */
    if (!emscripten_websocket_is_supported())
        return false;
    EmscriptenWebSocketCreateAttributes attr;
    emscripten_websocket_init_create_attributes(&attr);
    attr.url = url;
    wsc.ws = emscripten_websocket_new(&attr);
    if (wsc.ws <= 0)
        return false;
    emscripten_websocket_set_onopen_callback(wsc.ws, &wsc, on_open);
    emscripten_websocket_set_onclose_callback(wsc.ws, &wsc, on_close);
    emscripten_websocket_set_onerror_callback(wsc.ws, &wsc, on_error);
    emscripten_websocket_set_onmessage_callback(wsc.ws, &wsc, on_message);
    memset(out, 0, sizeof *out);
    out->len = 1;
    out->b[0] = 1;
    return true;
}

void net_wsc_format(const net_addr_t *a, char *buf, int size)
{
    (void)a;
    snprintf(buf, (size_t)size, "WebSocket");
}
