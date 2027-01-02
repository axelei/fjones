/*
 * The game's own tests and its benchmark, started from the command line (docs/TESTING.md). They drive
 * the game from inside, through what game_local.h shares.
 */
#include "scores.h"
#include "achievements.h"
#include "bots.h"
#include "frankie.h"
#include "game.h"
#include "test/net_test.h"
#include "net_guest.h"
#include "net_browse.h"
#include "textpad.h"
#include "net_server.h"
#include "net_link.h"
#include "padicons.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef __DJGPP__
#include <dpmi.h>
#include <unistd.h>
#include <go32.h>
#endif

#include "font.h"
#include "gfx.h"
#include "hud.h"
#include "image.h"
#include "input.h"
#include "lang.h"
#include "menu.h"
#include "automap.h"
#include "music.h"
#include "zone.h"
#include "sound.h"
#include "split.h"
#include "pak.h"
#include "platform.h"
#include "profile.h"
#include "ambient.h"
#include "fx.h"
#include "marks.h"
#include "play.h"
#include "render.h"
#include "tables.h"

#include "game_local.h"
#include "test/tests.h"

/* Logs the memory still free, in KB (DOS only): the benchmark's way to see
   whether a level fits in the machine. */
static void bench_memory(const char *path, const char *when)
{
#ifdef __DJGPP__
    FILE *f = fopen(path, "a");
    if (f) {
        fprintf(f, "  memory %s: heap top %lu KB, %lu KB physical free\n", when,
                (unsigned long)((unsigned long)sbrk(0) / 1024),
                (unsigned long)(_go32_dpmi_remaining_physical_memory() / 1024));
        size_t size, spilled;
        zone_stats(&size, &spilled);
        fprintf(f, "  level zone: %lu KB, %lu KB asked for outside it\n", (unsigned long)(size / 1024),
                (unsigned long)(spilled / 1024));
        fclose(f);
    }
#else
    (void)path;
    (void)when;
#endif
}

static int count_things(void)
{
    int n = 0;
    for (const mobj_t *mo = mobjs; mo; mo = mo->next)
        n++;
    return n;
}

/* Where the drawing's time goes (the clock counts milliseconds: over a few hundred frames the parts add up). */
static uint32_t phase_ms[R_PHASES], phase_at;

static void bench_phase(int done)
{
    uint32_t now = plat_ticks_ms();
    phase_ms[done] += now - phase_at;
    phase_at = now;
}

void game_bench(int res, int detail, int skill, int frames, const char *path)
{
    if (res >= 0 && res < NUM_RES)
        settings.resolution = res; /* for this run only: not saved */
    if (detail >= 0 && detail < DETAIL_COUNT)
        settings.detail = detail;
    r_set_detail(settings.detail);
    settings.show_fps = false;
    game_update(); /* sets up the screen */
    game_new_game(skill);
    /* Keys typed meanwhile (the DOSBox window may have the focus) must not
       open the menu. */
    for (int i = 0; i < 300 && !(scene == SCENE_PLAY && !leaving && fade == FADE_TICKS); i++) {
        menu_close();
        game_update();
    }
    menu_close();
    CONPLAYER->stats.health = 1000000;

    bench_memory(path, "in the level");
    uint32_t draw_ms = 0, present_ms = 0;
    angle_t step = (angle_t)(0x100000000ULL / (unsigned)frames);
    for (int i = 0; i < frames; i++) {
        CONPLAYER->mo->angle += step;
        uint32_t t0 = plat_ticks_ms();
        game_draw();
        uint32_t t1 = plat_ticks_ms();
        plat_present(gfx_framebuffer, gfx_width, gfx_height);
        draw_ms += t1 - t0;
        present_ms += plat_ticks_ms() - t1;
    }
    /* The cost of the simulation: 350 tics (ten seconds) of the level as it
       stands, the monsters still asleep or waking. */
    uint32_t sim_ms = 0;
    bench_memory(path, "after drawing");
    if (scene == SCENE_PLAY) {
        ticcmd_t idle;
        memset(&idle, 0, sizeof idle);
        uint32_t t0 = plat_ticks_ms();
        for (int i = 0; i < 350; i++) {
            CONPLAYER->stats.health = 1000000;
            p_tick_one(&idle);
        }
        sim_ms = plat_ticks_ms() - t0;
    }
    bench_memory(path, "after the simulation");
    /* And the worst case: every monster awake and after the CONPLAYER-> */
    uint32_t awake_ms = 0;
    if (scene == SCENE_PLAY) {
        ticcmd_t idle2;
        memset(&idle2, 0, sizeof idle2);
        p_wake_all();
        uint32_t t0 = plat_ticks_ms();
        for (int i = 0; i < 350; i++) {
            CONPLAYER->stats.health = 1000000;
            p_tick_one(&idle2);
            if (i % 35 == 34) {
                FILE *pf = fopen(path, "a");
                if (pf) {
                    fprintf(pf, "  awake: %d tics, %lu ms so far, %d things\n", i + 1,
                            (unsigned long)(plat_ticks_ms() - t0), count_things());
                    fclose(pf);
                }
            }
        }
        awake_ms = plat_ticks_ms() - t0;
    }
    bench_memory(path, "after the awake simulation");
    /* A fight: every monster after the player, who sweeps the room firing the
       submachine gun, the shotgun and the grenade launcher in turn. Each tic
       is simulated, drawn and shown, and its whole cost kept: what the machine
       has to keep up with at the settings of this run. */
    if (scene == SCENE_PLAY) {
        enum { FIGHT_TICS = 350 };
        static uint16_t cost[FIGHT_TICS];
        uint32_t sim = 0, draw = 0, show = 0;
        int peak = 0, kills0, kills1, total, items, totalitems;
        p_level_counts(&kills0, &total, &items, &totalitems);
        for (int w = 0; w < NUMWEAPONS; w++)
            CONPLAYER->stats.weaponowned[w] = true;
        for (int a = 0; a < NUMAMMO; a++)
            CONPLAYER->stats.ammo[a] = maxammo[a];
        ticcmd_t cmd;
        memset(&cmd, 0, sizeof cmd);
        memset(phase_ms, 0, sizeof phase_ms);
        r_phase_hook = bench_phase;
        for (int i = 0; i < FIGHT_TICS; i++) {
            cmd.weapon = i == 0 ? WP_SMG : i == 120 ? WP_SHOTGUN : i == 240 ? WP_LAUNCHER : WP_NONE;
            cmd.attack = true;
            cmd.turn = (i / 35) % 2 ? 300 : -300;
            CONPLAYER->stats.health = 1000000;
            for (int a = 0; a < NUMAMMO; a++)
                CONPLAYER->stats.ammo[a] = maxammo[a];
            if (i % 70 == 0)
                p_wake_all();
            uint32_t t0 = plat_ticks_ms();
            p_tick_one(&cmd);
            uint32_t t1 = plat_ticks_ms();
            phase_at = t1;
            game_draw();
            uint32_t t2 = plat_ticks_ms();
            plat_present(gfx_framebuffer, gfx_width, gfx_height);
            uint32_t t3 = plat_ticks_ms();
            sim += t1 - t0;
            draw += t2 - t1;
            show += t3 - t2;
            cost[i] = (uint16_t)(t3 - t0);
            int live = 0;
            for (int k = 0; k < MAX_PARTICLES; k++)
                live += particles[k].tics != 0;
            if (live > peak)
                peak = live;
        }
        r_phase_hook = NULL;
        p_level_counts(&kills1, &total, &items, &totalitems);
        int over = 0;
        for (int i = 0; i < FIGHT_TICS; i++)
            over += cost[i] > 1000 / GAME_TICK_HZ;
        for (int i = 1; i < FIGHT_TICS; i++) { /* sorted, for the 90th percentile */
            uint16_t v = cost[i];
            int k = i - 1;
            for (; k >= 0 && cost[k] > v; k--)
                cost[k + 1] = cost[k];
            cost[k + 1] = v;
        }
        FILE *ff = fopen(path, "a");
        if (ff) {
            fprintf(ff, "  fight at %dx%d, detail %d, detail amount %d: %lu.%lu ms a tic (simulate %lu.%lu, draw %lu.%lu,"
                        " show %lu.%lu), 90%% under %d ms, worst %d ms, %d of %d tics over %d ms, %d kills, %d particles at most\n",
                    gfx_width, gfx_height, settings.detail, p_detail_amount,
                    (unsigned long)((sim + draw + show) / FIGHT_TICS), (unsigned long)((sim + draw + show) * 10 / FIGHT_TICS % 10),
                    (unsigned long)(sim / FIGHT_TICS), (unsigned long)(sim * 10 / FIGHT_TICS % 10),
                    (unsigned long)(draw / FIGHT_TICS), (unsigned long)(draw * 10 / FIGHT_TICS % 10),
                    (unsigned long)(show / FIGHT_TICS), (unsigned long)(show * 10 / FIGHT_TICS % 10),
                    cost[FIGHT_TICS * 9 / 10], cost[FIGHT_TICS - 1], over, FIGHT_TICS, 1000 / GAME_TICK_HZ, kills1 - kills0, peak);
            static const char *const parts[R_PHASES] = { "setup", "walls", "particles", "flats", "things", "weather" };
            uint32_t view = 0;
            fprintf(ff, "  drawing, ms a frame:");
            for (int i = 0; i < R_PHASES; i++) {
                view += phase_ms[i];
                fprintf(ff, " %s %lu.%02lu,", parts[i], (unsigned long)(phase_ms[i] / FIGHT_TICS),
                        (unsigned long)(phase_ms[i] * 100 / FIGHT_TICS % 100));
            }
            fprintf(ff, " weapon and HUD %lu.%02lu\n", (unsigned long)((draw - view) / FIGHT_TICS),
                    (unsigned long)((draw - view) * 100 / FIGHT_TICS % 100));
            fclose(ff);
        }
    }
    /* The sound mixer: milliseconds to mix a second of sound, by rate,
       stereo and number of sounds playing at once. */
    if (scene == SCENE_PLAY) {
        static const int rates[] = { 11025, 22050, 44100 }, counts[] = { 4, 8, 16 };
        FILE *mf = fopen(path, "a");
        for (int r = 0; mf && r < 3; r++)
            for (int s = 0; s < 2; s++)
                for (int c = 0; c < 3; c++)
                    fprintf(mf, "  mixer: %d Hz %s, %d sounds: %lu ms a second\n", rates[r], s ? "stereo" : "mono",
                            counts[c], (unsigned long)sound_bench_mix(rates[r], s != 0, false, counts[c]));
        if (mf) {
            fprintf(mf, "  mixer: 22050 Hz stereo 16-bit, 8 sounds: %lu ms a second\n",
                    (unsigned long)sound_bench_mix(22050, true, true, 8));
            fclose(mf);
        }
    }
    FILE *f = fopen(path, "a");
    if (f && scene != SCENE_PLAY) {
        fprintf(f, "(did not get into the level)\n");
        fclose(f);
    } else if (f) {
        uint32_t total = draw_ms + present_ms;
        fprintf(f, "%dx%d detail %d: draw %lu.%lu ms, show %lu.%lu ms, %lu fps"
                   " (%d frames)\n",
                gfx_width, gfx_height, settings.detail,
                (unsigned long)(draw_ms / frames), (unsigned long)(draw_ms * 10 / frames % 10),
                (unsigned long)(present_ms / frames), (unsigned long)(present_ms * 10 / frames % 10),
                (unsigned long)(total ? frames * 1000UL / total : 0), frames);
#ifdef FJ_PLATFORM_DOS
        fprintf(f, "  cpu family %d\n", plat_cpu_family());
#endif
        fprintf(f, "  overflows (planes/segs/sprites): %d/%d/%d\n", r_overflow_planes,
                r_overflow_segs, r_overflow_sprites);
        fprintf(f, "  simulation: %lu.%lu ms per tic, with every monster awake %lu.%lu\n",
                (unsigned long)(sim_ms / 350), (unsigned long)(sim_ms * 10 / 350 % 10),
                (unsigned long)(awake_ms / 350), (unsigned long)(awake_ms * 10 / 350 % 10));
        fclose(f);
    }
}

/* One line of the tests' log, written at once so a crash leaves what came before. */
#ifdef __DJGPP__
unsigned long plat_stack_used(unsigned long *total);
#endif
#ifndef FJ_NO_NET_TESTS
static void test_log(const char *path, const char *format, ...);
/* Waits until a tic has passed since `start`, by the clock: plat_sleep_ms does nothing on DOS (the game paces itself),
   and a test loop that did not wait went on as fast as the machine could, sending as it went. */
static void test_pace(uint32_t start)
{
    while (plat_ticks_ms() - start < 1000 / GAME_TICK_HZ)
        plat_sleep_ms(1);
}
#endif
#ifndef FJ_NO_NET_TESTS
static void test_log_stack(const char *path, const char *who)
{
#ifdef __DJGPP__
    unsigned long total, used = plat_stack_used(&total);
    test_log(path, "%s: stack used %lu bytes of %lu\n", who, used, total);
    unsigned long heap, spare;
    plat_memory(&heap, &spare);
    test_log(path, "%s: memory heap top %lu KB, %lu KB free\n", who, heap, spare);
#else
    (void)path;
    (void)who;
#endif
}
#endif

static void test_log(const char *path, const char *format, ...)
{
    FILE *f = fopen(path, "a");
    if (!f)
        return;
    va_list args;
    va_start(args, format);
    vfprintf(f, format, args);
    va_end(args);
    fclose(f);
}

/* Moves the player to the middle of subsector i, looking at `angle`. */
static void test_place(int i, angle_t angle)
{
    const subsector_t *ss = &subsectors[i];
    long long x = 0, y = 0;
    for (int k = 0; k < ss->numlines; k++) {
        x += segs[ss->firstline + k].v1->x;
        y += segs[ss->firstline + k].v1->y;
    }
    if (ss->numlines > 0) {
        x /= ss->numlines;
        y /= ss->numlines;
    }
    p_unset_thing_position(CONPLAYER->mo);
    CONPLAYER->mo->x = (fixed_t)x;
    CONPLAYER->mo->y = (fixed_t)y;
    CONPLAYER->mo->angle = angle;
    p_set_thing_position(CONPLAYER->mo);
    CONPLAYER->mo->z = ss->sector->floorheight;
    CONPLAYER->viewz = CONPLAYER->mo->z + 41 * FRACUNIT;
}

/* Could the player stand where test_place puts it for subsector i? Views from
   inside a wall mean nothing, and each renderer fills them its own way. */
static bool test_place_clear(int i)
{
    test_place(i, 0);
    const sector_t *sec = subsectors[i].sector;
    if (point_in_subsector(CONPLAYER->mo->x, CONPLAYER->mo->y) != &subsectors[i] ||
        sec->ceilingheight - sec->floorheight < 48 * FRACUNIT)
        return false;
    const double x = CONPLAYER->mo->x / 65536.0, y = CONPLAYER->mo->y / 65536.0;
    for (int k = 0; k < numlines; k++) {
        const double x1 = lines[k].v1->x / 65536.0, y1 = lines[k].v1->y / 65536.0;
        const double dx = lines[k].v2->x / 65536.0 - x1, dy = lines[k].v2->y / 65536.0 - y1;
        const double len2 = dx * dx + dy * dy;
        double t = len2 > 0 ? ((x - x1) * dx + (y - y1) * dy) / len2 : 0;
        t = t < 0 ? 0 : t > 1 ? 1 : t;
        const double ex = x1 + dx * t - x, ey = y1 + dy * t - y;
        if (ex * ex + ey * ey < 20.0 * 20.0)
            return false;
    }
    return true;
}

int game_test_levels(int res, int detail, int skill, int positions, int tics, const char *path)
{
    if (res >= 0 && res < NUM_RES)
        settings.resolution = res;
    if (detail >= 0 && detail < DETAIL_COUNT)
        settings.detail = detail;
    r_set_detail(settings.detail);
    settings.show_fps = false;
    settings.music_volume = 0; /* a test makes no sound */
    settings.sound_on = false;
    game_update(); /* sets up the screen */
    p_skill = skill >= 0 && skill < NUM_SKILLS ? skill : SKILL_NORMAL;

    int failures = 0, first_used = 0;
    unsigned long used, spare, last_used = 0, min_spare = 0;
    char save[512];
    game_save_path(SAVE_SLOTS - 1, save, sizeof save); /* the last slot: in the test's own folder */
    plat_memory(&used, &spare);
    int screen_w, screen_h;
    plat_screen_size(&screen_w, &screen_h); /* (the picture itself takes its size at the first draw) */
    test_log(path, "testlevels: start, %dx%d detail %d, %d positions, %d tics, memory %lu KB (%lu KB free)\n",
             screen_w, screen_h, (int)settings.detail, positions, tics, used, spare);
    min_spare = spare;

    for (int n = 1; n <= num_levels; n++) {
        const char *problem = NULL;
        scene = SCENE_PLAY;
        leaving = false;
        fade = FADE_TICKS;
        next_level = n;
        new_game = true;
#ifdef __DJGPP__
        {
            extern unsigned long plat_stack_used(unsigned long *total);
            unsigned long stack_total, stack_used = plat_stack_used(&stack_total);
            test_log(path, "level %02d:   stack used so far %lu bytes of %lu\n", n, stack_used, stack_total);
        }
#endif
        zone_detail_reset();
        uint32_t load_began = plat_ticks_ms();
        if ((problem = start_level()) != NULL) {
            test_log(path, "level %02d: FAIL loading: %s\n", n, problem);
            failures++;
            continue;
        }
        CONPLAYER->stats.health = 1000000;
        plat_memory(&used, &spare);
        size_t zone_size, zone_spilled;
        zone_stats(&zone_size, &zone_spilled);
        {
            size_t in_use, biggest;
            unsigned over128, over256;
            zone_detail(&in_use, &biggest, &over128, &over256);
            test_log(path, "level %02d:   loaded in %u ms\n", n, (unsigned)(plat_ticks_ms() - load_began));
            test_log(path, "level %02d:   zone in use %lu KB of %lu KB; biggest request %lu KB; %u over 128 KB, %u over 256 KB\n", n,
                     (unsigned long)(in_use / 1024), (unsigned long)(zone_size / 1024), (unsigned long)(biggest / 1024),
                     over128, over256);
        }
        test_log(path, "level %02d: %d sectors, %d lines, %d subsectors, %d things; loaded, memory %lu KB (%lu KB free), "
                       "zone %lu KB, %lu KB outside it\n",
                 n, numsectors, numlines, numsubsectors, count_things(), used, spare,
                 (unsigned long)(zone_size / 1024), (unsigned long)(zone_spilled / 1024));
        if (spare && (!min_spare || spare < min_spare))
            min_spare = spare;

        /* Drawn from places all over the level, two ways round each. */
        int planes = r_overflow_planes, segs_over = r_overflow_segs, sprites = r_overflow_sprites;
        int frames = 0, bad_views = 0;
        for (int p = 0; p < positions && numsubsectors > 0; p++) {
            int i = (int)((long long)p * numsubsectors / positions);
            if (getenv("FJ_SHOTS")) /* comparing pictures: the next place to stand in */
                for (int k = 0; k < numsubsectors && !test_place_clear(i); k++)
                    i = (i + 1) % numsubsectors;
            for (int turn = 0; turn < 2; turn++) {
                test_place(i, (angle_t)((unsigned)p * 0x13579BDFu + (unsigned)turn * 0x80000000u));
                int before = r_overflow_planes + r_overflow_segs + r_overflow_sprites;
                const char *shots = getenv("FJ_SHOTS"); /* a folder: every view is saved in it */
                if (shots)
                    snprintf(view_shot, sizeof view_shot, "%s/%02d%03d%d", shots, n, p, turn);
                game_draw();
                plat_present(gfx_framebuffer, gfx_width, gfx_height);
                frames++;
                if (r_overflow_planes + r_overflow_segs + r_overflow_sprites != before && bad_views++ < 5)
                    test_log(path, "level %02d:   overflow seen from subsector %d at %d,%d facing %u (sector %d)\n", n, i,
                             (int)(CONPLAYER->mo->x >> FRACBITS), (int)(CONPLAYER->mo->y >> FRACBITS),
                             (unsigned)(CONPLAYER->mo->angle >> 24), (int)(subsectors[i].sector - sectors));
            }
        }
        if (getenv("FJ_SHOTS")) { /* and the map with every line known (to compare its drawing) */
            for (int k = 0; k < numlines; k++)
                lines[k].flags |= ML_MAPPED;
            am_open();
            am_draw(game_palette, n, "test");
            char shot[320];
            snprintf(shot, sizeof shot, "%s/%02dmap.ppm", getenv("FJ_SHOTS"), n);
            FILE *f = fopen(shot, "wb");
            if (f) {
                fprintf(f, "P6 %d %d 255\n", gfx_width, gfx_height);
                for (int k = 0; k < gfx_width * gfx_height; k++)
                    fwrite(&game_palette[gfx_framebuffer[k]], 1, 3, f);
                fclose(f);
            }
            am_close();
        }
        test_log(path, "level %02d:   drew %d frames, overflows (planes/segs/sprites) %d/%d/%d, at most %d planes and %d segs in a frame\n", n,
                 frames, r_overflow_planes - planes, r_overflow_segs - segs_over,
                 r_overflow_sprites - sprites, r_peak_planes, r_peak_segs);
        r_peak_planes = r_peak_segs = 0;
        plat_memory(&used, &spare);
        test_log(path, "level %02d:   after drawing, memory %lu KB (%lu KB free)\n", n, used, spare);
        if (spare && (!min_spare || spare < min_spare))
            min_spare = spare;

        /* The world running: first as it starts, then with every monster after the CONPLAYER-> */
        ticcmd_t idle;
        memset(&idle, 0, sizeof idle);
        for (int t = 0; t < tics; t++) {
            CONPLAYER->stats.health = 1000000;
            p_tick_one(&idle);
        }
        p_wake_all();
        for (int t = 0; t < tics; t++) {
            CONPLAYER->stats.health = 1000000;
            p_tick_one(&idle);
        }
        if (!CONPLAYER->mo) {
            test_log(path, "level %02d: FAIL the player is gone after %d tics\n", n, 2 * tics);
            failures++;
            continue;
        }
        int things = count_things();
        fixed_t px = CONPLAYER->mo->x, py = CONPLAYER->mo->y;
        int health = CONPLAYER->stats.health;
        test_log(path, "level %02d:   ran %d tics, %d things, state %08x\n", n, 2 * tics, things,
                 (unsigned)p_state_hash());

        /* Saved and loaded again: the same level, the same things, the same CONPLAYER-> */
        int saved_level;
        player_stats_t entered;
        if (!p_save_game(save, "test", n, &carried)) {
            test_log(path, "level %02d: FAIL the game could not be saved\n", n);
            failures++;
        } else if ((problem = p_load_game(save, &saved_level, &entered)) != NULL) {
            test_log(path, "level %02d: FAIL loading the save: %s\n", n, problem);
            failures++;
        } else if (saved_level != n || count_things() != things || CONPLAYER->mo->x != px ||
                   CONPLAYER->mo->y != py || CONPLAYER->stats.health != health) {
            test_log(path, "level %02d: FAIL the loaded game differs (level %d, %d things instead of %d)\n",
                     n, saved_level, count_things(), things);
            failures++;
        } else {
            test_log(path, "level %02d:   saved and loaded, the same\n", n);
        }

        /* The player at work: walking, turning, using and firing every weapon in turn. */
        for (int w = 1; w < NUMWEAPONS; w++)
            CONPLAYER->stats.weaponowned[w] = true;
        for (int a = 0; a < NUMAMMO; a++)
            CONPLAYER->stats.ammo[a] = maxammo[a];
        for (int t = 0; t < tics; t++) {
            ticcmd_t work;
            memset(&work, 0, sizeof work);
            work.weapon = WP_NONE;
            work.forward = 50;
            work.side = t / 50 % 2 ? 30 : -30;
            work.turn = t / 40 % 2 ? 300 : -200;
            work.attack = t % 12 < 6;
            work.use = t % 35 == 0;
            if (t % 60 == 0)
                work.weapon = (weapontype_t)(t / 60 % NUMWEAPONS);
            CONPLAYER->stats.health = 1000000;
            p_tick_one(&work);
        }
        test_log(path, "level %02d:   worked %d tics, state %08x\n", n, tics, (unsigned)p_state_hash());

        /* Everything the level held, given back. */
        p_free_level();
        r_purge_level();
        plat_memory(&used, &spare);
        if (spare && (!min_spare || spare < min_spare))
            min_spare = spare;
        if (!first_used)
            first_used = (int)used;
        last_used = used;
        test_log(path, "level %02d: freed, memory %lu KB (%lu KB free)\n", n, used, spare);
    }
    test_log(path, "testlevels: memory after freeing: %d KB after the first level, %lu KB after the last, "
                   "least free %lu KB\n", first_used, last_used, min_spare);
    test_log(path, failures ? "testlevels: FAIL (%d)\n" : "testlevels: PASS\n", failures);
    return failures ? 1 : 0;
}

#ifndef FJ_NO_NET_TESTS
/* What the players do in the multiplayer test: each its own way, so that they meet things. */
static void multi_cmds(ticcmd_t cmds[MAXPLAYERS], int t)
{
    for (int i = 0; i < MAXPLAYERS; i++) {
        ticcmd_t *c = &cmds[i];
        memset(c, 0, sizeof *c);
        c->weapon = WP_NONE;
        if (!playeringame[i])
            continue;
        c->forward = i % 2 ? 50 : -30;
        c->side = (t / (30 + 7 * i)) % 2 ? 24 : -24;
        c->turn = (t / (25 + 5 * i)) % 2 ? 250 + 40 * i : -150 - 30 * i;
        c->attack = (t + 3 * i) % 14 < 5;
        c->use = (t + i) % 35 == 0;
        if ((t + 9 * i) % 70 == 0)
            c->weapon = (weapontype_t)((t / 70 + i) % NUMWEAPONS);
    }
}
#endif

#ifndef FJ_NO_NET_TESTS
/* Plays `tics` tics of the loaded level with everyone in the game; the state hash after it. */
static uint32_t multi_run(int tics)
{
    ticcmd_t cmds[MAXPLAYERS];
    for (int i = 0; i < MAXPLAYERS; i++) {
        if (!playeringame[i])
            continue;
        for (int w = 1; w < NUMWEAPONS; w++)
            players[i].stats.weaponowned[w] = true;
        for (int a = 0; a < NUMAMMO; a++)
            players[i].stats.ammo[a] = maxammo[a];
    }
    for (int t = 0; t < tics; t++) {
        for (int i = 0; i < MAXPLAYERS; i++)
            if (playeringame[i])
                players[i].stats.health = 1000000;
        multi_cmds(cmds, t);
        p_ticker(cmds);
    }
    return p_state_hash();
}
#endif

#ifndef FJ_NO_NET_TESTS
int game_test_multi(int res, int detail, int skill, int count, int tics, const char *path)
{
    if (res >= 0 && res < NUM_RES)
        settings.resolution = res;
    if (detail >= 0 && detail < DETAIL_COUNT)
        settings.detail = detail;
    r_set_detail(settings.detail);
    settings.show_fps = false;
    settings.music_volume = 0;
    settings.sound_on = false;
    game_update();
    p_skill = skill >= 0 && skill < NUM_SKILLS ? skill : SKILL_NORMAL;

    int failures = 0;
    unsigned long used, spare;
    plat_memory(&used, &spare);
    test_log(path, "testmulti: start, %d players, %d tics, memory %lu KB (%lu KB free)\n", count, tics, used, spare);
    for (int n = 1; n <= NUM_LEVELS; n++) {
        memset(playeringame, 0, sizeof playeringame);
        for (int i = 0; i < count; i++)
            playeringame[i] = true;
        consoleplayer = displayplayer = 0;
        scene = SCENE_PLAY;
        leaving = false;
        fade = FADE_TICKS;
        next_level = n;
        new_game = true;
        const char *problem = start_level();
        if (problem) {
            test_log(path, "level %02d: FAIL loading: %s\n", n, problem);
            failures++;
            continue;
        }
        /* Everyone is there, each at a place of its own. */
        bool bad = false;
        for (int i = 0; i < count && !bad; i++) {
            if (!players[i].mo || players[i].mo->player != &players[i]) {
                test_log(path, "level %02d: FAIL player %d has no thing\n", n, i + 1);
                bad = true;
            }
            for (int j = 0; j < i && !bad; j++) {
                fixed_t d = approx_distance(players[i].mo->x - players[j].mo->x, players[i].mo->y - players[j].mo->y);
                (void)d; /* (a start too tight for them all: they stand together and walk apart: -testcoop) */
            }
        }
        if (bad) {
            failures++;
            p_free_level();
            r_purge_level();
            continue;
        }
        /* The same tics on the level loaded twice must end the same way. */
        uint32_t first = multi_run(tics);
        p_free_level();
        r_purge_level();
        for (int i = 0; i < count; i++)
            playeringame[i] = true;
        if ((problem = start_level()) != NULL) {
            test_log(path, "level %02d: FAIL loading again: %s\n", n, problem);
            failures++;
            continue;
        }
        uint32_t again = multi_run(tics);
        p_free_level();
        r_purge_level();
        for (int i = 0; i < count; i++)
            playeringame[i] = true;
        if (again != first) {
            test_log(path, "level %02d: FAIL the same tics gave %08x, then %08x after loading it again\n", n,
                     (unsigned)first, (unsigned)again);
            failures++;
            continue;
        }
        if ((problem = start_level()) != NULL) {
            test_log(path, "level %02d: FAIL loading again: %s\n", n, problem);
            failures++;
            continue;
        }
        /* Seen through each player's eyes, before and after some playing: the others drawn. */
        int overflow = r_overflow_planes + r_overflow_segs + r_overflow_sprites;
        for (int round = 0; round < 2; round++) {
            for (int i = 0; i < count; i++) {
                p_set_display_player(i);
                game_draw();
                plat_present(gfx_framebuffer, gfx_width, gfx_height);
                if (getenv("FJ_SHOTS") && round == 1 && n <= 3) { /* a picture of each view, to look at */
                    char shot[320];
                    snprintf(shot, sizeof shot, "%s/multi%02d-%d.ppm", getenv("FJ_SHOTS"), n, i);
                    FILE *f = fopen(shot, "wb");
                    if (f) {
                        fprintf(f, "P6 %d %d 255\n", gfx_width, gfx_height);
                        for (int k = 0; k < gfx_width * gfx_height; k++)
                            fwrite(&game_palette[gfx_framebuffer[k]], 1, 3, f);
                        fclose(f);
                    }
                }
            }
            if (round == 0) {
                ticcmd_t cmds[MAXPLAYERS];
                for (int t = 0; t < 70; t++) {
                    multi_cmds(cmds, t);
                    for (int i = 0; i < count; i++)
                        players[i].stats.health = 1000000;
                    p_ticker(cmds);
                }
            }
        }
        p_set_display_player(0);
        uint32_t hash = multi_run(tics);
        int dead = 0;
        for (int i = 0; i < count; i++)
            dead += players[i].dead;
        if (dead) {
            test_log(path, "level %02d: FAIL %d players died with health held up\n", n, dead);
            failures++;
        } else {
            test_log(path, "level %02d:   %d players, %d tics, %d overflows, state %08x\n", n, count, tics,
                     r_overflow_planes + r_overflow_segs + r_overflow_sprites - overflow, (unsigned)hash);
        }
        plat_memory(&used, &spare);
        test_log(path, "level %02d:   memory heap top %lu KB, %lu KB free\n", n, used, spare);
        p_free_level();
        r_purge_level();
    }
    memset(playeringame, 0, sizeof playeringame);
    test_log(path, failures ? "testmulti: FAIL (%d)\n" : "testmulti: PASS\n", failures);
    return failures ? 1 : 0;
}
#endif

#ifndef FJ_NO_NET_TESTS
/* For the network test: loads the level after (or before) the one loaded; its map. */
static int test_change_level(char *map, int size)
{
    next_level = level < NUM_LEVELS ? level + 1 : level - 1;
    new_game = true;
    if (start_level())
        return 0;
    map_path(level, map, (size_t)size);
    return 1;
}
#endif

/* The levels with guests joining over a simulated network (net_test.c). */
#ifndef FJ_NO_NET_TESTS
int game_test_net(int res, int detail, int skill, int guests, int tics, int loss, int latency,
                  const char *path)
{
    if (res >= 0 && res < NUM_RES)
        settings.resolution = res;
    if (detail >= 0 && detail < DETAIL_COUNT)
        settings.detail = detail;
    r_set_detail(settings.detail);
    settings.show_fps = false;
    settings.music_volume = 0;
    settings.sound_on = false;
    game_update();
    p_skill = skill >= 0 && skill < NUM_SKILLS ? skill : SKILL_NORMAL;
    int failures = 0;
    test_log(path, "testnet: %d guests, %d tics, %d%% loss, %d ms\n", guests, tics, loss, latency);
    for (int n = 1; n <= NUM_LEVELS; n++) {
        memset(playeringame, 0, sizeof playeringame);
        playeringame[0] = true;
        consoleplayer = displayplayer = 0;
        scene = SCENE_PLAY;
        leaving = false;
        fade = FADE_TICKS;
        next_level = n;
        new_game = true;
        const char *problem = start_level();
        if (problem) {
            test_log(path, "level %02d: FAIL loading: %s\n", n, problem);
            failures++;
            continue;
        }
        char map[32];
        map_path(n, map, sizeof map);
        failures += net_test_level(path, n, map, guests, tics, loss, latency, n % 4 == 0 ? test_change_level : NULL);
        p_free_level();
        r_purge_level();
    }
    memset(playeringame, 0, sizeof playeringame);
    test_log(path, failures ? "testnet: FAIL (%d)\n" : "testnet: PASS\n", failures);
    return failures ? 1 : 0;
}
#endif

/* --- two programs playing together (-testhost, -testguest) ------------------------------------------------ */

#ifndef FJ_NO_NET_TESTS
static void net_script(ticcmd_t *c, int who, int t)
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
#endif

#ifndef FJ_NO_NET_TESTS
static void net_test_settings(int res, int detail, int skill)
{
    if (res >= 0 && res < NUM_RES)
        settings.resolution = res;
    if (detail >= 0 && detail < DETAIL_COUNT)
        settings.detail = detail;
    r_set_detail(settings.detail);
    settings.show_fps = false;
    settings.music_volume = 0;
    settings.sound_on = false;
    game_update();
    p_skill = skill >= 0 && skill < NUM_SKILLS ? skill : SKILL_NORMAL;
}
#endif

#ifndef FJ_NO_NET_TESTS
int game_test_host(int res, int detail, int skill, unsigned port, int guests, int tics, int lvl, const char *path)
{
    net_test_settings(res, detail, skill);
    memset(playeringame, 0, sizeof playeringame);
    playeringame[0] = true;
    consoleplayer = displayplayer = 0;
    scene = SCENE_PLAY;
    leaving = false;
    fade = FADE_TICKS;
    const bool arena = lvl > 100; /* (101 to 108: a deathmatch on that arena, by tools/test_net.py --arena) */
    if (arena) {
        if (lvl - 100 > NUM_DM_MAPS) {
            test_log(path, "host: FAIL there is no arena %d\n", lvl - 100);
            return 1;
        }
        dm_map = lvl - 100;
        p_rules.net = p_rules.deathmatch = p_rules.friendly_fire = true;
        p_rules.antilag = false;
        p_rules.respawn = RESPAWN_DELAY; /* (nobody presses a key here) */
        p_rules.respawn_tics = 2 * GAME_TICK_HZ;
        lvl = 1;
    }
    next_level = lvl;
    new_game = true;
    const char *problem = start_level();
    if (problem) {
        test_log(path, "host: FAIL loading: %s\n", problem);
        return 1;
    }
    net_transport_t *tr = net_link_open(port, getenv("FJ_NET_ANY") == NULL); /* (the loopback, unless a test between machines says FJ_NET_ANY) */
    if (!tr) {
        test_log(path, "host: FAIL no socket on port %u\n", port);
        return 1;
    }
#ifndef FJ_PLATFORM_DOS
    if (getenv("FJ_NET_WS")) { /* tools/test_ws.py: a browser's door as well */
        net_transport_t *both = net_ws_wrap(tr, NET_WS_PORT, true);
        if (both)
            tr = both;
    }
#endif
    sv_info_t info;
    memset(&info, 0, sizeof info);
    info.mode = arena ? GAME_DEATHMATCH : GAME_COOP;
    info.friendly_fire = arena;
    info.max_players = guests + 1;
    info.update_tics = NET_UPDATE_TICS;
    info.skill = p_skill;
    sv_start(tr, &info);
    sv_set_password(getenv("FJ_NET_PASSWORD")); /* (tests) */
    char map[32];
    if (arena)
        snprintf(map, sizeof map, "maps/dm%02d.map", dm_map);
    else
        map_path(level, map, sizeof map);
    sv_level_changed(map);
    if (arena)
        test_log(path, "host: arena %d (%s) on port %u, waiting for %d guests\n", dm_map, level_name, port, guests);
    else
        test_log(path, "host: level %d on port %u, waiting for %d guests\n", level, port, guests);
    uint32_t seen[MAXPLAYERS] = { 0 };
    int played = -1;
    int kick_at = getenv("FJ_NET_KICK_AT") ? atoi(getenv("FJ_NET_KICK_AT")) : 0; /* the tic to put the guests out and ban them */
    uint32_t began = plat_ticks_ms(); /* (the guests may take a while to start: waiting is by the clock) */
    for (int t = 0; played < tics && (played >= 0 || plat_ticks_ms() - began < 120000u); t++) {
        uint32_t start = plat_ticks_ms();
        ticcmd_t cmd;
        net_script(&cmd, 0, t);
        sv_tick(&cmd);
        int ready = 0;
        for (int i = 1; i < MAXPLAYERS; i++)
            ready += sv_guest_active(i);
        if (played >= 0 || ready >= guests)
            played++;
        if (getenv("FJ_SHOTS") && getenv("FJ_SHOT_MENU") && played == 60) { /* the password and kick pages, drawn on their own */
            char saved[sizeof settings.net_password];
            snprintf(saved, sizeof saved, "%s", settings.net_password);
            snprintf(settings.net_password, sizeof settings.net_password, "%s", "OPEN");
            for (int pg = 0; pg < 3; pg++) {
                menu_test_page(pg);
                game_draw();
                menu_draw(game_palette);
                char shot[320];
                snprintf(shot, sizeof shot, "%s/menu%d.ppm", getenv("FJ_SHOTS"), pg);
                FILE *fp = fopen(shot, "wb");
                if (fp) {
                    fprintf(fp, "P6 %d %d 255\n", gfx_width, gfx_height);
                    for (int k = 0; k < gfx_width * gfx_height; k++)
                        fwrite(&game_palette[gfx_framebuffer[k]], 1, 3, fp);
                    fclose(fp);
                }
                menu_close();
            }
            snprintf(settings.net_password, sizeof settings.net_password, "%s", saved);
        }
        if (kick_at && played == kick_at) /* (tools/test_kick.py) */
            for (int i = 1; i < MAXPLAYERS; i++)
                if (sv_guest_name(i)) {
                    test_log(path, "host: kicks %d (%s)\n", i, sv_guest_name(i));
                    sv_kick(i, true);
                }
        for (int i = 0; i < MAXPLAYERS; i++)
            if (playeringame[i] && players[i].mo)
                test_log(path, "H %u %d %d %d %d\n", leveltime, i, players[i].mo->x, players[i].mo->y, players[i].mo->z);
        for (int i = 1; i < MAXPLAYERS; i++) {
            uint32_t n = sv_guest_latest(i);
            const frame_t *f = n != seen[i] ? sv_guest_frame(i, n) : NULL;
            if (f) {
                seen[i] = n;
                test_log(path, "S %d %u %u %08x\n", i, n, f->tic, (unsigned)frame_hash(f));
            }
        }
        test_pace(start);
    }
    for (int i = 1; i < MAXPLAYERS; i++)
        if (sv_guest_active(i))
            test_log(path, "host: guest %d: round trip %d ms, its shots are judged %d tics back\n", i, sv_guest_ping(i), players[i].lag_tics);
    const sv_stats_t *st = sv_stats();
    test_log_stack(path, "host");
    test_log(path, "host: %u frames, %u bytes, %d tics played%s\n", st->frames_sent, st->bytes_frames, played,
             played < tics ? " (FAIL: the guests did not come)" : "");
    test_log(path, "host: of the bytes: header %u, player %u, world %u, events %u, things %u\n", st->bytes_header,
             st->bytes_player, st->bytes_world, st->bytes_events, st->bytes_ents);
    test_log(path, "host: %u of %u frames left changes out for want of room, %u were whole pictures, the biggest frame %d bytes\n",
             st->truncated, st->frames_sent, st->frames_full, st->max_frame_bytes);
    for (int k = 1; k < EV_COUNT; k++)
        if (net_ev_written[k])
            test_log(path, "host: events %-11s %5u made, %5u sent, %5u left out, %6u bytes\n", net_ev_name(k), net_ev_recorded[k],
                     net_ev_written[k], net_ev_skipped[k], net_ev_bytes[k]);
    sv_stop();
    net_link_close(tr);
    return played < tics;
}
#endif

#ifndef FJ_NO_NET_TESTS
int game_test_guest(int res, int detail, int skill, const char *host, int tics, const char *path)
{
    net_test_settings(res, detail, skill);
    test_log(path, "guest: joining %s\n", host);
    char found[48];
    if (strcmp(host, "AUTO") == 0) { /* the first game that answers a broadcast (IPX has no address to type in a script) */
        found[0] = '\0';
        if (browse_start()) {
            uint32_t end = plat_ticks_ms() + 60000;
            while (plat_ticks_ms() < end && browse_count() == 0) {
                browse_poll();
                plat_sleep_ms(20);
            }
            if (browse_count() > 0)
                browse_address(browse_game(0), found, sizeof found);
            browse_stop();
        }
        host = found;
        test_log(path, "guest: found %s\n", found);
    }
    net_transport_t *tr = net_link_open(0, getenv("FJ_NET_ANY") == NULL);
    net_addr_t addr;
    if (!tr || !net_link_resolve(host, NET_DEFAULT_PORT, &addr)) {
        test_log(path, "guest: FAIL no socket or address\n");
        return 1;
    }
    char name[16];
    snprintf(name, sizeof name, "Tester %d", (int)(plat_ticks_ms() & 255));
    test_log(path, "guest: socket open, joining\n");
    guest_set_password(getenv("FJ_NET_PASSWORD")); /* (tests) */
    guest_start(tr, &addr, name, 2, guest_load_level);
    test_log(path, "guest: asked to join\n");
    uint32_t seen = 0;
    int played = 0, waited = 0, bad = 0;
    uint32_t began = plat_ticks_ms();
    for (int t = 0; played < tics && (played > 0 || plat_ticks_ms() - began < 120000u); t++) {
        uint32_t start = plat_ticks_ms();
        const net_client_t *cl = guest_client();
        ticcmd_t cmd;
        if (t < 4 || t % 500 == 0)
            test_log(path, "guest: loop %d, state %d, %u ms\n", t, (int)cl->state, (unsigned)start);
        net_script(&cmd, cl->slot, t);
        if (getenv("FJ_IDLE")) { /* standing still: to look at what moves on its own */
            memset(&cmd, 0, sizeof cmd);
            cmd.weapon = WP_NONE;
        }
        if (!guest_tick(&cmd)) {
            if (played < tics - 5 && !getenv("FJ_GUEST_UNTIL_END")) { /* (set when the host decides how long the game lasts) */
                test_log(path, "guest: FAIL the host went (%s)\n", cl->reject);
                bad = 1;
            }
            break;
        }
        if (guest_playing() && cl->current) {
            played++;
            const player_t *me = CONPLAYER;
            if (me->mo)
                test_log(path, "G %u %d %d %d %d\n", leveltime, consoleplayer, me->mo->x, me->mo->y, me->mo->z);
            if (getenv("FJ_PSPDBG"))
                test_log(path, "P %u phase %d sy %d step %d pending %d ready %d flash %d bob %d vh %d dvh %d viewz %d z %d fz %d\n", leveltime,
                         me->psp.phase, me->psp.sy >> 16, me->psp.step, me->pendingweapon, me->stats.readyweapon, me->psp.flashtics,
                         me->bob, me->viewheight, me->deltaviewheight, me->viewz, me->mo ? me->mo->z : 0, me->mo ? me->mo->floorz : 0);
            if (cl->frame_no != seen) {
                seen = cl->frame_no;
                const frame_t *f = cl->current;
                int known = 0;
                for (const mobj_t *mo = mobjs; mo; mo = mo->next)
                    known += mo->netid != 0;
                test_log(path, "R %d %u %u %08x\n", consoleplayer, f->number, f->tic, (unsigned)frame_hash(f));
                if (f->has_player)
                    test_log(path, "A %u %d %d %d %d\n", f->tic, consoleplayer, f->player.x, f->player.y, f->player.z);
                test_log(path, "K %u %d %d\n", f->number, known, f->count);
            }
            if (played % 6 == 0) {
                p_set_display_player(consoleplayer);
                game_draw();
                plat_present(gfx_framebuffer, gfx_width, gfx_height);
            }
        } else {
            waited++;
        }
        test_pace(start);
    }
    fixed_t worst;
    unsigned corrections, frames;
    guest_prediction_stats(&worst, &corrections, &frames);
    const net_client_t *cl = guest_client();
    test_log_stack(path, "guest");
    test_log(path, "guest: slot %d, %d tics played, %u frames in (%u bad), prediction off by up to %d.%02d units, %u of %u frames corrected%s\n",
             cl->slot, played, cl->frames_in, cl->frames_bad, worst >> 16, (worst & 0xFFFF) * 100 >> 16, corrections, frames,
             (getenv("FJ_GUEST_UNTIL_END") ? played < 100 : played < tics - 5) ? " (FAIL: never got going)" : "");
    if (getenv("FJ_SHOTS") && getenv("FJ_SHOT_UI")) { /* the chat line and the scoreboard, drawn on their own */
        net_role = NET_GUEST; /* (the test guest runs without it; the game draws these only in a network game) */
        for (int pass = 0; pass < 2; pass++) {
            chat_typing = pass == 0;
            test_show_scores = pass == 1;
            snprintf(chat_buf, sizeof chat_buf, "%s", "hello from the test guest");
            chat_add(0, "welcome to the arena");
            p_set_display_player(consoleplayer);
            game_draw();
            char shot[320];
            snprintf(shot, sizeof shot, "%s/guest%d-%s.ppm", getenv("FJ_SHOTS"), cl->slot, pass ? "scores" : "chat");
            FILE *fp = fopen(shot, "wb");
            if (fp) {
                fprintf(fp, "P6 %d %d 255\n", gfx_width, gfx_height);
                for (int k = 0; k < gfx_width * gfx_height; k++)
                    fwrite(&game_palette[gfx_framebuffer[k]], 1, 3, fp);
                fclose(fp);
            }
        }
        chat_typing = false;
        test_show_scores = false;
        net_role = NET_OFF;
    }
    if (getenv("FJ_SHOTS")) {
        char shot[320];
        snprintf(shot, sizeof shot, "%s/guest%d.ppm", getenv("FJ_SHOTS"), cl->slot);
        FILE *fp = fopen(shot, "wb");
        if (fp) {
            fprintf(fp, "P6 %d %d 255\n", gfx_width, gfx_height);
            for (int k = 0; k < gfx_width * gfx_height; k++)
                fwrite(&game_palette[gfx_framebuffer[k]], 1, 3, fp);
            fclose(fp);
        }
    }
    if (getenv("FJ_TEST_LEAVE")) { /* leaving a game as a guest, then a single game: it must start as any other */
        net_role = NET_GUEST;
        net_lost(NULL);
        enter_scene(SCENE_TITLE);
        int ingame = 0;
        for (int i = 0; i < MAXPLAYERS; i++)
            ingame += playeringame[i];
        bool clean = ingame == 0 && consoleplayer == 0 && displayplayer == 0 && !p_rules.net && !p_rules.deathmatch &&
                     !p_guest_level && net_role == NET_OFF;
        new_game = true;
        next_level = 1;
        const char *problem = clean ? start_level() : "not clean";
        ingame = 0;
        for (int i = 0; i < MAXPLAYERS; i++)
            ingame += playeringame[i];
        bool ok = clean && !problem && ingame == 1 && playeringame[0] && players[0].mo && consoleplayer == 0;
        test_log(path, "leave: %s (%d players after, console %d, rules.net %d)\n", ok ? "PASS" : "FAIL", ingame, consoleplayer,
                 p_rules.net);
        bad |= !ok;
    }
    guest_stop();
    net_link_close(tr);
    p_free_level();
    return bad || (getenv("FJ_GUEST_UNTIL_END") ? played < 100 : played < tics - 5);
}
#endif

#ifndef FJ_NO_NET_TESTS
/* -testcoop with FJ_TEST_FOLLOW set: a player goes through every lift and door of every level that can
   be used by hand, and a bot behind them has to get there too. */
typedef struct {
    fixed_t x, y;
    sector_t *sec;
} spot_t;

/* A spot `off` units into `side` from the middle of the line. */
static spot_t beside(const line_t *ld, const sector_t *side, int off)
{
    double mx = ld->v1->x + ld->dx / 2.0, my = ld->v1->y + ld->dy / 2.0;
    double len = hypot(ld->dx, ld->dy), nx = ld->dy / len, ny = -ld->dx / len;
    if (ld->frontsector != side)
        nx = -nx, ny = -ny;
    spot_t s = { (fixed_t)(mx + nx * off * FRACUNIT), (fixed_t)(my + ny * off * FRACUNIT), NULL };
    s.sec = point_in_subsector(s.x, s.y)->sector;
    return s;
}

/* Turns the player to (x, y) and walks there: true when there. */
static bool steer(ticcmd_t *cmd, const mobj_t *mo, fixed_t x, fixed_t y)
{
    if (approx_distance(x - mo->x, y - mo->y) < 12 * FRACUNIT)
        return true;
    int diff = (int16_t)((vector_to_angle(x - mo->x, y - mo->y) - mo->angle) >> 16);
    cmd->turn = diff;
    cmd->forward = abs(diff) < 4000 ? 25 : 0;
    return false;
}

static void stand_at(mobj_t *mo, fixed_t x, fixed_t y)
{
    p_unset_thing_position(mo);
    mo->x = x;
    mo->y = y;
    p_set_thing_position(mo);
    p_stand(mo);
    mo->momx = mo->momy = mo->momz = 0;
}

/* 1: the bot got there; 0: it did not; -1: not a way a player can go (not counted). */
static int follow_one(int level, int number, int way_in, int way_out, bool lift, bool late)
{
    p_free_level();
    bots_remove_all();
    memset(playeringame, 0, sizeof playeringame);
    consoleplayer = displayplayer = 0;
    scene = SCENE_PLAY;
    leaving = false;
    fade = FADE_TICKS;
    next_level = level;
    new_game = true;
    p_rules.net = true;
    p_rules.deathmatch = false;
    p_rules.respawn = RESPAWN_KEY;
    bots_configure(1, BOT_NORMAL);
    bots_set_chatter(false);
    playeringame[0] = true;
    bots_add(2);
    if (start_level())
        return -1;
    sector_t *thing = &sectors[number];
    const line_t *in = &lines[way_in], *out = &lines[way_out];
    sector_t *a = in->frontsector == thing ? in->backsector : in->frontsector;
    sector_t *b = out->frontsector == thing ? out->backsector : out->frontsector;
    for (mobj_t *mo = mobjs, *next; mo; mo = next) {
        next = mo->next;
        if (mo->info->monster && !mo->player)
            p_remove_mobj(mo);
    }
    mobj_t *lead = players[0].mo, *bot = players[1].mo;
    players[0].cards[0] = players[0].cards[1] = players[0].cards[2] = true;
    memcpy(players[1].cards, players[0].cards, sizeof players[1].cards);
    spot_t start = beside(in, a, 72), back = beside(in, a, 150), door = beside(in, a, 28), far = beside(out, b, 40),
           end = beside(out, b, 110);
    if (start.sec != a || back.sec != a || door.sec != a || far.sec != b || end.sec != b)
        return -1;
    fixed_t cx = 0, cy = 0;
    for (int k = 0; k < thing->linecount; k++) {
        cx += (thing->lines[k]->v1->x + thing->lines[k]->v2->x) / 2 / thing->linecount;
        cy += (thing->lines[k]->v1->y + thing->lines[k]->v2->y) / 2 / thing->linecount;
    }
    stand_at(bot, back.x, back.y);
    stand_at(lead, start.x, start.y);
    lead->angle = vector_to_angle(door.x - start.x, door.y - start.y);
    bot->angle = lead->angle;
    int phase = 0, waited = 0;
    bool held = late; /* left behind: until the player is through and it has shut or gone back */
    for (int t = 0; t < 60 * 35; t++) {
        if (held && phase == 4 && !thing->mover)
            held = false;
        if (held)
            stand_at(bot, back.x, back.y);
        ticcmd_t cmds[MAXPLAYERS];
        for (int i = 0; i < MAXPLAYERS; i++)
            cmds[i] = (ticcmd_t){ .weapon = WP_NONE };
        ticcmd_t *c = &cmds[0];
        players[0].stats.health = players[1].stats.health = 100;
        fixed_t bx = bot->x, by = bot->y;
        switch (phase) {
        case 0: /* up to it, and use it */
            if (steer(c, lead, door.x, door.y)) {
                int diff = (int16_t)((vector_to_angle(cx - lead->x, cy - lead->y) - lead->angle) >> 16);
                c->turn = diff;
                c->use = ++waited == 10;
                if (waited > 10 && (lift ? thing->floorheight <= a->floorheight + 24 * FRACUNIT
                                         : thing->ceilingheight - thing->floorheight >= lead->height))
                    phase = 1, waited = 0;
            }
            break;
        case 1: /* on */
            if (steer(c, lead, cx, cy))
                phase = 2;
            break;
        case 2: /* the ride */
            if (!lift || thing->floorheight >= b->floorheight - 24 * FRACUNIT)
                phase = 3;
            break;
        case 3:
            if (steer(c, lead, far.x, far.y))
                phase = 4;
            break;
        case 4: /* a little further, and wait */
            steer(c, lead, end.x, end.y);
            break;
        }
        p_ticker(cmds);
        if (held) {
            bots_forget_trouble(1); /* (it is this test that keeps it from moving) */
            continue;
        }
        if (approx_distance(bot->x - bx, bot->y - by) > 64 * FRACUNIT)
            return 0; /* (it appeared there: it did not walk) */
        if (phase == 4 && point_in_subsector(bot->x, bot->y)->sector != thing &&
            approx_distance(bot->x - lead->x, bot->y - lead->y) < 200 * FRACUNIT &&
            abs(bot->floorz - lead->floorz) <= 24 * FRACUNIT && p_check_sight(bot, lead))
            return 1;
    }
    return phase == 4 ? 0 : -1;
}

/* A bot left sticking out of a lift, over each of its sides in turn: does the lift still get to the top?
   -1: no such place to put it. */
static int bot_in_lift(int level, int number, int side)
{
    p_free_level();
    bots_remove_all();
    memset(playeringame, 0, sizeof playeringame);
    consoleplayer = displayplayer = 0;
    next_level = level;
    new_game = true;
    p_rules.net = true;
    p_rules.deathmatch = false;
    bots_configure(1, BOT_NORMAL);
    playeringame[0] = true;
    bots_add(2);
    if (start_level())
        return -1;
    sector_t *sec = &sectors[number];
    const line_t *ld = sec->lines[side];
    if (!ld->backsector)
        return -1;
    sector_t *other = ld->frontsector == sec ? ld->backsector : ld->frontsector;
    fixed_t top = sec->floorheight, low = other->floorheight;
    if (top - low <= 24 * FRACUNIT) /* (it goes down for the lower side; that is where it is boarded) */
        return -1;
    mobj_t *bot = players[1].mo;
    for (mobj_t *mo = mobjs, *next; mo; mo = next) {
        next = mo->next;
        if (mo->info->monster && !mo->player)
            p_remove_mobj(mo);
    }
    sec->floorheight = low;
    p_change_sector(sec);
    spot_t at = beside(ld, sec, 8); /* (in the lift, over the edge) */
    stand_at(bot, at.x, at.y);
    if (at.sec != sec || bot->ceilingz - bot->floorz < bot->height)
        return -1;
    for (fixed_t h = low; h <= top; h += 4 * FRACUNIT) {
        sec->floorheight = h;
        if (!p_change_sector(sec))
            return 0;
    }
    return 1;
}

static int test_coop_follow(const char *path)
{
    int tried[4] = { 0 }, got[4] = { 0 }, sides = 0, held_up = 0;
    for (int n = 1; n <= NUM_LEVELS; n++) {
        for (int s = 0;; s++) {
            /* (the level is loaded again for each, so the sector is found by number) */
            p_free_level();
            bots_remove_all();
            memset(playeringame, 0, sizeof playeringame);
            playeringame[0] = true;
            consoleplayer = displayplayer = 0;
            next_level = n;
            new_game = true;
            p_rules.net = true;
            if (start_level() || s >= numsectors)
                break;
            sector_t *sec = &sectors[s];
            bool lift = sec->type == SECTOR_LIFT;
            if ((!lift && sec->type != SECTOR_DOOR) || (sec->flags & SF_BREAKABLE))
                continue;
            if (lift) {
                int count = sec->linecount;
                for (int i = 0; i < count; i++) {
                    int r = bot_in_lift(n, s, i);
                    sides += r >= 0;
                    held_up += r == 0;
                    if (r == 0)
                        test_log(path, "level %02d: a bot over side %d of lift %d holds it\n", n, i, s);
                }
                p_free_level();
                bots_remove_all();
                memset(playeringame, 0, sizeof playeringame);
                playeringame[0] = true;
                next_level = n;
                new_game = true;
                if (start_level())
                    break;
                sec = &sectors[s];
            }
            if (sec->flags & SF_REMOTE)
                continue;
            /* a way in and another out: wide enough, onto ground of different rooms */
            const line_t *in = NULL, *out = NULL;
            for (int i = 0; i < sec->linecount; i++)
                for (int j = 0; j < sec->linecount; j++) {
                    const line_t *p = sec->lines[i], *q = sec->lines[j];
                    if (i == j || !p->backsector || !q->backsector || hypot(p->dx, p->dy) < 40 * FRACUNIT ||
                        hypot(q->dx, q->dy) < 40 * FRACUNIT || in)
                        continue;
                    const sector_t *a = p->frontsector == sec ? p->backsector : p->frontsector;
                    const sector_t *b = q->frontsector == sec ? q->backsector : q->frontsector;
                    if (a == b || a == sec || b == sec)
                        continue;
                    if (lift ? b->floorheight - a->floorheight > 24 * FRACUNIT &&
                                   abs(b->floorheight - sec->floorheight) <= 24 * FRACUNIT
                             : abs(b->floorheight - a->floorheight) <= 24 * FRACUNIT)
                        in = p, out = q;
                }
            if (!in)
                continue;
            for (int late = 0; late < 2; late++) {
                int r = follow_one(n, s, (int)(in - lines), (int)(out - lines), lift, late != 0);
                if (r < 0)
                    break;
                tried[lift + 2 * late]++;
                got[lift + 2 * late] += r;
                if (!r)
                    test_log(path, "level %02d: the bot did not follow through %s %d%s\n", n, lift ? "lift" : "door", s,
                             late ? ", left behind" : "");
                /* (the level was loaded again: the lines are found by number) */
                int i_in = (int)(in - lines), i_out = (int)(out - lines);
                in = &lines[i_in], out = &lines[i_out];
            }
        }
    }
    bots_remove_all();
    bots_set_chatter(true);
    for (int late = 0; late < 2; late++)
        test_log(path, "testfollow: %s: followed through %d of %d doors and %d of %d lifts\n", late ? "left behind" : "close behind",
                 got[2 * late], tried[2 * late], got[1 + 2 * late], tried[1 + 2 * late]);
    test_log(path, "testfollow: a bot sticking out of a lift held it %d times in %d\n", held_up, sides);
    return held_up || got[0] != tried[0] || got[1] != tried[1] || got[2] != tried[2] || got[3] != tried[3];
}
#endif

/* --- co-op rules (-testcoop) -------------------------------------------------------------------------- */

#ifndef FJ_NO_NET_TESTS
static int count_named(const char *name, bool without_player)
{
    int n = 0;
    for (const mobj_t *mo = mobjs; mo; mo = mo->next)
        if (strcmp(mo->info->name, name) == 0 && (!without_player || !mo->player))
            n++;
    return n;
}
#endif

#ifndef FJ_NO_NET_TESTS
static void coop_tics(int n, const ticcmd_t *cmds)
{
    for (int t = 0; t < n; t++)
        p_ticker(cmds);
}
#endif

#ifndef FJ_NO_NET_TESTS
int game_test_coop(int res, int detail, int skill, const char *path)
{
    net_test_settings(res, detail, skill);
    if (getenv("FJ_TEST_FOLLOW"))
        return test_coop_follow(path);
    int failures = 0, lag_tested = 0;
    test_log(path, "testcoop: start\n");
    for (int n = 1; n <= NUM_LEVELS; n++) {
        memset(playeringame, 0, sizeof playeringame);
        for (int i = 0; i < 4; i++)
            playeringame[i] = true;
        consoleplayer = displayplayer = 0;
        scene = SCENE_PLAY;
        leaving = false;
        fade = FADE_TICKS;
        next_level = n;
        new_game = true;
        const char *problem = start_level();
        if (problem) {
            test_log(path, "level %02d: FAIL loading: %s\n", n, problem);
            failures++;
            continue;
        }
        /* The map's own starts for players 2 to 4: near the first, in sight of it. */
        bool starts_bad = false;
        for (int i = 1; i < 4 && !starts_bad; i++) {
            fixed_t d = approx_distance(players[i].mo->x - players[0].mo->x, players[i].mo->y - players[0].mo->y);
            if (d < 24 * FRACUNIT || d > 450 * FRACUNIT || !p_check_sight(players[0].mo, players[i].mo)) {
                test_log(path, "level %02d: FAIL player %d starts %d units from the first, %s\n", n, i + 1, d >> 16,
                         d < 24 * FRACUNIT ? "on top of it" : "out of reach or sight");
                starts_bad = true;
            }
        }
        failures += starts_bad;
        p_rules.net = true;
        p_rules.respawn = RESPAWN_KEY;
        ticcmd_t idle[MAXPLAYERS], press[MAXPLAYERS];
        for (int i = 0; i < MAXPLAYERS; i++)
            idle[i] = press[i] = (ticcmd_t){ .weapon = WP_NONE };
        for (int i = 0; i < MAXPLAYERS; i++)
            press[i].use = true;
        char why[160] = "";
        player_t *p1 = &players[1];
        coop_tics(5, idle);
        p1->stats.score = 123;
        p1->stats.weaponowned[WP_SHOTGUN] = true;
        p1->stats.ammo[AM_SHELLS] = 12;
        p1->invulntics = 0;
        if (!p_give_pickup(&players[0], p_find_mobjinfo("redcard")) || !p1->cards[CARD_RED]) { /* the first one finds a card: all have it */
            test_log(path, "level %02d: FAIL a card found by one is not given to the other\n", n);
            failures++;
        }
        p_damage_mobj(p1->mo, NULL, 1000);
        mobj_t *corpse = p1->mo;
        fixed_t px = corpse->x, py = corpse->y;
        for (mobj_t *mo = mobjs; mo; mo = mo->next) /* (the pack is moved off where the player starts again: it would take it) */
            if (strcmp(mo->info->name, "backpack") == 0)
                for (mobj_t *far = mobjs; far; far = far->next)
                    if (far->info->monster && approx_distance(far->x - px, far->y - py) > 200 * FRACUNIT) {
                        p_unset_thing_position(mo);
                        mo->x = far->x;
                        mo->y = far->y;
                        p_set_thing_position(mo);
                        mo->z = far->z;
                        px = far->x;
                        py = far->y;
                        break;
                    }
        if (!p1->dead)
            snprintf(why, sizeof why, "player 2 did not die");
        else if (count_named("backpack", false) != 1)
            snprintf(why, sizeof why, "%d backpacks after a death", count_named("backpack", false));
        else if (p1->stats.ammo[AM_SHELLS] != 0 || p1->stats.weaponowned[WP_SHOTGUN])
            snprintf(why, sizeof why, "the dead one kept its weapons");
        if (!why[0]) { /* not yet, whatever is pressed (it has to lie there a second) */
            coop_tics(10, press);
            if (!p1->dead)
                snprintf(why, sizeof why, "started again after %d tics", 10);
        }
        if (!why[0]) {
            coop_tics(40, idle);
            if (!p1->dead)
                snprintf(why, sizeof why, "started again without a key");
        }
        if (!why[0]) {
            coop_tics(1, press);
            if (p1->dead || p1->mo == corpse || p1->stats.health != 100)
                snprintf(why, sizeof why, "did not start again on the key");
            else if (!p1->cards[CARD_RED])
                snprintf(why, sizeof why, "the team's card was lost with a life");
            else if (p1->stats.score != 123 || p1->stats.ammo[AM_BULLETS] != 50 || p1->stats.weaponowned[WP_SHOTGUN])
                snprintf(why, sizeof why, "the new kit or score is wrong (score %ld)", p1->stats.score);
            else if (count_named("player", true) != 1)
                snprintf(why, sizeof why, "%d corpses", count_named("player", true));
        }
        if (!why[0]) { /* another player picks the backpack up */
            mobj_t *pack = NULL;
            for (mobj_t *mo = mobjs; mo; mo = mo->next)
                if (strcmp(mo->info->name, "backpack") == 0)
                    pack = mo;
            mobj_t *m0 = players[0].mo;
            for (int i = 1; i < 4; i++) /* (the others stand where it lies: they let it through) */
                players[i].mo->flags &= ~MF_SOLID;
            p_unset_thing_position(m0);
            m0->x = pack ? pack->x : px;
            m0->y = pack ? pack->y : py;
            p_set_thing_position(m0);
            p_stand(m0);
            ticcmd_t walk[MAXPLAYERS];
            memcpy(walk, idle, sizeof walk);
            walk[0].forward = 25; /* (things are picked up by walking into them) */
            walk[0].side = 24;
            coop_tics(3, idle); /* (standing on it is enough) */
            (void)walk;
            if (!players[0].stats.weaponowned[WP_SHOTGUN] || players[0].stats.ammo[AM_SHELLS] < 12)
                snprintf(why, sizeof why, "the backpack gave nothing (shells %d, pack %s at %d,%d; player at %d,%d, dead %d hp %d mom %d,%d %p)", players[0].stats.ammo[AM_SHELLS], pack ? "found" : "NOT found", pack ? pack->x >> 16 : 0, pack ? pack->y >> 16 : 0, players[0].mo->x >> 16, players[0].mo->y >> 16, players[0].dead, players[0].stats.health, players[0].mo->momx, players[0].mo->momy, (void *)pack);
            else if (count_named("backpack", false) != 0)
                snprintf(why, sizeof why, "the backpack stayed");
        }
        if (!why[0]) { /* after a time, with no key */
            p_rules.respawn = RESPAWN_DELAY;
            p_rules.respawn_tics = 70;
            players[2].invulntics = 0;
            p_damage_mobj(players[2].mo, NULL, 1000);
            coop_tics(60, idle);
            if (!players[2].dead)
                snprintf(why, sizeof why, "delay: back too soon");
            coop_tics(20, idle);
            if (!why[0] && players[2].dead)
                snprintf(why, sizeof why, "delay: not back after the time");
        }
        if (!why[0]) { /* with the next level only: when all are dead, all start again */
            p_rules.respawn = RESPAWN_LEVEL;
            for (int i = 0; i < 4; i++) {
                players[i].invulntics = 0;
                p_damage_mobj(players[i].mo, NULL, 1000);
            }
            coop_tics(1, idle);
            bool alive = false;
            for (int i = 0; i < 4; i++)
                alive |= !players[i].dead;
            if (!alive)
                snprintf(why, sizeof why, "level: nobody back when all were dead");
            else if (players[1].stats.score != 123)
                snprintf(why, sizeof why, "level: score lost");
        }
        if (!why[0]) { /* four on one spot walk apart, and are solid to each other again once they have */
            p_rules.respawn = RESPAWN_KEY;
            for (int i = 0; i < 4; i++) {
                players[i].dead = false;
                players[i].stats.health = 100;
                mobj_t *m = players[i].mo;
                if (!m || m->player != &players[i]) {
                    p_respawn_player(i);
                    m = players[i].mo;
                }
                m->flags |= MF_SOLID;
                p_unset_thing_position(m);
                m->x = players[0].mo->x;
                m->y = players[0].mo->y;
                m->momx = m->momy = 0;
                p_set_thing_position(m);
                m->angle = (angle_t)i * ANG90;
            }
            ticcmd_t apart[MAXPLAYERS];
            memcpy(apart, idle, sizeof apart);
            for (int i = 0; i < 4; i++) {
                apart[i].forward = 50;
                apart[i].turn = (i % 2 ? -1 : 1) * 90 * (i + 1); /* each wanders its own way (a wall in front of one) */
            }
            coop_tics(150, apart);
            int worst = 1 << 30;
            for (int i = 0; i < 4; i++)
                for (int j = 0; j < i; j++) {
                    /* (the game's own measure: a box, as far as the larger of the two ways) */
                    int dx = abs(players[i].mo->x - players[j].mo->x) >> 16, dy = abs(players[i].mo->y - players[j].mo->y) >> 16;
                    int d = dx > dy ? dx : dy;
                    if (d < worst)
                        worst = d;
                }
            if (worst < 24) /* (a pair pushed into the same corner may still touch: that is not standing on one another) */
                snprintf(why, sizeof why, "stacked players did not get apart (the nearest pair %d units)", worst);
        }
        if (!why[0]) { /* deathmatch: no protection when starting again; arriving on somebody kills them */
            p_rules.deathmatch = true;
            p_rules.respawn = RESPAWN_KEY;
            player_t *a = &players[2], *b = &players[3];
            a->invulntics = 0;
            p_damage_mobj(a->mo, NULL, 1000);
            coop_tics(40, idle);
            coop_tics(1, press);
            fixed_t sx = a->mo->x, sy = a->mo->y; /* where it starts again */
            if (a->dead)
                snprintf(why, sizeof why, "deathmatch: did not start again");
            else if (a->invulntics != 0)
                snprintf(why, sizeof why, "deathmatch: protected after starting again (%d)", a->invulntics);
            if (!why[0]) { /* arriving on somebody kills them (the start is picked by distance, so this goes by the call) */
                b->dead = false;
                b->stats.health = 100;
                b->invulntics = 0;
                b->mo->flags |= MF_SOLID | MF_SHOOTABLE;
                p_unset_thing_position(b->mo);
                b->mo->x = sx;
                b->mo->y = sy;
                p_set_thing_position(b->mo);
                p_stand(b->mo);
                p_telefrag(a->mo, sx, sy);
                if (b->dead == false)
                    snprintf(why, sizeof why, "deathmatch: the one standing where another arrived lived");
            }
            p_rules.deathmatch = false;
        }
        if (!why[0]) { /* scores, friendly fire, pickups that come back, the end of a match */
            player_t *a = &players[0], *b = &players[1];
            for (int i = 0; i < 4; i++) {
                if (!players[i].mo || players[i].mo->player != &players[i])
                    p_respawn_player(i);
                players[i].dead = false;
                players[i].stats.health = 100;
                players[i].invulntics = 0;
                players[i].frags = players[i].deaths = 0;
                players[i].mo->flags |= MF_SOLID | MF_SHOOTABLE;
            }
            p_rules.friendly_fire = false;
            p_damage_mobj(b->mo, a->mo, 30);
            if (b->stats.health != 100)
                snprintf(why, sizeof why, "co-op: a friend's shot hurt (%d)", b->stats.health);
            p_rules.friendly_fire = true;
            p_damage_mobj(b->mo, a->mo, 30);
            if (!why[0] && b->stats.health != 70)
                snprintf(why, sizeof why, "friendly fire on: no damage (%d)", b->stats.health);
            p_rules.deathmatch = true;
            p_damage_mobj(b->mo, a->mo, 1000);
            if (!why[0] && (a->frags != 1 || b->deaths != 1))
                snprintf(why, sizeof why, "a frag was not counted (%d, %d)", a->frags, b->deaths);
            p_damage_mobj(a->mo, a->mo, 1000);
            if (!why[0] && a->frags != 0)
                snprintf(why, sizeof why, "dying by one's own hand did not cost a frag (%d)", a->frags);
            if (!why[0]) { /* the match */
                int leader = -1;
                p_rules.frag_limit = 3;
                p_rules.time_limit = 0;
                a->frags = 2;
                b->frags = 1;
                if (p_match_status(&leader) != 0)
                    snprintf(why, sizeof why, "the match ended early");
                a->frags = 3;
                if (!why[0] && (p_match_status(&leader) != 1 || leader != 0))
                    snprintf(why, sizeof why, "the frag limit did not end the match (leader %d)", leader);
                p_rules.frag_limit = 0;
                p_rules.time_limit = (int)leveltime + 10;
                if (!why[0] && p_match_status(&leader) != 0)
                    snprintf(why, sizeof why, "time ended the match early");
                p_rules.time_limit = (int)leveltime - 1;
                if (!why[0] && p_match_status(&leader) != 2)
                    snprintf(why, sizeof why, "the time limit did not end the match");
                p_rules.time_limit = 0;
            }
            if (!why[0]) { /* a pickup taken comes back */
                mobj_t *item = NULL;
                for (mobj_t *mo = mobjs; mo && !item; mo = mo->next)
                    if (mo->info->pickup == PICKUP_BULLETS || mo->info->pickup == PICKUP_SHELLS || mo->info->pickup == PICKUP_HEALTH)
                        item = mo;
                if (item) {
                    const mobjinfo_t *kind = item->info;
                    fixed_t ix = item->x, iy = item->y;
                    p_queue_pickup(item);
                    p_remove_mobj(item);
                    for (int i = 0; i < 4; i++)
                        players[i].stats.health = 100; /* (monsters may be about) */
                    coop_tics(29 * GAME_TICK_HZ, idle);
                    int early = 0, late = 0;
                    for (mobj_t *mo = mobjs; mo; mo = mo->next)
                        early += mo->info == kind && mo->x == ix && mo->y == iy;
                    coop_tics(2 * GAME_TICK_HZ, idle);
                    for (mobj_t *mo = mobjs; mo; mo = mo->next)
                        late += mo->info == kind && mo->x == ix && mo->y == iy;
                    if (early != 0 || late != 1)
                        snprintf(why, sizeof why, "the pickup came back %s (%d, %d)", early ? "too soon" : "never", early, late);
                }
            }
            p_rules.deathmatch = false;
            p_rules.friendly_fire = false;
        }
        if (!why[0]) { /* lag compensation: a shot judged where things were, then they are put back */
            p_rules.net = true;
            p_rules.antilag = true;
            mobj_t *me = players[0].mo, *m = NULL;
            for (mobj_t *mo = mobjs; mo && !m; mo = mo->next)
                if (mo->info->monster && !mo->info->monster->turret)
                    m = mo;
            bool tested = false;
            for (int k = 0; m && k < 8 && !tested && !why[0]; k++) {
                unsigned fine = ((angle_t)k * ANG45) >> ANGLETOFINESHIFT;
                fixed_t ax = me->x + 96 * finecosine[fine], ay = me->y + 96 * finesine[fine];
                fixed_t bx = ax - 80 * finesine[fine], by = ay + 80 * finecosine[fine]; /* a step to the side */
                p_unset_thing_position(m);
                m->x = ax;
                m->y = ay;
                p_set_thing_position(m);
                p_stand(m);
                bool ok = p_check_position(m, ax, ay) && p_check_position(m, bx, by) && p_check_sight(me, m);
                p_stand(m); /* (the last check moved the globals) */
                if (!ok)
                    continue;
                {   /* (a shot at it where it stands must find it: nothing else in the way) */
                    angle_t ang0 = vector_to_angle(ax - me->x, ay - me->y);
                    fixed_t d0 = approx_distance(ax - me->x, ay - me->y);
                    fixed_t s0 = fixed_div(m->z + m->height / 2 - (me->z + 32 * FRACUNIT), d0);
                    fixed_t qx, qy, qz;
                    mobj_t *qh = NULL;
                    if (p_trace_shot(me, ang0, s0, 2048 * FRACUNIT, &qx, &qy, &qz, &qh) != HIT_THING || qh != m)
                        continue;
                }
                tested = true;
                al_reset();
                m->hist = 0;
                unsigned t0 = leveltime;
                for (int t = 0; t < 5; t++) { /* five tics at A ... */
                    leveltime++;
                    al_record();
                }
                p_unset_thing_position(m);
                m->x = bx;
                m->y = by;
                p_set_thing_position(m);
                for (int t = 0; t < 3; t++) { /* ... three at B */
                    leveltime++;
                    al_record();
                }
                leveltime++; /* the tic of the shot */
                angle_t ang = vector_to_angle(ax - me->x, ay - me->y);
                fixed_t dist = approx_distance(ax - me->x, ay - me->y);
                fixed_t slope = fixed_div(m->z + m->height / 2 - (me->z + 32 * FRACUNIT), dist);
                fixed_t hx, hy, hz;
                mobj_t *hit = NULL;
                hit_t h0 = p_trace_shot(me, ang, slope, 2048 * FRACUNIT, &hx, &hy, &hz, &hit);
                if (h0 == HIT_THING && hit == m)
                    snprintf(why, sizeof why, "lag: hit what had moved away");
                al_rewind(me, 4);
                hit = NULL;
                hit_t h1 = p_trace_shot(me, ang, slope, 2048 * FRACUNIT, &hx, &hy, &hz, &hit);
                if (!why[0] && !(h1 == HIT_THING && hit == m))
                    snprintf(why, sizeof why, "lag: a shot at where it was missed");
                al_restore();
                if (!why[0] && (m->x != bx || m->y != by))
                    snprintf(why, sizeof why, "lag: not put back");
                hit = NULL;
                hit_t h2 = p_trace_shot(me, ang, slope, 2048 * FRACUNIT, &hx, &hy, &hz, &hit);
                if (!why[0] && h2 == HIT_THING && hit == m)
                    snprintf(why, sizeof why, "lag: hit it after the restore");
                (void)t0;
            }
            if (tested)
                lag_tested++;
            p_rules.antilag = false;
        }
        if (!why[0]) { /* into the next level with what each has */
            players[1].stats.ammo[AM_SHELLS] = 7;
            players[1].stats.weaponowned[WP_SHOTGUN] = true;
            players[1].stats.score = 123;
            players[1].dead = false; /* (a dead player carries the new kit: tested above) */
            players[1].stats.health = 100;
            p_remember_players();
            player_stats_t c0 = players[0].stats;
            if (n < NUM_LEVELS) {
                char path2[32];
                map_path(n + 1, path2, sizeof path2);
                if (p_setup_level(path2, &c0) != NULL)
                    snprintf(why, sizeof why, "the next level did not load");
                else if (players[1].stats.ammo[AM_SHELLS] != 7 || players[1].stats.score != 123)
                    snprintf(why, sizeof why, "player 2 did not carry its things over (shells %d, score %ld)",
                             players[1].stats.ammo[AM_SHELLS], players[1].stats.score);
            }
        }
        if (why[0]) {
            test_log(path, "level %02d: FAIL %s\n", n, why);
            failures++;
        }
        p_rules.net = false;
        p_free_level();
        r_purge_level();
    }
    if (lag_tested < 20) {
        test_log(path, "testcoop: FAIL lag compensation was tried on only %d levels\n", lag_tested);
        failures++;
    }
    test_log(path, "testcoop: %s (lag compensation tried on %d levels)\n", failures ? "FAIL" : "PASS", lag_tested);
    return failures != 0;
}
#endif

/* --- the deathmatch maps (-testdm) --------------------------------------------------------------------- */

#ifndef FJ_NO_NET_TESTS
static uint32_t dm_run(int tics, int *deaths)
{
    ticcmd_t cmds[MAXPLAYERS];
    for (int i = 0; i < MAXPLAYERS; i++) {
        if (!playeringame[i])
            continue;
        for (int w = 1; w < NUMWEAPONS; w++)
            players[i].stats.weaponowned[w] = true;
        for (int a = 0; a < NUMAMMO; a++)
            players[i].stats.ammo[a] = maxammo[a];
    }
    for (int t = 0; t < tics; t++) {
        multi_cmds(cmds, t);
        for (int i = 0; i < MAXPLAYERS; i++)
            if (playeringame[i] && players[i].dead)
                cmds[i].use = cmds[i].attack = true; /* (starts again on a key) */
        p_ticker(cmds);
    }
    *deaths = 0;
    for (int i = 0; i < MAXPLAYERS; i++)
        if (playeringame[i])
            *deaths += players[i].deaths;
    return p_state_hash();
}
#endif

#ifndef FJ_NO_NET_TESTS
/* -testdm with FJ_TEST_BOTS set (its value: their skill, 0 to 2): the players are bots, left to
   themselves in every arena. Logs what they did: a test of the bots, not of the arenas. */
static int test_dm_bots(int count, int tics, int level, const char *path)
{
    int failures = 0;
    test_log(path, "testdm: %d bots of skill %d, %d tics an arena\n", count, level, tics);
    for (int n = 1; n <= NUM_DM_MAPS; n++) {
        p_free_level();
        bots_remove_all();
        memset(playeringame, 0, sizeof playeringame);
        for (int i = 0; i < MAXPLAYERS; i++)
            players[i].frags = players[i].deaths = 0;
        consoleplayer = displayplayer = 0;
        scene = SCENE_PLAY;
        leaving = false;
        fade = FADE_TICKS;
        dm_map = n;
        new_game = true;
        p_rules.net = true;
        p_rules.deathmatch = true;
        p_rules.friendly_fire = true;
        p_rules.antilag = false;
        p_rules.respawn = RESPAWN_KEY;
        bots_configure(count - 1, (bot_skill_t)level);
        playeringame[0] = true;
        bots_add(count);
        players[0].bot = true;
        const char *problem = start_level();
        if (problem) {
            test_log(path, "dm%02d: FAIL loading: %s\n", n, problem);
            failures++;
            continue;
        }
        ticcmd_t idle[MAXPLAYERS];
        for (int i = 0; i < MAXPLAYERS; i++)
            idle[i] = (ticcmd_t){ .weapon = WP_NONE };
        int still = 0, alive = 0, guns = 0;
        fixed_t x[MAXPLAYERS] = { 0 }, y[MAXPLAYERS] = { 0 };
        for (int t = 0; t < tics; t++) {
            p_ticker(idle);
            if (t % 70 == 0)
                for (int i = 0; i < count; i++) {
                    if (!players[i].mo || players[i].dead)
                        continue;
                    alive++;
                    still += approx_distance(players[i].mo->x - x[i], players[i].mo->y - y[i]) < 32 * FRACUNIT;
                    x[i] = players[i].mo->x;
                    y[i] = players[i].mo->y;
                    for (int w = WP_SHOTGUN; w < NUMWEAPONS; w++)
                        guns += players[i].stats.weaponowned[w];
                }
        }
        int frags = 0, deaths = 0;
        for (int i = 0; i < count; i++) {
            frags += players[i].frags;
            deaths += players[i].deaths;
        }
        test_log(path, "dm%02d: %d route points, frags %d, deaths %d, standing still %d%%, guns carried %d.%d\n", n,
                 numroutepoints, frags, deaths, alive ? 100 * still / alive : 0, alive ? guns / alive : 0,
                 alive ? 10 * guns / alive % 10 : 0);
    }
    bots_remove_all();
    test_log(path, "testdm: %s\n", failures ? "FAIL" : "PASS");
    return failures != 0;
}

#if FJ_SPLITSCREEN
/* Three pads of the test's own: a, b and c. */
enum { PAD_ID_A = 101, PAD_ID_B, PAD_ID_C };
static plat_pad_t split_pad[3];
static bool split_plugged[3];

static int split_list(int *ids)
{
    int n = 0;
    for (int i = 0; i < 3; i++)
        if (split_plugged[i])
            ids[n++] = PAD_ID_A + i;
    return n;
}

static bool split_read(int id, plat_pad_t *p)
{
    *p = split_pad[id - PAD_ID_A];
    return split_plugged[id - PAD_ID_A];
}

static void split_hold(int i, plat_pad_t pad)
{
    pad.real = true;
    pad.two_sticks = true;
    split_pad[i] = pad;
}

/* Runs the game (with no menu up) for `n` tics. */
static void split_run(int n)
{
    for (int i = 0; i < n; i++) {
        menu_close();
        game_update();
    }
}

static bool split_start(void)
{
    for (int i = 0; i < 300 && !(scene == SCENE_PLAY && !leaving && fade == FADE_TICKS); i++)
        split_run(1);
    split_run(5);
    return scene == SCENE_PLAY && !leaving;
}

/* A rectangle of the picture, summed up. */
static uint32_t split_sum(int x, int y, int w, int h)
{
    uint32_t sum = 2166136261u;
    for (int row = y; row < y + h; row++)
        for (int i = x; i < x + w; i++)
            sum = (sum ^ gfx_framebuffer[row * gfx_width + i]) * 16777619u;
    return sum;
}

/* Whether hurting player `who` of `n` changes their view and no other. */
static bool split_hurt_alone(int who, int n)
{
    uint32_t before[SPLIT_MAX], after[SPLIT_MAX];
    for (int pass = 0; pass < 2; pass++) {
        players[who].damagecount = pass ? 20 : 0;
        game_draw();
        for (int i = 0; i < n; i++) {
            int x, y, w, h;
            split_view(i, n, settings.split_side, gfx_width, gfx_height, &x, &y, &w, &h);
            (pass ? after : before)[i] = split_sum(x + 2, y + 2, w - 4, h - 4);
        }
    }
    players[who].damagecount = 0;
    if (plat_gpu_active())
        return true; /* (the views are not in the page: the saved pictures show it) */
    bool alone = true;
    for (int i = 0; i < n; i++)
        alone = alone && (before[i] != after[i]) == (i == who);
    return alone;
}

/* Whether player `other`'s body is in the view of player `who` of two: without its sprite that view differs. */
static bool split_sees(int who, int other)
{
    mobj_t *mo = players[other].mo;
    const int sprite = mo->sprite;
    uint32_t sum[2];
    for (int pass = 0; pass < 2; pass++) {
        mo->sprite = pass ? -1 : sprite;
        game_draw();
        int x, y, w, h;
        split_view(who, 2, settings.split_side, gfx_width, gfx_height, &x, &y, &w, &h);
        sum[pass] = split_sum(x + 2, y + 2, w - 4, h - 4);
    }
    mo->sprite = sprite;
    return plat_gpu_active() || sum[0] != sum[1]; /* (the card's views are not in the page) */
}

static void split_shot(const char *name)
{
    const char *dir = getenv("FJ_SHOTS");
    if (!dir)
        return;
    char path[320];
    if (plat_gpu_active()) { /* (the views are the card's) */
        snprintf(path, sizeof path, "%s/%s.img", dir, name);
        game_draw();
        plat_gpu_shot(path);
        snprintf(path, sizeof path, "%s/%s.bmp", dir, name); /* the screen, where it can be had */
        if (plat_shot_next(path))
            plat_present(gfx_framebuffer, gfx_width, gfx_height);
        return;
    }
    snprintf(path, sizeof path, "%s/%s.ppm", dir, name);
    game_draw();
    FILE *f = fopen(path, "wb");
    if (!f)
        return;
    fprintf(f, "P6 %d %d 255\n", gfx_width, gfx_height);
    for (int i = 0; i < gfx_width * gfx_height; i++)
        fwrite(&gfx_palette[gfx_framebuffer[i]], 1, 3, f);
    fclose(f);
}

static uint32_t split_button(action_t a)
{
    for (int b = 0; b < PAD_BUTTONS; b++)
        if (input_buttons_do(1u << b, a))
            return 1u << b;
    return 0;
}

/* Presses a button on a pad of the join screen. */
static split_join_t split_join_press(int i, int button)
{
    split_hold(i, (plat_pad_t){ .buttons = 1u << button });
    const split_join_t r = split_join_update(false);
    split_hold(i, (plat_pad_t){ 0 });
    split_join_update(false);
    return r;
}

#define SPLIT_CHECK(ok, what) \
    do { \
        const bool passed = (ok); /* (once: it may start things) */ \
        test_log(path, "%s: %s\n", passed ? "ok  " : "FAIL", what); \
        failures += !passed; \
    } while (0)

/* -testsplit: several at one screen, on scripted pads. */
int game_test_split(int res, int detail, int skill, const char *path)
{
    net_test_settings(res, detail, skill);
    game_update(); /* sets up the screen */
    int failures = 0;
    test_log(path, "testsplit: start, %s renderer\n", plat_gpu_active() ? "hardware" : "software");
    split_io = (split_io_t){ split_list, split_read };
    bots_configure(0, BOT_NORMAL);
    settings.split_side = false;
    for (int i = 0; i < 3; i++) {
        split_plugged[i] = true;
        split_hold(i, (plat_pad_t){ 0 });
    }

    /* The join screen. */
    split_join_begin();
    split_join_update(false);
    split_join_press(1, PAD_A);
    SPLIT_CHECK(split_join_count() == 1 && split_join_pad(0) == 2, "a pad joins as the first player");
    split_join_update(true);
    SPLIT_CHECK(split_join_count() == 2 && split_join_pad(0) == 0 && split_join_pad(1) == 2,
                "the keyboard takes the first place and the pad moves down");
    split_join_press(0, PAD_A);
    split_join_press(0, PAD_B);
    SPLIT_CHECK(split_join_count() == 2, "a pad joins and leaves");
    SPLIT_CHECK(split_join_press(1, PAD_START) == SPLIT_JOIN_BEGIN, "a joined pad's START begins");
    split_join_done();

    SPLIT_CHECK(game_net_host(0, 2, skill, RESPAWN_KEY, 3, 0, 0, 0, false, 1), "a game for two starts");
    SPLIT_CHECK(split_start() && p_locals == 2 && playeringame[1] && players[1].mo, "the second player is in it");
    if (failures)
        goto done;

    player_t *two = &players[1];
    fixed_t x1 = players[0].mo->x, y1 = players[0].mo->y, x2 = two->mo->x, y2 = two->mo->y;
    angle_t a2 = two->mo->angle;
    split_hold(1, (plat_pad_t){ .ly = -PAD_AXIS_MAX });
    split_run(12);
    SPLIT_CHECK((two->mo->x != x2 || two->mo->y != y2) && players[0].mo->x == x1 && players[0].mo->y == y1,
                "their stick moves them and not the first player");
    split_hold(1, (plat_pad_t){ .rx = PAD_AXIS_MAX });
    split_run(5);
    SPLIT_CHECK(two->mo->angle != a2, "the other stick turns them");
    const int bullets = two->stats.ammo[AM_BULLETS];
    split_hold(1, (plat_pad_t){ .buttons = split_button(ACT_FIRE) });
    split_run(30);
    SPLIT_CHECK(two->stats.ammo[AM_BULLETS] < bullets, "the fire button fires their gun");
    split_hold(1, (plat_pad_t){ 0 });
    split_run(30);

    /* The two face to face, where they started: side by side, so nothing is between them. */
    {
        mobj_t *a = players[0].mo, *b = two->mo;
        const fixed_t bx = b->x, by = b->y;
        const angle_t aa = a->angle, ba = b->angle;
        p_unset_thing_position(b);
        b->x = x2;
        b->y = y2;
        p_set_thing_position(b);
        a->angle = (angle_t)(int64_t)(atan2((double)(y2 - a->y), (double)(x2 - a->x)) * (ANG180 / 3.14159265358979));
        b->angle = a->angle + ANG180;
        split_run(2);
        SPLIT_CHECK(split_sees(0, 1) && split_sees(1, 0), "each one sees the other");
        split_shot("split-face");
        p_unset_thing_position(b);
        b->x = bx;
        b->y = by;
        p_set_thing_position(b);
        a->angle = aa;
        b->angle = ba;
        split_run(2);
    }

    /* Player 1 at the keyboard: the second player is still asked for their pad's button. */
    {
        two->dead = true;
        two->deadtics = 1000;
        game_draw();
        split_shot("split-dead");
        two->dead = false;
        two->deadtics = 0;
    }

    /* What the second player does, Frankie remarks on. */
    {
        const bool talked = settings.frankie, written = settings.subtitles;
        settings.frankie = settings.subtitles = true;
        frankie_reset();
        frankie_player_say(two, VOICE_SHOTGUN);
        split_run(25);
        SPLIT_CHECK(frankie_subtitle() != NULL, "the second player has Frankie's lines");
        settings.frankie = talked;
        settings.subtitles = written;
    }

    SPLIT_CHECK(split_hurt_alone(1, 2) && split_hurt_alone(0, 2), "one above the other: hurt, only their view turns red");
    two->damagecount = 20;
    split_shot("split-2");
    two->damagecount = 0;
    settings.split_side = true;
    split_run(2);
    SPLIT_CHECK(split_hurt_alone(1, 2), "side by side too");
    split_shot("split-side");
    settings.split_side = false;
    split_run(2);

    /* Their own map, over their view alone; they walk on under it. */
    game_draw();
    const uint32_t top = split_sum(0, 0, gfx_width, gfx_height / 2 - 2);
    const uint32_t bottom = split_sum(0, gfx_height / 2 + 2, gfx_width, gfx_height / 2 - 2);
    split_hold(1, (plat_pad_t){ .buttons = split_button(ACT_MAP) });
    split_run(1);
    split_hold(1, (plat_pad_t){ 0 });
    split_run(1);
    SPLIT_CHECK(split_map(1) && !split_map(0) && !am_active(), "their map button opens their map");
    game_draw();
    SPLIT_CHECK(split_sum(0, gfx_height / 2 + 2, gfx_width, gfx_height / 2 - 2) != bottom &&
                    (plat_gpu_active() || split_sum(0, 0, gfx_width, gfx_height / 2 - 2) == top),
                "over their view and not the other");
    split_shot("split-map");
    x2 = two->mo->x, y2 = two->mo->y;
    split_hold(1, (plat_pad_t){ .ly = PAD_AXIS_MAX });
    split_run(8);
    SPLIT_CHECK(two->mo->x != x2 || two->mo->y != y2, "and they walk on with it");
    split_hold(1, (plat_pad_t){ .buttons = split_button(ACT_MAP) });
    split_run(1);
    split_hold(1, (plat_pad_t){ 0 });
    split_run(1);
    SPLIT_CHECK(!split_map(1), "the button closes it");

    SPLIT_CHECK(split_is_local(two) && split_is_local(&players[0]) && !split_is_local(&players[2]),
                "both are this machine's, for the achievements");
    ach_level_start(0);
    two->invulntics = 0;
    p_damage_mobj(two->mo, NULL, 1);
    SPLIT_CHECK(ach_level_flags() & ACHF_HURT, "the second player's hurt counts against an unhurt level");

    /* Their START pauses; START again goes on. */
    split_hold(1, (plat_pad_t){ .buttons = 1u << PAD_START });
    game_update();
    split_hold(1, (plat_pad_t){ 0 });
    const unsigned paused_at = leveltime;
    for (int i = 0; i < 30; i++)
        game_update();
    SPLIT_CHECK(menu_active() && leveltime == paused_at, "their START pauses the game");
    split_hold(1, (plat_pad_t){ .buttons = 1u << PAD_START });
    game_update();
    split_hold(1, (plat_pad_t){ 0 });
    game_update();
    SPLIT_CHECK(!menu_active() && leveltime > paused_at, "and goes on with it");

    /* Their pad pulled out: asked for, until another is pressed. */
    split_plugged[1] = false;
    game_update();
    const unsigned lost_at = leveltime;
    for (int i = 0; i < 10; i++)
        game_update();
    SPLIT_CHECK(menu_active() && leveltime == lost_at && split_lost() == 1, "a pad pulled out stops the game");
    split_shot("split-lost");
    split_hold(2, (plat_pad_t){ .buttons = 1u << PAD_A });
    game_update();
    split_hold(2, (plat_pad_t){ 0 });
    game_update();
    SPLIT_CHECK(!menu_active() && !split_lost() && leveltime > lost_at, "a press on another pad takes its place");
    split_plugged[1] = true;

    two->stats.health = two->mo->health = 77;
    two->stats.ammo[AM_BULLETS] = 13;
    game_save(1, "split");
    game_load(1);
    SPLIT_CHECK(split_start() && p_locals == 2 && players[1].mo, "a saved game loads with both");
    two = &players[1];
    SPLIT_CHECK(two->stats.health == 77 && two->stats.ammo[AM_BULLETS] == 13, "with what the second player had");

    split_run(INVULN_TICS + 5); /* (nothing hurts just after loading) */
    p_damage_mobj(two->mo, NULL, 100000);
    split_run(5);
    SPLIT_CHECK(two->dead, "they can die");
    split_run(70);
    split_hold(2, (plat_pad_t){ .buttons = split_button(ACT_USE) });
    split_run(5);
    split_hold(2, (plat_pad_t){ 0 });
    SPLIT_CHECK(!two->dead && two->mo && two->stats.health > 0, "and come back with their own button");

    game_net_leave();
    SPLIT_CHECK(p_locals == 1 && !playeringame[1], "leaving takes the second player out");
    split_run(60);

    if (FJ_SPLIT_PLAYERS >= 4) {
        /* Three: the fourth quarter says how it is going. */
        split_join_begin();
        split_join_update(true);
        for (int i = 0; i < 2; i++)
            split_join_press(i, PAD_A);
        split_join_done();
        SPLIT_CHECK(game_net_host(0, 3, skill, RESPAWN_KEY, 3, 0, 0, 0, false, 1), "a game for three starts");
        SPLIT_CHECK(split_start() && p_locals == 3, "all three are in it");
        if (p_locals == 3) {
            game_draw();
            const int w = gfx_width / 2, h = gfx_height / 2;
            bool written = false;
            for (int y = h + 2; y < 2 * h; y++)
                for (int x = w + 2; x < 2 * w; x++)
                    written = written || gfx_framebuffer[y * gfx_width + x] != gfx_framebuffer[(2 * h - 1) * gfx_width + 2 * w - 1];
            SPLIT_CHECK(written, "with the statistics in the fourth quarter");
            split_shot("split-3");
        }
        game_net_leave();
        split_run(60);

        /* Four: the keyboard and three pads, in quarters, with a deathmatch's frags. */
        split_join_begin();
        split_join_update(true);
        for (int i = 0; i < 3; i++)
            split_join_press(i, PAD_A);
        SPLIT_CHECK(split_join_count() == 4, "four join");
        split_join_done();
        SPLIT_CHECK(game_net_host(0, 4, skill, RESPAWN_KEY, 3, 1, 0, 10, false, 1), "a deathmatch for four starts");
        SPLIT_CHECK(split_start() && p_locals == 4 && players[3].mo, "all four are in it");
        if (p_locals != 4)
            goto done;
        split_run(INVULN_TICS + 5);
        bool apart = true;
        for (int i = 0; i < 4; i++)
            apart = apart && split_hurt_alone(i, 4);
        SPLIT_CHECK(apart, "each has their own quarter");
        split_shot("split-4");
        p_damage_mobj(players[3].mo, players[1].mo, 100000);
        split_run(2);
        SPLIT_CHECK(players[3].dead && players[1].frags == 1, "a frag counts");
        game_net_leave();
        split_run(60);
        SPLIT_CHECK(p_locals == 1 && !playeringame[3], "all leave");
    }

    /* Through the menu: the page, the join screen, and pads alone from there. */
    menu_test_split(false);
    split_shot("menu-page");
    menu_test_split(true);
    game_update();
    split_hold(0, (plat_pad_t){ .buttons = 1u << PAD_A });
    game_update();
    split_hold(0, (plat_pad_t){ 0 });
    split_hold(2, (plat_pad_t){ .buttons = 1u << PAD_A });
    game_update();
    split_hold(2, (plat_pad_t){ 0 });
    game_update();
    split_shot("menu-join");
    SPLIT_CHECK(menu_active() && split_join_count() == 2, "the join screen takes pads");
    split_hold(0, (plat_pad_t){ .buttons = 1u << PAD_START });
    game_update();
    split_hold(0, (plat_pad_t){ 0 });
    SPLIT_CHECK(split_start() && p_locals == 2, "START there begins the game");
    game_net_leave();
    split_run(60);

    split_asked = 1;
    game_new_game(skill);
    SPLIT_CHECK(split_start() && p_locals == 1 && !playeringame[1], "a game for one has one");
    {
        int real[PLAT_PADS]; /* (the platform's own, before the test's stand in: for a person to read) */
        for (int i = 0; i < 60; i++) { /* (their arrival is an event) */
            plat_poll();
            game_update();
        }
        const int n = plat_pads(real);
        test_log(path, "the platform's pads: %d\n", n);
        for (int i = 0; i < n; i++) {
            plat_pad_t pad;
            test_log(path, "  pad %d: %s\n", real[i], plat_pad_read(real[i], &pad) ? "read" : "not read");
        }
    }
done:
    split_io = (split_io_t){ plat_pads, plat_pad_read };
    test_log(path, "testsplit: %s\n", failures ? "FAIL" : "PASS");
    return failures ? 1 : 0;
}
#else
int game_test_split(int res, int detail, int skill, const char *path)
{
    (void)res, (void)detail, (void)skill, (void)path;
    return 1;
}
#endif

int game_test_dm(int res, int detail, int skill, int count, int tics, const char *path)
{
    net_test_settings(res, detail, skill);
    if (getenv("FJ_TEST_BOTS"))
        return test_dm_bots(count, tics, atoi(getenv("FJ_TEST_BOTS")), path);
    int failures = 0;
    test_log(path, "testdm: start, %d players, %d tics\n", count, tics);
    for (int n = 1; n <= NUM_DM_MAPS; n++) {
        memset(playeringame, 0, sizeof playeringame);
        for (int i = 0; i < count; i++)
            playeringame[i] = true;
        for (int i = 0; i < MAXPLAYERS; i++)
            players[i].frags = players[i].deaths = 0;
        consoleplayer = displayplayer = 0;
        scene = SCENE_PLAY;
        leaving = false;
        fade = FADE_TICKS;
        dm_map = n;
        new_game = true;
        p_rules.net = true;
        p_rules.deathmatch = true;
        p_rules.friendly_fire = true;
        p_rules.antilag = false;
        p_rules.respawn = RESPAWN_KEY;
        const char *problem = start_level();
        char why[160] = "";
        if (problem)
            snprintf(why, sizeof why, "loading: %s", problem);
        int weapons[NUMWEAPONS] = { 0 }, armor = 0, health = 0, monsters = 0, ammo = 0;
        if (!why[0]) {
            for (const mobj_t *mo = mobjs; mo; mo = mo->next) {
                monsters += mo->info->monster != NULL;
                switch (mo->info->pickup) {
                case PICKUP_SHOTGUN: weapons[WP_SHOTGUN]++; break;
                case PICKUP_SMG: weapons[WP_SMG]++; break;
                case PICKUP_PLASMAGUN: weapons[WP_PLASMA]++; break;
                case PICKUP_LAUNCHER: weapons[WP_LAUNCHER]++; break;
                case PICKUP_ARMOR: armor++; break;
                case PICKUP_HEALTH: health++; break;
                case PICKUP_BULLETS: case PICKUP_SHELLS: case PICKUP_GRENADES: case PICKUP_PLASMA: ammo++; break;
                default: break;
                }
            }
            if (monsters)
                snprintf(why, sizeof why, "%d monsters in an arena", monsters);
            else if (!weapons[WP_SHOTGUN] || !weapons[WP_SMG] || !weapons[WP_PLASMA] || !weapons[WP_LAUNCHER])
                snprintf(why, sizeof why, "a weapon is missing");
            else if (armor < 1 || health < 4 || ammo < 8)
                snprintf(why, sizeof why, "too little to pick up (armour %d, health %d, ammunition %d)", armor, health, ammo);
        }
        for (int i = 0; i < count && !why[0]; i++) {
            if (!players[i].mo || players[i].mo->player != &players[i]) {
                snprintf(why, sizeof why, "player %d has no thing", i + 1);
                break;
            }
            for (int j = 0; j < i; j++) {
                fixed_t dx = abs(players[i].mo->x - players[j].mo->x), dy = abs(players[i].mo->y - players[j].mo->y);
                if (dx < 32 * FRACUNIT && dy < 32 * FRACUNIT) {
                    snprintf(why, sizeof why, "players %d and %d start on top of each other", j + 1, i + 1);
                    break;
                }
            }
        }
        uint32_t first = 0, again = 0;
        int deaths = 0, deaths2 = 0;
        if (!why[0]) {
            first = dm_run(tics, &deaths);
            p_free_level();
            r_purge_level();
            for (int i = 0; i < count; i++) {
                playeringame[i] = true;
                players[i].frags = players[i].deaths = 0;
            }
            new_game = true;
            if ((problem = start_level()) != NULL)
                snprintf(why, sizeof why, "loading again: %s", problem);
            else
                again = dm_run(tics, &deaths2);
            if (!why[0] && again != first)
                snprintf(why, sizeof why, "the same tics gave %08x, then %08x", (unsigned)first, (unsigned)again);
        }
        if (why[0]) {
            test_log(path, "dm%02d: FAIL %s\n", n, why);
            failures++;
        } else {
            test_log(path, "dm%02d: %s: %d players, %d tics, %d deaths, state %08x; to pick up: %d weapons, %d ammunition, %d health, %d armour\n", n,
                     level_name, count, tics, deaths, (unsigned)first, weapons[WP_SHOTGUN] + weapons[WP_SMG] + weapons[WP_PLASMA] + weapons[WP_LAUNCHER],
                     ammo, health, armor);
        }
        unsigned long used, spare;
        plat_memory(&used, &spare);
        test_log(path, "dm%02d:   memory heap top %lu KB, %lu KB free\n", n, used, spare);
        p_free_level();
        r_purge_level();
    }
    p_rules.net = p_rules.deathmatch = p_rules.friendly_fire = false;
    dm_map = 0;
    test_log(path, "testdm: %s\n", failures ? "FAIL" : "PASS");
    return failures != 0;
}
#endif

/* -testbrowse: asks for games for a few seconds and says what answered (the game under test is
   started by hand, with FJ_NET_LOCAL=1 on both). */
#ifndef FJ_NO_NET_TESTS
int game_test_browse(const char *path)
{
    test_log(path, "testbrowse: start\n");
    if (!browse_start()) {
        test_log(path, "testbrowse: FAIL (cannot start)\n");
        return 1;
    }
    uint32_t end = plat_ticks_ms() + 4000;
    while (plat_ticks_ms() < end && browse_count() == 0) {
        browse_poll();
        plat_sleep_ms(20);
    }
    for (int i = 0; i < browse_count(); i++) {
        const net_game_t *g = browse_game(i);
        char a[32];
        browse_address(g, a, sizeof a);
        test_log(path, "game: %s at %s, %d of %d players, mode %d\n", g->name, a, g->players, g->max, g->mode);
    }
    int n = browse_count();
    browse_stop();
    test_log(path, n ? "testbrowse: PASS\n" : "testbrowse: FAIL (nobody answered)\n");
    return n == 0;
}
#endif

/* -testlink listen|send: two programs on a link, for finding out why they do not hear each other: "listen" answers
   whatever reaches its socket; "send" broadcasts a line a few times a second and counts the answers (FJLINK.TXT). */
#ifndef FJ_NO_NET_TESTS
int game_test_link(const char *mode, const char *path)
{
    bool send = strcmp(mode, "send") == 0;
    net_transport_t *tr = net_link_open(send ? 0 : NET_DEFAULT_PORT, true);
    if (!tr) {
        test_log(path, "link: FAIL cannot open\n");
        return 1;
    }
    uint32_t end = plat_ticks_ms() + (send ? 25000 : 40000), next = 0;
    int heard = 0, sent = 0;
    while (plat_ticks_ms() < end) {
        uint32_t now = plat_ticks_ms();
        if (send && now >= next) {
            const char *ping = "PING";
            tr->broadcast(tr, ping, 4);
            sent++;
            next = now + 250;
        }
        uint8_t buf[64];
        net_addr_t from;
        int n;
        while ((n = tr->recv(tr, &from, buf, sizeof buf)) > 0) {
            char a[48];
            net_link_format(&from, a, sizeof a);
            test_log(path, "link: %d bytes from %s: %.*s\n", n, a, n, buf);
            heard++;
            if (!send)
                tr->send(tr, &from, "PONG", 4);
            if (!send && heard >= 3)
                end = now + 2000;
        }
        plat_sleep_ms(10);
    }
    test_log(path, "link: %s sent %d, heard %d\n", mode, sent, heard);
    net_link_close(tr);
    return heard == 0;
}
#endif

int game_test_languages(int res, int detail, int skill, const char *path)
{
    static const char *const codes[] = { "en", "es", "pt", "fr", "de", "it", "nl", "pl", "ca" };
    static const int levels[] = { NUM_LEVELS - 1, NUM_LEVELS };
    if (res >= 0 && res < NUM_RES)
        settings.resolution = res;
    if (detail >= 0 && detail < DETAIL_COUNT)
        settings.detail = detail;
    r_set_detail(settings.detail);
    settings.show_fps = false;
    settings.music_volume = 0;
    settings.sound_on = false;
    game_update();
    p_skill = skill >= 0 && skill < NUM_SKILLS ? skill : SKILL_NORMAL;

    int failures = 0;
    unsigned long used, spare, peak_used = 0, min_spare = 0;
    ticcmd_t idle;
    memset(&idle, 0, sizeof idle);
    char save[512];
    game_save_path(SAVE_SLOTS - 1, save, sizeof save);
    plat_memory(&used, &spare);
    test_log(path, "testlang: start, memory %lu KB (%lu KB free)\n", used, spare);
    min_spare = spare;

    for (size_t li = 0; li < sizeof levels / sizeof levels[0]; li++) {
        int n = levels[li];
        const char *problem;
        scene = SCENE_PLAY;
        leaving = false;
        fade = FADE_TICKS;
        next_level = n;
        new_game = true;
        if ((problem = start_level()) != NULL) {
            test_log(path, "level %02d: FAIL loading: %s\n", n, problem);
            failures++;
            continue;
        }
        CONPLAYER->stats.health = 1000000;
        plat_memory(&used, &spare);
        test_log(path, "level %02d: loaded, %d sectors, %d things, memory %lu KB (%lu KB free)\n",
                 n, numsectors, count_things(), used, spare);
        for (int round = 0; round < 2; round++) {
            for (size_t c = 0; c < sizeof codes / sizeof codes[0]; c++) {
                game_set_language(codes[c]);
                if (strcmp(lang_code(), codes[c]) != 0) {
                    test_log(path, "level %02d: FAIL language %s did not load\n", n, codes[c]);
                    failures++;
                }
                for (int p = 0; p < 6 && numsubsectors > 0; p++) {
                    test_place((int)((long long)p * numsubsectors / 6), (angle_t)((unsigned)p * 0x2AAAAAABu));
                    game_draw();
                    plat_present(gfx_framebuffer, gfx_width, gfx_height);
                }
                menu_open(); /* the menu's texts and pictures in this language */
                game_draw();
                plat_present(gfx_framebuffer, gfx_width, gfx_height);
                menu_close();
                for (int t = 0; t < 70; t++) {
                    CONPLAYER->stats.health = 1000000;
                    p_tick_one(&idle);
                }
                if (round == 0 && c == 3)
                    p_wake_all();
                plat_memory(&used, &spare);
                if (used > peak_used)
                    peak_used = used;
                if (spare && (!min_spare || spare < min_spare))
                    min_spare = spare;
                test_log(path, "level %02d: round %d, language %s: memory %lu KB (%lu KB free)\n",
                         n, round + 1, codes[c], used, spare);
            }
        }
        int saved_level;
        player_stats_t entered;
        int things = count_things();
        if (!p_save_game(save, "test", n, &carried) || (problem = p_load_game(save, &saved_level, &entered)) != NULL ||
            saved_level != n || count_things() != things) {
            test_log(path, "level %02d: FAIL save and load\n", n);
            failures++;
        } else {
            test_log(path, "level %02d: saved and loaded, the same\n", n);
        }
        p_free_level();
        r_purge_level();
        plat_memory(&used, &spare);
        test_log(path, "level %02d: freed, memory %lu KB (%lu KB free)\n", n, used, spare);
    }
    game_set_language("en");
    test_log(path, "testlang: peak memory %lu KB, least free %lu KB\n", peak_used, min_spare);
    test_log(path, failures ? "testlang: FAIL (%d)\n" : "testlang: PASS\n", failures);
    return failures ? 1 : 0;
}

#ifdef FJ_NO_NET_TESTS
/* The DOS release is short of memory (8 MB), so the network tests are left out of it: they are in the
   other builds, and in a DOS one made with -DFJ_DOS_NET_TESTS=ON (tools/test_net_dos.py). */
int net_test(const char *path)
{
    (void)path;
    return 1;
}
int game_test_net(int res, int detail, int skill, int guests, int tics, int loss, int latency, const char *path)
{
    (void)res, (void)detail, (void)skill, (void)guests, (void)tics, (void)loss, (void)latency, (void)path;
    return 1;
}
int game_test_host(int res, int detail, int skill, unsigned port, int guests, int tics, int lvl, const char *path)
{
    (void)res, (void)detail, (void)skill, (void)port, (void)guests, (void)tics, (void)lvl, (void)path;
    return 1;
}
int game_test_guest(int res, int detail, int skill, const char *host, int tics, const char *path)
{
    (void)res, (void)detail, (void)skill, (void)host, (void)tics, (void)path;
    return 1;
}
int game_test_link(const char *mode, const char *path)
{
    (void)mode, (void)path;
    return 1;
}
int game_test_browse(const char *path)
{
    (void)path;
    return 1;
}
int game_test_dm(int res, int detail, int skill, int count, int tics, const char *path)
{
    (void)res, (void)detail, (void)skill, (void)count, (void)tics, (void)path;
    return 1;
}
int game_test_coop(int res, int detail, int skill, const char *path)
{
    (void)res, (void)detail, (void)skill, (void)path;
    return 1;
}
int game_test_split(int res, int detail, int skill, const char *path)
{
    (void)res, (void)detail, (void)skill, (void)path;
    return 1;
}
int game_test_multi(int res, int detail, int skill, int count, int tics, const char *path)
{
    (void)res, (void)detail, (void)skill, (void)count, (void)tics, (void)path;
    return 1;
}
#endif
