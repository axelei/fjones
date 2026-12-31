#ifndef FJ_NET_CLIENT_H
#define FJ_NET_CLIENT_H

/*
 * A guest in a network game: connects to a host, sends what its player does each tic, and keeps
 * the picture of the world the host sends (frames). Nothing here draws or plays: that is on top
 * (and the tests use it as it is, "headless").
 */

#include "net_events.h"
#include "net_frame.h"
#include "net_world.h"

typedef enum {
    CL_DISCONNECTED,
    CL_CHALLENGING,  /* asked for a challenge */
    CL_FETCHING,     /* getting the host's maps and rules */
    CL_CONNECTING,   /* sent the challenge back */
    CL_CONNECTED,    /* accepted: waiting for the game and level */
    CL_LOADING,      /* told to load a level */
    CL_ACTIVE        /* said ready: frames come */
} cl_state_t;

typedef struct {
    int id;
    char name[PLAYER_NAME_LEN];
    int color;
    bool present, bot;
} cl_player_t;

typedef struct net_client_s {
    net_transport_t *tr;
    net_addr_t server;
    cl_state_t state;
    netchan_t chan;
    unsigned qport;
    char name[PLAYER_NAME_LEN];
    int color;
    char password[NET_PASSWORD_LEN + 1]; /* sent with the connect (empty: none) */
    uint32_t challenge;
    uint32_t last_try;        /* when the connecting packet last went */
    uint32_t began;           /* when connecting began (a host that never answers is given up) */
    char reject[48];
    /* The host's maps and rules, while being got (CL_FETCHING): `files_got` of `files_size`. */
    uint32_t host_mods;
    uint8_t *files;
    uint32_t files_size, files_got;
    int files_pieces; /* received since the last request */
    bool fetched;     /* and taken: a host that still differs is given up on */

    sv_info_t info;
    int slot;
    char map[24];
    uint32_t instance;
    bool level_pending;       /* told to load `map`: whoever is on top loads it, then cl_level_ready */
    cl_player_t roster[MAXPLAYERS];
    struct { int slot; char text[NET_SAY_LEN + 1]; } says[8]; /* chat lines not taken yet */
    int num_says;
    /* The screen the host is on between levels (SVC_SCREEN; 0: a level), and what it says of the one done. */
    int screen, screen_level, screen_kills, screen_treasure, screen_secrets;
    char say_out[4][NET_SAY_LEN + 1]; /* lines to say, waiting for room in the reliable lot */
    int num_out;

    ticcmd_t cmds[64];        /* what was done lately, by sequence (sent again, and played again
                                 when the host says where the player was) */
    uint32_t cmd_seq;

    frame_t ring[NET_FRAMES];
    uint32_t frame_no;        /* the newest frame taken */
    frame_t *current;         /* NULL until the first */
    uint32_t tic;             /* the game tic that frame shows */
    uint32_t cmd_applied;     /* the newest move of ours it had played */
    worldstate_t world_init;  /* the level as it was loaded here */
    worldstate_t world;       /* the level as the host has told */
    /* What the host says happened that looks or sounds like something: handed to `on_event`
       (NULL: only counted). */
    void (*on_event)(const net_event_t *ev, void *user);
    void *on_event_user;
    uint32_t ev_count, ev_hash;
    uint32_t frames_in, frames_bad;
} net_client_t;

/* Takes a host's bundle (mods_bundle) so that our mods_hash becomes `hash`; false if it can't. */
typedef bool (*net_files_t)(const uint8_t *data, uint32_t size, uint32_t hash);
void cl_set_files_hook(net_files_t hook);

net_client_t *cl_create(net_transport_t *tr, const net_addr_t *server, const char *name, int color,
                        unsigned qport);
void cl_destroy(net_client_t *c);
/* Takes in what has come, and sends what connecting needs. Often. */
void cl_poll(net_client_t *c);
/* The level is loaded: the host may send frames. */
void cl_level_ready(net_client_t *c);
/* The level as it is just after loading it here (NULL: as it is in the game now): what the
   host's changes are told against. Done by cl_level_ready if not before. */
bool cl_set_world(net_client_t *c, const worldstate_t *init);
/* One tic of what the player does: sent to the host (with the last few again). */
void cl_send_move(net_client_t *c, const ticcmd_t *cmd);
void cl_disconnect(net_client_t *c);

/* Chat: says a line to everybody; takes the next line that came (false: none). */
bool cl_say(net_client_t *c, const char *text);
bool cl_take_say(net_client_t *c, int *slot, char *text, size_t size);

#endif
