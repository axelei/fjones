/*
 * The Sega Dreamcast (homebrew, KallistiOS: see cmake/FjDreamcast.cmake). No SDL: the picture is the software
 * renderer's, copied to the framebuffer by the processor; the input is the controller in the first port
 * found; audio_dc.c is the sound. The game's files are on the disc (/cd), its saves on the memory unit
 * (dc_vmu.c).
 */

#include <arch/arch.h>
#include <arch/timer.h>
#include <dc/flashrom.h>
#include <dc/maple.h>
#include <dc/maple/controller.h>
#include <dc/maple/purupuru.h>
#include <dc/video.h>
#include <kos/thread.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "dc_vmu.h"
#include "gfx.h"
#include "platform.h"

#define BASE_DIR "/cd/"

static const char *save_dir = "/ram/"; /* (with no memory unit: gone with the power) */
static uint16_t palette16[256];
static int current_res = RES_ADAPTIVE;
static int screen_w, screen_h;
static bool vsync = true;
static int back;
static uint32_t rumble_until;
static bool rumbling;

/* --- what there is nothing of --------------------------------------------------------------------- */

#define PLAT_NONE_GPU
#define PLAT_NONE_GPU_APIS
#define PLAT_NONE_STEREO
#define PLAT_NONE_SECOND_SCREEN
#define PLAT_NONE_WINDOW
#define PLAT_NONE_OSK
#define PLAT_NONE_KEYBOARD_MOUSE
#define PLAT_NONE_USER_NAME
#define PLAT_NONE_GOODBYE
#include "plat_none.h"

bool plat_res_needs_confirm(void) { return false; }
uint32_t plat_free_kb(void) { return UINT32_MAX; }

/* --- start and stop ------------------------------------------------------------------------------- */

const char *plat_base_dir(void)
{
    return BASE_DIR;
}

/* The memory unit is mounted before main, as the folder is asked for first thing. */
__attribute__((constructor)) static void mount_storage(void)
{
    if (dc_vmu_mount())
        save_dir = "/card/";
    fprintf(stderr, "Frankie Jones 3D: files from %s, saves in %s\n", BASE_DIR, save_dir);
}

const char *plat_save_dir(void)
{
    return save_dir;
}

const char *plat_language(void)
{
    static const char *const codes[] = { "ja", "en", "de", "fr", "es", "it" };
    flashrom_syscfg_t cfg;
    if (flashrom_get_syscfg(&cfg) < 0)
        return "en";
    return cfg.language >= 0 && cfg.language < (int)(sizeof codes / sizeof codes[0]) ? codes[cfg.language] : "en";
}

/* A picture of 320 wide gets the 320x240 screen, a bigger one 640x480. Two buffers, drawn in turn (at the
   start of the video memory: KallistiOS's own multi-buffer mode sets up dozens, and showed none). */
static void set_screen(int w)
{
    int sw = w > 320 ? 640 : 320;
    if (sw == screen_w)
        return;
    screen_w = sw;
    screen_h = sw == 640 ? 480 : 240;
    vid_set_mode(sw == 640 ? DM_640x480 : DM_320x240, PM_RGB565);
    vid_empty();
    back = 0;
}

bool plat_init(const char *title)
{
    (void)title;
    set_screen(320);
    fprintf(stderr, "plat_init: video %dx%d, cable %d\n", screen_w, screen_h, vid_check_cable());
    return true;
}

void plat_shutdown(void)
{
    plat_rumble(0, 0, 0);
}

void plat_error(const char *message)
{
    fprintf(stderr, "%s\n", message);
}

/* --- time ------------------------------------------------------------------------------------------ */

uint32_t plat_ticks_ms(void)
{
    return (uint32_t)timer_ms_gettime64();
}

void plat_sleep_ms(uint32_t ms)
{
    thd_sleep((int)ms);
}

void plat_memory(unsigned long *used_kb, unsigned long *free_kb)
{
    struct mallinfo mi = mallinfo();
    if (used_kb)
        *used_kb = (unsigned long)mi.uordblks / 1024;
    if (free_kb) /* what the heap has not yet taken (the top 64 KB are the stack), and its own holes */
        *free_kb = ((unsigned long)(_arch_mem_top - 0x10000 - (uintptr_t)sbrk(0)) + (unsigned long)mi.fordblks) / 1024;
}

/* --- the picture ----------------------------------------------------------------------------------- */

bool plat_res_available(int res)
{
    return res >= 0 && res < NUM_RES && res != RES_800X600;
}

bool plat_set_res(int res)
{
    if (!plat_res_available(res))
        return false;
    current_res = res;
    return true;
}

void plat_screen_size(int *w, int *h)
{
    if (current_res == RES_ADAPTIVE) {
        *w = 320;
        *h = 240;
        return;
    }
    plat_res_size(current_res, w, h);
}

void plat_set_vsync(bool on)
{
    vsync = on;
}

void plat_set_palette(const gfx_color pal[256])
{
    for (int i = 0; i < 256; i++)
        palette16[i] = (uint16_t)((pal[i].r >> 3) << 11 | (pal[i].g >> 2) << 5 | pal[i].b >> 3);
}

/* The picture fills the screen (the game's 320x200 is a 4:3 one). A line is made in memory and copied to each
   row of video memory that shows it. */
void plat_present(const uint8_t *framebuffer, int w, int h)
{
    static uint16_t line[640] __attribute__((aligned(32)));
    static uint16_t xmap[640];
    static int map_w, map_dw;
    set_screen(w);
    int dw = screen_w, dh = screen_h;
    if (map_w != w || map_dw != dw) {
        for (int x = 0; x < dw; x++)
            xmap[x] = (uint16_t)(x * w / dw);
        map_w = w;
        map_dw = dw;
    }
    uint16_t *out = vram_s + back * dw * dh;
    int made = -1;
    for (int y = 0; y < dh; y++) {
        int sy = y * h / dh;
        if (sy != made) {
            const uint8_t *src = framebuffer + sy * w;
            for (int x = 0; x < dw; x++)
                line[x] = palette16[src[xmap[x]]];
            made = sy;
        }
        memcpy(out + y * dw, line, (size_t)dw * 2);
    }
    /* Shown from the next retrace (at once, with vsync off); the other one is drawn on meanwhile. */
    if (vsync)
        vid_waitvbl();
    vid_set_start((uint32_t)(back * dw * dh) * 2);
    back ^= 1;
}

/* --- input ------------------------------------------------------------------------------------------ */

void plat_poll(void)
{
    if (rumbling && (int32_t)(plat_ticks_ms() - rumble_until) >= 0)
        plat_rumble(0, 0, 0);
}

bool plat_quit_requested(void)
{
    return false;
}

static int axis(int v)
{
    int a = v * PAD_AXIS_MAX / 127;
    return a > PAD_AXIS_MAX ? PAD_AXIS_MAX : a < -PAD_AXIS_MAX ? -PAD_AXIS_MAX : a;
}

bool plat_pad(plat_pad_t *p)
{
    memset(p, 0, sizeof *p);
    maple_device_t *dev = maple_enum_type(0, MAPLE_FUNC_CONTROLLER);
    cont_state_t *s = dev ? (cont_state_t *)maple_dev_status(dev) : NULL;
    if (!s)
        return false;
    static const struct { int pad; uint32_t dc; } map[] = {
        { PAD_A, CONT_A }, { PAD_B, CONT_B }, { PAD_X, CONT_X }, { PAD_Y, CONT_Y }, { PAD_START, CONT_START },
        { PAD_UP, CONT_DPAD_UP }, { PAD_DOWN, CONT_DPAD_DOWN },
        { PAD_LEFT, CONT_DPAD_LEFT }, { PAD_RIGHT, CONT_DPAD_RIGHT },
    };
    for (size_t i = 0; i < sizeof map / sizeof map[0]; i++)
        if (s->buttons & map[i].dc)
            p->buttons |= 1u << map[i].pad;
    if (s->ltrig > 64)
        p->buttons |= 1u << PAD_LB;
    if (s->rtrig > 64)
        p->buttons |= 1u << PAD_RB;
    p->lx = axis(s->joyx);
    p->ly = axis(s->joyy);
    p->two_sticks = false;
    p->real = true;
    return true;
}

/* The vibration pack has one motor: the harder of the two asked for, in its seven steps. */
void plat_rumble(unsigned heavy, unsigned light, unsigned ms)
{
    rumbling = heavy || light;
    rumble_until = plat_ticks_ms() + ms;
    maple_device_t *dev = maple_enum_type(0, MAPLE_FUNC_PURUPURU);
    if (!dev)
        return;
    purupuru_effect_t e = { .raw = 0 };
    unsigned power = (heavy > light ? heavy : light / 2) * 7 / 65535;
    e.motor = 1;
    if (power) {
        e.cont = true;
        e.fpow = power;
        e.freq = heavy >= light ? 12 : 30;
        e.inc = 1;
    }
    purupuru_rumble(dev, &e);
}

int plat_pad_style(void)
{
    return PAD_STYLE_XBOX; /* (the same letters in the same places) */
}

void plat_touch_layout(int layout)
{
    (void)layout;
}
