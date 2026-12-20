#include "net_link.h"

#include <stdio.h>
#include <string.h>

#include "menu.h"

int net_link_com(void)
{
    return settings.net_com;
}

int net_link_baud(void)
{
    return settings.net_baud;
}

/* A cable has one other end: whatever the address says. */
bool net_link_resolve(const char *text, unsigned default_port, net_addr_t *out)
{
    if (net_link_com()) {
        (void)text;
        (void)default_port;
        memset(out, 0, sizeof *out);
        out->len = 1;
        out->b[0] = 1;
        return true;
    }
    return net_ipx_resolve(text, default_port, out);
}

void net_link_format(const net_addr_t *a, char *buf, int size)
{
    if (net_link_com())
        snprintf(buf, (size_t)size, "COM%d", net_link_com());
    else
        net_ipx_format(a, buf, size);
}
