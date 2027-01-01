/*
 * The Nintendo Switch (homebrew, libnx; devkitPro's toolchain: see cmake/Switch.cmake). SDL has no public
 * port for the console, so this is a platform of its own: the picture is the software renderer's, shown
 * through the system's framebuffer, with the pad and the touch screen for input and audio_switch.c for sound.
 */

#include <errno.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <switch.h>

#include "gfx.h"
#include "hw.h"
#include "platform.h"
#include "render.h"

#define NX_MAX_W 1920
#define NX_MAX_H 1080
/* The screen the pictures are made for: 720p, the handheld's own, or 1080p when that resolution is chosen
   (a docked console's; in handheld mode the system scales it down). */
static int nx_w = 1280, nx_h = 720;
#define NX_W nx_w
#define NX_H nx_h
#define BASE_DIR "sdmc:/switch/fjones/"

static Framebuffer fb;
static bool fb_ready;
static PadState pad;

/* Split screen: the pads one by one, as 1 to 5: controllers 1 to 4, then the console's own. */
#define SPLIT_PADS 5
static PadState split_pads[SPLIT_PADS];
static unsigned taken; /* other players', a bit each */
static uint32_t pad_rumble_until[SPLIT_PADS];
static bool pad_rumbling[SPLIT_PADS];
static void stop_pad_rumbles(void);
static gfx_color palette_[256];
static uint32_t palette32[256];
static int current_res = RES_ADAPTIVE;
static bool want_quit;
static bool shown_once;
static unsigned long start_ticks;
static int touch_layout = TOUCH_NONE;
static bool using_gpu;
static int want_gpu;
/* Rumble: the motors of the console's own controllers (handheld mode), of a pair of Joy-Cons and of a Pro Controller. */
static HidVibrationDeviceHandle vib_handheld[2], vib_dual[2], vib_pro[1];
static uint32_t rumble_until;
static bool rumbling;

/* There is no console to read what the game says: it goes to a file next to the game (FJLOG.TXT, new at each start). */
__attribute__((constructor)) static void open_log(void)
{
    if (freopen(BASE_DIR "FJLOG.TXT", "w", stderr)) {
        setvbuf(stderr, NULL, _IONBF, 0);
        fprintf(stderr, "Frankie Jones 3D on the Switch\n");
    }
}

/* --- what there is nothing of --------------------------------------------------------------------- */

bool plat_shot_next(const char *path) { (void)path; return false; }
bool plat_gpu_has_options(void)
{
#ifdef FJ_HW
    return true;
#else
    return false;
#endif
}
bool plat_gpu_has_filtering(void)
{
#ifdef FJ_HW
    return true;
#else
    return false;
#endif
}
void plat_gpu_motion_blur(bool on)
{
    (void)on; /* no motion blur here: it only smeared the picture when turning (hwb_set_motion is left for later) */
}

/* --- the hardware renderer (hw_switch.c, deko3d) ------------------------------------------------------ */

/* The system's framebuffer and deko3d's swapchain can't both have the window: one is closed for the other. */
static bool open_framebuffer(void)
{
    NWindow *win = nwindowGetDefault();
    nwindowSetDimensions(win, NX_W, NX_H);
    if (R_FAILED(framebufferCreate(&fb, win, NX_W, NX_H, PIXEL_FORMAT_RGBA_8888, 2)))
        return false;
    framebufferMakeLinear(&fb);
    fb_ready = true;
    return true;
}

void plat_request_gpu(int mode) { want_gpu = mode; }
int plat_gpu_mode(void) { return using_gpu ? want_gpu : 0; }
bool plat_gpu_active(void) { return using_gpu; }

bool plat_gpu_available(void)
{
#ifdef FJ_HW
    return true;
#else
    return false;
#endif
}

/* The hardware renderer has never run on a console, and a crash in it would come back at every start (the setting is saved):
   so a file is made before it starts and removed once it has drawn a few frames. If it is still there at the next start
   the renderer went wrong, and the game starts in software (and saves that). */
#define HW_TRY BASE_DIR "HWTRY.TXT"
static int hw_frames;
#ifdef FJ_HW
static void hw_try_done(void)
{
    if (hw_frames >= 0)
        remove(HW_TRY);
    hw_frames = -1;
}
#endif

bool plat_set_gpu(bool on, int texmode, bool mipmaps, bool effects, bool antialias)
{
#ifdef FJ_HW
    static bool checked;
    FILE *f;
    (void)effects; /* too slow on the console, and not offered: off whatever the settings say */
    if (hwb_set_options(texmode, mipmaps, false, antialias != 0) && using_gpu)
        hw_refresh();
    if (on == using_gpu)
        return using_gpu;
    if (on && !checked) {
        checked = true;
        f = fopen(HW_TRY, "rb");
        if (f) {
            fclose(f);
            remove(HW_TRY);
            fprintf(stderr, "hardware renderer: it did not get through its first frames last time: software instead\n");
            return false;
        }
    }
    if (on) {
        if ((f = fopen(HW_TRY, "wb")) != NULL)
            fclose(f);
        hw_frames = 0;
        if (fb_ready)
            framebufferClose(&fb);
        fb_ready = false;
        using_gpu = hw_start();
        if (!using_gpu) {
            fprintf(stderr, "hardware renderer: could not start, software instead\n");
            open_framebuffer();
        } else
            fprintf(stderr, "hardware renderer: on\n");
    } else {
        hw_stop();
        using_gpu = false;
        hw_try_done();
        open_framebuffer();
        fprintf(stderr, "hardware renderer: off\n");
    }
    return using_gpu;
#else
    (void)on, (void)texmode, (void)mipmaps, (void)effects, (void)antialias;
    return false;
#endif
}

/* The screen's size changes: whoever has the window starts again at the new one. */
static void set_screen(int w, int h)
{
    if (w == nx_w && h == nx_h)
        return;
#ifdef FJ_HW
    if (using_gpu) {
        hw_stop();
        nx_w = w;
        nx_h = h;
        switch_set_output(w, h);
        using_gpu = hw_start();
        if (!using_gpu)
            open_framebuffer();
        return;
    }
    switch_set_output(w, h);
#endif
    nx_w = w;
    nx_h = h;
    if (fb_ready) {
        framebufferClose(&fb);
        fb_ready = false;
        open_framebuffer();
    }
}

bool plat_gpu_shot(const char *path)
{
#if defined(FJ_HW) && defined(FJ_TEST_DIR)
    return using_gpu && hwb_shot(path);
#else
    (void)path;
    return false;
#endif
}
/* libnx's keyboard is an applet over the game: open does not return until it is closed, so poll only hands
   over what it said. */
static char osk_answer[64];
static plat_osk_t osk_state = PLAT_OSK_CANCELLED;

bool plat_osk_available(void) { return true; }

bool plat_osk_open(const char *initial, size_t size)
{
    SwkbdConfig kbd;
    if (size < 2 || R_FAILED(swkbdCreate(&kbd, 0)))
        return false;
    if (size > sizeof osk_answer)
        size = sizeof osk_answer;
    swkbdConfigMakePresetDefault(&kbd);
    swkbdConfigSetStringLenMax(&kbd, (u32)(size - 1));
    swkbdConfigSetInitialText(&kbd, initial);
    snprintf(osk_answer, sizeof osk_answer, "%s", initial);
    Result r = swkbdShow(&kbd, osk_answer, size); /* (an error is also how it says it was given up) */
    swkbdClose(&kbd);
    osk_state = R_SUCCEEDED(r) ? PLAT_OSK_DONE : PLAT_OSK_CANCELLED;
    fprintf(stderr, "keyboard: %s\n", R_SUCCEEDED(r) ? "done" : "given up");
    return true;
}

plat_osk_t plat_osk_poll(char *buf, size_t size)
{
    snprintf(buf, size, "%s", osk_answer);
    return osk_state;
}

void plat_osk_close(void) {}
bool plat_res_needs_confirm(void) { return false; }
void plat_set_vsync(bool on) { (void)on; }
uint32_t plat_free_kb(void) { return UINT32_MAX; }

#define PLAT_NONE_GPU_APIS
#define PLAT_NONE_STEREO
#define PLAT_NONE_SECOND_SCREEN
#define PLAT_NONE_WINDOW
#define PLAT_NONE_KEYBOARD_MOUSE
#define PLAT_NONE_USER_NAME
#define PLAT_NONE_GOODBYE
#define PLAT_HAS_MOTION
#include "plat_none.h"
#include "motion.h"

/* --- start and stop ------------------------------------------------------------------------------- */

const char *plat_base_dir(void)
{
    return BASE_DIR;
}

const char *plat_save_dir(void)
{
    return BASE_DIR;
}

/* The language the console is set to, as the codes the game knows. */
const char *plat_language(void)
{
    static char lang[16];
    if (lang[0])
        return lang;
    static const char *const codes[] = {
        "ja", "en", "fr", "de", "it", "es", "zh", "ko", "nl", "pt", "ru", "zh", "zh",
        "en", "fr", "es", "zh", "zh", "pt"
    };
    if (R_SUCCEEDED(setInitialize())) {
        u64 code = 0;
        SetLanguage l;
        if (R_SUCCEEDED(setGetSystemLanguage(&code)) && R_SUCCEEDED(setMakeLanguage(code, &l)) &&
            (unsigned)l < sizeof codes / sizeof codes[0])
            snprintf(lang, sizeof lang, "%s", codes[l]);
        setExit();
    }
    if (!lang[0])
        snprintf(lang, sizeof lang, "en");
    return lang;
}

bool plat_init(const char *title)
{
    (void)title;
    fprintf(stderr, "plat_init\n");
    mkdir("sdmc:/switch", 0777);
    mkdir(BASE_DIR, 0777);
    padConfigureInput(4, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&pad);
    for (int i = 0; i < SPLIT_PADS; i++)
        padInitializeWithMask(&split_pads[i], 1ULL << (i < 4 ? HidNpadIdType_No1 + i : 32));
    hidSetNpadJoyHoldType(HidNpadJoyHoldType_Horizontal); /* (a lone Joy-Con is held sideways) */
    hidInitializeVibrationDevices(vib_handheld, 2, HidNpadIdType_Handheld, HidNpadStyleTag_NpadHandheld);
    hidInitializeVibrationDevices(vib_dual, 2, HidNpadIdType_No1, HidNpadStyleTag_NpadJoyDual);
    hidInitializeVibrationDevices(vib_pro, 1, HidNpadIdType_No1, HidNpadStyleTag_NpadFullKey);
    hidInitializeTouchScreen();
    if (!open_framebuffer())
        return false;
    start_ticks = (unsigned long)armGetSystemTick();
    fprintf(stderr, "framebuffer ok\n");
    return true;
}

void plat_shutdown(void)
{
#ifdef FJ_HW
    if (using_gpu) {
        hw_stop();
        using_gpu = false;
        if (hw_frames > 0) /* a clean exit after drawing: nothing went wrong */
            hw_try_done();
    }
#endif
    if (fb_ready)
        framebufferClose(&fb);
    fb_ready = false;
}

void plat_error(const char *message)
{
    FILE *f = fopen(BASE_DIR "error.txt", "w");
    if (f) {
        fprintf(f, "%s\n", message);
        fclose(f);
    }
    fprintf(stderr, "%s\n", message);
}

/* --- time ------------------------------------------------------------------------------------------ */

uint32_t plat_ticks_ms(void)
{
    return (uint32_t)(armTicksToNs(armGetSystemTick()) / 1000000ULL);
}

void plat_sleep_ms(uint32_t ms)
{
    svcSleepThread((int64_t)ms * 1000000);
}

/* The program's heap (libnx gives it all the memory the system allows at the start). */
extern char *fake_heap_start, *fake_heap_end;

void plat_memory(unsigned long *used_kb, unsigned long *free_kb)
{
    struct mallinfo mi = mallinfo();
    unsigned long used = (unsigned long)mi.uordblks;
    unsigned long heap = (unsigned long)(fake_heap_end - fake_heap_start);
    if (used_kb)
        *used_kb = used / 1024;
    if (free_kb)
        *free_kb = heap > used ? (heap - used) / 1024 : 0;
}

/* --- the picture ----------------------------------------------------------------------------------- */

bool plat_res_available(int res)
{
    return plat_res_fits(res, NX_MAX_W, NX_MAX_H);
}

bool plat_set_res(int res)
{
    if (!plat_res_available(res))
        return false;
    current_res = res;
    set_screen(res == RES_1920X1080 ? NX_MAX_W : 1280, res == RES_1920X1080 ? NX_MAX_H : 720);
    return true;
}

void plat_screen_size(int *w, int *h)
{
    if (current_res == RES_ADAPTIVE) { /* the screen's own shape, at half its size */
        *w = 640; /* half the handheld's screen */
        *h = 360;
        return;
    }
    plat_res_size(current_res, w, h);
}

void plat_set_palette(const gfx_color pal[256])
{
    memcpy(palette_, pal, sizeof palette_);
    for (int i = 0; i < 256; i++)
        palette32[i] = 0xFF000000u | (uint32_t)palette_[i].b << 16 | (uint32_t)palette_[i].g << 8 | palette_[i].r;
}

void plat_present(const uint8_t *framebuffer, int w, int h)
{
#ifdef FJ_HW
    if (using_gpu) { /* deko3d draws the whole screen: the 3D view, then this picture over it */
        switch_present(framebuffer, w, h, palette_, r_page_rows(h), gfx_dimmed ? gfx_dim_plane : NULL,
                       GPU_KEY_COLOR, true);
        if (hw_frames >= 0 && ++hw_frames == 30) {
            fprintf(stderr, "hardware renderer: 30 frames drawn\n");
            hw_try_done();
        }
        return;
    }
#endif
    if (!fb_ready)
        return;
    static int frames;
    static uint32_t last_ms;
    uint32_t now_ms = plat_ticks_ms();
    if (frames < 5 || frames % 200 == 0)
        fprintf(stderr, "frame %d (%dx%d), %u ms since the last\n", frames, w, h, (unsigned)(now_ms - last_ms));
    last_ms = now_ms;
    if (frames == 120 || frames == 400) { /* (a look at what is drawn, for the tests: only if SHOTS is there) */
        FILE *probe = fopen(BASE_DIR "SHOTS", "rb");
        if (probe) {
            fclose(probe);
            char name[64];
            snprintf(name, sizeof name, BASE_DIR "FJSHOT%d.PPM", frames);
            FILE *f = fopen(name, "wb");
            if (f) {
                fprintf(f, "P6 %d %d 255\n", w, h);
                for (int i = 0; i < w * h; i++) {
                    const gfx_color *c = &palette_[framebuffer[i]];
                    fputc(c->r, f), fputc(c->g, f), fputc(c->b, f);
                }
                fclose(f);
            }
        }
    }
    frames++;
    uint32_t t0 = plat_ticks_ms();
    u32 stride;
    u32 *out = (u32 *)framebufferBegin(&fb, &stride);
    uint32_t t1 = plat_ticks_ms();
    int pitch = (int)(stride / sizeof(u32));
    /* The picture fills the screen if it has the screen's shape, else it is 4:3 (the game's 320x200 is a 4:3
       picture) with a bar at each side. */
    int dw = NX_W, dh = NX_H, dx = 0;
    if (w * NX_H != h * NX_W) {
        dw = NX_H * 4 / 3;
        dx = (NX_W - dw) / 2;
    }
    if (!shown_once) { /* (the bars: black, once; the system gives a new buffer each time, so they are every time) */
        shown_once = true;
    }
    static int xmap[NX_MAX_W];
    static int map_w = -1, map_dw = -1;
    if (map_w != w || map_dw != dw) {
        for (int x = 0; x < dw; x++)
            xmap[x] = x * w / dw;
        map_w = w;
        map_dw = dw;
    }
    for (int y = 0; y < dh; y++) {
        u32 *row = out + y * pitch;
        const uint8_t *src = framebuffer + (y * h / dh) * w;
        for (int x = 0; x < dx; x++)
            row[x] = 0xFF000000u;
        for (int x = 0; x < dw; x++)
            row[dx + x] = palette32[src[xmap[x]]];
        for (int x = dx + dw; x < NX_W; x++)
            row[x] = 0xFF000000u;
    }
    uint32_t t2 = plat_ticks_ms();
    framebufferEnd(&fb);
    if (frames == 100 || frames == 101)
        fprintf(stderr, "present: begin %u ms, copy %u ms, end %u ms\n", (unsigned)(t1 - t0), (unsigned)(t2 - t1), (unsigned)(plat_ticks_ms() - t2));
}

/* --- input ------------------------------------------------------------------------------------------ */

void plat_poll(void)
{
    if (!appletMainLoop())
        want_quit = true;
    padUpdate(&pad);
    for (int i = 0; i < SPLIT_PADS; i++)
        padUpdate(&split_pads[i]);
    stop_pad_rumbles();
    if (rumbling && (int32_t)(plat_ticks_ms() - rumble_until) >= 0)
        plat_rumble(0, 0, 0);
}

bool plat_quit_requested(void)
{
    return want_quit;
}

/* The larger push of two of the same axis. */
static int pushed(int a, int b)
{
    return abs(b) > abs(a) ? b : a;
}

/* Adds what one controller is doing to p. */
static void read_one(PadState *from, plat_pad_t *p)
{
    const u64 b = padGetButtons(from), style = padGetStyleSet(from);
    /* A lone Joy-Con, held sideways with SL and SR on top: its stick and buttons are turned, and by
       position it is a small pad with one stick. SR fires. */
    struct button {
        int pad;
        u64 nx;
    };
    static const struct button whole[] = {
        { PAD_A, HidNpadButton_B }, { PAD_B, HidNpadButton_A }, /* by position: the south button is the game's A */
        { PAD_X, HidNpadButton_Y }, { PAD_Y, HidNpadButton_X },
        { PAD_BACK, HidNpadButton_Minus }, { PAD_START, HidNpadButton_Plus },
        { PAD_LSTICK, HidNpadButton_StickL }, { PAD_RSTICK, HidNpadButton_StickR },
        { PAD_LB, HidNpadButton_L }, { PAD_RB, HidNpadButton_R },
        { PAD_UP, HidNpadButton_Up }, { PAD_DOWN, HidNpadButton_Down },
        { PAD_LEFT, HidNpadButton_Left }, { PAD_RIGHT, HidNpadButton_Right },
        { PAD_LT, HidNpadButton_ZL }, { PAD_RT, HidNpadButton_ZR },
    }, left[] = {
        { PAD_A, HidNpadButton_Left }, { PAD_B, HidNpadButton_Down }, { PAD_X, HidNpadButton_Up },
        { PAD_Y, HidNpadButton_Right }, { PAD_START, HidNpadButton_Minus }, { PAD_LSTICK, HidNpadButton_StickL },
        { PAD_LT, HidNpadButton_LeftSL }, { PAD_RT, HidNpadButton_LeftSR }, { PAD_LB, HidNpadButton_L },
        { PAD_RB, HidNpadButton_ZL },
    }, right[] = {
        { PAD_A, HidNpadButton_A }, { PAD_B, HidNpadButton_X }, { PAD_X, HidNpadButton_B },
        { PAD_Y, HidNpadButton_Y }, { PAD_START, HidNpadButton_Plus }, { PAD_LSTICK, HidNpadButton_StickR },
        { PAD_LT, HidNpadButton_RightSL }, { PAD_RT, HidNpadButton_RightSR }, { PAD_LB, HidNpadButton_R },
        { PAD_RB, HidNpadButton_ZR },
    };
    const bool lone_left = style & HidNpadStyleTag_NpadJoyLeft, lone_right = style & HidNpadStyleTag_NpadJoyRight;
    const struct button *map = lone_left ? left : lone_right ? right : whole;
    const size_t n = lone_left    ? sizeof left / sizeof left[0]
                     : lone_right ? sizeof right / sizeof right[0]
                                  : sizeof whole / sizeof whole[0];
    for (size_t i = 0; i < n; i++)
        if (b & map[i].nx)
            p->buttons |= 1u << map[i].pad;
    const HidAnalogStickState l = padGetStickPos(from, 0), r = padGetStickPos(from, 1);
    if (lone_left) { /* the console's y is up */
        p->lx = pushed(p->lx, -l.y);
        p->ly = pushed(p->ly, -l.x);
    } else if (lone_right) {
        p->lx = pushed(p->lx, r.y);
        p->ly = pushed(p->ly, r.x);
    } else {
        p->lx = pushed(p->lx, l.x);
        p->ly = pushed(p->ly, -l.y);
        p->rx = pushed(p->rx, r.x);
        p->ry = pushed(p->ry, -r.y);
        p->two_sticks = true;
    }
    p->real = true;
}

bool plat_pad(plat_pad_t *p)
{
    memset(p, 0, sizeof *p);
    if (!taken)
        read_one(&pad, p); /* (controller 1 and the console's own, as one) */
    else
        for (int i = 0; i < SPLIT_PADS; i++)
            if (!(taken & (1u << i)) && padIsConnected(&split_pads[i]))
                read_one(&split_pads[i], p);
    p->real = true;
    return true;
}

void plat_pads_arrange(void)
{
    HidLaControllerSupportArg arg;
    hidLaCreateControllerSupportArg(&arg);
    arg.hdr.player_count_min = 1;
    arg.hdr.player_count_max = 4;
    arg.hdr.enable_single_mode = 0;
    hidLaShowControllerSupport(NULL, &arg); /* (if it cannot be shown, the controllers stay as they are) */
    for (int i = 0; i < SPLIT_PADS; i++)
        padUpdate(&split_pads[i]);
}

int plat_pads(int ids[PLAT_PADS])
{
    int n = 0;
    for (int i = 0; i < SPLIT_PADS; i++)
        if (padIsConnected(&split_pads[i]))
            ids[n++] = i + 1;
    return n;
}

bool plat_pad_read(int id, plat_pad_t *p)
{
    memset(p, 0, sizeof *p);
    if (id < 1 || id > SPLIT_PADS || !padIsConnected(&split_pads[id - 1]))
        return false;
    read_one(&split_pads[id - 1], p);
    return true;
}

void plat_pads_reserve(const int *ids, int n)
{
    taken = 0;
    for (int i = 0; i < n; i++)
        if (ids[i] >= 1 && ids[i] <= SPLIT_PADS)
            taken |= 1u << (ids[i] - 1);
}

static void shake_pad(int i, float heavy, float light)
{
    const u64 style = padGetStyleSet(&split_pads[i]);
    const HidNpadIdType who = i < 4 ? (HidNpadIdType)(HidNpadIdType_No1 + i) : HidNpadIdType_Handheld;
    HidVibrationDeviceHandle handles[2];
    const int count = style & (HidNpadStyleTag_NpadJoyDual | HidNpadStyleTag_NpadHandheld) ? 2 : 1;
    const u64 tag = style & HidNpadStyleTag_NpadHandheld  ? HidNpadStyleTag_NpadHandheld
                    : style & HidNpadStyleTag_NpadJoyDual  ? HidNpadStyleTag_NpadJoyDual
                    : style & HidNpadStyleTag_NpadJoyLeft  ? HidNpadStyleTag_NpadJoyLeft
                    : style & HidNpadStyleTag_NpadJoyRight ? HidNpadStyleTag_NpadJoyRight
                                                           : HidNpadStyleTag_NpadFullKey;
    if (R_FAILED(hidInitializeVibrationDevices(handles, count, who, (HidNpadStyleTag)tag)))
        return;
    const HidVibrationValue v = { .amp_low = heavy, .freq_low = 160.0f, .amp_high = light, .freq_high = 320.0f };
    const HidVibrationValue both[2] = { v, v };
    hidSendVibrationValues(handles, both, count);
}

void plat_pad_rumble(int id, unsigned heavy, unsigned light, unsigned ms)
{
    if (id < 1 || id > SPLIT_PADS)
        return;
    shake_pad(id - 1, (float)heavy / 65535.0f, (float)light / 65535.0f);
    pad_rumbling[id - 1] = heavy || light;
    pad_rumble_until[id - 1] = plat_ticks_ms() + ms;
}

static void stop_pad_rumbles(void)
{
    for (int i = 0; i < SPLIT_PADS; i++)
        if (pad_rumbling[i] && (int32_t)(plat_ticks_ms() - pad_rumble_until[i]) >= 0) {
            shake_pad(i, 0, 0);
            pad_rumbling[i] = false;
        }
}

/* The gyroscopes: the console's own, a Pro Controller's, a pair of Joy-Cons' (the right one is read). */
static HidSixAxisSensorHandle gyro_handheld, gyro_pro, gyro_pair[2];

static void start_gyros(void)
{
    static bool started;
    if (started)
        return;
    started = true;
    hidGetSixAxisSensorHandles(&gyro_handheld, 1, HidNpadIdType_Handheld, HidNpadStyleTag_NpadHandheld);
    hidGetSixAxisSensorHandles(&gyro_pro, 1, HidNpadIdType_No1, HidNpadStyleTag_NpadFullKey);
    hidGetSixAxisSensorHandles(gyro_pair, 2, HidNpadIdType_No1, HidNpadStyleTag_NpadJoyDual);
    hidStartSixAxisSensor(gyro_handheld);
    hidStartSixAxisSensor(gyro_pro);
    hidStartSixAxisSensor(gyro_pair[0]);
    hidStartSixAxisSensor(gyro_pair[1]);
}

bool plat_motion_available(void) { return true; }

void plat_motion(int *dx, int *dy)
{
    static uint32_t before;
    start_gyros();
    const u64 style = padGetStyleSet(&pad);
    const HidSixAxisSensorHandle handle = style & HidNpadStyleTag_NpadHandheld ? gyro_handheld
                                        : style & HidNpadStyleTag_NpadFullKey  ? gyro_pro
                                                                               : gyro_pair[1];
    HidSixAxisSensorState state = { 0 };
    const uint32_t now = plat_ticks_ms();
    const float dt = (float)(now - before) * 0.001f;
    before = now;
    *dx = *dy = 0;
    if (hidGetSixAxisSensorStates(handle, &state, 1) < 1)
        return;
    /* Turns a second, about x (right), y (the far edge) and z (out of the screen). Held up at a slant,
       turning left is about both of the last two. */
    const float turn = 6.2831853f;
    motion_counts((state.angular_velocity.y + state.angular_velocity.z) * 0.707f * turn,
                  state.angular_velocity.x * turn, dt, dx, dy);
}

/* heavy and light are 0 to 65535: the low-pitched motor is the heavy one, the high-pitched one the light one. */
void plat_rumble(unsigned heavy, unsigned light, unsigned ms)
{
    HidVibrationValue v = { .amp_low = (float)heavy / 65535.0f, .freq_low = 160.0f,
                            .amp_high = (float)light / 65535.0f, .freq_high = 320.0f };
    HidVibrationValue two[2] = { v, v };
    hidSendVibrationValues(vib_handheld, two, 2);
    hidSendVibrationValues(vib_dual, two, 2);
    hidSendVibrationValues(vib_pro, two, 1);
    rumbling = heavy || light;
    rumble_until = plat_ticks_ms() + ms;
}

int plat_pad_style(void)
{
    return PAD_STYLE_NINTENDO;
}

void plat_touch_layout(int layout)
{
    touch_layout = layout; /* (the touch screen has no buttons yet) */
}
