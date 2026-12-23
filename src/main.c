#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bots.h"
#include "crash.h"
#include "game.h"
#include "gfx.h"
#include "lang.h"
#include "menu.h"
#include "music.h"
#include "net_test.h"
#include "pak.h"
#include "platform.h"
#include "play.h"
#ifdef FJ_PLAYBOT
#include "playbot.h"
#endif
#include "render.h"

#ifdef FJ_PLATFORM_SDL3
/* Lets SDL provide the real entry point where needed (WinMain on Windows). */
#include <SDL3/SDL_main.h>
#endif
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

/* Never simulate more than this many ticks per frame after a stall. */
#define MAX_CATCH_UP_TICKS 10

/* One turn of the main loop; false when the game is to end. */
static bool run_frame(void)
{
    /* Fixed timestep: `acc` counts elapsed time in 1/(1000*GAME_TICK_HZ) s
       units so ticks stay exact without floating point. */
    static bool started;
    static uint32_t prev, acc;
    static uint32_t next_us; /* with a frame cap, when the next frame is due */
    static bool running = true;
    if (!started) {
        started = true;
        prev = plat_ticks_ms();
        next_us = prev * 1000u;
    }
    if (!running || plat_quit_requested())
        return false;

#ifndef __EMSCRIPTEN__ /* a browser paces the frames itself */
    if (settings.fps_cap > 0) {
        uint32_t step = 1000000u / (uint32_t)settings.fps_cap;
        while ((int32_t)(next_us - plat_ticks_ms() * 1000u) > 0)
            plat_sleep_ms(1);
        /* Keep the rhythm, unless it has fallen well behind. */
        uint32_t now_us = plat_ticks_ms() * 1000u;
        next_us = (int32_t)(now_us - next_us) < (int32_t)step ? next_us + step : now_us + step;
    }
#endif
    plat_poll();

    uint32_t now = plat_ticks_ms();
    acc += (now - prev) * GAME_TICK_HZ;
    prev = now;
    if (acc > MAX_CATCH_UP_TICKS * 1000)
        acc = MAX_CATCH_UP_TICKS * 1000;

    while (running && acc >= 1000) {
        running = game_update();
        acc -= 1000;
    }

    game_draw();
    plat_present(gfx_framebuffer, gfx_width, gfx_height);
    return true;
}

/* Everything after the last frame; main's result. */
static int finish(void)
{
    plat_shutdown();
    const char *err = game_error();
    if (err) {
        plat_error(err);
    } else {
        char credits[96];
        snprintf(credits, sizeof credits, T(TXT_TITLE_VERSION), FJ_VERSION);
#ifdef FJ_BEST_EFFORT
        size_t n = strlen(credits);
        snprintf(credits + n, sizeof credits - n, " (386)");
        plat_goodbye(T(TXT_TITLE_386), credits);
#else
        plat_goodbye(T(TXT_BYE_THANKS), credits);
#endif
    }
    game_shutdown();
    pak_close();
    return err ? 1 : 0;
}

#ifdef __EMSCRIPTEN__
static void web_frame(void)
{
    if (!run_frame()) {
        emscripten_cancel_main_loop();
        finish();
    }
}
#endif

#ifdef _WIN32
void dinput_win_probe(void); /* platform/dinput_win.c */
#endif

#ifdef __DJGPP__
void plat_stack_paint(void);
#endif
int main(int argc, char *argv[])
{
#ifdef __DJGPP__
    plat_stack_paint();
#endif
#ifdef _WIN32
    /* The child that asks DirectInput if it hangs (see platform/dinput_win.c): nothing else. */
    if (argc > 1 && strcmp(argv[1], "-dinputprobe") == 0) {
        dinput_win_probe();
        return 0;
    }
#endif
    /* -lang CODE picks the language; otherwise the system's is used. */
    const char *lang = NULL;
    /* Developer options: -bench [frames] times the drawing; -res N and
       -detail N set the resolution (as in the options, from 0) and detail
       for it; -skill N the difficulty (0 easy, 1 normal, 2 hard). */
    int bench = 0, res = -1, detail = -1, skill = 1;
    bool checkmaps = false;
    int testlevels = 0, positions = 40, tics = 350; /* -testlevels [places [tics]] */
    bool testlang = false;
    int testmulti = 0; /* -testmulti [players] */
    bool testnet = false;
    bool testcoop = false, testdm = false, testbrowse = false;
    const char *testlink = NULL;
    int dm_players = 16, dm_tics = 700;
    const char *testhost = NULL, *testguest = NULL; /* -testhost PORT [guests [tics [level]]], -testguest HOST:PORT [tics] */
    const char *host_port = NULL, *connect_to = NULL; /* -host [port], -connect host[:port] */
    int host_bots = 0;
    int host_dmmap = 0, host_players = 0; /* -dmmap N, -players N */
    int host_dm = 0, host_time = 0, host_frags = 0, host_ff = 0; /* -deathmatch [minutes [frags]], -friendlyfire */
    int host_respawn = 0, host_respawn_secs = 5; /* -respawn key|delay [secs]|level */
    int host_guests = 1, host_level = 1, host_tics = 350;
    int net_guests = 3, net_loss = 0, net_latency = 0; /* -testnet [guests [loss% [ms]]] */
#ifdef FJ_PLAYBOT
    /* -playbot ROUTES [seed [maxtics]] (tools/playbot_routes.py): a bot plays all the levels. */
    const char *botroutes = NULL;
    unsigned botseed = 1;
    int botmax = 35 * 60 * 15;
#endif
#ifdef FJ_ASM
    /* -noasm draws with the C loops; -drawtest compares them with the
       assembly ones and quits. */
    bool drawtest = false;
#endif
    for (int i = 1; i < argc; i++) {
        const char *next = i + 1 < argc ? argv[i + 1] : NULL;
        if (strcmp(argv[i], "-gpu") == 0)
            plat_request_gpu(3);
        else if (strcmp(argv[i], "-gpusmooth") == 0)
            plat_request_gpu(3);
        else if (strcmp(argv[i], "-gpuapi") == 0 && next) { /* vulkan, d3d12 (direct3d12) or metal; also asks for the hardware renderer */
            plat_request_gpu_api(strcmp(next, "d3d12") == 0 ? "direct3d12" : next);
            plat_request_gpu(3);
            i++;
        }
        else if (strcmp(argv[i], "-com") == 0 && next) /* DOS: play over a cable on COM1..4 (0: IPX) */
            settings.net_com = atoi(next) >= 0 && atoi(next) <= 4 ? atoi(next) : 0;
        else if (strcmp(argv[i], "-baud") == 0 && next) /* DOS cable: the speed, the same on both PCs (0: the best the port has) */
            settings.net_baud = atoi(next) >= 1200 && atoi(next) <= 115200 ? atoi(next) : 0;
        else if ((strcmp(argv[i], "-lang") == 0 || strcmp(argv[i], "--lang") == 0) && next)
            lang = next;
        else if (strcmp(argv[i], "-checkmaps") == 0)
            checkmaps = true;
#ifdef FJ_PLATFORM_DOS
        else if (strcmp(argv[i], "-nodetect") == 0)
            plat_detect_mode(1);
        else if (strcmp(argv[i], "-detect") == 0)
            plat_detect_mode(2);
#endif
#ifdef FJ_ASM
        else if (strcmp(argv[i], "-noasm") == 0)
            r_set_asm(false);
        else if (strcmp(argv[i], "-drawtest") == 0)
            drawtest = true;
#endif
        else if (strcmp(argv[i], "-testlang") == 0)
            testlang = true;
        else if (strcmp(argv[i], "-testcoop") == 0)
            testcoop = true;
        else if (strcmp(argv[i], "-testlink") == 0 && next)
            testlink = next;
        else if (strcmp(argv[i], "-testbrowse") == 0)
            testbrowse = true;
        else if (strcmp(argv[i], "-testdm") == 0) {
            testdm = true;
            if (next && next[0] >= '0' && next[0] <= '9')
                dm_players = atoi(next);
            if (i + 2 < argc && argv[i + 2][0] >= '0' && argv[i + 2][0] <= '9')
                dm_tics = atoi(argv[i + 2]);
        }
        else if (strcmp(argv[i], "-host") == 0)
            host_port = next && next[0] >= '0' && next[0] <= '9' ? next : "24700";
        else if (strcmp(argv[i], "-deathmatch") == 0) {
            host_dm = 1;
            if (next && next[0] >= '0' && next[0] <= '9')
                host_time = atoi(next);
            if (i + 2 < argc && argv[i + 2][0] >= '0' && argv[i + 2][0] <= '9')
                host_frags = atoi(argv[i + 2]);
        } else if (strcmp(argv[i], "-dmmap") == 0 && next)
            host_dmmap = atoi(next);
        else if (strcmp(argv[i], "-players") == 0 && next)
            host_players = atoi(next);
        else if (strcmp(argv[i], "-bots") == 0 && next) /* co-op: that many computer companions */
            host_bots = atoi(next);
        else if (strcmp(argv[i], "-friendlyfire") == 0)
            host_ff = 1;
        else if (strcmp(argv[i], "-respawn") == 0 && next) {
            host_respawn = strcmp(next, "level") == 0 ? 2 : strcmp(next, "delay") == 0 ? 1 : 0;
            if (i + 2 < argc && argv[i + 2][0] >= '0' && argv[i + 2][0] <= '9')
                host_respawn_secs = atoi(argv[i + 2]);
        } else if (strcmp(argv[i], "-connect") == 0 && next)
            connect_to = next;
        else if (strcmp(argv[i], "-testhost") == 0 && next) {
            testhost = next;
            if (i + 2 < argc)
                host_guests = atoi(argv[i + 2]);
            if (i + 3 < argc)
                host_tics = atoi(argv[i + 3]);
            if (i + 4 < argc)
                host_level = atoi(argv[i + 4]);
        } else if (strcmp(argv[i], "-testguest") == 0 && next) {
            testguest = next;
            if (i + 2 < argc)
                host_tics = atoi(argv[i + 2]);
        } else if (strcmp(argv[i], "-testnet") == 0) {
            testnet = true;
            if (next && atoi(next) >= 0 && next[0] >= '0' && next[0] <= '9') {
                net_guests = atoi(next) < MAXPLAYERS ? atoi(next) : MAXPLAYERS - 1;
                if (i + 2 < argc)
                    net_loss = atoi(argv[i + 2]);
                if (i + 3 < argc)
                    net_latency = atoi(argv[i + 3]);
            }
        }
        else if (strcmp(argv[i], "-testmulti") == 0) { /* -testmulti [players [tics]] */
            testmulti = next && atoi(next) >= 1 && atoi(next) <= MAXPLAYERS ? atoi(next) : 4;
            if (next && i + 2 < argc && atoi(argv[i + 2]) > 0)
                tics = atoi(argv[i + 2]);
        }
#ifdef FJ_PLAYBOT
        else if (strcmp(argv[i], "-playbot") == 0 && next) {
            botroutes = next;
            if (i + 2 < argc && atoi(argv[i + 2]) > 0)
                botseed = (unsigned)atoi(argv[i + 2]);
            if (i + 3 < argc && atoi(argv[i + 3]) > 0)
                botmax = atoi(argv[i + 3]);
        }
#endif
        else if (strcmp(argv[i], "-testlevels") == 0) {
            testlevels = 1;
            if (next && atoi(next) > 0)
                positions = atoi(next);
            if (next && i + 2 < argc && atoi(argv[i + 2]) > 0)
                tics = atoi(argv[i + 2]);
        } else if (strcmp(argv[i], "-bench") == 0)
            bench = next && atoi(next) > 0 ? atoi(next) : 140;
        else if (strcmp(argv[i], "-res") == 0 && next)
            res = atoi(next);
        else if (strcmp(argv[i], "-detail") == 0 && next)
            detail = atoi(next);
        else if (strcmp(argv[i], "-skill") == 0 && next)
            skill = atoi(next);
    }

#ifdef FJ_TEST_DIR
    /* A console's test build (tools/test_hardware.py): no command line. */
    int setenv(const char *, const char *, int); /* not in strict C */
    setenv("FJ_TEST", "1", 1);
    setenv("FJ_SHOTS", FJ_TEST_DIR "shots", 1);
    testlevels = 1;
    positions = 8;
    tics = 1;
    detail = 0;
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
                testguest = nethost;
                host_tics = nettics;
                testlevels = 0;
                setenv("FJ_GUEST_UNTIL_END", "1", 1);
                setenv("FJ_NET_ANY", "1", 1); /* (a console has no loopback of its own to bind to) */
            }
            fclose(nf);
        }
    }
#endif

    /* The data file is opened before the screen, so a missing one is
       reported in text mode / a plain message box; the rest loads with the
       screen up, showing the loading diskette, and on an error the screen
       is closed again before reporting it. */
    char pak_path[512];
    snprintf(pak_path, sizeof pak_path, "%sDATA.PAK", plat_base_dir());
    if (!pak_open(pak_path)) {
        plat_error(pak_error());
        return 1;
    }

    if (!plat_init("Frankie Jones 3D")) {
        pak_close();
        return 1;
    }
#ifdef FJ_CRASH_REPORT
    crash_install(game_describe);
#endif
    plat_save_sync(); /* the system's save data, where there is such a thing */

    const char *err = game_init(lang);
    if (err) {
        plat_shutdown();
        plat_error(err);
        pak_close();
        return 1;
    }

    bots_configure(host_bots, BOT_NORMAL);
    if (host_port && !game_net_host((unsigned)atoi(host_port), host_players, skill >= 0 ? skill : 1, host_respawn, host_respawn_secs, host_dm,
                      host_time, host_frags, host_ff, host_dmmap))
        fprintf(stderr, "Cannot host a game on port %s\n", host_port);
    else if (connect_to && !game_net_join(connect_to))
        fprintf(stderr, "Cannot connect to %s\n", connect_to);

#ifdef FJ_PLATFORM_SDL3
    /* The developer runs play their music with TinySoundFont, never the
       system's MIDI synth: it goes through SDL's audio, so a test that sets
       SDL_AUDIO_DRIVER=dummy is silent. Not saved to the settings. */
    bool developer_run = bench || checkmaps || testlevels || testlang || testmulti || testnet || testhost || testguest || testcoop || testdm || testbrowse || testlink ||
                         getenv("FJ_NET_QUIT") != NULL;
#ifdef FJ_PLAYBOT
    developer_run = developer_run || botroutes;
#endif
#ifdef FJ_ASM
    developer_run = developer_run || drawtest;
#endif
    if (developer_run)
        settings.music_device = MUS_SOUNDFONT;
#endif

#ifdef FJ_ASM
    if (drawtest) {
        char path[512];
        snprintf(path, sizeof path, "%sFJBENCH.TXT", plat_save_dir());
        const char *bad = r_draw_selftest();
        FILE *f = fopen(path, "a");
        if (f) {
            fprintf(f, "drawtest: %s\n", bad ? bad : "assembly and C draw the same");
            fclose(f);
        }
        plat_shutdown();
        game_shutdown();
        pak_close();
        return bad ? 1 : 0;
    }
#endif

    if (checkmaps) {
        char path[512];
        snprintf(path, sizeof path, "%sFJBENCH.TXT", plat_save_dir());
        const char *bad = game_check_maps();
        FILE *f = fopen(path, "a");
        if (f) {
            fprintf(f, "checkmaps: %s\n", bad ? bad : "every level loads");
            fclose(f);
        }
        plat_shutdown();
        game_shutdown();
        pak_close();
        return bad ? 1 : 0;
    }

    if (testlang) {
        char path[512];
        snprintf(path, sizeof path, "%sFJTEST.TXT", plat_save_dir());
        int bad = game_test_languages(res, detail, skill, path);
        plat_shutdown();
        game_shutdown();
        pak_close();
        return bad;
    }

#ifdef FJ_PLAYBOT
    if (botroutes) {
        char path[512];
        snprintf(path, sizeof path, "%sFJBOT.TXT", plat_save_dir());
        int bad = playbot_run(res, detail, skill, botroutes, botseed, botmax, path);
        plat_shutdown();
        game_shutdown();
        pak_close();
        return bad;
    }
#endif

    if (testlink) {
        char path[512];
        snprintf(path, sizeof path, "%sFJLINK.TXT", plat_save_dir());
        int bad = game_test_link(testlink, path);
        plat_shutdown();
        game_shutdown();
        pak_close();
        return bad;
    }

    if (testbrowse) {
        char path[512];
        snprintf(path, sizeof path, "%sFJBROWSE.TXT", plat_save_dir());
        int bad = game_test_browse(path);
        plat_shutdown();
        game_shutdown();
        pak_close();
        return bad;
    }

    if (testdm) {
        char path[512];
        snprintf(path, sizeof path, "%sFJDM.TXT", plat_save_dir());
        if (dm_players < 2)
            dm_players = 2;
        if (dm_players > MAXPLAYERS)
            dm_players = MAXPLAYERS;
        int bad = game_test_dm(res, detail, skill, dm_players, dm_tics, path);
        plat_shutdown();
        game_shutdown();
        pak_close();
        return bad;
    }

    if (testcoop) {
        char path[512];
        snprintf(path, sizeof path, "%sFJCOOP.TXT", plat_save_dir());
        int bad = game_test_coop(res, detail, skill, path);
        plat_shutdown();
        game_shutdown();
        pak_close();
        return bad;
    }

    if (testhost || testguest) {
        char path[512];
        snprintf(path, sizeof path, "%s%s", plat_save_dir(), testhost ? "FJHOST.TXT" : "FJGUEST.TXT");
        int bad = testhost ? game_test_host(res, detail, skill, (unsigned)atoi(testhost), host_guests, host_tics, host_level, path)
                           : game_test_guest(res, detail, skill, testguest, host_tics, path);
        plat_shutdown();
        game_shutdown();
        pak_close();
        return bad;
    }

    if (testnet) {
        char path[512];
        snprintf(path, sizeof path, "%sFJTEST.TXT", plat_save_dir());
        int bad = net_test(path);
        if (net_guests > 0)
            bad |= game_test_net(res, detail, skill, net_guests, tics, net_loss, net_latency, path);
        plat_shutdown();
        game_shutdown();
        pak_close();
        return bad;
    }

    if (testmulti) {
        char path[512];
        snprintf(path, sizeof path, "%sFJTEST.TXT", plat_save_dir());
        int bad = game_test_multi(res, detail, skill, testmulti, tics, path);
        plat_shutdown();
        game_shutdown();
        pak_close();
        return bad;
    }

    if (testlevels) {
        char path[512];
        snprintf(path, sizeof path, "%sFJTEST.TXT", plat_save_dir());
        int bad = game_test_levels(res, detail, skill, positions, tics, path);
        plat_shutdown();
        game_shutdown();
        pak_close();
        return bad;
    }

    if (bench) {
        char path[512];
        snprintf(path, sizeof path, "%sFJBENCH.TXT", plat_save_dir());
        game_bench(res, detail, skill, bench, path);
        plat_shutdown();
        game_shutdown();
        pak_close();
        return 0;
    }

#ifdef __EMSCRIPTEN__
    /* The browser calls for each frame; this doesn't return. */
    emscripten_set_main_loop(web_frame, 0, 1);
    return 0;
#else
    while (run_frame())
        ;
    return finish();
#endif
}
