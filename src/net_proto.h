#ifndef FJ_NET_PROTO_H
#define FJ_NET_PROTO_H

/*
 * What the host and its guests say to each other, and how: the commands, the picture of a thing
 * that a frame carries, and how a frame's things are told as changes from one the guest has.
 * Built after QuakeWorld: the host plays the game and sends each guest, every few tics,
 * a frame (what is near them, as changes against the last frame they said they had); a guest
 * sends what its player does, each tic, with the last few repeated in case a packet is lost.
 */

#include "net_chan.h"
#include "play.h"

#define NET_PROTOCOL 6
#define NET_VERSION_LEN 32 /* what is told of the game's version, with its end */
#define NET_PASSWORD_LEN 12 /* the longest game password */
/* The most a move can ask: what the controls give at a run (game.c: forwardmove[1], sidemove[1]). The host
   takes no more from a guest. */
#define NET_MOVE_FORWARD 50
#define NET_MOVE_SIDE 40

#define NET_DEFAULT_PORT 24700

/* --- outside any channel (connecting; net_chan.h) ------------------------------------------ */

enum {
    OOB_GETCHALLENGE = 1, /* guest: version (net_write_version) */
    OOB_CHALLENGE,        /* host: u32 number to send back, u32 mods_hash */
    OOB_CONNECT,          /* guest: version, u32 challenge, u16 qport, string name, u8 colour, string password */
    OOB_ACCEPT,           /* host: (then the channel starts) */
    OOB_REJECT,           /* host: string why */
    OOB_INFO,             /* guest: asks about the game (finding games) */
    OOB_INFO_REPLY,       /* host: string name, u8 players, u8 max, u8 mode, version */
    /* A guest without the host's maps and rules (mods_hash) asks for them before it connects,
       a few pieces at a time (mods_bundle). */
    OOB_GETFILES,         /* guest: version, u32 challenge, string password, u32 offset */
    OOB_FILES             /* host: u32 size of all, u32 offset, u16 n, n bytes */
};

#define NET_FILE_PIECE  1024 /* bytes in an OOB_FILES, at most (less on a link with small packets) */
#define NET_FILE_WINDOW 4    /* OOB_FILES for each OOB_GETFILES */

/* Only the same version of the game can play together (levels, monsters and weapons differ between
   versions, and a guest works out much of it by itself): u8 protocol, string FJ_VERSION,
   u32 mods_hash (their maps and rules must be the same too). */
void net_write_version(netmsg_t *m);
/* Reads what net_write_version wrote: whether it is this version. */
/* *same_mods (may be NULL): whether they have our maps and rules. */
bool net_read_same_version(netmsg_t *m, bool *same_mods);

/* --- from the host --------------------------------------------------------------------- */

enum {
    SVC_NOP = 0,
    SVC_DISCONNECT,  /* string why */
    SVC_SERVERINFO,  /* (reliable) the game: see sv_info_t */
    SVC_LEVEL,       /* (reliable) load this level: string map, uvar instance; the guest then says ready */
    SVC_PLAYER,      /* (reliable) one player of the roster: u8 slot, u8 present, string name, u8 colour */
    SVC_SCORES,      /* (reliable) u8 slot, then svar frags, deaths, kills: the scoreboard */
    SVC_PRINT,       /* (reliable) a chat line: u8 slot (who said it), string */
    SVC_SCREEN,      /* (reliable) between levels: u8 screen (scene_id), u8 level, u8 kills, treasure, secrets (%) */
    SVC_FRAME        /* (not reliable) the world as it is: see sv_main.c */
};

/* --- from a guest ----------------------------------------------------------------------- */

enum {
    CLC_NOP = 0,
    CLC_DISCONNECT,
    CLC_MOVE,   /* (not reliable) what the player does: see net_write_move */
    CLC_READY,  /* (reliable) uvar instance: the level is loaded, start sending frames */
    CLC_NAME,   /* (reliable) string name, u8 colour */
    CLC_SAY     /* (reliable) string: a chat line */
};

/* The game as the host runs it, sent when a guest joins and when it changes. */
#define NET_SAY_LEN 60 /* the longest chat line */
#define NET_SAY_SYSTEM 255 /* the "who" of a line the game says (who killed whom): shown as it is */
enum { GAME_COOP, GAME_DEATHMATCH };
enum { RESPAWN_ON_KEY, RESPAWN_AFTER_DELAY, RESPAWN_NEXT_LEVEL };
typedef struct {
    int protocol;
    int mode;            /* GAME_* */
    int skill;
    int max_players;
    int slot;            /* the guest's own player */
    int update_tics;     /* a frame every this many tics */
    int friendly_fire;
    int respawn;         /* RESPAWN_* */
    int time_limit;      /* minutes; 0: none */
    int frag_limit;      /* 0: none */
} sv_info_t;

void net_write_info(netmsg_t *m, const sv_info_t *info);
void net_read_info(netmsg_t *m, sv_info_t *info);

/* --- what a player does ------------------------------------------------------------------------ */

#define NET_CMD_REDUNDANCY 3

void net_write_cmd(netmsg_t *m, const ticcmd_t *cmd);
void net_read_cmd(netmsg_t *m, ticcmd_t *cmd);

/* --- a thing in a frame ---------------------------------------------------------------------- */

/* What a guest needs to draw a thing: where it is (in half units: the fields are named for the
   resolution they once had), which way it faces (to 1.4 degrees: it is drawn from 8 sides), what
   it is, and, if it acts, what it is doing. The same on both sides, so that changes can be told
   against it. */
typedef struct {
    int32_t x8, y8, z8;
    uint8_t angle;        /* the top 8 bits */
    uint16_t type;        /* 1 + the number of its mobjinfo; 0: nothing here */
    uint16_t flags;       /* the low bits of mobj_t.flags */
    int16_t health;
    uint8_t mstate, anim, frame;
    uint8_t translation;
    int8_t player;        /* which player it is, or -1 */
} netent_t;

enum {
    NE_X = 1, NE_Y = 2, NE_Z = 4, NE_ANGLE = 8, NE_FLAGS = 16, NE_STATE = 32, NE_HEALTH = 64,
    NE_TYPE = 128 /* a new thing (or another kind in its place): everything follows */
};

/* A thing as the game has it now. Things that are not sent (effects, which guests make
   themselves from events) have type 0. */
void net_ent_from_mobj(netent_t *e, const mobj_t *mo);
/* Tells `to` as changes from `from` (NULL: nothing was there). False if it is the same. */
/* `sync`: also tell a change of the animation frame alone (else a guest steps the frames
   itself, and they are only put right now and then). */
bool net_ent_write(netmsg_t *m, const netent_t *from, const netent_t *to, bool sync);
/* Reads what net_ent_write wrote on top of `ent` (which holds what `from` was). */
void net_ent_read(netmsg_t *m, netent_t *ent);
bool net_ent_equal(const netent_t *a, const netent_t *b);
/* The same but for the animation frame. */
bool net_ent_alike(const netent_t *a, const netent_t *b);

/* --- a guest's own player ---------------------------------------------------------------------- */

/* What a guest needs of its own player, exactly (it plays it ahead of the host: prediction) and
   to show its state: the numbers on the status bar, the weapon in the hand. */
typedef struct {
    int32_t x, y, z, momx, momy, momz;
    uint32_t angle;
    int32_t pitch, viewheight, deltaviewheight, floorz, ceilingz;
    int32_t score;
    int16_t health, armor;
    int16_t ammo[NUMAMMO];
    uint16_t weapons;          /* bit w: weapon w owned */
    uint8_t ready, pending;
    uint8_t cards;
    uint8_t flags;             /* NP_* */
    uint8_t phase, flashtics;
    uint16_t psp_step, psp_tics;
    int32_t psp_sy;
    uint16_t damagecount, bonustics, bootstics, invulntics, berserktics, attacktics, deadtics;
    int16_t frags, deaths, kills;
    uint8_t ping;              /* in 20 ms */
} netplayer_t;

enum { NP_ARMORHEAVY = 1, NP_DEAD = 2, NP_CHEATED = 4 };

void net_player_from(netplayer_t *n, const player_t *pl);
bool net_player_equal(const netplayer_t *a, const netplayer_t *b);
/* The same but for the timers (which a guest counts down itself). */
bool net_player_alike(const netplayer_t *a, const netplayer_t *b);
/* The changes from `from` (NULL: all of it) to `to`; `have` is what the other side then has
   (`to`, but for what was left out: a timer running down). */
void net_player_write(netmsg_t *m, const netplayer_t *from, const netplayer_t *to, netplayer_t *have);
void net_player_read(netmsg_t *m, netplayer_t *p);

#endif
