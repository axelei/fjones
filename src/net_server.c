#include "mods.h"
#include "net_server.h"
#include "bots.h"
#include "render.h"
#include "net_events.h"
#include "net_world.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define CMDQ 16               /* a guest's moves waiting to be played */
#define CMDQ_COMFY 2          /* more than this waiting: play two a tic, to catch up (each one waiting is 28 ms between the guest pressing fire and the host playing it) */
#define MAX_CHALLENGES 32
#define WRONG_KEPT 8
#define TIMEOUT_MS 15000
#define LOADING_TIMEOUT_MS 60000 /* (a guest loading a level sends nothing: a slow PC takes a while) */
#define KEEPALIVE_MS 150
#define INTEREST (2048 * FRACUNIT) /* how far from a guest's player the things it is told of may be */
#define CHALLENGE_MS 10000
#define MAX_BANS 16

enum { CS_FREE, CS_LOADING, CS_ACTIVE };

typedef struct {
    int state;
    int slot;
    netchan_t chan;
    unsigned qport;
    ticcmd_t q[CMDQ];
    int qhead, qn;
    ticcmd_t last_cmd;
    uint32_t last_seq;        /* the newest move taken in */
    uint32_t applied_seq;     /* the newest move played */
    uint32_t ack_frame;       /* the newest frame they say they have */
    int ping_ms;              /* the round trip to them, smoothed (0: not known yet) */
    uint32_t world_base;      /* the level is told of what changed after this tic */
    uint32_t frame_seq;
    uint32_t last_packet;     /* when we sent last */
    int talk;                 /* (may_talk) */
    uint32_t talk_at;
    uint32_t instance;        /* the level they have been told of */
    uint32_t screen_told;     /* and the screen between levels (sv->screen_seq) */
    struct { int slot; char text[NET_SAY_LEN + 1]; } says[8]; /* chat lines waiting for room */
    int num_says;
    unsigned roster_dirty;    /* players whose names they have not been told */
    frame_t ring[NET_FRAMES];
    fent_t *cur;              /* what is near them */
    int ncur, curcap;
    int last_skipped;         /* changes of the last frame that did not fit */
    uint32_t ev_seq;          /* the newest event it has been told of (or passed over) */
    uint32_t ev_count, ev_hash; /* what has been told (a check) */
} client_t;

typedef struct {
    net_addr_t addr;
    uint32_t number, time;
    bool used;
} challenge_t;

typedef struct {
    net_transport_t *tr;
    sv_info_t info;
    char map[24];
    uint32_t instance;
    struct { net_addr_t from; uint32_t at; } wrong[WRONG_KEPT]; /* who last got the password wrong */
    int wrong_next;
    uint32_t screen_seq; /* the screen between levels, as SVC_SCREEN has it (screen[0] 0: none) */
    uint8_t screen[5];
    client_t *clients;        /* MAXPLAYERS of them */
    challenge_t challenges[MAX_CHALLENGES];
    char password[NET_PASSWORD_LEN + 1];
    net_addr_t bans[MAX_BANS]; /* kicked for good (until the game ends) */
    int numbans;
    uint32_t rng, secret; /* (the secret is not told: it is made from the time, the clock and where the server is in memory) */
    sv_stats_t stats;
    /* every thing that is told of, by id */
    fent_t *world;
    fixed_t *wx, *wy;
    int nworld, worldcap;
    uint8_t *idused;          /* 65536 bits */
    unsigned next_id;
    worldtrack_t wt;
} server_t;

/* The colour asked for, or the next one nobody else has. */
static int free_color(int slot, int want)
{
    for (int k = 0; k < NUM_PLAYER_COLORS; k++) {
        int c = (want + k) % NUM_PLAYER_COLORS;
        bool used = false;
        for (int i = 0; i < MAXPLAYERS; i++)
            if (i != slot && playeringame[i] && players[i].color == c)
                used = true;
        if (!used)
            return c;
    }
    return want;
}

static server_t *sv;

/* A step of a generator whose output is mixed (the murmur3 finish), so that one number seen says nothing of the next. */
static unsigned sv_rand(void)
{
    sv->rng = sv->rng * 1664525u + 1013904223u;
    uint32_t x = sv->rng ^ sv->secret;
    x ^= x >> 16;
    x *= 0x85EBCA6Bu;
    x ^= x >> 13;
    x *= 0xC2B2AE35u;
    x ^= x >> 16;
    return x;
}

bool sv_active(void)
{
    return sv != NULL;
}

bool sv_start(net_transport_t *tr, const sv_info_t *info)
{
    if (sv)
        sv_stop();
    sv = calloc(1, sizeof *sv);
    if (!sv)
        return false;
    sv->clients = calloc(MAXPLAYERS, sizeof *sv->clients);
    sv->idused = calloc(65536 / 8, 1);
    if (!sv->clients || !sv->idused) {
        free(sv->clients);
        free(sv->idused);
        free(sv);
        sv = NULL;
        return false;
    }
    p_rules.net = true; /* (only now that it cannot fail) */
    p_rules.antilag = true;
    p_rules.deathmatch = info->mode == GAME_DEATHMATCH;
    sv->tr = tr;
    sv->info = *info;
    sv->info.protocol = NET_PROTOCOL;
    if (sv->info.update_tics < 1)
        sv->info.update_tics = 2;
    if (sv->info.max_players < 1 || sv->info.max_players > MAXPLAYERS)
        sv->info.max_players = MAXPLAYERS;
    sv->rng = net_now() * 2654435761u + 12345;
    sv->secret = (uint32_t)time(NULL) * 2246822519u ^ (uint32_t)clock() * 3266489917u ^ (uint32_t)(uintptr_t)sv ^
                 (uint32_t)(uintptr_t)&sv->rng * 668265263u;
    net_ev_start();
    sv->instance = 1;
    return true;
}

static void free_client(client_t *c)
{
    for (int i = 0; i < NET_FRAMES; i++)
        frame_free(&c->ring[i]);
    free(c->cur);
    memset(c, 0, sizeof *c);
}

void sv_stop(void)
{
    p_rules.net = false;
    p_rules.antilag = false;
    p_rules.deathmatch = false;
    if (!sv)
        return;
    bots_remove_all();
    for (int i = 0; i < MAXPLAYERS; i++)
        if (sv->clients[i].state != CS_FREE) {
            uint8_t b[8];
            netmsg_t m;
            msg_init(&m, b, sizeof b);
            msg_write_u8(&m, SVC_DISCONNECT);
            msg_write_string(&m, "");
            netchan_transmit(&sv->clients[i].chan, b, m.cursize);
            p_leave_player(i);
            free_client(&sv->clients[i]);
        }
    free(sv->clients);
    free(sv->idused);
    net_ev_stop();
    wt_free(&sv->wt);
    free(sv->world);
    free(sv->wx);
    free(sv->wy);
    free(sv);
    sv = NULL;
}

int sv_num_guests(void)
{
    int n = 0;
    if (sv)
        for (int i = 0; i < MAXPLAYERS; i++)
            n += sv->clients[i].state != CS_FREE;
    return n;
}

const sv_stats_t *sv_stats(void)
{
    static const sv_stats_t none;
    return sv ? &sv->stats : &none;
}

const frame_t *sv_guest_frame(int slot, uint32_t number)
{
    return sv && slot >= 0 && slot < MAXPLAYERS ? frame_find(sv->clients[slot].ring, number) : NULL;
}

bool sv_guest_active(int slot)
{
    return sv && slot >= 0 && slot < MAXPLAYERS && sv->clients[slot].state == CS_ACTIVE;
}

void sv_guest_events(int slot, uint32_t *count, uint32_t *hash)
{
    *count = *hash = 0;
    if (sv && slot >= 0 && slot < MAXPLAYERS) {
        *count = sv->clients[slot].ev_count;
        *hash = sv->clients[slot].ev_hash;
    }
}

int sv_guest_ping(int slot)
{
    return sv && slot >= 0 && slot < MAXPLAYERS ? sv->clients[slot].ping_ms : 0;
}

uint32_t sv_guest_latest(int slot)
{
    return sv && slot >= 0 && slot < MAXPLAYERS ? sv->clients[slot].frame_seq : 0;
}

int sv_guest_skipped(int slot)
{
    return sv && slot >= 0 && slot < MAXPLAYERS ? sv->clients[slot].last_skipped : 0;
}

uint32_t sv_guest_ack(int slot)
{
    return sv && slot >= 0 && slot < MAXPLAYERS ? sv->clients[slot].ack_frame : 0;
}

/* --- what the host tells over the reliable channel -------------------------------------------- */

static void roster_write(netmsg_t *m, int i)
{
    msg_write_u8(m, SVC_PLAYER);
    msg_write_u8(m, (unsigned)i);
    /* (2: a co-op companion, which nobody is stopped by; in a deathmatch a bot is as anyone else) */
    msg_write_u8(m, playeringame[i] ? players[i].bot && !p_rules.deathmatch ? 2 : 1 : 0);
    msg_write_string(m, players[i].name);
    msg_write_u8(m, (unsigned)players[i].color);
}

static int roster_size(int i)
{
    return 4 + (int)strlen(players[i].name) + 1;
}

/* Fills a guest's reliable queue with what it has not been told: the game, the level, the roster. */
static void send_reliable(client_t *c)
{
    netmsg_t *m = &c->chan.message;
    if (c->instance != sv->instance && sv->map[0] && netchan_reliable_space(&c->chan) >= 40) {
        msg_write_u8(m, SVC_SERVERINFO);
        sv_info_t info = sv->info;
        info.slot = c->slot;
        net_write_info(m, &info);
        msg_write_u8(m, SVC_LEVEL);
        msg_write_string(m, sv->map);
        msg_write_uvar(m, sv->instance);
        c->instance = sv->instance;
        c->state = CS_LOADING;
        c->roster_dirty = ~0u;
    }
    if (c->screen_told != sv->screen_seq && sv->screen[0] && netchan_reliable_space(&c->chan) >= 6) {
        msg_write_u8(m, SVC_SCREEN);
        for (int i = 0; i < 5; i++)
            msg_write_u8(m, sv->screen[i]);
        c->screen_told = sv->screen_seq;
    }
    while (c->num_says > 0 && netchan_reliable_space(&c->chan) >= (int)strlen(c->says[0].text) + 4) {
        msg_write_u8(m, SVC_PRINT);
        msg_write_u8(m, (unsigned)c->says[0].slot);
        msg_write_string(m, c->says[0].text);
        memmove(c->says, c->says + 1, (size_t)(--c->num_says) * sizeof c->says[0]);
    }
    for (int i = 0; i < MAXPLAYERS && c->roster_dirty; i++) {
        if (!(c->roster_dirty & (1u << i)))
            continue;
        if (netchan_reliable_space(&c->chan) < roster_size(i))
            break;
        roster_write(m, i);
        c->roster_dirty &= ~(1u << i);
    }
}

static void roster_changed(int slot)
{
    for (int i = 0; i < MAXPLAYERS; i++)
        if (sv->clients[i].state != CS_FREE)
            sv->clients[i].roster_dirty |= 1u << slot;
}

void (*sv_say_hook)(int slot, const char *text);

static size_t clean_text(char *clean, size_t size, const char *text);

void sv_say(int slot, const char *text)
{
    char clean[NET_SAY_LEN + 1];
    size_t n = clean_text(clean, sizeof clean, text);
    if (!n)
        return;
    if (sv)
        for (int i = 0; i < MAXPLAYERS; i++) {
            client_t *c = &sv->clients[i];
            if (c->state == CS_FREE)
                continue;
            if (c->num_says == 8) {
                memmove(c->says, c->says + 1, 7 * sizeof c->says[0]);
                c->num_says--;
            }
            c->says[c->num_says].slot = slot;
            snprintf(c->says[c->num_says].text, sizeof c->says[0].text, "%s", clean);
            c->num_says++;
        }
    if (sv_say_hook)
        sv_say_hook(slot, clean);
}

void sv_screen(int screen, int level, int kills, int treasure, int secrets)
{
    if (!sv)
        return;
    sv->screen[0] = (uint8_t)screen;
    sv->screen[1] = (uint8_t)level;
    sv->screen[2] = (uint8_t)kills;
    sv->screen[3] = (uint8_t)treasure;
    sv->screen[4] = (uint8_t)secrets;
    sv->screen_seq++;
}

void sv_level_changed(const char *map)
{
    if (!sv)
        return;
    if (map)
        sv->screen[0] = 0;
    if (!map) { /* no level now (the title, the screens between): guests wait */
        sv->map[0] = 0;
        return;
    }
    snprintf(sv->map, sizeof sv->map, "%s", map);
    sv->info.skill = p_skill;
    wt_start(&sv->wt);
    sv->instance++;
    sv->next_id = 0;
    for (int i = 0; i < MAXPLAYERS; i++) {
        client_t *c = &sv->clients[i];
        if (c->state == CS_FREE)
            continue;
        c->state = CS_LOADING;
        c->ack_frame = 0;
        c->world_base = 0;
        for (int k = 0; k < NET_FRAMES; k++)
            c->ring[k].number = 0;
        c->qn = 0;
        if (!playeringame[i])
            p_join_player(i);
    }
}

/* --- connecting ---------------------------------------------------------------------------------- */

static void oob_reply(const net_addr_t *to, const void *data, int len)
{
    net_send_oob(sv->tr, to, data, len);
}

/* A browser's address (net_ws.c): 8 bytes, the last four its IPv4 address. */
static bool web_address(const net_addr_t *a)
{
    return a->len == 8 && a->b[0] == 0xFE;
}

/* The same machine: the address without the port (UDP, a browser), or the whole of it (IPX); others cannot be told
   apart. */
static bool same_machine(const net_addr_t *a, const net_addr_t *b)
{
    if (a->len != b->len)
        return false;
    if (web_address(a))
        return web_address(b) && memcmp(a->b + 4, b->b + 4, 4) == 0;
    if (a->len == 6)
        return memcmp(a->b, b->b, 4) == 0;
    return a->len > 6 && net_addr_equal(a, b);
}

static bool banned(const net_addr_t *a)
{
    for (int i = 0; i < sv->numbans; i++)
        if (same_machine(&sv->bans[i], a))
            return true;
    return false;
}

/* (capitals or not: the menu font has no small letters, and a console types both) */
static bool same_password(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if (toupper((unsigned char)*a) != toupper((unsigned char)*b))
            return false;
    return *a == *b;
}

/* What a player typed, as it may be shown: capitals (the small font has no others) and whole UTF-8 characters,
   never half of one, and no control characters. Returns the length. */
static size_t clean_text(char *clean, size_t size, const char *text)
{
    size_t n = 0;
    while (*text) { /* capitals (the small font has no others) and whole UTF-8 characters, never half of one */
        unsigned char c = (unsigned char)*text;
        size_t len = c < 0x80 ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 0;
        size_t got = len ? 1 : 0;
        while (got < len && ((unsigned char)text[got] & 0xC0) == 0x80)
            got++;
        if (!len || got < len || c < ' ' || c == 127) { /* a control character or a broken one: left out */
            text++;
            continue;
        }
        if (n + len >= size)
            break;
        if (c >= 'a' && c <= 'z')
            clean[n++] = (char)(c - 32);
        else {
            memcpy(clean + n, text, len);
            n += len;
        }
        text += len;
    }
    clean[n] = '\0';
    return n;
}

/* Guessing the password is slow: a machine that got it wrong is not listened to for two seconds. */
#define GUESS_WAIT_MS 2000

static void reject(const net_addr_t *to, const char *why)
{
    uint8_t b[64];
    netmsg_t m;
    msg_init(&m, b, sizeof b);
    msg_write_u8(&m, OOB_REJECT);
    msg_write_string(&m, why);
    oob_reply(to, b, m.cursize);
}

static challenge_t *challenge_of(const net_addr_t *from, uint32_t number, uint32_t now)
{
    for (int i = 0; i < MAX_CHALLENGES; i++) {
        challenge_t *ch = &sv->challenges[i];
        if (ch->used && net_addr_equal(&ch->addr, from) && ch->number == number &&
            (int32_t)(now - ch->time) < CHALLENGE_MS)
            return ch;
    }
    return NULL;
}

/* The game's password, if it has one; says so to one that is wrong. */
static bool password_ok(const net_addr_t *from, const char *password, uint32_t now)
{
    for (int i = 0; i < WRONG_KEPT; i++)
        if (sv->wrong[i].from.len && same_machine(&sv->wrong[i].from, from) && now - sv->wrong[i].at < GUESS_WAIT_MS)
            return false; /* (it asks again by itself: the answer comes when the time is up) */
    if (sv->password[0] && !same_password(password, sv->password)) {
        sv->wrong[sv->wrong_next].from = *from;
        sv->wrong[sv->wrong_next].at = now;
        sv->wrong_next = (sv->wrong_next + 1) % WRONG_KEPT;
        reject(from, "wrong password");
        return false;
    }
    return true;
}

/* The maps and rules, a few pieces from `offset`, to one that has shown it is at its address
   (the challenge) and knows the password. */
static void send_files(const net_addr_t *from, uint32_t offset)
{
    uint32_t size;
    const uint8_t *all = mods_bundle(&size);
    if (!all) {
        reject(from, "the host's mods are too big");
        return;
    }
    int piece = sv->tr->mtu - 4 - 11;
    if (piece > NET_FILE_PIECE)
        piece = NET_FILE_PIECE;
    for (int i = 0; i < NET_FILE_WINDOW && piece > 0 && offset <= size; i++) {
        const uint32_t n = size - offset < (uint32_t)piece ? size - offset : (uint32_t)piece;
        uint8_t b[NET_FILE_PIECE + 16];
        netmsg_t m;
        msg_init(&m, b, sizeof b);
        msg_write_u8(&m, OOB_FILES);
        msg_write_u32(&m, size);
        msg_write_u32(&m, offset);
        msg_write_u16(&m, n);
        msg_write_bytes(&m, all + offset, (int)n);
        oob_reply(from, b, m.cursize);
        offset += n;
        if (offset == size)
            break;
    }
}

static void handle_oob(const net_addr_t *from, const uint8_t *data, int len)
{
    netmsg_t r;
    msg_init_read(&r, data + 4, len - 4);
    unsigned what = msg_read_u8(&r);
    uint8_t b[96];
    netmsg_t m;
    msg_init(&m, b, sizeof b);
    uint32_t now = net_now();

    if (what == OOB_GETCHALLENGE) {
        if (!net_read_same_version(&r, NULL)) {
            reject(from, "other version of the game");
            return;
        }
        challenge_t *slot = NULL, *spare = &sv->challenges[0];
        for (int i = 0; i < MAX_CHALLENGES; i++) {
            challenge_t *ch = &sv->challenges[i];
            if (ch->used && net_addr_equal(&ch->addr, from)) {
                slot = ch;
                break;
            }
            /* else the one to take over: a free one, or the oldest */
            if (spare->used && (!ch->used || (int32_t)(ch->time - spare->time) < 0))
                spare = ch;
        }
        if (!slot) {
            slot = spare;
            slot->used = true;
            slot->addr = *from;
            slot->number = sv_rand() ^ (sv_rand() << 13);
        }
        slot->time = now;
        msg_write_u8(&m, OOB_CHALLENGE);
        msg_write_u32(&m, slot->number);
        msg_write_u32(&m, mods_hash());
        oob_reply(from, b, m.cursize);
    } else if (what == OOB_CONNECT) {
        bool same_mods = false;
        if (!net_read_same_version(&r, &same_mods)) {
            reject(from, "other version of the game");
            return;
        }
        if (!same_mods) {
            reject(from, "other maps or rules (mods)");
            return;
        }
        uint32_t number = msg_read_u32(&r);
        unsigned qport = msg_read_u16(&r);
        char name[PLAYER_NAME_LEN];
        msg_read_string(&r, name, sizeof name);
        unsigned color = msg_read_u8(&r);
        char password[NET_PASSWORD_LEN + 1];
        msg_read_string(&r, password, sizeof password);
        if (r.badread)
            return;
        /* One already in: its answer was lost, say it again. */
        for (int i = 0; i < MAXPLAYERS; i++) {
            client_t *c = &sv->clients[i];
            if (c->state != CS_FREE && net_addr_equal(&c->chan.addr, from) && c->qport == qport) {
                msg_write_u8(&m, OOB_ACCEPT);
                msg_write_u8(&m, (unsigned)i);
                oob_reply(from, b, m.cursize);
                return;
            }
        }
        if (banned(from)) {
            reject(from, "kicked by the host");
            return;
        }
        challenge_t *ch = challenge_of(from, number, now);
        if (!ch) {
            reject(from, "bad challenge");
            return;
        }
        if (!password_ok(from, password, now))
            return;
        ch->used = false;
        int slot = -1;
        for (int i = 0; i < sv->info.max_players && slot < 0; i++)
            if (sv->clients[i].state == CS_FREE && !playeringame[i])
                slot = i;
        if (slot < 0)
            slot = bots_give_way(sv->info.max_players);
        if (slot < 0) {
            reject(from, "game is full");
            return;
        }
        client_t *c = &sv->clients[slot];
        memset(c, 0, sizeof *c);
        c->slot = slot;
        c->state = CS_LOADING;
        c->qport = qport;
        netchan_init(&c->chan, sv->tr, from, false, qport);
        c->instance = 0;
        if (!clean_text(players[slot].name, sizeof players[slot].name, name))
            snprintf(players[slot].name, sizeof players[slot].name, "PLAYER");
        players[slot].bot = false;
    players[slot].color = free_color(slot, (int)(color % 16));
        if (!sv->map[0] || !p_join_player(slot))
            playeringame[slot] = true; /* (no level now: it is put in the next one) */
        c->last_packet = now;
        sv->stats.joined++;
        roster_changed(slot);
        msg_write_u8(&m, OOB_ACCEPT);
        msg_write_u8(&m, (unsigned)slot);
        oob_reply(from, b, m.cursize);
    } else if (what == OOB_GETFILES) {
        if (!net_read_same_version(&r, NULL)) {
            reject(from, "other version of the game");
            return;
        }
        uint32_t number = msg_read_u32(&r);
        char password[NET_PASSWORD_LEN + 1];
        msg_read_string(&r, password, sizeof password);
        uint32_t offset = msg_read_u32(&r);
        if (r.badread)
            return;
        if (banned(from)) {
            reject(from, "kicked by the host");
            return;
        }
        challenge_t *ch = challenge_of(from, number, now);
        if (!ch) {
            reject(from, "bad challenge");
            return;
        }
        if (!password_ok(from, password, now))
            return;
        ch->time = now; /* (it stays good while the files are being got) */
        send_files(from, offset);
    } else if (what == OOB_INFO) {
        msg_write_u8(&m, OOB_INFO_REPLY);
        msg_write_string(&m, players[consoleplayer].name[0] ? players[consoleplayer].name : "Frankie Jones");
        int n = 0;
        for (int i = 0; i < MAXPLAYERS; i++)
            n += playeringame[i] && !players[i].bot; /* (a bot makes room) */
        msg_write_u8(&m, (unsigned)n);
        msg_write_u8(&m, (unsigned)sv->info.max_players);
        msg_write_u8(&m, (unsigned)sv->info.mode);
        net_write_version(&m);
        oob_reply(from, b, m.cursize);
    }
}

static void drop(client_t *c, const char *why)
{
    (void)why;
    int slot = c->slot;
    p_leave_player(slot);
    free_client(c);
    sv->stats.left++;
    roster_changed(slot);
}

void sv_set_password(const char *password)
{
    if (sv)
        snprintf(sv->password, sizeof sv->password, "%s", password ? password : "");
}

const char *sv_guest_name(int slot)
{
    if (!sv || slot < 0 || slot >= MAXPLAYERS || sv->clients[slot].state == CS_FREE)
        return NULL;
    return players[slot].name;
}

bool sv_kick(int slot, bool ban)
{
    if (!sv || slot < 0 || slot >= MAXPLAYERS || sv->clients[slot].state == CS_FREE)
        return false;
    client_t *c = &sv->clients[slot];
    /* (a cable has no address to ban; browsers from this machine come through a proxy, which is all of them) */
    if (ban && c->chan.addr.len >= 6 && !(web_address(&c->chan.addr) && c->chan.addr.b[4] == 127) &&
        !banned(&c->chan.addr) && sv->numbans < MAX_BANS)
        sv->bans[sv->numbans++] = c->chan.addr;
    for (int i = 0; i < 3; i++) { /* (three times: the first may be lost) */
        uint8_t b[32];
        netmsg_t m;
        msg_init(&m, b, sizeof b);
        msg_write_u8(&m, SVC_DISCONNECT);
        msg_write_string(&m, "kicked by the host");
        netchan_transmit(&c->chan, b, m.cursize);
    }
    drop(c, "kicked");
    return true;
}

/* --- what the guests do --------------------------------------------------------------------------- */

static void push_cmd(client_t *c, const ticcmd_t *cmd)
{
    if (c->qn >= CMDQ) { /* far behind: the oldest is dropped */
        c->qhead = (c->qhead + 1) % CMDQ;
        c->qn--;
        sv->stats.cmds_lost++;
    }
    c->q[(c->qhead + c->qn) % CMDQ] = *cmd;
    c->qn++;
}

#define TALK_BURST 8   /* lines said, or names changed, at once */
#define TALK_MS    700 /* and then one more this often */

static bool may_talk(client_t *c)
{
    uint32_t now = net_now(), back = (now - c->talk_at) / TALK_MS;
    if (back) {
        c->talk = back < (uint32_t)c->talk ? c->talk - (int)back : 0;
        c->talk_at = now;
    }
    if (c->talk >= TALK_BURST)
        return false;
    c->talk++;
    return true;
}

static void parse_client(client_t *c, netmsg_t *m)
{
    while (msg_left(m) > 0 && !m->badread) {
        unsigned what = msg_read_u8(m);
        switch (what) {
        case CLC_NOP:
            break;
        case CLC_DISCONNECT:
            drop(c, "left");
            return;
        case CLC_MOVE: {
            uint32_t ack = msg_read_u32(m);
            uint32_t newest = msg_read_u32(m);
            unsigned n = msg_read_u8(m);
            if (n > NET_CMD_REDUNDANCY * 2 || m->badread)
                return;
            ticcmd_t cmds[NET_CMD_REDUNDANCY * 2];
            for (unsigned i = 0; i < n; i++)
                net_read_cmd(m, &cmds[i]);
            if (m->badread)
                return;
            if (ack > c->ack_frame && ack <= c->frame_seq) {
                c->ack_frame = ack;
                const frame_t *f = frame_find(c->ring, ack);
                if (f) {
                    c->world_base = f->world_to;
                    int sample = (int)(net_now() - f->sent_ms);
                    if (sample >= 0 && sample < 2000)
                        c->ping_ms = c->ping_ms ? (c->ping_ms * 7 + sample) / 8 : sample;
                }
            }
            /* The last n moves end with `newest`: those not seen yet are taken. */
            for (unsigned i = 0; i < n; i++) {
                uint32_t seq = newest - (n - 1 - i);
                if (seq > c->last_seq) {
                    if (c->last_seq && seq > c->last_seq + 1)
                        sv->stats.cmds_lost += seq - c->last_seq - 1;
                    c->last_seq = seq;
                    push_cmd(c, &cmds[i]);
                    sv->stats.cmds_in++;
                }
            }
            break;
        }
        case CLC_READY: {
            uint32_t instance = msg_read_uvar(m);
            if (instance == sv->instance && c->state == CS_LOADING) {
                c->state = CS_ACTIVE;
                c->ack_frame = 0;
                c->world_base = 0;
                c->ev_seq = net_ev_newest();
            }
            break;
        }
        case CLC_SAY: {
            char text[NET_SAY_LEN + 1];
            msg_read_string(m, text, sizeof text);
            if (!m->badread && text[0] && may_talk(c))
                sv_say(c->slot, text);
            break;
        }
        case CLC_NAME: {
            char name[PLAYER_NAME_LEN];
            msg_read_string(m, name, sizeof name);
            unsigned color = msg_read_u8(m);
            char shown[PLAYER_NAME_LEN];
            if (!m->badread && clean_text(shown, sizeof shown, name) && may_talk(c)) {
                snprintf(players[c->slot].name, sizeof players[c->slot].name, "%s", shown);
                players[c->slot].color = free_color(c->slot, (int)(color % 16));
                if (players[c->slot].mo)
                    players[c->slot].mo->translation = TR_PLAYER0 + players[c->slot].color;
                roster_changed(c->slot);
            }
            break;
        }
        default:
            m->badread = true; /* garbage: the rest is no use */
            return;
        }
    }
}

static void read_packets(void)
{
    uint8_t buf[NET_MAX_PACKET];
    net_addr_t from;
    int n;
    while ((n = sv->tr->recv(sv->tr, &from, buf, sizeof buf)) > 0) {
        if (net_is_oob(buf, n)) {
            handle_oob(&from, buf, n);
            continue;
        }
        if (n < NET_HEADER_CLIENT)
            continue;
        unsigned qport = (unsigned)(buf[8] | (buf[9] << 8));
        for (int i = 0; i < MAXPLAYERS; i++) {
            client_t *c = &sv->clients[i];
            if (c->state == CS_FREE || c->qport != qport || !net_addr_equal(&c->chan.addr, &from))
                continue;
            netmsg_t payload;
            if (netchan_process(&c->chan, buf, n, &payload))
                parse_client(c, &payload);
            break;
        }
    }
}

/* What a guest does this tic: the next move waiting, or the last repeated without what is done once. */
static void take_cmd(client_t *c, ticcmd_t *out)
{
    if (c->qn == 0) { /* not here yet: the player waits (as a lag does) and does it when it comes */
        memset(out, 0, sizeof *out);
        out->weapon = WP_NONE;
        out->skip = true;
        sv->stats.cmds_repeated++;
        return;
    }
    *out = c->q[c->qhead];
    c->qhead = (c->qhead + 1) % CMDQ;
    c->qn--;
    c->applied_seq = c->last_seq - (uint32_t)c->qn;
    /* Bunched up: the next is played with this one (turning and looking added), to catch up. */
    if (c->qn > CMDQ_COMFY) {
        const ticcmd_t *next = &c->q[c->qhead];
        out->turn += next->turn;
        out->look += next->look;
        out->forward = next->forward;
        out->side = next->side;
        out->use |= next->use;
        out->attack |= next->attack;
        out->center_view |= next->center_view;
        if (next->weapon != WP_NONE)
            out->weapon = next->weapon;
        c->qhead = (c->qhead + 1) % CMDQ;
        c->qn--;
        c->applied_seq = c->last_seq - (uint32_t)c->qn;
        sv->stats.cmds_merged++;
    }
    c->last_cmd = *out;
}

/* --- the world as the guests are told of it --------------------------------------------------------- */

static bool replicated(const mobj_t *mo)
{
    if (mo->player)
        return true;
    if (mo->mapstatic)
        return false;
    const mobjinfo_t *info = mo->info;
    if (p_mobjinfo_index(info) < 0)
        return false;
    if ((info->flags & MF_NODRAW) && !(info->flags & ~MF_NODRAW) && !info->sprite)
        return false; /* a marker */
    if (info->anim && !(mo->flags & (MF_MISSILE | MF_GRENADE)))
        return false; /* an effect, or a hovering light: guests make those themselves */
    return mo->sprite >= 0 && (info->sprite || info->monster || (mo->flags & MF_NODRAW) == 0);
}

static int cmp_fent(const void *a, const void *b)
{
    return (int)((const fent_t *)a)->id - (int)((const fent_t *)b)->id;
}

static void build_world(void)
{
    sv->nworld = 0;
    memset(sv->idused, 0, 65536 / 8);
    for (const mobj_t *mo = mobjs; mo; mo = mo->next)
        if (mo->netid)
            sv->idused[mo->netid >> 3] |= (uint8_t)(1u << (mo->netid & 7));
    for (mobj_t *mo = mobjs; mo; mo = mo->next) {
        if (!replicated(mo))
            continue;
        if (!mo->netid) { /* the next free number */
            unsigned tries = 0;
            do {
                sv->next_id = sv->next_id % 65535 + 1;
            } while ((sv->idused[sv->next_id >> 3] & (1u << (sv->next_id & 7))) && ++tries < 65535);
            if (tries >= 65535)
                continue;
            mo->netid = (uint16_t)sv->next_id;
            sv->idused[mo->netid >> 3] |= (uint8_t)(1u << (mo->netid & 7));
        }
        if (sv->nworld >= sv->worldcap) {
            int cap = sv->worldcap ? sv->worldcap * 2 : 512;
            fent_t *w = realloc(sv->world, (size_t)cap * sizeof *w);
            fixed_t *wx = realloc(sv->wx, (size_t)cap * sizeof *wx);
            fixed_t *wy = realloc(sv->wy, (size_t)cap * sizeof *wy);
            if (w)
                sv->world = w;
            if (wx)
                sv->wx = wx;
            if (wy)
                sv->wy = wy;
            if (!w || !wx || !wy)
                return;
            sv->worldcap = cap;
        }
        fent_t *f = &sv->world[sv->nworld];
        f->id = mo->netid;
        net_ent_from_mobj(&f->e, mo);
        sv->wx[sv->nworld] = mo->x;
        sv->wy[sv->nworld] = mo->y;
        sv->nworld++;
    }
    /* by id: the positions go along (sorted as a copy, then looked up again below) */
}

typedef struct {
    fent_t f;
    fixed_t x, y;
} wsort_t;

static int cmp_wsort(const void *a, const void *b)
{
    return (int)((const wsort_t *)a)->f.id - (int)((const wsort_t *)b)->f.id;
}

/* Sorts the world list by id (with the positions kept alongside). */
static void sort_world(void)
{
    if (sv->nworld < 2)
        return;
    wsort_t *t = malloc((size_t)sv->nworld * sizeof *t);
    if (!t) {
        qsort(sv->world, (size_t)sv->nworld, sizeof *sv->world, cmp_fent);
        return;
    }
    for (int i = 0; i < sv->nworld; i++) {
        t[i].f = sv->world[i];
        t[i].x = sv->wx[i];
        t[i].y = sv->wy[i];
    }
    qsort(t, (size_t)sv->nworld, sizeof *t, cmp_wsort);
    for (int i = 0; i < sv->nworld; i++) {
        sv->world[i] = t[i].f;
        sv->wx[i] = t[i].x;
        sv->wy[i] = t[i].y;
    }
    free(t);
}

static void select_near(client_t *c)
{
    const mobj_t *me = playeringame[c->slot] ? players[c->slot].mo : NULL;
    if (c->curcap < NET_MAX_ENTS) {
        fent_t *p = realloc(c->cur, NET_MAX_ENTS * sizeof *p);
        if (!p) {
            c->ncur = 0;
            return;
        }
        c->cur = p;
        c->curcap = NET_MAX_ENTS;
    }
    c->ncur = 0;
    for (int i = 0; i < sv->nworld && c->ncur < NET_MAX_ENTS; i++) {
        const fent_t *f = &sv->world[i];
        bool near = f->e.player >= 0 || !me;
        int prio = 0;
        if (f->e.player < 0 && me) {
            fixed_t dx = sv->wx[i] - me->x, dy = sv->wy[i] - me->y;
            near = dx > -INTEREST && dx < INTEREST && dy > -INTEREST && dy < INTEREST;
            if (dx < 0)
                dx = -dx;
            if (dy < 0)
                dy = -dy;
            /* sooner: players, then what moves or fights, then the rest; the nearer the sooner */
            prio = 1 + (int)((dx > dy ? dx : dy) >> 20) +
                   ((f->e.flags & (MF_MISSILE | MF_GRENADE | MF_SHOOTABLE)) ? 0 : 40);
        }
        if (near) {
            c->cur[c->ncur] = *f;
            c->cur[c->ncur++].prio = (uint8_t)prio;
        }
    }
}

static void ev_check(const net_event_t *ev, void *user)
{
    client_t *c = user;
    c->ev_count++;
    c->ev_hash = event_hash(c->ev_hash, ev);
}

static void send_frame(client_t *c)
{
    uint8_t buf[NET_MAX_PACKET];
    netmsg_t m;
    int room = c->chan.max_packet - NET_HEADER_SERVER - 2 - c->chan.message.cursize - c->chan.reliable_length - 8;
    if (room > (int)sizeof buf)
        room = (int)sizeof buf;
    msg_init(&m, buf, room);
    c->frame_seq++;
    frame_t *out = &c->ring[c->frame_seq & (NET_FRAMES - 1)];
    frame_t *old = frame_find(c->ring, c->ack_frame);
    if (old == out)
        old = NULL; /* the one it is told against is the one that is overwritten: too old */
    msg_write_u8(&m, SVC_FRAME);
    msg_write_uvar(&m, c->frame_seq);
    msg_write_uvar(&m, old ? c->frame_seq - old->number : 0);
    msg_write_uvar(&m, leveltime);
    msg_write_uvar(&m, c->applied_seq);
    frame_t fresh = { 0 };
    netplayer_t np;
    sv->stats.bytes_header += (unsigned)m.cursize;
    int mark = m.cursize;
    bool has = playeringame[c->slot] && players[c->slot].mo;
    msg_write_u8(&m, has);
    if (has) {
        net_player_from(&np, &players[c->slot]);
        netplayer_t have;
        net_player_write(&m, old && old->has_player ? &old->player : NULL, &np, &have);
        fresh.has_player = true;
        fresh.player = have;
    }
    sv->stats.bytes_player += (unsigned)(m.cursize - mark);
    mark = m.cursize;
    bool world_complete = true;
    int left = m.maxsize - m.cursize - 24; /* (what follows: the entities, at least the count) */
    int world_budget = left / 2 < 360 ? left / 2 : 360;
    fresh.world_to = wt_write(&sv->wt, &m, c->world_base, world_budget > 0 ? world_budget : 0, &world_complete);
    fresh.world_full = world_complete;
    sv->stats.bytes_world += (unsigned)(m.cursize - mark);
    mark = m.cursize;
    {
        const mobj_t *me = playeringame[c->slot] ? players[c->slot].mo : NULL;
        int start = m.cursize;
        net_ev_write(&m, &c->ev_seq, me ? me->x : 0, me ? me->y : 0, me ? INTEREST : 0x7FFFFFFF, c->slot,
                    m.maxsize - m.cursize - 24 < 200 ? (m.maxsize - m.cursize - 24 > 0 ? m.maxsize - m.cursize - 24 : 0) : 200);
        netmsg_t back;
        msg_init_read(&back, m.data + start, m.cursize - start);
        net_ev_read(&back, ev_check, c);
    }
    sv->stats.bytes_events += (unsigned)(m.cursize - mark);
    mark = m.cursize;
    int skipped;
    if (!frame_write_delta(&m, 1, old, c->cur, c->ncur, &fresh, &skipped, c->frame_seq)) {
        frame_free(&fresh);
        return;
    }
    sv->stats.bytes_ents += (unsigned)(m.cursize - mark);
    bool had_player = fresh.has_player;
    netplayer_t keep = fresh.player;
    uint32_t world_to = fresh.world_to;
    bool world_full = fresh.world_full;
    frame_free(out);
    *out = fresh;
    out->has_player = had_player;
    out->player = keep;
    out->world_to = world_to;
    out->world_full = world_full;
    out->number = c->frame_seq;
    out->sent_ms = net_now();
    out->tic = leveltime;
    netchan_transmit(&c->chan, buf, m.cursize);
    c->last_packet = net_now();
    sv->stats.frames_sent++;
    sv->stats.truncated += skipped > 0;
    c->last_skipped = skipped;
    sv->stats.bytes_frames += (unsigned)m.cursize;
    if (!old)
        sv->stats.frames_full++;
    if (m.cursize > sv->stats.max_frame_bytes)
        sv->stats.max_frame_bytes = m.cursize;
}

static void send_keepalive(client_t *c)
{
    uint8_t b = CLC_NOP;
    netchan_transmit(&c->chan, &b, 1);
    c->last_packet = net_now();
}

/* Between levels: the guests are kept (and new ones let in) while the game itself does not run. */
void sv_idle(void)
{
    if (!sv)
        return;
    uint32_t now = net_now();
    read_packets();
    for (int i = 0; i < MAXPLAYERS; i++) {
        client_t *c = &sv->clients[i];
        if (c->state == CS_FREE)
            continue;
        if ((int32_t)(now - c->chan.last_received) > (c->state == CS_LOADING ? LOADING_TIMEOUT_MS : TIMEOUT_MS)) {
            sv->stats.timeouts++;
            drop(c, "timed out");
            continue;
        }
        send_reliable(c);
        if (((int32_t)(now - c->last_packet) >= KEEPALIVE_MS || c->chan.message.cursize > 0) &&
            netchan_can_send(&c->chan))
            send_keepalive(c);
    }
}

#if FJ_SPLITSCREEN
static ticcmd_t local_cmds[SPLIT_MAX];
static unsigned local_given; /* which of them are in, a bit each */

void sv_local_cmd(int slot, const ticcmd_t *cmd)
{
    if (slot > 0 && slot < SPLIT_MAX) {
        local_cmds[slot] = *cmd;
        local_given |= 1u << slot;
    }
}
#endif

void sv_tick(const ticcmd_t *local)
{
    ticcmd_t cmds[MAXPLAYERS];
    memset(cmds, 0, sizeof cmds);
    for (int i = 0; i < MAXPLAYERS; i++)
        cmds[i].weapon = WP_NONE;
    if (!sv) {
        if (local)
            cmds[consoleplayer] = *local;
        p_ticker(cmds);
        return;
    }
    uint32_t now = net_now();
    read_packets();
    for (int i = 0; i < MAXPLAYERS; i++) {
        client_t *c = &sv->clients[i];
        if (c->state == CS_FREE)
            continue;
        if ((int32_t)(now - c->chan.last_received) > (c->state == CS_LOADING ? LOADING_TIMEOUT_MS : TIMEOUT_MS)) {
            sv->stats.timeouts++;
            drop(c, "timed out");
            continue;
        }
        if (c->state == CS_ACTIVE && playeringame[i])
            take_cmd(c, &cmds[i]);
    }
    if (local && playeringame[consoleplayer])
        cmds[consoleplayer] = *local;
#if FJ_SPLITSCREEN
    for (int i = 1; i < SPLIT_MAX; i++)
        if ((local_given & (1u << i)) && playeringame[i])
            cmds[i] = local_cmds[i];
    local_given = 0;
#endif
    /* Each guest's shots are judged against what it was seeing: the round trip, and the frames it shows things behind. */
    for (int i = 0; i < MAXPLAYERS; i++) {
        const client_t *c = &sv->clients[i];
        int lag = 0;
        if (c->state == CS_ACTIVE && i != consoleplayer)
            lag = (c->ping_ms * 35 + 500) / 1000 + sv->info.update_tics;
        players[i].lag_tics = lag > al_max_tics() ? al_max_tics() : lag;
        players[i].ping = c->state == CS_ACTIVE && i != consoleplayer ? c->ping_ms : 0;
    }
    p_ticker(cmds);

    /* What a guest's own player is told on the screen (a pickup, a door) goes to it as an event. */
    static const char *told[MAXPLAYERS];
    static int told_tics[MAXPLAYERS];
    for (int i = 0; i < MAXPLAYERS; i++) {
        const player_t *p = &players[i];
        if (sv->clients[i].state != CS_ACTIVE || i == consoleplayer || !playeringame[i])
            continue;
        if (p->message && p->message_tics > 0 && (p->message != told[i] || p->message_tics > told_tics[i])) {
            text_id id = lang_find_text(p->message);
            if (id != TXT_NONE)
                net_ev_message(i, (int)id, p->message_tics);
        }
        told[i] = p->message_tics > 0 ? p->message : NULL;
        told_tics[i] = p->message_tics;
    }

    bool frame_tic = false;
    for (int i = 0; i < MAXPLAYERS; i++)
        frame_tic |= sv->clients[i].state == CS_ACTIVE;
    if (frame_tic) {
        wt_update(&sv->wt, leveltime);
        build_world();
        sort_world();
    }
    for (int i = 0; i < MAXPLAYERS; i++) {
        client_t *c = &sv->clients[i];
        if (c->state == CS_FREE)
            continue;
        send_reliable(c);
        bool sent = false;
        if (c->state == CS_ACTIVE && (leveltime + (unsigned)i) % (unsigned)sv->info.update_tics == 0 &&
            netchan_can_send(&c->chan)) {
            select_near(c);
            send_frame(c);
            sent = true;
        }
        if (!sent && (int32_t)(now - c->last_packet) >= KEEPALIVE_MS && netchan_can_send(&c->chan))
            send_keepalive(c);
        else if (!sent && c->chan.message.cursize > 0 && netchan_can_send(&c->chan))
            send_keepalive(c); /* something to tell: don't wait */
    }
}
