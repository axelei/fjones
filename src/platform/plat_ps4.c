/*
 * The PS4 (homebrew, the OpenOrbis toolchain: see cmake/PS4.cmake). No SDL: the picture is the software
 * renderer's, enlarged into a 1920x1080 framebuffer by the processor; the input is the DualShock 4;
 * audio_ps4.c is the sound. The game's files are in the package (/app0), its saves in /data/fjones.
 */

#include <orbis/Pad.h>
#include <orbis/SystemService.h>
#include <orbis/UserService.h>
#include <orbis/VideoOut.h>
#include <orbis/libkernel.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "gfx.h"
#include "platform.h"

#define BASE_DIR "/app0/"
#define SAVE_DIR "/data/fjones/"
#define TV_W 1920
#define TV_H 1080
#define BUFFERS 2
#define BUFFER_BYTES (TV_W * TV_H * 4)
#define MEM_ALIGN 0x200000
#define MEM_WRITE_COMBINED 3 /* (ORBIS_KERNEL_WC_GARLIC) */
#define MEM_PROTECTION 0x33  /* read and write, by the processor and the graphics chip */

static int32_t video = -1, pad_handle = -1;
static uint32_t *buffers[BUFFERS];
static int back;
static uint32_t palette32[256];
static gfx_color palette_[256];
static int current_res = RES_ADAPTIVE;
static uint32_t rumble_until;
static bool rumbling;

/* There is no console to read what the game says: it goes to FJLOG.TXT, new at each start. Opened by
   whoever asks for a folder first, which is before anything is read. */
static void open_log(void)
{
    static bool opened;
    if (opened)
        return;
    opened = true;
    mkdir("/data", 0777);
    mkdir("/data/fjones", 0777);
    if (freopen(SAVE_DIR "FJLOG.TXT", "w", stderr)) {
        setvbuf(stderr, NULL, _IONBF, 0);
        fprintf(stderr, "Frankie Jones 3D on the PS4\n");
    }
}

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
void plat_set_vsync(bool on) { (void)on; } /* (a flip is shown at the screen's next refresh, always) */
uint32_t plat_free_kb(void) { return UINT32_MAX; }

/* --- start and stop ------------------------------------------------------------------------------- */

const char *plat_base_dir(void)
{
    open_log();
    return BASE_DIR;
}

const char *plat_save_dir(void)
{
    open_log();
    return SAVE_DIR;
}

const char *plat_language(void)
{
    static const char *const codes[] = { "ja", "en", "fr", "es", "de", "it", "nl", "pt", "ru", "ko",
                                         "zh", "zh", "fi", "sv", "da", "no", "pl", "pt", "en", "tr", "es" };
    int32_t l = 1;
    if (sceSystemServiceParamGetInt(ORBIS_SYSTEM_SERVICE_PARAM_ID_LANG, &l) != 0)
        return "en";
    return l >= 0 && l < (int32_t)(sizeof codes / sizeof codes[0]) ? codes[l] : "en";
}

static bool open_video(void)
{
    video = sceVideoOutOpen(ORBIS_VIDEO_USER_MAIN, ORBIS_VIDEO_OUT_BUS_MAIN, 0, NULL);
    if (video < 0) {
        fprintf(stderr, "video: open failed, %08x\n", (unsigned)video);
        return false;
    }
    size_t each = (BUFFER_BYTES + MEM_ALIGN - 1) / MEM_ALIGN * MEM_ALIGN, size = each * BUFFERS;
    off_t where = 0;
    void *mem = NULL;
    int32_t rc = sceKernelAllocateDirectMemory(0, sceKernelGetDirectMemorySize(), size, MEM_ALIGN,
                                               MEM_WRITE_COMBINED, &where);
    if (rc == 0)
        rc = sceKernelMapDirectMemory(&mem, size, MEM_PROTECTION, 0, where, MEM_ALIGN);
    if (rc != 0) {
        fprintf(stderr, "video: no memory for the screen, %08x\n", (unsigned)rc);
        return false;
    }
    void *list[BUFFERS];
    for (int i = 0; i < BUFFERS; i++) {
        buffers[i] = (uint32_t *)((char *)mem + each * i);
        memset(buffers[i], 0, BUFFER_BYTES);
        list[i] = buffers[i];
    }
    OrbisVideoOutBufferAttribute attr;
    sceVideoOutSetBufferAttribute(&attr, 0x80000000 /* A8R8G8B8 */, 1 /* linear */, 0, TV_W, TV_H, TV_W);
    rc = sceVideoOutRegisterBuffers(video, 0, list, BUFFERS, &attr);
    if (rc < 0) {
        fprintf(stderr, "video: the buffers were refused, %08x\n", (unsigned)rc);
        return false;
    }
    sceVideoOutSetFlipRate(video, 0);
    return true;
}

/* A program that returns from main is reported as having crashed: this asks the system to end it. */
static void leave(void)
{
    fflush(NULL);
    sceSystemServiceLoadExec("exit", NULL);
}

bool plat_init(const char *title)
{
    (void)title;
    open_log();
    atexit(leave);
    if (!open_video())
        return false;
    int32_t user = 0;
    sceUserServiceInitialize(NULL);
    sceUserServiceGetInitialUser(&user);
    scePadInit();
    pad_handle = scePadOpen(user, 0, 0, NULL);
    fprintf(stderr, "plat_init: video %dx%d, user %d, pad %d\n", TV_W, TV_H, (int)user, (int)pad_handle);
    return true;
}

void plat_shutdown(void)
{
    plat_rumble(0, 0, 0);
    if (video >= 0)
        sceVideoOutClose(video);
    video = -1;
}

void plat_error(const char *message)
{
    open_log();
    FILE *f = fopen(SAVE_DIR "error.txt", "w");
    if (f) {
        fprintf(f, "%s\n", message);
        fclose(f);
    }
    fprintf(stderr, "%s\n", message);
}

/* --- time ------------------------------------------------------------------------------------------ */

uint32_t plat_ticks_ms(void)
{
    return (uint32_t)(sceKernelGetProcessTime() / 1000);
}

void plat_sleep_ms(uint32_t ms)
{
    sceKernelUsleep(ms * 1000);
}

/* (the C library doesn't say) */
void plat_memory(unsigned long *used_kb, unsigned long *free_kb)
{
    if (used_kb)
        *used_kb = 0;
    if (free_kb)
        *free_kb = 0;
}

/* --- the picture ----------------------------------------------------------------------------------- */

bool plat_res_available(int res)
{
    return res >= 0 && res < NUM_RES;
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
    if (current_res == RES_ADAPTIVE) { /* the screen's own shape, at a third of its size */
        *w = TV_W / 3;
        *h = TV_H / 3;
        return;
    }
    plat_res_size(current_res, w, h);
}

void plat_set_palette(const gfx_color pal[256])
{
    memcpy(palette_, pal, sizeof palette_);
    for (int i = 0; i < 256; i++)
        palette32[i] = 0x80000000u | (uint32_t)pal[i].r << 16 | (uint32_t)pal[i].g << 8 | pal[i].b;
}

void plat_present(const uint8_t *framebuffer, int w, int h)
{
    if (video < 0)
        return;
    /* The last flip must have happened before its other buffer is written over. */
    while (sceVideoOutIsFlipPending(video) > 0)
        sceKernelUsleep(500);
    /* The picture fills the screen if it has the screen's shape, else it is 4:3 (the game's 320x200 is a
       4:3 picture) with a bar at each side. */
    int dw = TV_W, dx = 0;
    if (w * TV_H != h * TV_W) {
        dw = TV_H * 4 / 3;
        dx = (TV_W - dw) / 2;
    }
    static int xmap[TV_W];
    static int map_w = -1, map_dw = -1;
    if (map_w != w || map_dw != dw) {
        for (int x = 0; x < dw; x++)
            xmap[x] = x * w / dw;
        map_w = w;
        map_dw = dw;
    }
    /* The screen's memory is slow to read back: a line is made here and copied to each row that shows it. */
    static uint32_t line[TV_W];
    int made = -1;
    for (int x = 0; x < TV_W; x++)
        line[x] = 0x80000000u;
    uint32_t *out = buffers[back];
    for (int y = 0; y < TV_H; y++) {
        int sy = y * h / TV_H;
        if (sy != made) {
            const uint8_t *src = framebuffer + sy * w;
            for (int x = 0; x < dw; x++)
                line[dx + x] = palette32[src[xmap[x]]];
            made = sy;
        }
        memcpy(out + y * TV_W, line, sizeof line);
    }
    __asm__ volatile("sfence" ::: "memory"); /* (write-combined memory: see that it all got there) */
    sceVideoOutSubmitFlip(video, back, ORBIS_VIDEO_OUT_FLIP_VSYNC, 0);
    back = (back + 1) % BUFFERS;
    static bool shown;
    if (!shown) {
        shown = true;
        sceSystemServiceHideSplashScreen();
        fprintf(stderr, "first frame, %dx%d\n", w, h);
    }
}

/* --- input ------------------------------------------------------------------------------------------ */

void plat_poll(void)
{
    if (rumbling && (int32_t)(plat_ticks_ms() - rumble_until) >= 0)
        plat_rumble(0, 0, 0);
}

bool plat_quit_requested(void)
{
    return false; /* (the system ends the program itself) */
}

static int axis(int v)
{
    int a = (v - 128) * PAD_AXIS_MAX / 127;
    return a > PAD_AXIS_MAX ? PAD_AXIS_MAX : a < -PAD_AXIS_MAX ? -PAD_AXIS_MAX : a;
}

bool plat_pad(plat_pad_t *p)
{
    memset(p, 0, sizeof *p);
    OrbisPadData data;
    if (pad_handle < 0 || scePadReadState(pad_handle, &data) != 0 || !data.connected)
        return false;
    static const struct { int pad; uint32_t ps; } map[] = {
        { PAD_A, ORBIS_PAD_BUTTON_CROSS }, { PAD_B, ORBIS_PAD_BUTTON_CIRCLE },
        { PAD_X, ORBIS_PAD_BUTTON_SQUARE }, { PAD_Y, ORBIS_PAD_BUTTON_TRIANGLE },
        /* (SHARE is the system's: the touch pad's click does for it) */
        { PAD_BACK, ORBIS_PAD_BUTTON_TOUCH_PAD }, { PAD_START, ORBIS_PAD_BUTTON_OPTIONS },
        { PAD_LSTICK, ORBIS_PAD_BUTTON_L3 }, { PAD_RSTICK, ORBIS_PAD_BUTTON_R3 },
        { PAD_LB, ORBIS_PAD_BUTTON_L1 }, { PAD_RB, ORBIS_PAD_BUTTON_R1 },
        { PAD_LT, ORBIS_PAD_BUTTON_L2 }, { PAD_RT, ORBIS_PAD_BUTTON_R2 },
        { PAD_UP, ORBIS_PAD_BUTTON_UP }, { PAD_DOWN, ORBIS_PAD_BUTTON_DOWN },
        { PAD_LEFT, ORBIS_PAD_BUTTON_LEFT }, { PAD_RIGHT, ORBIS_PAD_BUTTON_RIGHT },
    };
    for (size_t i = 0; i < sizeof map / sizeof map[0]; i++)
        if (data.buttons & map[i].ps)
            p->buttons |= 1u << map[i].pad;
    p->lx = axis(data.leftStick.x);
    p->ly = axis(data.leftStick.y);
    p->rx = axis(data.rightStick.x);
    p->ry = axis(data.rightStick.y);
    p->two_sticks = true;
    p->real = true;
    return true;
}

/* heavy and light are 0 to 65535: the DualShock's large motor and its small one. */
void plat_rumble(unsigned heavy, unsigned light, unsigned ms)
{
    OrbisPadVibeParam v = { .lgMotor = (uint8_t)(heavy >> 8), .smMotor = (uint8_t)(light >> 8) };
    if (pad_handle >= 0)
        scePadSetVibration(pad_handle, &v);
    rumbling = heavy || light;
    rumble_until = plat_ticks_ms() + ms;
}

int plat_pad_style(void)
{
    return PAD_STYLE_PLAYSTATION;
}

void plat_touch_layout(int layout)
{
    (void)layout; /* (the touch pad is one button here) */
}
