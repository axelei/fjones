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
#include "mods.h"
#include "pak.h"
#include "platform.h"
#include "play.h"
#include "render.h"
#include "test/test_main.h"

#ifdef FJ_PLATFORM_SDL3
/* Lets SDL provide the real entry point where needed (WinMain on Windows). */
#include <SDL3/SDL_main.h>
#endif
#if FJ_BROWSER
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

#if !FJ_BROWSER /* a browser paces the frames itself */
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

#if FJ_BROWSER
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
#if defined(FJ_PLATFORM_PS3) || defined(FJ_PLATFORM_PS4) || defined(FJ_PLATFORM_DC)
    argc = 1; /* no command line, and nothing promises that the toolchain's start-up passes a sound one */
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
    int skill = 1; /* -skill N: 0 easy, 1 normal, 2 hard (hosting, and the tests) */
    const char *host_port = NULL, *connect_to = NULL; /* -host [port], -connect host[:port] */
    int host_bots = 0;
    int start_level = 0; /* -map N: straight into level N (the level editor's test) */
    int host_dmmap = 0, host_players = 0; /* -dmmap N, -players N */
    int host_dm = 0, host_time = 0, host_frags = 0, host_ff = 0; /* -deathmatch [minutes [frags]], -friendlyfire */
    int host_respawn = 0, host_respawn_secs = 5; /* -respawn key|delay [secs]|level */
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
#ifdef FJ_PLATFORM_DOS
        else if (strcmp(argv[i], "-nodetect") == 0)
            plat_detect_mode(1);
        else if (strcmp(argv[i], "-detect") == 0)
            plat_detect_mode(2);
#endif
#ifdef FJ_ASM
        else if (strcmp(argv[i], "-noasm") == 0)
            r_set_asm(false);
#endif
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
        else if (strcmp(argv[i], "-bots") == 0 && next) /* that many computer players */
            host_bots = atoi(next);
        else if (strcmp(argv[i], "-friendlyfire") == 0)
            host_ff = 1;
        else if (strcmp(argv[i], "-respawn") == 0 && next) {
            host_respawn = strcmp(next, "level") == 0 ? 2 : strcmp(next, "delay") == 0 ? 1 : 0;
            if (i + 2 < argc && argv[i + 2][0] >= '0' && argv[i + 2][0] <= '9')
                host_respawn_secs = atoi(argv[i + 2]);
        } else if (strcmp(argv[i], "-connect") == 0 && next)
            connect_to = next;
        else if (strcmp(argv[i], "-map") == 0 && next)
            start_level = atoi(next);
        else if (strcmp(argv[i], "-skill") == 0 && next)
            skill = atoi(next);
        else
            test_option(argc, argv, i);
    }

    test_console_build();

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
    mods_load();      /* (which are on is kept there) */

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
    else if (start_level && !host_port && !connect_to)
        game_start_at(skill, start_level);

#ifdef FJ_PLATFORM_SDL3
    /* The developer runs play their music with TinySoundFont, never the
       system's MIDI synth: it goes through SDL's audio, so a test that sets
       SDL_AUDIO_DRIVER=dummy is silent. Not saved to the settings. */
    bool developer_run = test_wanted() || getenv("FJ_NET_QUIT") != NULL;
    if (developer_run)
        settings.music_device = MUS_SOUNDFONT;
#endif

    int tested = test_run(skill);
    if (tested >= 0) { /* a test or the benchmark was asked for: it ran, and that was all */
        plat_shutdown();
        game_shutdown();
        pak_close();
        return tested;
    }

#if FJ_BROWSER
    /* The browser calls for each frame; this doesn't return. */
    emscripten_set_main_loop(web_frame, 0, 1);
    return 0;
#else
    while (run_frame())
        ;
    return finish();
#endif
}
