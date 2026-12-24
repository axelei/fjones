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
#define PLAT_NONE_KEYBOARD_MOUSE
#define PLAT_NONE_USER_NAME
#define PLAT_NONE_GOODBYE
#include "plat_none.h"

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
    WPAD_SetDataFormat(WPAD_CHAN_0, WPAD_FMT_BTNS_ACC);
#endif
    mode = VIDEO_GetPreferredMode(NULL);
    for (int i = 0; i < 2; i++) {
        xfb[i] = MEM_K0_TO_K1(SYS_AllocateFramebuffer(mode));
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
        ogc_present(framebuffer, w, h, palette, r_view_h < h ? r_view_h : h, gfx_dimmed ? gfx_dim_plane : NULL,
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
    PAD_ScanPads();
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

static void gamecube_pad(plat_pad_t *p)
{
    static const struct button map[] = {
        { PAD_A, PAD_BUTTON_A }, { PAD_B, PAD_BUTTON_B }, { PAD_LB, PAD_BUTTON_X }, { PAD_BACK, PAD_BUTTON_Y },
        { PAD_RB, PAD_TRIGGER_Z }, { PAD_START, PAD_BUTTON_START },
        { PAD_UP, PAD_BUTTON_UP }, { PAD_DOWN, PAD_BUTTON_DOWN },
        { PAD_LEFT, PAD_BUTTON_LEFT }, { PAD_RIGHT, PAD_BUTTON_RIGHT },
        { PAD_LT, PAD_TRIGGER_L }, { PAD_RT, PAD_TRIGGER_R },
    };
    u32 held = PAD_ButtonsHeld(0);
    int lx = PAD_StickX(0), ly = PAD_StickY(0), rx = PAD_SubStickX(0), ry = PAD_SubStickY(0);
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
static void remote(plat_pad_t *p)
{
    u32 type;
    if (WPAD_Probe(WPAD_CHAN_0, &type) != WPAD_ERR_NONE)
        return;
    u32 held = WPAD_ButtonsHeld(WPAD_CHAN_0);
    if (held)
        gc_pad_last = false;
    WPADData *d = WPAD_Data(WPAD_CHAN_0);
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

bool plat_pad(plat_pad_t *p)
{
    memset(p, 0, sizeof *p);
    gamecube_pad(p);
#ifdef __wii__
    remote(p);
#endif
    p->real = true;
    return true;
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
