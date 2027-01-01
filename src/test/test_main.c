#include "../achievements.h"
#include "test/test_main.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gfx.h"
#include "platform.h"
#include "play.h"
#include "render.h"
#include "test/net_test.h"
#include "test/tests.h"
#ifdef FJ_PLAYBOT
#include "test/playbot.h"
#endif

/* What was asked for. -bench [frames] times the drawing; -res N and -detail N set the resolution
   (as in the options, from 0) and detail for it. */
static struct {
    int bench, res, detail;
    bool checkmaps;
    int testlevels, positions, tics; /* -testlevels [places [tics]] */
    bool testlang;
    int testmulti; /* -testmulti [players] */
    bool testnet, testcoop, testdm, testbrowse, testsplit;
    const char *testlink;
    int dm_players, dm_tics;
    const char *testhost, *testguest; /* -testhost PORT [guests [tics [level]]], -testguest HOST:PORT [tics] */
    int host_guests, host_level, host_tics;
    int net_guests, net_loss, net_latency; /* -testnet [guests [loss% [ms]]] */
#ifdef FJ_PLAYBOT
    /* -playbot ROUTES [seed [maxtics]] (tools/playbot_routes.py): a bot plays all the levels. */
    const char *botroutes;
    unsigned botseed;
    int botmax;
#endif
#ifdef FJ_ASM
    bool drawtest; /* -drawtest compares the C loops with the assembly ones and quits */
#endif
} run = {
    .res = -1, .detail = -1, .positions = 40, .tics = 350,
    .dm_players = 16, .dm_tics = 700,
    .host_guests = 1, .host_level = 1, .host_tics = 350,
    .net_guests = 3,
#ifdef FJ_PLAYBOT
    .botseed = 1, .botmax = 35 * 60 * 15,
#endif
};

/* argv[i] as a number, if it is there and starts with a digit. */
static bool number(int argc, char *argv[], int i)
{
    return i < argc && argv[i][0] >= '0' && argv[i][0] <= '9';
}

void test_option(int argc, char *argv[], int i)
{
    const char *next = i + 1 < argc ? argv[i + 1] : NULL;
    if (strcmp(argv[i], "-checkmaps") == 0)
        run.checkmaps = true;
#ifdef FJ_ASM
    else if (strcmp(argv[i], "-drawtest") == 0)
        run.drawtest = true;
#endif
    else if (strcmp(argv[i], "-testlang") == 0)
        run.testlang = true;
    else if (strcmp(argv[i], "-testsplit") == 0)
        run.testsplit = true;
    else if (strcmp(argv[i], "-testcoop") == 0)
        run.testcoop = true;
    else if (strcmp(argv[i], "-testlink") == 0 && next)
        run.testlink = next;
    else if (strcmp(argv[i], "-testbrowse") == 0)
        run.testbrowse = true;
    else if (strcmp(argv[i], "-testdm") == 0) {
        run.testdm = true;
        if (number(argc, argv, i + 1))
            run.dm_players = atoi(next);
        if (number(argc, argv, i + 2))
            run.dm_tics = atoi(argv[i + 2]);
    } else if (strcmp(argv[i], "-testhost") == 0 && next) {
        run.testhost = next;
        if (i + 2 < argc)
            run.host_guests = atoi(argv[i + 2]);
        if (i + 3 < argc)
            run.host_tics = atoi(argv[i + 3]);
        if (i + 4 < argc)
            run.host_level = atoi(argv[i + 4]);
    } else if (strcmp(argv[i], "-testguest") == 0 && next) {
        run.testguest = next;
        if (i + 2 < argc)
            run.host_tics = atoi(argv[i + 2]);
    } else if (strcmp(argv[i], "-testnet") == 0) {
        run.testnet = true;
        if (number(argc, argv, i + 1)) {
            run.net_guests = atoi(next) < MAXPLAYERS ? atoi(next) : MAXPLAYERS - 1;
            if (i + 2 < argc)
                run.net_loss = atoi(argv[i + 2]);
            if (i + 3 < argc)
                run.net_latency = atoi(argv[i + 3]);
        }
    } else if (strcmp(argv[i], "-testmulti") == 0) { /* -testmulti [players [tics]] */
        run.testmulti = next && atoi(next) >= 1 && atoi(next) <= MAXPLAYERS ? atoi(next) : 4;
        if (next && i + 2 < argc && atoi(argv[i + 2]) > 0)
            run.tics = atoi(argv[i + 2]);
    }
#ifdef FJ_PLAYBOT
    else if (strcmp(argv[i], "-playbot") == 0 && next) {
        run.botroutes = next;
        if (i + 2 < argc && atoi(argv[i + 2]) > 0)
            run.botseed = (unsigned)atoi(argv[i + 2]);
        if (i + 3 < argc && atoi(argv[i + 3]) > 0)
            run.botmax = atoi(argv[i + 3]);
    }
#endif
    else if (strcmp(argv[i], "-testlevels") == 0) {
        run.testlevels = 1;
        if (next && atoi(next) > 0)
            run.positions = atoi(next);
        if (next && i + 2 < argc && atoi(argv[i + 2]) > 0)
            run.tics = atoi(argv[i + 2]);
    } else if (strcmp(argv[i], "-bench") == 0)
        run.bench = next && atoi(next) > 0 ? atoi(next) : 140;
    else if (strcmp(argv[i], "-res") == 0 && next)
        run.res = atoi(next);
    else if (strcmp(argv[i], "-detail") == 0 && next)
        run.detail = atoi(next);
}

void test_console_build(void)
{
#ifdef FJ_TEST_DIR
    /* A console's test build (tools/test_hardware.py): no command line. */
    int setenv(const char *, const char *, int); /* not in strict C */
    setenv("FJ_TEST", "1", 1);
    setenv("FJ_SHOTS", FJ_TEST_DIR "shots", 1);
    run.testlevels = 1;
    run.positions = 8;
    run.tics = 1;
    run.detail = 0;
    /* With BENCH.TXT ("FRAMES") beside it the console runs the benchmark instead (tools/test_ps2.py). */
    {
        FILE *bf = fopen(FJ_TEST_DIR "BENCH.TXT", "r");
        int frames = 0;
        if (bf) {
            if (fscanf(bf, "%d", &frames) == 1 && frames > 0) {
                run.bench = frames;
                run.testlevels = 0;
            }
            fclose(bf);
        }
    }
    /* With SPLIT.TXT beside it the console runs the split screen test instead. */
    {
        FILE *sf = fopen(FJ_TEST_DIR "SPLIT.TXT", "r");
        if (sf) {
            run.testsplit = true;
            run.testlevels = 0;
            fclose(sf);
        }
    }
    /* tools/test_net_hh.py: with NETTEST.TXT ("HOST[:PORT] TICS") beside it the
       console joins that test host (as -testguest) instead of playing the levels,
       and stays until the host ends the game. */
    {
        FILE *nf = fopen(FJ_TEST_DIR "NETTEST.TXT", "r");
        static char nethost[64];
        int nettics = 0;
        char netpass[16] = "-"; /* (the game's password; "-": none) */
        if (nf) {
            if (fscanf(nf, "%63s %d %15s", nethost, &nettics, netpass) >= 2 && nettics > 0) {
                if (strcmp(netpass, "-") != 0)
                    setenv("FJ_NET_PASSWORD", netpass, 1);
                run.testguest = nethost;
                run.host_tics = nettics;
                run.testlevels = 0;
                setenv("FJ_GUEST_UNTIL_END", "1", 1);
                setenv("FJ_NET_ANY", "1", 1); /* (a console has no loopback of its own to bind to) */
            }
            fclose(nf);
        }
    }
#endif
}

bool test_wanted(void)
{
    bool wanted = run.bench || run.checkmaps || run.testlevels || run.testlang || run.testmulti || run.testnet ||
                  run.testhost || run.testguest || run.testcoop || run.testdm || run.testbrowse || run.testlink || run.testsplit;
#ifdef FJ_PLAYBOT
    wanted = wanted || run.botroutes;
#endif
#ifdef FJ_ASM
    wanted = wanted || run.drawtest;
#endif
    return wanted;
}

/* A log in the save folder. */
static const char *log_path(const char *name)
{
    static char path[512];
    snprintf(path, sizeof path, "%s%s", plat_save_dir(), name);
    return path;
}

/* The one line a check leaves. */
static int checked(const char *what, const char *bad, const char *good)
{
    FILE *f = fopen(log_path("FJBENCH.TXT"), "a");
    if (f) {
        fprintf(f, "%s: %s\n", what, bad ? bad : good);
        fclose(f);
    }
    return bad ? 1 : 0;
}

int test_run(int skill)
{
    if (!test_wanted())
        return -1; /* the game itself: every start of it comes through here */
    ach_disable(); /* (a test run unlocks nothing) */
    int res = run.res, detail = run.detail;
#ifdef FJ_ASM
    if (run.drawtest)
        return checked("drawtest", r_draw_selftest(), "assembly and C draw the same");
#endif
    if (run.checkmaps)
        return checked("checkmaps", game_check_maps(), "every level loads");
    if (run.testlang)
        return game_test_languages(res, detail, skill, log_path("FJTEST.TXT"));
#ifdef FJ_PLAYBOT
    if (run.botroutes)
        return playbot_run(res, detail, skill, run.botroutes, run.botseed, run.botmax, log_path("FJBOT.TXT"));
#endif
    if (run.testsplit)
        return game_test_split(res, detail, skill, log_path("FJSPLIT.TXT"));
    if (run.testlink)
        return game_test_link(run.testlink, log_path("FJLINK.TXT"));
    if (run.testbrowse)
        return game_test_browse(log_path("FJBROWSE.TXT"));
    if (run.testdm) {
        int players = run.dm_players < 2 ? 2 : run.dm_players > MAXPLAYERS ? MAXPLAYERS : run.dm_players;
        return game_test_dm(res, detail, skill, players, run.dm_tics, log_path("FJDM.TXT"));
    }
    if (run.testcoop)
        return game_test_coop(res, detail, skill, log_path("FJCOOP.TXT"));
    if (run.testhost)
        return game_test_host(res, detail, skill, (unsigned)atoi(run.testhost), run.host_guests, run.host_tics,
                              run.host_level, log_path("FJHOST.TXT"));
    if (run.testguest)
        return game_test_guest(res, detail, skill, run.testguest, run.host_tics, log_path("FJGUEST.TXT"));
    if (run.testnet) {
        const char *path = log_path("FJTEST.TXT");
        int bad = net_test(path);
        if (run.net_guests > 0)
            bad |= game_test_net(res, detail, skill, run.net_guests, run.tics, run.net_loss, run.net_latency, path);
        return bad;
    }
    if (run.testmulti)
        return game_test_multi(res, detail, skill, run.testmulti, run.tics, log_path("FJTEST.TXT"));
    if (run.testlevels)
        return game_test_levels(res, detail, skill, run.positions, run.tics, log_path("FJTEST.TXT"));
    if (run.bench) {
        game_bench(res, detail, skill, run.bench, log_path("FJBENCH.TXT"));
        return 0;
    }
    return -1;
}
