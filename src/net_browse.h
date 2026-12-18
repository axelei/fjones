#ifndef FJ_NET_BROWSE_H
#define FJ_NET_BROWSE_H

/*
 * Finding games: asks everybody on the local network (broadcast) who is hosting, and keeps the answers.
 * Poll it every frame while a list is on the screen.
 */

#include "net_proto.h"
#include "net_transport.h"

#define BROWSE_MAX 8

typedef struct {
    net_addr_t addr;
    char name[PLAYER_NAME_LEN];
    int players, max, mode;
    uint32_t seen; /* when it last answered */
} net_game_t;

/* Opens its own socket (NULL if the medium cannot broadcast, or cannot open). */
bool browse_start(void);
void browse_stop(void);
void browse_poll(void);
int browse_count(void);
const net_game_t *browse_game(int i);
/* "1.2.3.4:27960" */
void browse_address(const net_game_t *g, char *buf, int size);

#endif
