/*
 * The Sega Dreamcast (homebrew, KallistiOS: see cmake/FjDreamcast.cmake). No SDL: the picture is the software
 * renderer's, copied to the framebuffer by the processor; the input is the controllers (split screen) or
 * the first one found; audio_dc.c is the sound. The game's files are on the disc (/cd), its saves on the memory unit
 * (dc_vmu.c).
 */

#include <arch/arch.h>
#include <arch/timer.h>
#include <dc/flashrom.h>
#include <dc/maple.h>
#include <dc/maple/controller.h>
#include <dc/maple/keyboard.h>
#include <dc/maple/mouse.h>
#include "usbkbd.h"
#include <dc/maple/purupuru.h>
#include <dc/maple/vmu.h>
#include <dc/video.h>
#include <kos/thread.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "dc_face.h"
#include "dc_vmu.h"
#include "gfx.h"
#include "hw.h"
#include "platform.h"
#include "render.h"

#define BASE_DIR "/cd/"

static const char *save_dir = "/ram/"; /* (with no memory unit: gone with the power) */
static uint16_t palette16[256];
static gfx_color palette[256]; /* the hardware renderer's side of the palette */
static bool using_gpu;
static int current_res = RES_ADAPTIVE;
static int screen_w, screen_h;
static bool vsync = true;
static uint32_t rumble_until[MAPLE_PORT_COUNT];
static unsigned rumbling; /* the ports whose pack is going, a bit each */

/* --- what there is nothing of --------------------------------------------------------------------- */

#define PLAT_NONE_GPU_APIS
#define PLAT_NONE_STEREO
#define PLAT_NONE_SECOND_SCREEN
#define PLAT_NONE_WINDOW
#define PLAT_NONE_OSK
#define PLAT_NONE_USER_NAME
#define PLAT_NONE_GOODBYE
#define PLAT_HAS_TV_MODES
#include "plat_none.h"

bool plat_res_needs_confirm(void) { return false; }
uint32_t plat_free_kb(void) { return UINT32_MAX; }

/* --- the hardware renderer (hw.h, hw_dc.c) -------------------------------------------------------- */

void plat_request_gpu(int m) { (void)m; }
int plat_gpu_mode(void) { return 0; }
bool plat_gpu_active(void) { return using_gpu; }
bool plat_gpu_available(void) { return true; }
bool plat_gpu_has_options(void) { return false; }
bool plat_gpu_has_filtering(void) { return false; }
void plat_gpu_motion_blur(bool on) { (void)on; }
bool plat_shot_next(const char *path) { (void)path; return false; }

bool plat_set_gpu(bool on, int texmode, bool mipmaps, bool effects, bool antialias)
{
    (void)texmode, (void)mipmaps, (void)effects, (void)antialias;
    if (on)
        using_gpu = hw_start();
    else {
        hw_stop();
        using_gpu = false;
    }
    return using_gpu;
}

bool plat_gpu_shot(const char *path)
{
#ifdef FJ_TEST_DIR
    return using_gpu && hwb_shot(path);
#else
    (void)path;
    return false;
#endif
}

void dc_screen_lost(void)
{
    screen_w = 0;
}

/* --- the memory unit's screen --------------------------------------------------------------------- */

#define LCD_W 48
#define LCD_H 32

static void lcd_dot(uint8_t *lcd, int x, int y)
{
    lcd[y * (LCD_W / 8) + x / 8] |= (uint8_t)(0x80 >> x % 8);
}

/* The face, with the health in digits to its left (or alone, in the middle). */
void plat_show_status(int face, int health)
{
    static const uint16_t digits[10] = { 075557, 026227, 071747, 071717, 055711,
                                         074717, 074757, 071111, 075757, 075717 }; /* 3x5, a row each three bits */
    static int shown = -1;
    if (health > 999)
        health = 999;
    int now = face << 11 | (health + 1);
    if (now == shown || face < 0 || face >= (int)(sizeof dc_face / sizeof dc_face[0]))
        return;
    maple_device_t *dev = maple_enum_type(0, MAPLE_FUNC_LCD);
    if (!dev)
        return;
    static uint8_t lcd[LCD_W * LCD_H / 8] __attribute__((aligned(4)));
    memset(lcd, 0, sizeof lcd);
    int left = health < 0 ? (LCD_W - DC_FACE_W) / 2 : LCD_W - DC_FACE_W - 1;
    for (int y = 0; y < DC_FACE_H; y++)
        for (int x = 0; x < DC_FACE_W; x++)
            if (dc_face[face][y] >> (DC_FACE_W - 1 - x) & 1)
                lcd_dot(lcd, left + x, y + 1);
    for (int n = health, x = 16; n >= 0; n = n / 10 ? n / 10 : -1, x -= 8) /* twice the size, from the right */
        for (int j = 0; j < 10; j++)
            for (int i = 0; i < 6; i++)
                if (digits[n % 10] >> ((4 - j / 2) * 3 + 2 - i / 2) & 1)
                    lcd_dot(lcd, x + i, 11 + j);
    if (vmu_draw_lcd_rotated(dev, lcd) == MAPLE_EOK) /* (busy: the next call will do) */
        shown = now;
}

static void port_rumble(int port, unsigned heavy, unsigned light, unsigned ms);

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

/* A picture of 320 wide gets the 320x240 screen, a bigger one 640x480. One buffer: drawing into a hidden
   one and then pointing the screen at it showed nothing new in Flycast, which looks for writes to the
   memory being shown (KallistiOS's multi-buffer mode did the same). */
static int tv_mode; /* plat_set_tv_mode's */

/* 640x480, or 320x240 for a small picture, in the chosen standard (0: as the console has it). A VGA screen
   has only its own. */
void dc_video(bool small)
{
    int big = DM_640x480, little = DM_320x240;
    if (tv_mode && vid_check_cable() != CT_VGA) {
        big = tv_mode == 1 ? DM_640x480_PAL_IL : DM_640x480_NTSC_IL;
        little = tv_mode == 1 ? DM_320x240_PAL : DM_320x240_NTSC;
    }
    vid_set_mode(big, PM_RGB565);
    if (small) {
        /* KallistiOS's 320x240 mode for an NTSC TV starts 6 lines below its 640x480 one, which cut off the
           bottom of the picture: it is started where the big one starts (PAL and VGA agree already). */
        uint16_t top = vid_mode->bitmapy;
        vid_set_mode(little, PM_RGB565);
        vid_mode_t m = *vid_mode;
        m.bitmapy = top;
        vid_set_mode_ex(&m);
    }
}

static void set_screen(int w)
{
    int sw = w > 320 ? 640 : 320;
    if (sw == screen_w)
        return;
    screen_w = sw;
    screen_h = sw == 640 ? 480 : 240;
    dc_video(sw == 320);
    vid_empty();
}

bool plat_tv_modes(void)
{
    return vid_check_cable() != CT_VGA;
}

void plat_set_tv_mode(int mode)
{
    if (mode == tv_mode || !plat_tv_modes())
        return;
    tv_mode = mode;
    const int sw = screen_w;
    screen_w = 0; /* set again */
    if (using_gpu) { /* the graphics chip starts again in the new mode */
        hw_stop();
        using_gpu = hw_start();
    }
    if (!using_gpu)
        set_screen(sw);
}

bool plat_init(const char *title)
{
    (void)title;
    set_screen(320);
    plat_show_status(0, -1);
    fprintf(stderr, "plat_init: video %dx%d, cable %d\n", screen_w, screen_h, vid_check_cable());
    return true;
}

void plat_shutdown(void)
{
    hw_stop();
    using_gpu = false;
    for (int port = 0; port < MAPLE_PORT_COUNT; port++)
        port_rumble(port, 0, 0, 0);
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
    return res != RES_800X600 && plat_res_fits(res, 640, 480);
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
    memcpy(palette, pal, sizeof palette);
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
    if (using_gpu) { /* the graphics chip puts the picture over its 3D view */
        dc_present(framebuffer, w, h, palette, r_page_rows(h), gfx_dimmed ? gfx_dim_plane : NULL,
                   GPU_KEY_COLOR);
        return;
    }
    set_screen(w);
    int dw = screen_w, dh = screen_h;
    if (map_w != w || map_dw != dw) {
        for (int x = 0; x < dw; x++)
            xmap[x] = (uint16_t)(x * w / dw);
        map_w = w;
        map_dw = dw;
    }
    if (vsync) /* (the copy, begun now, stays ahead of the beam) */
        vid_waitvbl();
    int made = -1;
    for (int y = 0; y < dh; y++) {
        int sy = y * h / dh;
        if (sy != made) {
            const uint8_t *src = framebuffer + sy * w;
            for (int x = 0; x < dw; x++)
                line[x] = palette16[src[xmap[x]]];
            made = sy;
        }
        memcpy(vram_s + y * dw, line, (size_t)dw * 2);
    }
}

/* --- input ------------------------------------------------------------------------------------------ */

static void read_kbd_mouse(void)
{
    maple_device_t *dev = maple_enum_type(0, MAPLE_FUNC_KEYBOARD);
    const kbd_state_t *k = dev ? kbd_get_state(dev) : NULL;
    memset(kbd_keys, 0, sizeof kbd_keys);
    if (k) {
        for (int u = 4; u < KBD_MAX_KEYS; u++)
            if (k->key_states[u].is_down)
                usb_key_set(u, true);
        usb_modifiers(k->last_modifiers.raw);
    }
    dev = maple_enum_type(0, MAPLE_FUNC_MOUSE);
    const mouse_state_t *m = dev ? (const mouse_state_t *)maple_dev_status(dev) : NULL;
    if (m) {
        mouse_x += m->dx;
        mouse_y += m->dy;
        mouse_z -= m->dz > 0 ? 1 : m->dz < 0 ? -1 : 0;
        usb_mouse_button(MOUSE_LEFT, m->buttons & MOUSE_LEFTBUTTON);
        usb_mouse_button(MOUSE_RIGHT, m->buttons & MOUSE_RIGHTBUTTON);
        usb_mouse_button(MOUSE_MIDDLE, m->buttons & MOUSE_MIDDLEBUTTON);
    }
}

void plat_set_kbd_mouse(bool on)
{
    if (on != kbd_on)
        usb_forget();
    kbd_on = on;
}

bool plat_has_keyboard(void) { return kbd_on && maple_enum_type(0, MAPLE_FUNC_KEYBOARD); }
bool plat_key_down(int key) { return usb_key_down(key); }
void plat_mouse_capture(bool on) { (void)on; }
void plat_mouse(plat_mouse_t *m) { usb_mouse(m); }

void plat_poll(void)
{
    if (kbd_on)
        read_kbd_mouse();
    for (int port = 0; port < MAPLE_PORT_COUNT; port++)
        if ((rumbling >> port & 1) && (int32_t)(plat_ticks_ms() - rumble_until[port]) >= 0)
            port_rumble(port, 0, 0, 0);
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

/* The controller in a port (0 to 3), or NULL. */
static maple_device_t *port_controller(int port)
{
    maple_device_t *dev = maple_enum_dev(port, 0);
    return dev && (dev->info.functions & MAPLE_FUNC_CONTROLLER) ? dev : NULL;
}

static bool read_controller(maple_device_t *dev, plat_pad_t *p)
{
    memset(p, 0, sizeof *p);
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

static unsigned reserved; /* the ports that are other players' (split screen), a bit each */

/* The port plat_pad reads: the first with a controller that is nobody else's, or -1. */
static int own_port(void)
{
    for (int port = 0; port < MAPLE_PORT_COUNT; port++)
        if (!(reserved >> port & 1) && port_controller(port))
            return port;
    return -1;
}

bool plat_pad(plat_pad_t *p)
{
    const int port = own_port();
    return read_controller(port < 0 ? NULL : port_controller(port), p);
}

/* The vibration pack in a port's controller has one motor: the harder of the two asked for, in its
   seven steps. */
static void port_rumble(int port, unsigned heavy, unsigned light, unsigned ms)
{
    rumble_until[port] = plat_ticks_ms() + ms;
    if (heavy || light)
        rumbling |= 1u << port;
    else
        rumbling &= ~(1u << port);
    for (int unit = 1; unit < MAPLE_UNIT_COUNT; unit++) {
        maple_device_t *dev = maple_enum_dev(port, unit);
        if (!dev || !(dev->info.functions & MAPLE_FUNC_PURUPURU))
            continue;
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
        return;
    }
}

void plat_rumble(unsigned heavy, unsigned light, unsigned ms)
{
    const int port = own_port();
    if (port >= 0)
        port_rumble(port, heavy, light, ms);
}

#if FJ_SPLITSCREEN
/* Split screen: a pad's number is its port's, from 1. */
int plat_pads(int ids[PLAT_PADS])
{
    int n = 0;
    for (int port = 0; port < MAPLE_PORT_COUNT; port++)
        if (port_controller(port))
            ids[n++] = port + 1;
    return n;
}

void plat_pads_arrange(void) {}

bool plat_pad_read(int id, plat_pad_t *p)
{
    return read_controller(id > 0 && id <= MAPLE_PORT_COUNT ? port_controller(id - 1) : NULL, p);
}

void plat_pads_reserve(const int *ids, int n)
{
    reserved = 0;
    for (int i = 0; i < n; i++)
        if (ids[i] > 0 && ids[i] <= MAPLE_PORT_COUNT)
            reserved |= 1u << (ids[i] - 1);
}

void plat_pad_rumble(int id, unsigned heavy, unsigned light, unsigned ms)
{
    if (id > 0 && id <= MAPLE_PORT_COUNT)
        port_rumble(id - 1, heavy, light, ms);
}
#endif

int plat_pad_style(void)
{
    return PAD_STYLE_DREAMCAST;
}

void plat_touch_layout(int layout)
{
    (void)layout;
}
