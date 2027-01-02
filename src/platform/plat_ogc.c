/*
 * The Nintendo Wii and GameCube (homebrew, libogc; devkitPro's toolchain: see cmake/Wii.cmake and
 * cmake/GameCube.cmake of theirs). No SDL: the picture is the software renderer's, turned into the video
 * output's YCbCr by the processor; the input is a GameCube pad, or on the Wii a Classic Controller or a
 * Wiimote with its Nunchuk; audio_ogc.c is the sound. The GameCube reads its files from the disc.
 */

#define _DEFAULT_SOURCE 1 /* (-std=c99 hides usleep) */
#include <fat.h>
#include <gccore.h>
#include <malloc.h>
#include <ogc/lwp_watchdog.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __wii__
#include <ogc/conf.h>
#include <wiiuse/wpad.h>
#else
#include "gc_card.h"
#include "gc_disc.h"
#endif

#include "gfx.h"
#include "hw.h"
#include "platform.h"
#include "render.h"

#ifdef __wii__
#define SD_DIR "sd:/apps/fjones/"
#else
#define SD_DIR "sd:/fjones/"
#endif

/* Where DATA.PAK is read from and where the saves go: the SD card, but a GameCube disc for the first, and
   for the saves the GameCube's memory card if one is in (with neither card, the disc: to no avail). */
static const char *base_dir = SD_DIR;
static const char *save_dir = SD_DIR;

static GXRModeObj *mode;
static GXRModeObj *own_mode; /* the console's: the library's "preferred" one follows what is on the screen */
static void *xfb[2];
static int back;
static gfx_color palette[256]; /* the hardware renderer's side of the palette */
static bool using_gpu;
static uint8_t pal_y[256], pal_u[256], pal_v[256];
static int current_res = RES_ADAPTIVE;
static volatile bool want_quit;
static bool vsync = true;
static bool in_menu;
#ifdef __wii__
static bool gc_pad_last; /* a GameCube pad was used since the remote was: the button pictures follow */
#endif
static uint32_t rumble_until;
static bool rumbling;

/* Split screen: the pads one by one: 1 to 4 the GameCube ports, 5 to 8 the Wii's remotes. */
static unsigned gc_connected; /* a bit a port, at the last scan */
static unsigned taken;        /* other players', a bit each */
static uint32_t pad_rumble_until[8];
static unsigned pad_rumbling; /* a bit each */

static void quit_button(void)
{
    want_quit = true;
}

#ifdef __wii__
static void remote_quit_button(s32 chan)
{
    (void)chan;
    want_quit = true;
}
#endif

/* --- what there is nothing of --------------------------------------------------------------------- */

#define PLAT_NONE_GPU_APIS
#define PLAT_NONE_STEREO
#define PLAT_NONE_SECOND_SCREEN
#define PLAT_NONE_WINDOW
#define PLAT_NONE_OSK
#ifndef __wii__
#define PLAT_NONE_KEYBOARD_MOUSE
#endif
#define PLAT_NONE_USER_NAME
#define PLAT_NONE_GOODBYE
#define PLAT_HAS_TV_MODES
#ifdef __wii__
#define PLAT_HAS_MOTION
#endif
#include "plat_none.h"
#include "motion.h"
#ifdef __wii__
#include <ogc/usbmouse.h>
#include <wiikeyboard/keyboard.h>
#include "usbkbd.h"

static void read_kbd_mouse(void)
{
    keyboard_event k;
    while (KEYBOARD_GetEvent(&k) > 0) {
        if (k.type == KEYBOARD_PRESSED || k.type == KEYBOARD_RELEASED) {
            const bool down = k.type == KEYBOARD_PRESSED;
            if (k.keycode >= 0xE0 && k.keycode <= 0xE7) { /* the modifiers come as keys */
                static const uint8_t mod[8] = { KEY_CTRL, KEY_LSHIFT, KEY_ALT, 0, KEY_CTRL, KEY_RSHIFT, KEY_ALT, 0 };
                if (mod[k.keycode - 0xE0])
                    kbd_keys[mod[k.keycode - 0xE0]] = down;
            } else
                usb_key_set(k.keycode, down);
        } else if (k.type == KEYBOARD_DISCONNECTED)
            memset(kbd_keys, 0, sizeof kbd_keys);
    }
    mouse_event m;
    while (MOUSE_GetEvent(&m) > 0) {
        mouse_x += m.rx;
        mouse_y += m.ry;
        mouse_z += m.rz;
        usb_mouse_button(MOUSE_LEFT, m.button & 1);
        usb_mouse_button(MOUSE_RIGHT, m.button & 2);
        usb_mouse_button(MOUSE_MIDDLE, m.button & 4);
    }
}

void plat_set_kbd_mouse(bool on)
{
    static bool started;
    if (on && !started) {
        USB_Initialize();
        KEYBOARD_Init(NULL);
        MOUSE_Init();
        started = true;
    }
    if (on != kbd_on) {
        usb_forget();
        if (started) {
            KEYBOARD_FlushEvents();
            MOUSE_FlushEvents();
        }
    }
    kbd_on = on;
}

bool plat_has_keyboard(void) { return kbd_on; }
bool plat_key_down(int key) { return usb_key_down(key); }
void plat_mouse_capture(bool on) { (void)on; }
void plat_mouse(plat_mouse_t *m) { usb_mouse(m); }
#endif

bool plat_res_needs_confirm(void) { return false; }
uint32_t plat_free_kb(void) { return UINT32_MAX; }

/* --- the hardware renderer (hw.h, hw_ogc.c) ------------------------------------------------------- */

void plat_request_gpu(int m) { (void)m; }
int plat_gpu_mode(void) { return 0; }
bool plat_gpu_active(void) { return using_gpu; }
bool plat_gpu_available(void) { return mode != NULL; }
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

void *ogc_back_buffer(void)
{
    return xfb[back ^ 1];
}

/* --- start and stop ------------------------------------------------------------------------------- */

const char *plat_base_dir(void)
{
    return base_dir;
}

const char *plat_save_dir(void)
{
    return save_dir;
}

const char *plat_language(void)
{
#ifdef __wii__
    static const char *const codes[] = { "ja", "en", "de", "fr", "es", "it", "nl", "zh", "zh", "ko" };
    CONF_Init();
    s32 l = CONF_GetLanguage();
#else
    static const char *const codes[] = { "en", "de", "fr", "es", "it", "nl" };
    s32 l = SYS_GetLanguage();
#endif
    return l >= 0 && l < (s32)(sizeof codes / sizeof codes[0]) ? codes[l] : "en";
}

/* The SD card (and the disc) are mounted before main: the game reads DATA.PAK, and the log is opened,
   before plat_init. There is no console to read what the game says: it goes to FJLOG.TXT, new at each
   start (with no card, to the debugger's output, which Dolphin shows). */
__attribute__((constructor)) static void mount_storage(void)
{
    bool card = fatInitDefault();
    if (card) {
#ifdef __wii__
        mkdir("sd:/apps", 0777);
#endif
        mkdir(SD_DIR, 0777);
        chdir(SD_DIR);
    }
#ifndef __wii__
    if (gc_disc_mount()) {
        FILE *f = fopen("dvd:/DATA.PAK", "rb");
        if (f) { /* started from the disc: its files are the game's */
            fclose(f);
            base_dir = "dvd:/";
            if (!card)
                save_dir = base_dir;
        }
    }
#endif
    static char log[64]; /* (on the SD card: a memory card has no room for it) */
    snprintf(log, sizeof log, "%sFJLOG.TXT", SD_DIR);
    if (card && freopen(log, "w", stderr))
        setvbuf(stderr, NULL, _IONBF, 0);
    else
        SYS_STDIO_Report(true);
    bool saves = card;
#ifndef __wii__
    if (gc_card_mount()) {
        save_dir = "card:/";
        saves = true;
    }
#endif
    fprintf(stderr, "Frankie Jones 3D: files from %s, saves in %s\n", base_dir, saves ? save_dir : "nowhere (no card)");
}

bool plat_init(const char *title)
{
    (void)title;
    VIDEO_Init();
    PAD_Init();
#ifdef __wii__
    WPAD_Init();
    WPAD_SetDataFormat(WPAD_CHAN_ALL, WPAD_FMT_BTNS_ACC_IR); /* (and where it points) */
    WPAD_SetVRes(WPAD_CHAN_0, 640, 480);
#endif
    mode = own_mode = VIDEO_GetPreferredMode(NULL);
    /* Room for the tallest mode, as plat_set_tv_mode may change to it. */
    GXRModeObj largest = *mode;
    largest.fbWidth = 720;
    largest.xfbHeight = 576;
    for (int i = 0; i < 2; i++) {
        xfb[i] = MEM_K0_TO_K1(SYS_AllocateFramebuffer(&largest));
        if (!xfb[i])
            return false;
        VIDEO_ClearFrameBuffer(mode, xfb[i], COLOR_BLACK);
    }
    VIDEO_Configure(mode);
    VIDEO_SetNextFramebuffer(xfb[0]);
    VIDEO_SetBlack(false);
    VIDEO_Flush();
    VIDEO_WaitVSync();
    if (mode->viTVMode & VI_NON_INTERLACE)
        VIDEO_WaitVSync();
    SYS_SetResetCallback((resetcallback)quit_button);
#ifdef __wii__
    SYS_SetPowerCallback(quit_button);
    WPAD_SetPowerButtonCallback(remote_quit_button);
#endif
    fprintf(stderr, "plat_init: video %dx%d\n", mode->fbWidth, mode->xfbHeight);
    return true;
}

void plat_shutdown(void)
{
    hw_stop();
    using_gpu = false;
    plat_rumble(0, 0, 0);
#ifdef __wii__
    WPAD_Shutdown();
#endif
    VIDEO_SetBlack(true);
    VIDEO_Flush();
    VIDEO_WaitVSync();
}

void plat_error(const char *message)
{
    char path[64];
    snprintf(path, sizeof path, "%serror.txt", save_dir);
    FILE *f = fopen(path, "w");
    if (f) {
        fprintf(f, "%s\n", message);
        fclose(f);
    }
    fprintf(stderr, "%s\n", message);
}

/* --- time ------------------------------------------------------------------------------------------ */

uint32_t plat_ticks_ms(void)
{
    return (uint32_t)ticks_to_millisecs(gettime());
}

void plat_sleep_ms(uint32_t ms)
{
    usleep(ms * 1000);
}

void plat_memory(unsigned long *used_kb, unsigned long *free_kb)
{
    struct mallinfo mi = mallinfo();
    if (used_kb)
        *used_kb = (unsigned long)mi.uordblks / 1024;
    if (free_kb) /* the two arenas not yet handed to the heap, and the heap's own holes */
#ifdef __wii__
        *free_kb = ((unsigned long)SYS_GetArena1Size() + SYS_GetArena2Size() + (unsigned long)mi.fordblks) / 1024;
#else
        *free_kb = ((unsigned long)SYS_GetArena1Size() + (unsigned long)mi.fordblks) / 1024;
#endif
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

/* 50 and 60 Hz are for an interlaced television: a progressive screen keeps the console's own mode. */
bool plat_tv_modes(void)
{
    return own_mode && (own_mode->viTVMode & 3) != VI_PROGRESSIVE;
}

void plat_set_tv_mode(int tv)
{
    if (!plat_tv_modes())
        return;
    GXRModeObj *want = own_mode;
    const u32 standard = own_mode->viTVMode >> 2;
    if (tv == 1 && standard != VI_PAL)
        want = &TVPal528IntDf;
    else if (tv == 2 && (standard == VI_PAL || standard == VI_DEBUG_PAL))
        want = &TVEurgb60Hz480IntDf;
    if (want == mode)
        return;
    mode = want;
    VIDEO_SetBlack(true);
    for (int i = 0; i < 2; i++)
        VIDEO_ClearFrameBuffer(mode, xfb[i], COLOR_BLACK);
    VIDEO_Configure(mode);
    VIDEO_SetNextFramebuffer(xfb[back]);
    VIDEO_Flush();
    VIDEO_WaitVSync();
    ogc_video_changed(mode);
    VIDEO_SetBlack(false);
    VIDEO_Flush();
}

void plat_set_vsync(bool on)
{
    vsync = on;
}

void plat_set_palette(const gfx_color pal[256])
{
    memcpy(palette, pal, sizeof palette);
    for (int i = 0; i < 256; i++) { /* BT.601, video levels */
        int r = pal[i].r, g = pal[i].g, b = pal[i].b;
        pal_y[i] = (uint8_t)(16 + ((66 * r + 129 * g + 25 * b + 128) >> 8));
        pal_u[i] = (uint8_t)(128 + ((-38 * r - 74 * g + 112 * b + 128) >> 8));
        pal_v[i] = (uint8_t)(128 + ((112 * r - 94 * g - 18 * b + 128) >> 8));
    }
}

/* The picture fills the screen (the game's 320x200 is a 4:3 one). The output takes two pixels in a word,
   which share their colour: Y1 U Y2 V. */
void plat_present(const uint8_t *framebuffer, int w, int h)
{
    static uint16_t xmap[1024];
    static int map_w, map_dw;
    int dw = mode->fbWidth, dh = mode->xfbHeight;
    if (dw > (int)(sizeof xmap / sizeof xmap[0]))
        dw = (int)(sizeof xmap / sizeof xmap[0]);
    if (map_w != w || map_dw != dw) {
        for (int x = 0; x < dw; x++)
            xmap[x] = (uint16_t)(x * w / dw);
        map_w = w;
        map_dw = dw;
    }
    back ^= 1;
    if (using_gpu) { /* the graphics chip puts the picture over its 3D view */
        ogc_present(framebuffer, w, h, palette, r_page_rows(h), gfx_dimmed ? gfx_dim_plane : NULL,
                    GPU_KEY_COLOR, xfb[back]);
        VIDEO_SetNextFramebuffer(xfb[back]);
        VIDEO_Flush();
        if (vsync)
            VIDEO_WaitVSync();
        return;
    }
    u32 *out = xfb[back];
    for (int y = 0; y < dh; y++) {
        const uint8_t *src = framebuffer + (y * h / dh) * w;
        for (int x = 0; x < dw; x += 2) {
            int a = src[xmap[x]], b = src[xmap[x + 1]];
            *out++ = (u32)pal_y[a] << 24 | (u32)((pal_u[a] + pal_u[b]) / 2) << 16 |
                     (u32)pal_y[b] << 8 | (u32)((pal_v[a] + pal_v[b]) / 2);
        }
    }
    VIDEO_SetNextFramebuffer(xfb[back]);
    VIDEO_Flush();
    if (vsync)
        VIDEO_WaitVSync();
}

/* --- input ------------------------------------------------------------------------------------------ */

void plat_poll(void)
{
#ifdef __wii__
    if (kbd_on)
        read_kbd_mouse();
#endif
    gc_connected = PAD_ScanPads();
    for (int i = 0; i < 8; i++)
        if ((pad_rumbling & (1u << i)) && (int32_t)(plat_ticks_ms() - pad_rumble_until[i]) >= 0)
            plat_pad_rumble(i + 1, 0, 0, 0);
#ifdef __wii__
    WPAD_ScanPads();
#endif
    if (rumbling && (int32_t)(plat_ticks_ms() - rumble_until) >= 0)
        plat_rumble(0, 0, 0);
}

bool plat_quit_requested(void)
{
    return want_quit;
}

static int axis(int v, int full)
{
    int a = v * PAD_AXIS_MAX / full;
    return a > PAD_AXIS_MAX ? PAD_AXIS_MAX : a < -PAD_AXIS_MAX ? -PAD_AXIS_MAX : a;
}

#ifdef __wii__
/* A stick as the Wii's library gives it: how far (0 to 1) and which way (degrees, clockwise from up). */
static void stick(const joystick_t *js, int *x, int *y)
{
    float m = js->mag > 1.0f ? 1.0f : js->mag;
    float a = js->ang * 3.14159265f / 180.0f;
    if (m < 0.15f)
        return;
    int px = (int)(__builtin_sinf(a) * m * PAD_AXIS_MAX), py = (int)(-__builtin_cosf(a) * m * PAD_AXIS_MAX);
    if (px)
        *x = px;
    if (py)
        *y = py;
}

#endif

struct button {
    int pad;
    u32 mask;
};

static void buttons(plat_pad_t *p, u32 held, const struct button *map, size_t n)
{
    for (size_t i = 0; i < n; i++)
        if (held & map[i].mask)
            p->buttons |= 1u << map[i].pad;
}

#define COUNT(a) (sizeof(a) / sizeof(a)[0])

static void gamecube_pad(plat_pad_t *p, int port)
{
    static const struct button map[] = {
        { PAD_A, PAD_BUTTON_A }, { PAD_B, PAD_BUTTON_B }, { PAD_LB, PAD_BUTTON_X }, { PAD_BACK, PAD_BUTTON_Y },
        { PAD_RB, PAD_TRIGGER_Z }, { PAD_START, PAD_BUTTON_START },
        { PAD_UP, PAD_BUTTON_UP }, { PAD_DOWN, PAD_BUTTON_DOWN },
        { PAD_LEFT, PAD_BUTTON_LEFT }, { PAD_RIGHT, PAD_BUTTON_RIGHT },
        { PAD_LT, PAD_TRIGGER_L }, { PAD_RT, PAD_TRIGGER_R },
    };
    u32 held = PAD_ButtonsHeld(port);
    int lx = PAD_StickX(port), ly = PAD_StickY(port), rx = PAD_SubStickX(port), ry = PAD_SubStickY(port);
    if (lx * lx + ly * ly > 15 * 15) {
        p->lx = axis(lx, 80);
        p->ly = -axis(ly, 80);
    }
    if (rx * rx + ry * ry > 15 * 15) {
        p->rx = axis(rx, 70);
        p->ry = -axis(ry, 70);
    }
    if (held || p->lx || p->ly || p->rx || p->ry)
        p->two_sticks = true;
    buttons(p, held, map, COUNT(map));
#ifdef __wii__
    if (held || p->lx || p->ly || p->rx || p->ry)
        gc_pad_last = true;
#endif
}

#ifdef __wii__
/* The remote, with whatever is plugged into it. */
static void remote(plat_pad_t *p, int chan)
{
    u32 type;
    if (WPAD_Probe(chan, &type) != WPAD_ERR_NONE)
        return;
    u32 held = WPAD_ButtonsHeld(chan);
    if (held)
        gc_pad_last = false;
    WPADData *d = WPAD_Data(chan);
    if (d->exp.type == WPAD_EXP_CLASSIC) { /* by position: the south button is the game's A */
        static const struct button map[] = {
            { PAD_A, WPAD_CLASSIC_BUTTON_B }, { PAD_B, WPAD_CLASSIC_BUTTON_A },
            { PAD_X, WPAD_CLASSIC_BUTTON_Y }, { PAD_Y, WPAD_CLASSIC_BUTTON_X },
            { PAD_BACK, WPAD_CLASSIC_BUTTON_MINUS }, { PAD_START, WPAD_CLASSIC_BUTTON_PLUS },
            { PAD_LB, WPAD_CLASSIC_BUTTON_FULL_L }, { PAD_RB, WPAD_CLASSIC_BUTTON_FULL_R },
            { PAD_LT, WPAD_CLASSIC_BUTTON_ZL }, { PAD_RT, WPAD_CLASSIC_BUTTON_ZR },
            { PAD_UP, WPAD_CLASSIC_BUTTON_UP }, { PAD_DOWN, WPAD_CLASSIC_BUTTON_DOWN },
            { PAD_LEFT, WPAD_CLASSIC_BUTTON_LEFT }, { PAD_RIGHT, WPAD_CLASSIC_BUTTON_RIGHT },
        };
        buttons(p, held, map, COUNT(map));
        stick(&d->exp.classic.ljs, &p->lx, &p->ly);
        stick(&d->exp.classic.rjs, &p->rx, &p->ry);
        p->two_sticks = true;
    } else { /* one stick at most, which moves and turns; B fires, and goes back in a menu */
        static const struct button map[] = {
            { PAD_A, WPAD_BUTTON_A }, { PAD_RB, WPAD_BUTTON_1 }, { PAD_LB, WPAD_BUTTON_2 },
            { PAD_BACK, WPAD_BUTTON_MINUS }, { PAD_START, WPAD_BUTTON_PLUS },
            { PAD_UP, WPAD_BUTTON_UP }, { PAD_DOWN, WPAD_BUTTON_DOWN },
            { PAD_LEFT, WPAD_BUTTON_LEFT }, { PAD_RIGHT, WPAD_BUTTON_RIGHT },
        };
        buttons(p, held, map, COUNT(map));
        if (held & WPAD_BUTTON_B)
            p->buttons |= 1u << (in_menu ? PAD_B : PAD_RT);
        if (d->exp.type == WPAD_EXP_NUNCHUK) {
            static const struct button nunchuk[] = {
                { PAD_RT, WPAD_NUNCHUK_BUTTON_Z }, { PAD_LT, WPAD_NUNCHUK_BUTTON_C },
            };
            buttons(p, held, nunchuk, COUNT(nunchuk));
            stick(&d->exp.nunchuk.js, &p->lx, &p->ly);
        }
    }
    if (held & (WPAD_BUTTON_HOME | WPAD_CLASSIC_BUTTON_HOME))
        want_quit = true;
}

#endif

#ifdef __wii__
bool plat_motion_available(void) { return true; }

/* Pointing the remote away from the middle of the screen turns the view that way, faster the farther;
   in the middle it holds still. */
static float pointed(float v)
{
    const float a = (v < 0 ? -v : v) - 0.15f;
    if (a <= 0)
        return 0;
    const float r = a >= 0.6f ? 1.0f : a / 0.6f;
    return v < 0 ? -r * r : r * r;
}

void plat_motion(int *dx, int *dy)
{
    static uint32_t before;
    const uint32_t now = plat_ticks_ms();
    const float dt = (float)(now - before) * 0.001f;
    before = now;
    *dx = *dy = 0;
    u32 type;
    if (WPAD_Probe(WPAD_CHAN_0, &type) != WPAD_ERR_NONE)
        return;
    const WPADData *d = WPAD_Data(WPAD_CHAN_0);
    if (!d->ir.valid)
        return;
    const float x = (d->ir.x - 320.0f) / 320.0f, y = (d->ir.y - 240.0f) / 240.0f;
    motion_counts(-pointed(x) * 3.0f, -pointed(y) * 1.6f, dt, dx, dy); /* at most radians a second */
}
#endif

/* Adds what one pad is doing to p. */
static void read_one(int i, plat_pad_t *p)
{
    if (i < 4)
        gamecube_pad(p, i);
#ifdef __wii__
    else
        remote(p, i - 4);
#endif
}

static bool connected(int i)
{
    if (i < 4)
        return gc_connected & (1u << i);
#ifdef __wii__
    u32 type;
    return WPAD_Probe(i - 4, &type) == WPAD_ERR_NONE;
#else
    return false;
#endif
}

bool plat_pad(plat_pad_t *p)
{
    memset(p, 0, sizeof *p);
    if (!taken) { /* the first port and the first remote, as one */
        read_one(0, p);
        read_one(4, p);
    } else {
        for (int i = 0; i < 8; i++)
            if (!(taken & (1u << i)) && connected(i))
                read_one(i, p);
    }
    p->real = true;
    return true;
}

void plat_pads_arrange(void) {}

int plat_pads(int ids[PLAT_PADS])
{
    int n = 0;
    for (int i = 0; i < 8 && n < PLAT_PADS; i++)
        if (connected(i))
            ids[n++] = i + 1;
    return n;
}

bool plat_pad_read(int id, plat_pad_t *p)
{
    memset(p, 0, sizeof *p);
    if (id < 1 || id > 8 || !connected(id - 1))
        return false;
    read_one(id - 1, p);
    p->real = true;
    p->style = id <= 4 ? PAD_STYLE_GAMECUBE : PAD_STYLE_NINTENDO; /* (the first four are its ports) */
    return true;
}

void plat_pads_reserve(const int *ids, int n)
{
    taken = 0;
    for (int i = 0; i < n; i++)
        if (ids[i] >= 1 && ids[i] <= 8)
            taken |= 1u << (ids[i] - 1);
}

void plat_pad_rumble(int id, unsigned heavy, unsigned light, unsigned ms)
{
    if (id < 1 || id > 8)
        return;
    const int i = id - 1;
    const bool on = heavy > 8000 || light > 16000;
    if (i < 4)
        PAD_ControlMotor(i, on ? PAD_MOTOR_RUMBLE : PAD_MOTOR_STOP);
#ifdef __wii__
    else
        WPAD_Rumble(i - 4, on);
#endif
    pad_rumbling = on ? pad_rumbling | (1u << i) : pad_rumbling & ~(1u << i);
    pad_rumble_until[i] = plat_ticks_ms() + ms;
}

/* The motors are on or off. */
void plat_rumble(unsigned heavy, unsigned light, unsigned ms)
{
    bool on = heavy > 8000 || light > 16000;
    PAD_ControlMotor(0, on ? PAD_MOTOR_RUMBLE : PAD_MOTOR_STOP);
#ifdef __wii__
    WPAD_Rumble(WPAD_CHAN_0, on);
#endif
    rumbling = on;
    rumble_until = plat_ticks_ms() + ms;
}

int plat_pad_style(void)
{
#ifdef __wii__
    return gc_pad_last ? PAD_STYLE_GAMECUBE : PAD_STYLE_NINTENDO;
#else
    return PAD_STYLE_GAMECUBE;
#endif
}

void plat_touch_layout(int layout)
{
    in_menu = layout == TOUCH_MENU;
}
