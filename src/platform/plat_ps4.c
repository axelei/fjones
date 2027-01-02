/*
 * The PS4 (homebrew, the OpenOrbis toolchain: see cmake/PS4.cmake). No SDL: the picture is the software
 * renderer's, enlarged by the processor into a 1920x1080 framebuffer (3840x2160 when that resolution is
 * chosen, on a PS4 Pro with a 4K television) until the hardware renderer is turned on (hw_ps4.c, whose
 * driver then keeps the screen); the input is the DualShock 4;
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
#include "platform/hw.h"
#include "render.h"

#define BASE_DIR "/app0/"
#define SAVE_DIR "/data/fjones/"
#define TV_MAX_W 3840
#define TV_MAX_H 2160
#define BUFFERS 2
#define SEATS ORBIS_USER_SERVICE_MAX_LOGIN_USERS
#define MEM_ALIGN 0x200000
#define MEM_WRITE_COMBINED 3 /* (ORBIS_KERNEL_WC_GARLIC) */
#define MEM_PROTECTION 0x33  /* read and write, by the processor and the graphics chip */

static int32_t video = -1;
static int tv_w = 1920, tv_h = 1080;
static bool can_4k;
static bool gpu_owns_screen; /* the hardware renderer's driver has been started */
static bool using_gpu;
static uint32_t *buffers[BUFFERS];
static int back;
static uint32_t palette32[256];
static gfx_color palette_[256];
static int current_res = RES_ADAPTIVE;
static int32_t first_user;   /* who started the game: their pad is the game's while it is there */
static int main_seat = -1;   /* the seat plat_pad reads, -1 for none */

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

#define PLAT_NONE_GPU_APIS
#define PLAT_NONE_STEREO
#define PLAT_NONE_SECOND_SCREEN
#define PLAT_NONE_WINDOW
#define PLAT_NONE_OSK
#define PLAT_NONE_KEYBOARD_MOUSE
#define PLAT_NONE_USER_NAME
#define PLAT_NONE_GOODBYE
#define PLAT_HAS_MOTION
#define PLAT_HAS_PAD_LIGHT
#include "plat_none.h"
#include "motion.h"

bool plat_res_needs_confirm(void) { return false; }
void plat_set_vsync(bool on) { (void)on; } /* (a flip is shown at the screen's next refresh, always) */
uint32_t plat_free_kb(void) { return UINT32_MAX; }

/* --- the hardware renderer (hw.h, hw_ps4.c) ------------------------------------------------------- */

/* A crash in it would come back at every start (the setting is saved): a file is made before it starts and
   removed once it has drawn a few frames. If it is still there at the next start, the game starts in
   software (and saves that). */
#define HW_TRY SAVE_DIR "HWTRY.TXT"
static int hw_frames = -1;

static void hw_try_done(void)
{
    if (hw_frames >= 0)
        remove(HW_TRY);
    hw_frames = -1;
}

static bool open_video(void);
static void close_video(void);
static void look_for_users(void);
static void choose_main(void);
static void stop_rumbling(void);

void plat_request_gpu(int mode) { (void)mode; }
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
    static bool checked;
    if (on == using_gpu)
        return using_gpu;
    if (!on) {
        hw_stop();
        using_gpu = false;
        hw_try_done();
        return false;
    }
    if (!checked) {
        checked = true;
        FILE *f = fopen(HW_TRY, "rb");
        if (f) {
            fclose(f);
            remove(HW_TRY);
            fprintf(stderr, "hardware renderer: it did not get through its first frames last time: software instead\n");
            return false;
        }
    }
    FILE *f = fopen(HW_TRY, "wb");
    if (f)
        fclose(f);
    hw_frames = 0;
    if (!gpu_owns_screen) {
        close_video(); /* (the driver opens the screen itself) */
        gpu_owns_screen = ps4_gpu_start(tv_w, tv_h);
        if (!gpu_owns_screen) {
            fprintf(stderr, "hardware renderer: could not start, software instead\n");
            open_video();
            hw_try_done();
            return false;
        }
    }
    using_gpu = hw_start();
    if (!using_gpu)
        hw_try_done();
    fprintf(stderr, "hardware renderer: %s\n", using_gpu ? "on" : "could not start, software instead");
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

/* The screen's memory: taken once, for the largest screen this console and television can show. */
static bool screen_memory(void)
{
    if (buffers[0])
        return true;
    size_t each = (size_t)(can_4k ? TV_MAX_W * TV_MAX_H : 1920 * 1080) * 4;
    each = (each + MEM_ALIGN - 1) / MEM_ALIGN * MEM_ALIGN;
    size_t size = each * BUFFERS;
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
    for (int i = 0; i < BUFFERS; i++)
        buffers[i] = (uint32_t *)((char *)mem + each * i);
    return true;
}

static bool open_video(void)
{
    video = sceVideoOutOpen(ORBIS_VIDEO_USER_MAIN, ORBIS_VIDEO_OUT_BUS_MAIN, 0, NULL);
    if (video < 0) {
        fprintf(stderr, "video: open failed, %08x\n", (unsigned)video);
        return false;
    }
    static bool looked;
    if (!looked) { /* 4K: a PS4 Pro (and a package that says it knows of one), and a television that has it */
        looked = true;
        OrbisVideoOutResolutionStatus status;
        memset(&status, 0, sizeof status);
        can_4k = sceKernelIsNeoMode() && sceVideoOutGetResolutionStatus(video, &status) == 0 &&
                 status.height >= TV_MAX_H;
    }
    if (!screen_memory())
        return false;
    void *list[BUFFERS];
    for (int i = 0; i < BUFFERS; i++) {
        memset(buffers[i], 0, (size_t)tv_w * (size_t)tv_h * 4);
        list[i] = buffers[i];
    }
    OrbisVideoOutBufferAttribute attr;
    sceVideoOutSetBufferAttribute(&attr, 0x80000000 /* A8R8G8B8 */, 1 /* linear */, 0, tv_w, tv_h, tv_w);
    int32_t rc = sceVideoOutRegisterBuffers(video, 0, list, BUFFERS, &attr);
    if (rc < 0) {
        fprintf(stderr, "video: the buffers were refused at %dx%d, %08x\n", tv_w, tv_h, (unsigned)rc);
        sceVideoOutClose(video);
        video = -1;
        return false;
    }
    sceVideoOutSetFlipRate(video, 0);
    back = 0;
    return true;
}

static void close_video(void)
{
    if (video < 0)
        return;
    while (sceVideoOutIsFlipPending(video) > 0)
        sceKernelUsleep(500);
    sceVideoOutClose(video);
    video = -1;
}

/* The screen at 1920x1080 or 3840x2160. False: refused, and the size is as before. */
static bool set_screen(int w, int h)
{
    if (w == tv_w && h == tv_h)
        return true;
    if (gpu_owns_screen) {
        if (!ps4_gpu_resize(w, h))
            return false;
        tv_w = w;
        tv_h = h;
        return true;
    }
    if (video < 0) { /* not opened yet */
        tv_w = w;
        tv_h = h;
        return true;
    }
    const int was_w = tv_w, was_h = tv_h;
    close_video();
    tv_w = w;
    tv_h = h;
    if (open_video())
        return true;
    tv_w = was_w;
    tv_h = was_h;
    open_video();
    return false;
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
    sceUserServiceInitialize(NULL);
    sceUserServiceGetInitialUser(&first_user);
    scePadInit();
    look_for_users();
    choose_main();
    fprintf(stderr, "plat_init: video %dx%d%s, user %d, seat %d\n", tv_w, tv_h, can_4k ? " (4K to be had)" : "",
            (int)first_user, main_seat + 1);
    return true;
}

void plat_shutdown(void)
{
    stop_rumbling();
    if (using_gpu) {
        hw_stop();
        using_gpu = false;
        if (hw_frames > 0) /* a clean exit after drawing: nothing went wrong */
            hw_try_done();
    }
    close_video();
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
    return can_4k ? plat_res_fits(res, TV_MAX_W, TV_MAX_H) : plat_res_fits(res, 1920, 1080);
}

bool plat_set_res(int res)
{
    if (!plat_res_available(res) ||
        !set_screen(res == RES_3840X2160 ? TV_MAX_W : 1920, res == RES_3840X2160 ? TV_MAX_H : 1080))
        return false;
    current_res = res;
    return true;
}

void plat_screen_size(int *w, int *h)
{
    if (current_res == RES_ADAPTIVE) { /* the screen's own shape, at a third of its size */
        *w = 1920 / 3;
        *h = 1080 / 3;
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

static void first_frame(int w, int h)
{
    static bool shown;
    if (!shown) {
        shown = true;
        sceSystemServiceHideSplashScreen();
        fprintf(stderr, "first frame, %dx%d\n", w, h);
    }
}

void plat_present(const uint8_t *framebuffer, int w, int h)
{
    if (gpu_owns_screen) { /* the driver shows everything from then on, the software renderer's picture too */
        ps4_present(framebuffer, w, h, palette_, using_gpu ? r_page_rows(h) : 0,
                    using_gpu && gfx_dimmed ? gfx_dim_plane : NULL, GPU_KEY_COLOR);
        if (hw_frames >= 0 && ++hw_frames == 30)
            hw_try_done();
        first_frame(w, h);
        return;
    }
    if (video < 0)
        return;
    /* The last flip must have happened before its other buffer is written over. */
    while (sceVideoOutIsFlipPending(video) > 0)
        sceKernelUsleep(500);
    /* The picture fills the screen if it has the screen's shape, else it is 4:3 (the game's 320x200 is a
       4:3 picture) with a bar at each side. */
    int dw = tv_w, dx = 0;
    if (w * tv_h != h * tv_w) {
        dw = tv_h * 4 / 3;
        dx = (tv_w - dw) / 2;
    }
    static int xmap[TV_MAX_W];
    static int map_w = -1, map_dw = -1;
    if (map_w != w || map_dw != dw) {
        for (int x = 0; x < dw; x++)
            xmap[x] = x * w / dw;
        map_w = w;
        map_dw = dw;
    }
    /* The screen's memory is slow to read back: a line is made here and copied to each row that shows it. */
    static uint32_t line[TV_MAX_W];
    int made = -1;
    for (int x = 0; x < tv_w; x++)
        line[x] = 0x80000000u;
    uint32_t *out = buffers[back];
    for (int y = 0; y < tv_h; y++) {
        int sy = y * h / tv_h;
        if (sy != made) {
            const uint8_t *src = framebuffer + sy * w;
            for (int x = 0; x < dw; x++)
                line[dx + x] = palette32[src[xmap[x]]];
            made = sy;
        }
        memcpy(out + (size_t)y * tv_w, line, (size_t)tv_w * 4);
    }
    __asm__ volatile("sfence" ::: "memory"); /* (write-combined memory: see that it all got there) */
    sceVideoOutSubmitFlip(video, back, ORBIS_VIDEO_OUT_FLIP_VSYNC, 0);
    back = (back + 1) % BUFFERS;
    first_frame(w, h);
}

/* --- input ------------------------------------------------------------------------------------------ */

/* Each controller belongs to a user who has signed in, and they may come and go while the game runs: a seat
   for each, with its pad open. A pad's number for the split screen is its seat's, from 1. */
static struct {
    bool open;
    int32_t user, pad;
    uint32_t rumble_until;
    bool rumbling, motion;
} seats[SEATS];
static uint32_t taken;       /* seats whose pads are other players' (bit: the seat) */
static uint32_t looked_at;

static void rumble_seat(int s, unsigned heavy, unsigned light, unsigned ms)
{
    if (s < 0 || s >= SEATS || !seats[s].open)
        return;
    OrbisPadVibeParam v = { .lgMotor = (uint8_t)(heavy >> 8), .smMotor = (uint8_t)(light >> 8) };
    scePadSetVibration(seats[s].pad, &v);
    seats[s].rumbling = heavy || light;
    seats[s].rumble_until = plat_ticks_ms() + ms;
}

static void stop_rumbling(void)
{
    for (int s = 0; s < SEATS; s++)
        rumble_seat(s, 0, 0, 0);
}

/* Who is signed in now: opens the pads of the new ones, closes those of the gone. */
static void look_for_users(void)
{
    looked_at = plat_ticks_ms();
    OrbisUserServiceLoginUserIdList list;
    if (sceUserServiceGetLoginUserIdList(&list) != 0) {
        for (int i = 0; i < SEATS; i++)
            list.userId[i] = i ? -1 : first_user;
    }
    for (int s = 0; s < SEATS; s++) {
        bool there = false;
        for (int i = 0; i < SEATS; i++)
            there = there || (seats[s].open && list.userId[i] == seats[s].user);
        if (seats[s].open && !there) {
            scePadClose(seats[s].pad);
            memset(&seats[s], 0, sizeof seats[s]);
        }
    }
    for (int i = 0; i < SEATS; i++) {
        const int32_t user = list.userId[i];
        int free_seat = -1;
        bool seated = false;
        for (int s = SEATS - 1; s >= 0; s--) {
            if (!seats[s].open)
                free_seat = s;
            else if (seats[s].user == user)
                seated = true;
        }
        if (user == -1 || seated || free_seat < 0)
            continue;
        const int32_t pad = scePadOpen(user, 0, 0, NULL);
        if (pad < 0)
            continue; /* (tried again at the next look) */
        seats[free_seat].open = true;
        seats[free_seat].user = user;
        seats[free_seat].pad = pad;
        fprintf(stderr, "pad: seat %d, user %d, pad %d\n", free_seat + 1, (int)user, (int)pad);
    }
}

static bool read_seat(int s, OrbisPadData *data)
{
    return s >= 0 && s < SEATS && seats[s].open && scePadReadState(seats[s].pad, data) == 0 && data->connected;
}

/* The pad that is the game's: the first user's, else the first there is that no other player has. */
static void choose_main(void)
{
    OrbisPadData data;
    main_seat = -1;
    for (int pass = 0; pass < 2 && main_seat < 0; pass++)
        for (int s = 0; s < SEATS && main_seat < 0; s++)
            if (!(taken & (1u << s)) && (pass || (seats[s].open && seats[s].user == first_user)) && read_seat(s, &data))
                main_seat = s;
}

void plat_poll(void)
{
    const uint32_t now = plat_ticks_ms();
    if (now - looked_at >= 1000)
        look_for_users();
    for (int s = 0; s < SEATS; s++)
        if (seats[s].rumbling && (int32_t)(now - seats[s].rumble_until) >= 0)
            rumble_seat(s, 0, 0, 0);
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

static void fill_pad(const OrbisPadData *data, plat_pad_t *p)
{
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
        if (data->buttons & map[i].ps)
            p->buttons |= 1u << map[i].pad;
    p->lx = axis(data->leftStick.x);
    p->ly = axis(data->leftStick.y);
    p->rx = axis(data->rightStick.x);
    p->ry = axis(data->rightStick.y);
    p->two_sticks = true;
    p->real = true;
}

bool plat_pad(plat_pad_t *p)
{
    memset(p, 0, sizeof *p);
    OrbisPadData data;
    choose_main();
    if (!read_seat(main_seat, &data))
        return false;
    fill_pad(&data, p);
    return true;
}

void plat_pads_arrange(void)
{
    look_for_users(); /* (the join screen: one who has just signed in is there at once) */
}

int plat_pads(int ids[PLAT_PADS])
{
    OrbisPadData data;
    int n = 0;
    for (int s = 0; s < SEATS && n < PLAT_PADS; s++)
        if (read_seat(s, &data))
            ids[n++] = s + 1;
    return n;
}

bool plat_pad_read(int id, plat_pad_t *p)
{
    memset(p, 0, sizeof *p);
    OrbisPadData data;
    if (!read_seat(id - 1, &data))
        return false;
    fill_pad(&data, p);
    return true;
}

void plat_pads_reserve(const int *ids, int n)
{
    taken = 0;
    for (int i = 0; i < n; i++)
        if (ids[i] >= 1 && ids[i] <= SEATS)
            taken |= 1u << (ids[i] - 1);
    choose_main();
}

void plat_pad_rumble(int id, unsigned heavy, unsigned light, unsigned ms)
{
    rumble_seat(id - 1, heavy, light, ms);
}

bool plat_motion_available(void) { return main_seat >= 0; }

void plat_motion(int *dx, int *dy)
{
    static uint32_t before;
    *dx = *dy = 0;
    const uint32_t now = plat_ticks_ms();
    const float dt = (float)(now - before) * 0.001f;
    before = now;
    if (main_seat < 0 || !seats[main_seat].open)
        return;
    if (!seats[main_seat].motion) { /* (the header declares it without its arguments) */
        ((int (*)(int32_t, int))scePadSetMotionSensorState)(seats[main_seat].pad, 1);
        seats[main_seat].motion = true;
    }
    OrbisPadData data;
    if (!read_seat(main_seat, &data))
        return;
    motion_counts(data.vel.y, data.vel.x, dt, dx, dy); /* radians a second: x right, y up, z to the player */
}

void plat_pad_light(int health)
{
    static int shown = -1; /* (never touched until asked for) */
    static int32_t lit = -1;
    const int32_t pad = main_seat >= 0 && seats[main_seat].open ? seats[main_seat].pad : -1;
    if (health < 0)
        health = -1;
    if (pad < 0 || (health == shown && pad == lit))
        return;
    if (health < 0 && shown < 0)
        return;
    shown = health;
    lit = pad;
    if (health < 0) { /* the system's blue again */
        OrbisPadColor blue = { .r = 0, .g = 0, .b = 255, .a = 255 };
        scePadSetLightBar(pad, &blue);
        return;
    }
    const int h = health > 100 ? 100 : health;
    OrbisPadColor c = { .r = (uint8_t)((100 - h) * 255 / 100), .g = (uint8_t)(h * 255 / 100), .b = 0, .a = 255 };
    scePadSetLightBar(pad, &c);
}

/* heavy and light are 0 to 65535: the DualShock's large motor and its small one. */
void plat_rumble(unsigned heavy, unsigned light, unsigned ms)
{
    rumble_seat(main_seat, heavy, light, ms);
}

int plat_pad_style(void)
{
    return PAD_STYLE_PLAYSTATION;
}

void plat_touch_layout(int layout)
{
    (void)layout; /* (the touch pad is one button here) */
}
