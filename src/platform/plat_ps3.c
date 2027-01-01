/*
 * The PS3 (homebrew, PSL1GHT: see cmake/PS3.cmake). No SDL: the picture is the software renderer's, made
 * into pixels by the main processor and enlarged to the screen by the graphics chip's copy (or, with the hardware
 * renderer on, the chip draws the 3D view: hw_ps3.c); the input is the
 * first pad found; audio_ps3.c is the sound. The game's files, its saves and its
 * log are beside the program (the package's USRDIR).
 */

#include <io/pad.h>
#include <malloc.h>
#include <rsx/rsx.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/process.h>
#include <sys/stat.h>
#include <sys/systime.h>
#include <sysutil/sysutil.h>
#include <sysutil/video.h>
#include <unistd.h>

#include "gfx.h"
#include "hw.h"
#include "platform.h"
#include "ps3_gpu.h"
#include "render.h"

SYS_PROCESS_PARAM(1001, 0x100000); /* (the main thread's stack: 1 MB) */

#define INSTALLED_DIR "/dev_hdd0/game/FJNS00001/USRDIR/"

#define COMMANDS 0x100000
#define IO_BYTES (4 * 0x100000)
#define SRC_W 1920 /* the largest picture drawn: 1080p */
#define SRC_MAX (SRC_W * 1080)

static gcmContextData *context;
static uint32_t screen_w, screen_h;
static uint32_t *screen[2], *source[2];
static uint32_t screen_at[2], source_at[2];
static int back;
static bool first_flip = true, vsync = true;
static bool flip_pending; /* one was asked for and not yet waited for */
static uint32_t bars_for; /* the picture's width on the screen that the sides have been cleared for */
static int bars;          /* buffers still to clear */
static gfx_color palette[256]; /* the hardware renderer's side of the palette */
static bool using_gpu;
static uint32_t palette32[256];
static int current_res = RES_ADAPTIVE;
static volatile bool want_quit;
static uint32_t rumble_until;
static bool rumbling;
static padData pad_last;
static int pad_port = -1;

/* Split screen: the pads one by one are the ports, as 1 up. */
static unsigned taken; /* other players', a bit each */
static padData split_last[MAX_PADS];
static uint32_t pad_rumble_until[MAX_PADS];
static unsigned pad_rumbling; /* a bit each */

/* --- what there is nothing of --------------------------------------------------------------------- */

#define PLAT_NONE_GPU_APIS
#define PLAT_NONE_STEREO
#define PLAT_NONE_SECOND_SCREEN
#define PLAT_NONE_WINDOW
#define PLAT_NONE_OSK
#define PLAT_NONE_USER_NAME
#define PLAT_NONE_GOODBYE
#include "plat_none.h"
#include <sysmodule/sysmodule.h>
#include <io/kb.h>
#include <io/mouse.h>
#include "usbkbd.h"

/* (The keyboard is read in packet mode: each report is all the keys held.) */
static void read_kbd_mouse(void)
{
    KbData k;
    if (ioKbRead(0, &k) == 0 && k.nb_keycode > 0) {
        memset(kbd_keys, 0, sizeof kbd_keys);
        for (int i = 0; i < k.nb_keycode; i++)
            usb_key_set(k.keycode[i] & 0xFF, true);
        usb_modifiers(k.mkey._KbMkeyU.mkeys);
    }
    static mouseDataList list;
    if (ioMouseGetDataList(0, &list) == 0)
        for (u32 i = 0; i < list.count; i++) {
            mouse_x += list.list[i].x_axis;
            mouse_y += list.list[i].y_axis;
            mouse_z += list.list[i].wheel;
            usb_mouse_button(MOUSE_LEFT, list.list[i].buttons & 1);
            usb_mouse_button(MOUSE_RIGHT, list.list[i].buttons & 2);
            usb_mouse_button(MOUSE_MIDDLE, list.list[i].buttons & 4);
        }
}

void plat_set_kbd_mouse(bool on)
{
    static bool started;
    if (on && !started) {
        sysModuleLoad(SYSMODULE_IO);
        ioKbInit(1);
        ioKbSetCodeType(0, KB_CODETYPE_RAW);
        ioKbSetReadMode(0, KB_RMODE_PACKET);
        ioMouseInit(1);
        started = true;
    }
    if (on != kbd_on)
        usb_forget();
    kbd_on = on;
}

bool plat_has_keyboard(void) { return kbd_on; }
bool plat_key_down(int key) { return usb_key_down(key); }
void plat_mouse_capture(bool on) { (void)on; }
void plat_mouse(plat_mouse_t *m) { usb_mouse(m); }

bool plat_res_needs_confirm(void) { return false; }
uint32_t plat_free_kb(void) { return UINT32_MAX; }

/* --- the hardware renderer (hw.h, hw_ps3.c) ------------------------------------------------------- */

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
        bars_for = 0; /* (the chip may have left its view at the sides) */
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

/* --- start and stop ------------------------------------------------------------------------------- */

/* Where DATA.PAK is: beside the program that was started (which the system calls /app_home), else where the
   package installs it. */
static const char *game_dir(void)
{
    static const char *dir;
    if (!dir) {
        FILE *f = fopen("/app_home/DATA.PAK", "rb");
        dir = f ? "/app_home/" : INSTALLED_DIR;
        if (f)
            fclose(f);
    }
    return dir;
}

/* Saves and settings too: a program can't make a folder at the top of the PS3's disk, and may write in its
   own. (A console test build has its folder instead.) */
static const char *save_dir(void)
{
#ifdef FJ_TEST_DIR
    mkdir(FJ_TEST_DIR, 0777);
    return FJ_TEST_DIR;
#else
    return game_dir();
#endif
}

/* There is no console to read what the game says: it goes to FJLOG.TXT, new at each start. Opened by
   whoever asks for a folder first, which is before anything is read. */
static void open_log(void)
{
    static bool opened;
    if (opened)
        return;
    opened = true;
    char path[256];
    snprintf(path, sizeof path, "%sFJLOG.TXT", save_dir());
    FILE *f = fopen(path, "w");
    if (f) {
        setvbuf(f, NULL, _IONBF, 0);
        stderr = f; /* (not freopen: this C library's descriptor 2 is the debugger's, whatever is opened) */
        fprintf(stderr, "Frankie Jones 3D on the PS3\nfiles from %s, saves in %s\n", game_dir(), save_dir());
    }
}

const char *plat_base_dir(void)
{
    open_log();
    return game_dir();
}

const char *plat_save_dir(void)
{
    open_log();
    return save_dir();
}

const char *plat_language(void)
{
    static const char *const codes[] = { "ja", "en", "fr", "es", "de", "it", "nl", "pt", "ru", "ko",
                                         "zh", "zh", "fi", "sv", "da", "no", "pl", "pt", "en" };
    int32_t l = 1;
    if (sysUtilGetSystemParamInt(SYSUTIL_SYSTEMPARAM_ID_LANG, &l) != 0)
        return "en";
    return l >= 0 && l < (int32_t)(sizeof codes / sizeof codes[0]) ? codes[l] : "en";
}

/* "Quit game" from the system's menu. */
static void system_event(u64 status, u64 param, void *data)
{
    (void)param, (void)data;
    if (status == SYSUTIL_EXIT_GAME)
        want_quit = true;
}

static bool open_video(void)
{
    void *io = memalign(0x100000, IO_BYTES);
    if (!io || rsxInit(&context, COMMANDS, IO_BYTES, io) != 0)
        return false;
    videoState state;
    videoResolution res;
    if (videoGetState(0, 0, &state) != 0 || videoGetResolution(state.displayMode.resolution, &res) != 0)
        return false;
    videoConfiguration config;
    memset(&config, 0, sizeof config);
    config.resolution = state.displayMode.resolution;
    config.format = VIDEO_BUFFER_FORMAT_XRGB;
    config.pitch = res.width * 4;
    if (videoConfigure(0, &config, NULL, 0) != 0)
        return false;
    screen_w = res.width;
    screen_h = res.height;
    gcmSetFlipMode(GCM_FLIP_VSYNC);
    for (int i = 0; i < 2; i++) {
        screen[i] = rsxMemalign(64, screen_w * screen_h * 4);
        source[i] = rsxMemalign(64, SRC_MAX * 4);
        if (!screen[i] || !source[i])
            return false;
        memset(screen[i], 0, screen_w * screen_h * 4);
        rsxAddressToOffset(screen[i], &screen_at[i]);
        rsxAddressToOffset(source[i], &source_at[i]);
        gcmSetDisplayBuffer(i, screen_at[i], screen_w * 4, screen_w, screen_h);
    }
    gcmResetFlipStatus();
    return true;
}

bool plat_init(const char *title)
{
    (void)title;
    open_log();
    if (!open_video()) {
        fprintf(stderr, "video: could not be set up\n");
        return false;
    }
    sysUtilRegisterCallback(SYSUTIL_EVENT_SLOT0, system_event, NULL);
    ioPadInit(7);
    fprintf(stderr, "plat_init: video %ux%u\n", (unsigned)screen_w, (unsigned)screen_h);
    return true;
}

static void wait_flip(void)
{
    if (flip_pending) {
        while (gcmGetFlipStatus() != 0)
            usleep(200);
        gcmResetFlipStatus();
        flip_pending = false;
    }
}

bool ps3_target(ps3_target_t *t)
{
    if (!context)
        return false;
    wait_flip(); /* (the buffers about to be written over are free) */
    t->context = context;
    t->width = screen_w;
    t->height = screen_h;
    t->offset = screen_at[back];
    t->pixels = screen[back];
    return true;
}

void ps3_flip(void)
{
    gcmSetFlip(context, (u8)back);
    rsxFlushBuffer(context);
    gcmSetWaitFlip(context);
    back ^= 1;
    flip_pending = true;
    if (first_flip) {
        first_flip = false;
        fprintf(stderr, "first frame%s\n", using_gpu ? ", drawn by the graphics chip" : "");
    }
}

/* The picture fills the screen if it has the screen's shape, else it is 4:3 (the game's 320x200 is a 4:3
   picture) with a bar at each side. */
void ps3_fit(int w, int h, uint32_t *x, uint32_t *width)
{
    *width = screen_w;
    *x = 0;
    if ((uint32_t)w * screen_h != (uint32_t)h * screen_w && screen_w * 3 > screen_h * 4) {
        *width = screen_h * 4 / 3;
        *x = (screen_w - *width) / 2;
    }
}

void plat_shutdown(void)
{
    hw_stop();
    using_gpu = false;
    plat_rumble(0, 0, 0);
    if (context) {
        wait_flip();
        rsxFinish(context, 1);
        sysUtilUnregisterCallback(SYSUTIL_EVENT_SLOT0);
    }
}

void plat_error(const char *message)
{
    open_log();
    char path[256];
    snprintf(path, sizeof path, "%serror.txt", save_dir());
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
    u64 sec = 0, nsec = 0;
    sysGetCurrentTime(&sec, &nsec);
    return (uint32_t)(sec * 1000 + nsec / 1000000);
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
    if (free_kb) /* (some 200 MB are the program's; what is left of them isn't asked for) */
        *free_kb = 0;
}

/* --- the picture ----------------------------------------------------------------------------------- */

bool plat_res_available(int res)
{
    return plat_res_fits(res, (int)screen_w, (int)screen_h) && res != RES_3840X2160;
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
    if (current_res == RES_ADAPTIVE) { /* the screen's own shape, at a third of a 1080 screen's size */
        if (screen_w * 9 == screen_h * 16) {
            *w = 640;
            *h = 360;
        } else {
            *w = 320;
            *h = 240;
        }
        return;
    }
    plat_res_size(current_res, w, h);
}

void plat_set_vsync(bool on)
{
    if (on != vsync && context)
        gcmSetFlipMode(on ? GCM_FLIP_VSYNC : GCM_FLIP_HSYNC);
    vsync = on;
}

void plat_set_palette(const gfx_color pal[256])
{
    memcpy(palette, pal, sizeof palette);
    for (int i = 0; i < 256; i++)
        palette32[i] = (uint32_t)pal[i].r << 16 | (uint32_t)pal[i].g << 8 | pal[i].b;
}

void plat_present(const uint8_t *framebuffer, int w, int h)
{
    if (!context || w * h > SRC_MAX)
        return;
    if (using_gpu) { /* the graphics chip puts the picture over its 3D view */
        ps3_present(framebuffer, w, h, palette, r_page_rows(h), gfx_dimmed ? gfx_dim_plane : NULL,
                    GPU_KEY_COLOR);
        return;
    }
    wait_flip(); /* (the buffers about to be written over are free) */
    static uint32_t line[SRC_W];
    uint32_t *src = source[back];
    for (int y = 0; y < h; y++) {
        const uint8_t *in = framebuffer + y * w;
        for (int x = 0; x < w; x++)
            line[x] = palette32[in[x]];
        memcpy(src + y * w, line, (size_t)w * 4); /* (the graphics chip's memory: in whole lines) */
    }
    uint32_t dw, dx;
    ps3_fit(w, h, &dx, &dw);
    if (bars_for != dw) {
        bars_for = dw;
        bars = 2;
    }
    if (bars) { /* what a wider picture left at the sides, in each buffer in its turn */
        memset(screen[back], 0, screen_w * screen_h * 4);
        bars--;
    }

    gcmTransferScale scale;
    memset(&scale, 0, sizeof scale);
    scale.conversion = GCM_TRANSFER_CONVERSION_TRUNCATE;
    scale.format = GCM_TRANSFER_SCALE_FORMAT_A8R8G8B8;
    scale.operation = GCM_TRANSFER_OPERATION_SRCCOPY;
    scale.origin = GCM_TRANSFER_ORIGIN_CORNER;
    scale.interp = GCM_TRANSFER_INTERPOLATOR_NEAREST;
    scale.clipX = (s16)dx;
    scale.clipW = (u16)dw;
    scale.clipH = (u16)screen_h;
    scale.outX = (s16)dx;
    scale.outW = (u16)dw;
    scale.outH = (u16)screen_h;
    scale.ratioX = rsxGetFixedSint32((f32)w / dw);
    scale.ratioY = rsxGetFixedSint32((f32)h / screen_h);
    scale.inW = (u16)w;
    scale.inH = (u16)h;
    scale.pitch = (u16)(w * 4);
    scale.offset = source_at[back];
    gcmTransferSurface to;
    memset(&to, 0, sizeof to);
    to.format = GCM_TRANSFER_SURFACE_FORMAT_A8R8G8B8;
    to.pitch = (u16)(screen_w * 4);
    to.offset = screen_at[back];
    rsxSetTransferScaleMode(context, GCM_TRANSFER_LOCAL_TO_LOCAL, GCM_TRANSFER_SURFACE);
    rsxSetTransferScaleSurface(context, &scale, &to);
    ps3_flip();
}

/* --- input ------------------------------------------------------------------------------------------ */

void plat_poll(void)
{
    if (kbd_on)
        read_kbd_mouse();
    sysUtilCheckCallback();
    if (rumbling && (int32_t)(plat_ticks_ms() - rumble_until) >= 0)
        plat_rumble(0, 0, 0);
    for (int i = 0; i < MAX_PADS; i++)
        if ((pad_rumbling & (1u << i)) && (int32_t)(plat_ticks_ms() - pad_rumble_until[i]) >= 0)
            plat_pad_rumble(i + 1, 0, 0, 0);
}

bool plat_quit_requested(void)
{
    return want_quit;
}

static int axis(int v)
{
    int a = (v - 128) * PAD_AXIS_MAX / 127;
    return a > PAD_AXIS_MAX ? PAD_AXIS_MAX : a < -PAD_AXIS_MAX ? -PAD_AXIS_MAX : a;
}

static void fill_pad(const padData *s, plat_pad_t *p)
{
    const struct { int pad; unsigned down; } map[] = {
        { PAD_A, s->BTN_CROSS }, { PAD_B, s->BTN_CIRCLE }, { PAD_X, s->BTN_SQUARE }, { PAD_Y, s->BTN_TRIANGLE },
        { PAD_BACK, s->BTN_SELECT }, { PAD_START, s->BTN_START }, { PAD_LSTICK, s->BTN_L3 },
        { PAD_RSTICK, s->BTN_R3 }, { PAD_LB, s->BTN_L1 }, { PAD_RB, s->BTN_R1 }, { PAD_LT, s->BTN_L2 },
        { PAD_RT, s->BTN_R2 }, { PAD_UP, s->BTN_UP }, { PAD_DOWN, s->BTN_DOWN }, { PAD_LEFT, s->BTN_LEFT },
        { PAD_RIGHT, s->BTN_RIGHT },
    };
    for (size_t i = 0; i < sizeof map / sizeof map[0]; i++)
        if (map[i].down)
            p->buttons |= 1u << map[i].pad;
    p->lx = axis(s->ANA_L_H);
    p->ly = axis(s->ANA_L_V);
    p->rx = axis(s->ANA_R_H);
    p->ry = axis(s->ANA_R_V);
    p->two_sticks = true;
}

bool plat_pad(plat_pad_t *p)
{
    memset(p, 0, sizeof *p);
    padInfo info;
    if (ioPadGetInfo(&info) != 0)
        return false;
    int port = -1;
    for (int i = 0; i < MAX_PADS && port < 0; i++)
        if (info.status[i] && !(taken & (1u << i)))
            port = i;
    if (port != pad_port) { /* (a pad in its middle until it says otherwise) */
        pad_port = port;
        memset(&pad_last, 0, sizeof pad_last);
        pad_last.ANA_L_H = pad_last.ANA_L_V = pad_last.ANA_R_H = pad_last.ANA_R_V = 128;
    }
    if (port < 0)
        return false;
    padData d;
    if (ioPadGetData(port, &d) == 0 && d.len > 0) /* (nothing new: as it was) */
        pad_last = d;
    fill_pad(&pad_last, p);
    p->real = true;
    return true;
}

void plat_pads_arrange(void) {}

int plat_pads(int ids[PLAT_PADS])
{
    padInfo info;
    if (ioPadGetInfo(&info) != 0)
        return 0;
    int n = 0;
    for (int i = 0; i < MAX_PADS && n < PLAT_PADS; i++)
        if (info.status[i])
            ids[n++] = i + 1;
    return n;
}

bool plat_pad_read(int id, plat_pad_t *p)
{
    memset(p, 0, sizeof *p);
    padInfo info;
    const int port = id - 1;
    if (port < 0 || port >= MAX_PADS || ioPadGetInfo(&info) != 0 || !info.status[port])
        return false;
    padData d;
    if (ioPadGetData(port, &d) == 0 && d.len > 0)
        split_last[port] = d;
    else if (!split_last[port].len) /* (nothing said yet: a pad at rest) */
        split_last[port].ANA_L_H = split_last[port].ANA_L_V = split_last[port].ANA_R_H =
            split_last[port].ANA_R_V = 128;
    fill_pad(&split_last[port], p);
    p->real = true;
    return true;
}

void plat_pads_reserve(const int *ids, int n)
{
    taken = 0;
    for (int i = 0; i < n; i++)
        if (ids[i] >= 1 && ids[i] <= MAX_PADS)
            taken |= 1u << (ids[i] - 1);
}

void plat_pad_rumble(int id, unsigned heavy, unsigned light, unsigned ms)
{
    const int port = id - 1;
    if (port < 0 || port >= MAX_PADS)
        return;
    padActParam act;
    memset(&act, 0, sizeof act);
    act.small_motor = light > 0x2000;
    act.large_motor = (u8)(heavy >> 8);
    ioPadSetActDirect(port, &act);
    pad_rumbling = heavy || light ? pad_rumbling | (1u << port) : pad_rumbling & ~(1u << port);
    pad_rumble_until[port] = plat_ticks_ms() + ms;
}

/* heavy and light are 0 to 65535: the pad's large motor, and its small one, which is on or off. */
void plat_rumble(unsigned heavy, unsigned light, unsigned ms)
{
    rumbling = heavy || light;
    rumble_until = plat_ticks_ms() + ms;
    if (pad_port < 0)
        return;
    padActParam act;
    memset(&act, 0, sizeof act);
    act.small_motor = light > 0x2000;
    act.large_motor = (u8)(heavy >> 8);
    ioPadSetActDirect(pad_port, &act);
}

int plat_pad_style(void)
{
    return PAD_STYLE_PLAYSTATION;
}

void plat_touch_layout(int layout)
{
    (void)layout;
}
