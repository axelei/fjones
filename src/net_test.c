#include "net_test.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "net_chan.h"
#include "net_client.h"
#include "net_server.h"
#include "net_sim.h"
#include "net_world.h"
#include "play.h"

static int failures;
static const char *log_path;

static void say(const char *format, ...)
{
    FILE *f = fopen(log_path, "a");
    if (!f)
        return;
    va_list args;
    va_start(args, format);
    vfprintf(f, format, args);
    va_end(args);
    fclose(f);
}

#define CHECK(cond, ...)                                                                           \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            failures++;                                                                            \
            say("FAIL " __VA_ARGS__);                                                              \
            say("\n");                                                                             \
        }                                                                                          \
    } while (0)

/* --- messages ----------------------------------------------------------------------- */

/* The packet size the simulated network carries: FJ_NET_MTU, to try what a smaller medium (IPX: 546) does. */
static int test_mtu(void)
{
    const char *m = getenv("FJ_NET_MTU");
    return m && atoi(m) > 100 ? atoi(m) : 1400;
}

static void test_messages(void)
{
    uint8_t buf[256];
    netmsg_t m;
    msg_init(&m, buf, sizeof buf);
    msg_write_u8(&m, 200);
    msg_write_s8(&m, -100);
    msg_write_u16(&m, 65535);
    msg_write_s16(&m, -30000);
    msg_write_u32(&m, 0xDEADBEEFu);
    msg_write_s32(&m, -2000000000);
    static const uint32_t uvars[] = { 0, 1, 127, 128, 16383, 16384, 0x7FFFFFFFu, 0xFFFFFFFFu };
    static const int32_t svars[] = { 0, 1, -1, 63, -64, 64, -65, 2147483647, -2147483647 - 1 };
    for (unsigned i = 0; i < sizeof uvars / sizeof *uvars; i++)
        msg_write_uvar(&m, uvars[i]);
    for (unsigned i = 0; i < sizeof svars / sizeof *svars; i++)
        msg_write_svar(&m, svars[i]);
    msg_write_string(&m, "Frankie");
    CHECK(!m.overflowed, "messages: overflow writing");
    netmsg_t r;
    msg_init_read(&r, buf, m.cursize);
    CHECK(msg_read_u8(&r) == 200, "messages: u8");
    CHECK(msg_read_s8(&r) == -100, "messages: s8");
    CHECK(msg_read_u16(&r) == 65535, "messages: u16");
    CHECK(msg_read_s16(&r) == -30000, "messages: s16");
    CHECK(msg_read_u32(&r) == 0xDEADBEEFu, "messages: u32");
    CHECK(msg_read_s32(&r) == -2000000000, "messages: s32");
    for (unsigned i = 0; i < sizeof uvars / sizeof *uvars; i++)
        CHECK(msg_read_uvar(&r) == uvars[i], "messages: uvar %u", i);
    for (unsigned i = 0; i < sizeof svars / sizeof *svars; i++)
        CHECK(msg_read_svar(&r) == svars[i], "messages: svar %u", i);
    char s[16];
    msg_read_string(&r, s, sizeof s);
    CHECK(strcmp(s, "Frankie") == 0 && !r.badread && msg_left(&r) == 0, "messages: string");
    msg_read_u8(&r);
    CHECK(r.badread, "messages: reading past the end is noticed");
    msg_init(&m, buf, 4);
    msg_write_u32(&m, 1);
    msg_write_u8(&m, 1);
    CHECK(m.overflowed && m.cursize == 4, "messages: writing past the end is noticed");
    msg_init_read(&r, "abc", 3);
    msg_read_string(&r, s, sizeof s);
    CHECK(r.badread, "messages: a string without its end is noticed");
    say("messages: done\n");
}

/* --- the channel under a bad line ------------------------------------------------------- */

typedef struct {
    int latency, jitter, loss, dup;
    int rate;
    const char *name;
} line_t_;

/* The server sends numbered reliable messages at random times, and every 20 ms a packet of
   unreliable filler; the client does the same the other way. Every reliable message must
   arrive once, in order, whatever the line does. */
static void test_channel(const line_t_ *line, unsigned seed)
{
    netsim_t *sim = netsim_create(seed);
    netsim_use_clock(sim);
    netsim_set_link(sim, 1, line->latency, line->jitter, line->loss, line->dup);
    net_transport_t *ts = netsim_endpoint(sim, 0, test_mtu());
    net_transport_t *tc = netsim_endpoint(sim, 1, test_mtu());
    net_addr_t server_addr = netsim_addr(0), client_addr = netsim_addr(1);
    netchan_t sv, cl;
    netchan_init(&sv, ts, &client_addr, false, 7);
    netchan_init(&cl, tc, &server_addr, true, 7);
    sv.rate = cl.rate = line->rate;

    unsigned rng = seed * 7919u + 13;
#define RND(n) (rng = rng * 1664525u + 1013904223u, (int)((rng >> 12) % (unsigned)(n)))
    int sent_sv = 0, sent_cl = 0, got_sv = 0, got_cl = 0; /* reliable numbers */
    int unreliable_in = 0, bad_order = 0;
    const int duration = 30000;
    for (int t = 0; t < duration + 3000; t += 5) {
        netsim_advance(sim, 5);
        /* What arrives. */
        uint8_t buf[NET_MAX_PACKET];
        net_addr_t from;
        int n;
        while ((n = ts->recv(ts, &from, buf, sizeof buf)) > 0) {
            netmsg_t pl;
            if (!netchan_process(&sv, buf, n, &pl))
                continue;
            while (msg_left(&pl) > 0 && !pl.badread) {
                unsigned kind = msg_read_u8(&pl);
                if (kind == 1) { /* reliable */
                    int v = (int)msg_read_u32(&pl);
                    if (v != got_sv)
                        bad_order++;
                    got_sv = v + 1;
                } else if (kind == 2) {
                    msg_read_u32(&pl);
                    unreliable_in++;
                } else {
                    break;
                }
            }
        }
        while ((n = tc->recv(tc, &from, buf, sizeof buf)) > 0) {
            netmsg_t pl;
            if (!netchan_process(&cl, buf, n, &pl))
                continue;
            while (msg_left(&pl) > 0 && !pl.badread) {
                unsigned kind = msg_read_u8(&pl);
                if (kind == 1) {
                    int v = (int)msg_read_u32(&pl);
                    if (v != got_cl)
                        bad_order++;
                    got_cl = v + 1;
                } else if (kind == 2) {
                    msg_read_u32(&pl);
                    unreliable_in++;
                } else {
                    break;
                }
            }
        }
        /* New reliable messages now and then (none in the last seconds: what is on its way has
           time to arrive, the packets go on). */
        if (t < duration && RND(40) == 0 && netchan_reliable_space(&sv) >= 5) {
            msg_write_u8(&sv.message, 1);
            msg_write_u32(&sv.message, (uint32_t)sent_sv++);
        }
        if (t < duration && RND(40) == 0 && netchan_reliable_space(&cl) >= 5) {
            msg_write_u8(&cl.message, 1);
            msg_write_u32(&cl.message, (uint32_t)sent_cl++);
        }
        /* A packet each way every 20 ms, if the rate allows. */
        if (t % 20 == 0) {
            uint8_t filler[40];
            netmsg_t f;
            msg_init(&f, filler, sizeof filler);
            for (int k = 0; k < 6; k++) {
                msg_write_u8(&f, 2);
                msg_write_u32(&f, 0);
            }
            if (netchan_can_send(&sv))
                netchan_transmit(&sv, filler, f.cursize);
            if (netchan_can_send(&cl))
                netchan_transmit(&cl, filler, f.cursize);
        }
    }
    /* All of them, once each and in order. */
    CHECK(bad_order == 0, "channel %s: reliable messages out of order or repeated (%d)", line->name, bad_order);
    CHECK(got_sv == sent_cl, "channel %s: client to server: %d of %d reliable messages came", line->name, got_sv, sent_cl);
    CHECK(got_cl == sent_sv, "channel %s: server to client: %d of %d reliable messages came", line->name, got_cl, sent_sv);
    unsigned sent, lost;
    netsim_stats(sim, &sent, &lost);
    say("channel %-10s: %d + %d reliable messages through, %d unreliable packets seen, %u packets sent (%u lost), "
        "server %u bytes out\n",
        line->name, sent_sv, sent_cl, unreliable_in, sent, lost, sv.bytes_out);
    /* The rate: bytes sent are at most what the rate allows over the time (and one packet). */
    CHECK((int64_t)sv.bytes_out + sv.packets_out * 28 <= (int64_t)line->rate * (duration + 3000) / 1000 + 600,
          "channel %s: the server sent %u bytes in %d ms at a rate of %d", line->name, sv.bytes_out,
          duration, line->rate);
    netsim_destroy(sim);
}

int net_test(const char *path)
{
    log_path = path;
    failures = 0;
    say("testnet: start\n");
    test_messages();
    static const line_t_ lines[] = {
        { 0, 0, 0, 0, 100000, "perfect" },
        { 40, 30, 0, 0, 100000, "jittery" },
        { 60, 20, 10, 0, 100000, "10% loss" },
        { 80, 60, 30, 20, 100000, "bad" },
        { 120, 80, 50, 30, 100000, "terrible" },
        { 30, 10, 5, 5, 6000, "slow line" },
    };
    for (unsigned i = 0; i < sizeof lines / sizeof *lines; i++)
        for (unsigned seed = 1; seed <= 3; seed++)
            test_channel(&lines[i], seed + 10 * i);
    say(failures ? "testnet: FAIL (%d)\n" : "testnet: PASS\n", failures);
    return failures ? 1 : 0;
}

/* --- a level with guests ------------------------------------------------------------------------ */

static void script_cmd(ticcmd_t *c, int who, int t)
{
    memset(c, 0, sizeof *c);
    c->weapon = WP_NONE;
    c->forward = who % 2 ? 50 : -30;
    c->side = (t / (30 + 7 * who)) % 2 ? 24 : -24;
    c->turn = (t / (25 + 5 * who)) % 2 ? 250 + 40 * who : -150 - 30 * who;
    c->attack = (t + 3 * who) % 14 < 5;
    c->use = (t + who) % 35 == 0;
    if ((t + 9 * who) % 70 == 0)
        c->weapon = (weapontype_t)((t / 70 + who) % NUMWEAPONS);
}

static const mobj_t *mobj_by_id(unsigned id)
{
    for (const mobj_t *mo = mobjs; mo; mo = mo->next)
        if (mo->netid == id)
            return mo;
    return NULL;
}

/* The frame the host sent last to this guest, as it is in the game: the same things, the same
   way (when everything fitted). Returns the number of differences. */
static int truth_differences(int slot)
{
    const frame_t *f = sv_guest_frame(slot, sv_guest_latest(slot));
    if (!f || sv_guest_skipped(slot))
        return 0;
    int bad = 0;
    if (f->has_player) {
        netplayer_t np;
        net_player_from(&np, &players[slot]);
        bad += !net_player_alike(&np, &f->player);
    }
    for (int i = 0; i < f->count; i++) {
        const mobj_t *mo = mobj_by_id(f->ents[i].id);
        netent_t e;
        if (!mo) {
            bad++;
            continue;
        }
        net_ent_from_mobj(&e, mo);
        bad += !net_ent_alike(&e, &f->ents[i].e);
    }
    return bad;
}

int net_test_level(const char *path, int level, const char *map, int guests, int tics, int loss,
                   int latency, int (*change)(char *map, int size))
{
    log_path = path;
    int start_failures = failures;
    netsim_t *sim = netsim_create((unsigned)level * 31 + (unsigned)guests);
    netsim_use_clock(sim);
    net_transport_t *ts = netsim_endpoint(sim, 0, test_mtu());
    ts->default_rate = 12000; /* what a modem or a poor line carries: bytes a second to each guest */
    sv_info_t info;
    memset(&info, 0, sizeof info);
    info.mode = GAME_COOP;
    info.max_players = guests + 1;
    info.update_tics = 2;
    if (guests + 1 > MAXPLAYERS) {
        netsim_destroy(sim);
        return 0;
    }
    CHECK(sv_start(ts, &info), "level %02d: the host did not start", level);
    sv_level_changed(map);
    worldstate_t init0 = { 0 }, snaps[64] = { { 0 } };
    world_capture(&init0);

    net_client_t *cl[MAXPLAYERS] = { 0 };
    net_addr_t server = netsim_addr(0);
    for (int g = 1; g <= guests; g++) {
        netsim_set_link(sim, g, latency, latency / 4, loss, loss / 4);
        char name[16];
        snprintf(name, sizeof name, "Guest %d", g);
        cl[g] = cl_create(netsim_endpoint(sim, g, test_mtu()), &server, name, g % 6, 1000 + (unsigned)g);
        cl_set_world(cl[g], &init0);
    }
    bool said_ok = false;
    uint32_t checked[MAXPLAYERS] = { 0 };
    int ring_bad = 0, truth_bad = 0, frames_checked = 0, world_bad = 0, world_checked = 0;
    uint32_t world_seen[MAXPLAYERS] = { 0 };
    bool changed = false;
    unsigned active_at[MAXPLAYERS] = { 0 };
    unsigned next_ms = 0;
    for (int t = 0; t < tics; t++) {
        /* a tic is 1000/35 ms: the clock moves in steps to there, the guests listening all the while */
        unsigned until = (unsigned)((t + 1) * 1000 / 35);
        for (int g = 1; g <= guests; g++) {
            cl_poll(cl[g]);
            if (cl[g]->state == CL_LOADING) {
                cl_set_world(cl[g], &init0);
                cl_level_ready(cl[g]);
            }
            if (cl[g]->state == CL_ACTIVE && !active_at[g])
                active_at[g] = (unsigned)t + 1;
            ticcmd_t c;
            script_cmd(&c, g, t);
            cl_send_move(cl[g], &c);
        }
        if (change && t == tics / 2) {
            char map2[32];
            if (change(map2, sizeof map2)) {
                sv_level_changed(map2);
                world_capture(&init0);
                for (int i = 0; i < 64; i++)
                    world_free(&snaps[i]);
                changed = true;
            }
        }
        if (t == tics / 3 && guests >= 1 && cl[1]->state == CL_ACTIVE && players[cl[1]->slot].mo &&
            !players[cl[1]->slot].dead) { /* a guest's player dies: a backpack, a corpse, and later (on its use key) a new start */
            players[cl[1]->slot].invulntics = 0;
            p_damage_mobj(players[cl[1]->slot].mo, NULL, 1000);
        }
        bool all_in = true;
        for (int g = 1; g <= guests; g++)
            all_in &= cl[g]->state == CL_ACTIVE;
        if (t >= tics / 4 && !said_ok && guests >= 1 && all_in) { /* chat: one guest speaks, then the host */
            said_ok = cl_say(cl[1], "hello all");
            sv_say(0, "hi guests");
        }
        ticcmd_t host;
        script_cmd(&host, 0, t);
        sv_tick(&host);
        world_capture(&snaps[leveltime % 64]);
        for (int g = 1; g <= guests; g++) {
            int slot = cl[g]->slot;
            uint32_t latest = sv_guest_latest(slot);
            if (latest && latest != checked[g]) {
                checked[g] = latest;
                truth_bad += truth_differences(slot) > 0;
            }
        }
        for (; next_ms < until; next_ms += 4) {
            netsim_advance(sim, 4);
            for (int g = 1; g <= guests; g++) {
                cl_poll(cl[g]);
                net_client_t *c = cl[g];
                if (c->state == CL_ACTIVE && c->current) {
                    const frame_t *mine = c->current;
                    const frame_t *theirs = sv_guest_frame(c->slot, mine->number);
                    if (theirs && theirs->number == mine->number) {
                        frames_checked++;
                        bool same = theirs->count == mine->count && theirs->has_player == mine->has_player &&
                                    (!mine->has_player || net_player_equal(&mine->player, &theirs->player));
                        for (int k = 0; same && k < mine->count; k++)
                            same = mine->ents[k].id == theirs->ents[k].id &&
                                   net_ent_equal(&mine->ents[k].e, &theirs->ents[k].e);
                        ring_bad += !same;
                        /* Told the whole level of that tic: it must look as the game did then. */
                        if (mine->number != world_seen[g] && theirs->world_to == theirs->tic &&
                            leveltime - theirs->tic < 64) {
                            world_seen[g] = mine->number;
                            world_checked++;
                            world_bad += !world_equal(&c->world, &snaps[theirs->tic % 64]);
                        }
                    }
                }
            }
        }
    }
    /* The last frames still on their way arrive. */
    if (loss == 0)
        for (int k = 0; k < 100; k++) {
            netsim_advance(sim, 4);
            for (int g = 1; g <= guests; g++)
                cl_poll(cl[g]);
        }
    const sv_stats_t *st = sv_stats();
    unsigned ev_total = 0;
    for (int g = 1; g <= guests; g++) {
        uint32_t count, hash;
        sv_guest_events(cl[g]->slot, &count, &hash);
        ev_total += count;
        if (loss == 0) {
            CHECK(count == cl[g]->ev_count && hash == cl[g]->ev_hash,
                  "level %02d: guest %d was told %u events (sum %08x) and took in %u (%08x)", level, g, count,
                  (unsigned)hash, cl[g]->ev_count, (unsigned)cl[g]->ev_hash);
        }
    }
    int active = 0, in_roster = 0;
    for (int g = 1; g <= guests && said_ok; g++) {
        bool from_guest = false, from_host = false;
        int slot;
        char text[NET_SAY_LEN + 1];
        while (cl_take_say(cl[g], &slot, text, sizeof text)) {
            from_host |= slot == 0 && strcmp(text, "HI GUESTS") == 0;
            from_guest |= slot == cl[1]->slot && strcmp(text, "HELLO ALL") == 0;
        }
        CHECK(from_host, "level %02d: guest %d did not get the host's chat line", level, g);
        CHECK(from_guest, "level %02d: guest %d did not get guest 1's chat line", level, g);
    }
    CHECK(!change || changed, "level %02d: the level was not changed", level);
    for (int g = 1; g <= guests; g++) {
        CHECK(!changed || cl[g]->instance == 3, "level %02d: guest %d was not told of the new level", level, g);
        active += cl[g]->state == CL_ACTIVE && active_at[g] > 0;
        CHECK(cl[g]->state == CL_ACTIVE, "level %02d: guest %d did not get in (state %d)", level, g, cl[g]->state);
        CHECK(active_at[g] <= 140 || loss > 0, "level %02d: guest %d took %u tics to get in", level, g, active_at[g]);
        for (int p = 0; p <= guests; p++)
            in_roster += cl[g]->roster[p].present;
        CHECK(playeringame[g] && players[g].mo, "level %02d: guest %d has no player in the game", level, g);
        CHECK(cl[g]->frames_in > 0 || (loss > 0 && (int)active_at[g] > tics - 70), "level %02d: guest %d got no frames (state %d, instance %u, bad %u, active at %u, slot %d)", level, g, cl[g]->state, cl[g]->instance, cl[g]->frames_bad, active_at[g], cl[g]->slot);
        if (loss == 0)
            CHECK(cl[g]->frames_bad == 0, "level %02d: guest %d: %u frames it could not read", level, g, cl[g]->frames_bad);
    }
    CHECK(ring_bad == 0, "level %02d: %d frames differ from what the host thinks the guest has", level, ring_bad);
    CHECK(truth_bad == 0, "level %02d: %d frames differ from the game", level, truth_bad);
    CHECK(world_bad == 0, "level %02d: the level differed from the game in %d of %d complete frames", level, world_bad, world_checked);
    CHECK(in_roster == guests * (guests + 1), "level %02d: rosters hold %d players, not %d", level, in_roster, guests * (guests + 1));
    unsigned slowest = 0;
    for (int g = 1; g <= guests; g++)
        slowest = active_at[g] > slowest ? active_at[g] : slowest;
    double secs = tics / 35.0;
    say("level %02d: %d guests, %d%% loss, %d ms: %u frames (%u full, %u cut), avg %u bytes, max %d, "
        "%.1f kB/s to each guest, all in by tic %u, moves %u in (%u lost, %u merged, %u repeated), %d frames checked, %d level states, %u events; bytes: head %u player %u world %u events %u things %u\n",
        level, guests, loss, latency, st->frames_sent, st->frames_full, st->truncated,
        st->frames_sent ? st->bytes_frames / st->frames_sent : 0, st->max_frame_bytes,
        guests ? st->bytes_frames / secs / guests / 1000.0 : 0.0, slowest, st->cmds_in, st->cmds_lost,
        st->cmds_merged, st->cmds_repeated, frames_checked, world_checked, ev_total, st->bytes_header, st->bytes_player, st->bytes_world, st->bytes_events, st->bytes_ents);

    for (int g = 1; g <= guests; g++)
        cl_disconnect(cl[g]);
    for (int t = 0; t < 4; t++) {
        netsim_advance(sim, 30);
        sv_tick(NULL);
    }
    for (int g = 1; g <= guests; g++) {
        if (loss == 0)
            CHECK(!playeringame[g], "level %02d: guest %d is still in the game after leaving", level, g);
        cl_destroy(cl[g]);
    }
    sv_stop();
    for (int g = 1; g <= guests; g++)
        p_leave_player(g);
    netsim_destroy(sim);
    world_free(&init0);
    for (int i = 0; i < 64; i++)
        world_free(&snaps[i]);
    return failures > start_failures;
}
