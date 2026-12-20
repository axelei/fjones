#ifndef FJ_NET_FRAME_H
#define FJ_NET_FRAME_H

/* What a frame holds of the things in it, and how it is told as changes from an older one;
   shared by the host (net_server.c) and the guest (net_client.c). */

#include "net_proto.h"

/* frames kept to tell changes against (a power of 2): the longer, the worse a line it copes with */
#if defined(FJ_PLATFORM_DOS) || defined(__vita__) || defined(__PSP__) || defined(__3DS__)
#define NET_FRAMES 8
#else
#define NET_FRAMES 16
#endif
#define NET_MAX_ENTS 600   /* things in one frame, at most */

typedef struct {
    uint16_t id;
    uint8_t prio;      /* how soon it is told when there is not room for all: less is sooner */
    netent_t e;
} fent_t;

typedef struct {
    uint32_t number;   /* 0: not used */
    uint32_t tic;      /* leveltime it shows */
    uint32_t world_to; /* the level is told up to this change (wt_write) once it is acknowledged */
    bool world_full;   /* (the host) all that had changed was in it */
    uint32_t sent_ms;  /* (the host) when it went: the guest's acknowledgement gives the round trip */
    int count;
    int cap;
    fent_t *ents;      /* by id, rising */
    bool has_player;   /* the guest's own player follows ... */
    netplayer_t player; /* ... as of this frame */
} frame_t;

/* Makes room for n things. */
bool frame_reserve(frame_t *f, int n);
void frame_free(frame_t *f);
/* The frame with this number, if it is still kept (else NULL). */
frame_t *frame_find(frame_t ring[NET_FRAMES], uint32_t number);

/* Writes the changes from `old` (NULL: nothing) to `cur` as far as there is room in `m` (leaving
   `reserve` bytes), and makes `out` what the other side has afterwards. `*skipped` is how many
   changes did not fit (they go next time). `seq` is the frame's number (animation frames are
   put right in a few frames of the 8). */
bool frame_write_delta(netmsg_t *m, int reserve, const frame_t *old, const fent_t *cur, int ncur,
                       frame_t *out, int *skipped, uint32_t seq);
/* Reads what frame_write_delta wrote: `out` is `old` with the changes. False if it is damaged. */
bool frame_read_delta(netmsg_t *m, const frame_t *old, frame_t *out);

/* A sum of what a frame says (the things, and the position of the guest's own player): the tests compare
   what the host sent with what a guest in another program took in. */
uint32_t frame_hash(const frame_t *f);

/* A sum of what a frame says (the things, and the position of the guest's own player): the tests compare
   what the host sent with what a guest in another program took in. */
uint32_t frame_hash(const frame_t *f);

#endif
