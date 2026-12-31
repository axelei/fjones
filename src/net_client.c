#include "mods.h"
#include "net_client.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RETRY_MS 250
#define CONNECT_TIMEOUT_MS 30000 /* (a host loading a level on a slow PC does not answer for a while) */
#define HOST_TIMEOUT_MS 20000    /* nothing from the host in a game (the host drops a silent guest after 15 s) */

/* How long the tests wait (FJ_NET_TIMEOUT, in ms: both of the above). */
static int timeout_ms(int ordinary)
{
    const char *e = getenv("FJ_NET_TIMEOUT");
    return e && atoi(e) > 0 ? atoi(e) : ordinary;
}

net_client_t *cl_create(net_transport_t *tr, const net_addr_t *server, const char *name, int color,
                        unsigned qport)
{
    net_client_t *c = calloc(1, sizeof *c);
    if (!c)
        return NULL;
    c->tr = tr;
    c->server = *server;
    c->qport = qport;
    snprintf(c->name, sizeof c->name, "%s", name);
    c->color = color;
    c->state = CL_CHALLENGING;
    c->last_try = net_now() - RETRY_MS;
    c->began = net_now();
    return c;
}

void cl_destroy(net_client_t *c)
{
    if (!c)
        return;
    for (int i = 0; i < NET_FRAMES; i++)
        frame_free(&c->ring[i]);
    world_free(&c->world_init);
    world_free(&c->world);
    free(c->files);
    free(c);
}

static net_files_t files_hook;

void cl_set_files_hook(net_files_t hook)
{
    files_hook = hook;
}

static void give_up(net_client_t *c, const char *why)
{
    snprintf(c->reject, sizeof c->reject, "%s", why);
    c->state = CL_DISCONNECTED;
}

/* The host's maps and rules without asking for them: none to get, or kept from before. */
static bool have_files(uint32_t hash)
{
    if (!hash)
        return files_hook((const uint8_t *)"", 0, 0);
    uint32_t size;
    uint8_t *data = mods_cache_load(hash, &size);
    const bool ok = data && files_hook(data, size, hash);
    free(data);
    return ok;
}

static void oob(net_client_t *c, const netmsg_t *m)
{
    net_send_oob(c->tr, &c->server, m->data, m->cursize);
}

static void connect_tick(net_client_t *c)
{
    uint32_t now = net_now();
    if ((int32_t)(now - c->last_try) < RETRY_MS)
        return;
    c->last_try = now;
    uint8_t b[96];
    netmsg_t m;
    msg_init(&m, b, sizeof b);
    if (c->state == CL_CHALLENGING) {
        msg_write_u8(&m, OOB_GETCHALLENGE);
        net_write_version(&m);
    } else if (c->state == CL_CONNECTING) {
        msg_write_u8(&m, OOB_CONNECT);
        net_write_version(&m);
        msg_write_u32(&m, c->challenge);
        msg_write_u16(&m, c->qport);
        msg_write_string(&m, c->name);
        msg_write_u8(&m, (unsigned)c->color);
        msg_write_string(&m, c->password);
    } else if (c->state == CL_FETCHING) {
        msg_write_u8(&m, OOB_GETFILES);
        net_write_version(&m);
        msg_write_u32(&m, c->challenge);
        msg_write_string(&m, c->password);
        msg_write_u32(&m, c->files_got);
        c->files_pieces = 0;
    } else {
        return;
    }
    oob(c, &m);
}

static void parse_oob(net_client_t *c, const uint8_t *data, int len)
{
    netmsg_t r;
    msg_init_read(&r, data + 4, len - 4);
    unsigned what = msg_read_u8(&r);
    if (what == OOB_CHALLENGE && c->state == CL_CHALLENGING) {
        c->challenge = msg_read_u32(&r);
        c->host_mods = msg_read_u32(&r);
        if (r.badread)
            return;
        c->last_try = net_now() - RETRY_MS;
        if (c->host_mods == mods_hash()) {
            c->state = CL_CONNECTING;
        } else if (!c->fetched && files_hook && have_files(c->host_mods)) {
            c->fetched = true; /* (and asks again) */
        } else if (!c->fetched && files_hook) {
            c->state = CL_FETCHING;
            c->files_got = c->files_size = 0;
        } else {
            give_up(c, "other maps or rules (mods)");
        }
    } else if (what == OOB_FILES && c->state == CL_FETCHING) {
        uint32_t size = msg_read_u32(&r), offset = msg_read_u32(&r);
        unsigned n = msg_read_u16(&r);
        if (r.badread || n > NET_FILE_PIECE || (int)n > msg_left(&r))
            return;
        if (size > MODS_BUNDLE_MAX || (c->files && size != c->files_size)) {
            give_up(c, "the host's mods are too big");
            return;
        }
        if (offset != c->files_got || n > size - offset || (!n && size))
            return; /* (one lost before it, or said twice) */
        if (!c->files) {
            c->files = malloc((size_t)size + 1);
            c->files_size = size;
            if (!c->files) {
                give_up(c, "the host's mods are too big");
                return;
            }
        }
        msg_read_bytes(&r, c->files + offset, (int)n);
        c->files_got += n;
        c->began = net_now(); /* (it is coming: the time to give up starts again) */
        if (++c->files_pieces == NET_FILE_WINDOW)
            c->last_try = net_now() - RETRY_MS; /* (all of that request is in: the next) */
        if (c->files_got == c->files_size) {
            const bool ok = files_hook(c->files, c->files_size, c->host_mods);
            if (ok && c->host_mods)
                mods_cache_save(c->host_mods, c->files, c->files_size);
            free(c->files);
            c->files = NULL;
            c->fetched = true;
            if (!ok) {
                give_up(c, "can't use the host's maps");
                return;
            }
            c->state = CL_CHALLENGING; /* (again, now with what the host has) */
            c->last_try = net_now() - RETRY_MS;
        }
    } else if (what == OOB_ACCEPT && c->state == CL_CONNECTING) {
        int slot = (int)msg_read_u8(&r);
        if (r.badread || slot >= MAXPLAYERS)
            return; /* (a damaged packet: the host says it again) */
        c->slot = slot;
        netchan_init(&c->chan, c->tr, &c->server, true, c->qport);
        c->state = CL_CONNECTED;
    } else if (what == OOB_REJECT && c->state != CL_ACTIVE) {
        msg_read_string(&r, c->reject, sizeof c->reject);
        c->state = CL_DISCONNECTED;
    }
}

static void got_event(const net_event_t *ev, void *user)
{
    net_client_t *c = user;
    c->ev_count++;
    c->ev_hash = event_hash(c->ev_hash, ev);
    if (c->on_event)
        c->on_event(ev, c->on_event_user);
}

static void parse_frame(net_client_t *c, netmsg_t *m)
{
    uint32_t number = msg_read_uvar(m);
    uint32_t back = msg_read_uvar(m);
    uint32_t tic = msg_read_uvar(m);
    uint32_t applied = msg_read_uvar(m);
    if (m->badread)
        return;
    const frame_t *old = NULL;
    if (back) {
        old = frame_find(c->ring, number - back);
        if (!old) { /* told against one it no longer has: the next will be from nothing */
            c->frames_bad++;
            c->frame_no = c->frame_no; /* (the old ack stays: the host sends again) */
            m->badread = true;
            return;
        }
    }
    frame_t *slot = &c->ring[number & (NET_FRAMES - 1)];
    frame_t fresh = { 0 };
    bool has = msg_read_u8(m) != 0;
    netplayer_t np;
    if (has) {
        memset(&np, 0, sizeof np);
        if (old && old->has_player)
            np = old->player;
        net_player_read(m, &np);
    }
    if (m->badread) {
        c->frames_bad++;
        return;
    }
    if (c->world.sec && !world_read(m, &c->world, &c->world_init)) {
        c->frames_bad++;
        m->badread = true;
        return;
    }
    if (!net_ev_read(m, got_event, c)) {
        c->frames_bad++;
        m->badread = true;
        return;
    }
    if (!frame_read_delta(m, old, &fresh)) {
        frame_free(&fresh);
        c->frames_bad++;
        m->badread = true;
        return;
    }
    if (old == slot) { /* cannot happen (the host does not do that) */
        frame_free(&fresh);
        return;
    }
    frame_free(slot);
    *slot = fresh;
    slot->has_player = has;
    if (has)
        slot->player = np;
    slot->number = number;
    slot->tic = tic;
    c->frame_no = number;
    c->current = slot;
    c->tic = tic;
    c->cmd_applied = applied;
    c->frames_in++;
}

static void parse_server(net_client_t *c, netmsg_t *m)
{
    while (msg_left(m) > 0 && !m->badread) {
        unsigned what = msg_read_u8(m);
        switch (what) {
        case SVC_NOP:
            break;
        case SVC_DISCONNECT:
            msg_read_string(m, c->reject, sizeof c->reject);
            c->state = CL_DISCONNECTED;
            return;
        case SVC_SERVERINFO:
        {
            sv_info_t info;
            net_read_info(m, &info);
            /* (what no game has, from a damaged packet, is not taken: the slot is an index of the players) */
            if (m->badread || info.slot < 0 || info.slot >= MAXPLAYERS || info.max_players < 1 ||
                info.max_players > MAXPLAYERS || info.skill >= NUM_SKILLS || info.mode > GAME_DEATHMATCH)
                return;
            c->info = info;
            c->slot = info.slot;
            break;
        }
        case SVC_LEVEL: {
            char map[24];
            msg_read_string(m, map, sizeof map);
            uint32_t instance = msg_read_uvar(m);
            if (m->badread)
                return;
            if (instance != c->instance) {
                snprintf(c->map, sizeof c->map, "%s", map);
                c->instance = instance;
                c->level_pending = true;
                c->screen = 0;
                c->state = CL_LOADING;
                world_free(&c->world_init); /* the new level's start is taken when it is loaded */
                world_free(&c->world);
                c->current = NULL;
                c->frame_no = 0;
                for (int i = 0; i < NET_FRAMES; i++)
                    c->ring[i].number = 0;
            }
            break;
        }
        case SVC_PLAYER: {
            unsigned i = msg_read_u8(m);
            unsigned present = msg_read_u8(m);
            char name[PLAYER_NAME_LEN];
            msg_read_string(m, name, sizeof name);
            unsigned color = msg_read_u8(m);
            if (m->badread || i >= MAXPLAYERS)
                return;
            c->roster[i].id = (int)i;
            c->roster[i].present = present != 0;
            c->roster[i].bot = present == 2;
            snprintf(c->roster[i].name, sizeof c->roster[i].name, "%s", name);
            c->roster[i].color = (int)color;
            break;
        }
        case SVC_PRINT: {
            unsigned slot = msg_read_u8(m);
            char text[NET_SAY_LEN + 1];
            msg_read_string(m, text, sizeof text);
            if (m->badread)
                return;
            if (c->num_says == 8) { /* the oldest goes */
                memmove(c->says, c->says + 1, 7 * sizeof c->says[0]);
                c->num_says--;
            }
            c->says[c->num_says].slot = (int)slot;
            snprintf(c->says[c->num_says].text, sizeof c->says[0].text, "%s", text);
            c->num_says++;
            break;
        }
        case SVC_SCREEN: {
            unsigned screen = msg_read_u8(m), level = msg_read_u8(m), kills = msg_read_u8(m), treasure = msg_read_u8(m),
                     secrets = msg_read_u8(m);
            if (m->badread || screen < 2 || screen > 4 || level < 1 || level > 32)
                return;
            c->screen = (int)screen;
            c->screen_level = (int)level;
            c->screen_kills = (int)kills;
            c->screen_treasure = (int)treasure;
            c->screen_secrets = (int)secrets;
            break;
        }
        case SVC_FRAME:
            if (c->state == CL_ACTIVE)
                parse_frame(c, m);
            else
                m->badread = true; /* not wanted yet: the rest of the packet goes too */
            break;
        default:
            m->badread = true;
            return;
        }
    }
}

void cl_poll(net_client_t *c)
{
    if (c->state == CL_DISCONNECTED)
        return;
    uint8_t buf[NET_MAX_PACKET];
    net_addr_t from;
    int n;
    while ((n = c->tr->recv(c->tr, &from, buf, sizeof buf)) > 0) {
        if (!net_addr_equal(&from, &c->server))
            continue;
        if (net_is_oob(buf, n)) {
            parse_oob(c, buf, n);
            continue;
        }
        if (c->state < CL_CONNECTED)
            continue;
        netmsg_t payload;
        if (netchan_process(&c->chan, buf, n, &payload))
            parse_server(c, &payload);
    }
    uint32_t now = net_now();
    if (c->state == CL_DISCONNECTED)
        return; /* (it has ended already, for a reason it has given) */
    if (c->state < CL_CONNECTED) {
        if ((int32_t)(now - c->began) > timeout_ms(CONNECT_TIMEOUT_MS)) {
            snprintf(c->reject, sizeof c->reject, "No answer from the host");
            c->state = CL_DISCONNECTED;
            return;
        }
    } else if ((int32_t)(now - c->chan.last_received) > timeout_ms(HOST_TIMEOUT_MS)) { /* (after the packets that waited were taken) */
        snprintf(c->reject, sizeof c->reject, "Lost contact with the host");
        c->state = CL_DISCONNECTED;
        return;
    }
    connect_tick(c);
}

bool cl_set_world(net_client_t *c, const worldstate_t *init)
{
    world_free(&c->world_init);
    world_free(&c->world);
    if (!init) {
        return world_capture(&c->world_init) && world_capture(&c->world);
    }
    if (!world_alloc(&c->world_init, init->nsec, init->nline) || !world_alloc(&c->world, init->nsec, init->nline))
        return false;
    for (worldstate_t *w = &c->world_init; ; w = &c->world) {
        memcpy(w->sec, init->sec, (size_t)init->nsec * sizeof *w->sec);
        memcpy(w->line, init->line, (size_t)init->nline * sizeof *w->line);
        if (w == &c->world)
            break;
    }
    return true;
}

void cl_level_ready(net_client_t *c)
{
    if (c->state != CL_LOADING)
        return;
    if (!c->world.sec)
        cl_set_world(c, NULL);
    msg_write_u8(&c->chan.message, CLC_READY);
    msg_write_uvar(&c->chan.message, c->instance);
    c->level_pending = false;
    c->state = CL_ACTIVE;
}

bool cl_say(net_client_t *c, const char *text)
{
    if (c->state < CL_CONNECTED || c->num_out == 4)
        return false;
    snprintf(c->say_out[c->num_out++], sizeof c->say_out[0], "%s", text);
    return true;
}

bool cl_take_say(net_client_t *c, int *slot, char *text, size_t size)
{
    if (c->num_says == 0)
        return false;
    *slot = c->says[0].slot;
    snprintf(text, size, "%s", c->says[0].text);
    memmove(c->says, c->says + 1, (size_t)(--c->num_says) * sizeof c->says[0]);
    return true;
}

void cl_send_move(net_client_t *c, const ticcmd_t *cmd)
{
    while (c->num_out > 0 && netchan_reliable_space(&c->chan) >= (int)strlen(c->say_out[0]) + 4) {
        msg_write_u8(&c->chan.message, CLC_SAY);
        msg_write_string(&c->chan.message, c->say_out[0]);
        memmove(c->say_out, c->say_out + 1, (size_t)(--c->num_out) * sizeof c->say_out[0]);
    }
    if (c->state < CL_CONNECTED)
        return;
    c->cmd_seq++;
    c->cmds[c->cmd_seq & 63] = *cmd;
    uint8_t buf[128];
    netmsg_t m;
    msg_init(&m, buf, sizeof buf);
    unsigned n = c->cmd_seq < NET_CMD_REDUNDANCY ? c->cmd_seq : NET_CMD_REDUNDANCY;
    msg_write_u8(&m, CLC_MOVE);
    msg_write_u32(&m, c->state == CL_ACTIVE ? c->frame_no : 0);
    msg_write_u32(&m, c->cmd_seq);
    msg_write_u8(&m, n);
    for (unsigned i = 0; i < n; i++)
        net_write_cmd(&m, &c->cmds[(c->cmd_seq - (n - 1 - i)) & 63]);
    netchan_transmit(&c->chan, buf, m.cursize);
}

void cl_disconnect(net_client_t *c)
{
    if (c->state >= CL_CONNECTED) {
        uint8_t b = CLC_DISCONNECT;
        for (int i = 0; i < 3; i++)
            netchan_transmit(&c->chan, &b, 1);
    }
    c->state = CL_DISCONNECTED;
}
