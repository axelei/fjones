#include "net_browse.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "net_msg.h"
#include "net_link.h"

#define ASK_MS  1000
#define GONE_MS 4000

static net_transport_t *tr;
static net_game_t games[BROWSE_MAX];
static int count;
static uint32_t last_ask;

bool browse_start(void)
{
    browse_stop();
    tr = net_link_open(0, getenv("FJ_NET_LOCAL") != NULL);
    if (!tr)
        return false;
    if (!tr->broadcast) {
        browse_stop();
        return false;
    }
    last_ask = net_now() - ASK_MS;
    return true;
}

void browse_stop(void)
{
    if (tr)
        net_link_close(tr);
    tr = NULL;
    count = 0;
}

void browse_poll(void)
{
    if (!tr)
        return;
    uint32_t now = net_now();
    if ((int32_t)(now - last_ask) >= ASK_MS) {
        uint8_t b[8];
        netmsg_t m;
        msg_init(&m, b, sizeof b);
        b[0] = b[1] = b[2] = b[3] = 0xFF;
        m.cursize = 4;
        msg_write_u8(&m, OOB_INFO);
        tr->broadcast(tr, b, m.cursize);
        last_ask = now;
    }
    uint8_t buf[256];
    net_addr_t from;
    int n;
    while ((n = tr->recv(tr, &from, buf, sizeof buf)) > 0) {
        if (n < 6 || buf[0] != 0xFF || buf[1] != 0xFF || buf[2] != 0xFF || buf[3] != 0xFF)
            continue;
        netmsg_t r;
        msg_init_read(&r, buf + 4, n - 4);
        if (msg_read_u8(&r) != OOB_INFO_REPLY)
            continue;
        net_game_t g;
        memset(&g, 0, sizeof g);
        msg_read_string(&r, g.name, sizeof g.name);
        g.players = (int)msg_read_u8(&r);
        g.max = (int)msg_read_u8(&r);
        g.mode = (int)msg_read_u8(&r);
        unsigned protocol = msg_read_u8(&r);
        if (r.badread || protocol != NET_PROTOCOL)
            continue; /* (another version: it could not be joined) */
        g.addr = from;
        g.seen = now;
        int i = 0;
        while (i < count && !net_addr_equal(&games[i].addr, &from))
            i++;
        if (i == count) {
            if (count == BROWSE_MAX)
                continue;
            count++;
        }
        games[i] = g;
    }
    for (int i = 0; i < count;) /* those that stopped answering are gone */
        if ((int32_t)(now - games[i].seen) > GONE_MS)
            games[i] = games[--count];
        else
            i++;
}

int browse_count(void)
{
    return count;
}

const net_game_t *browse_game(int i)
{
    return i >= 0 && i < count ? &games[i] : NULL;
}

void browse_address(const net_game_t *g, char *buf, int size)
{
    net_link_format(&g->addr, buf, size);
}
