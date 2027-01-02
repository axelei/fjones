/*
 * SDL3 backend for Windows, Linux, macOS and the web (Emscripten).
 *
 * The indexed framebuffer is expanded through the palette into a streaming
 * texture. In the fixed resolutions it is shown at 4:3 using the largest
 * integer scale that fits, letterboxed: 320x200 and 640x400 have tall
 * pixels, as on a CRT, so they are shown as 320x240 and 640x480. Stretching
 * 200 lines to 240 can't be done with whole pixels, so it uses "sharp
 * bilinear": scale up by whole pixels with nearest filtering into an
 * intermediate texture, then linearly resample that down to the final size.
 * Columns stay pixel-exact and only row edges get a one-pixel blend. The
 * adaptive resolution draws at the window's size in pixels and shows it 1:1.
 */

#include "platform.h"

#include <SDL3/SDL.h>
#include <stdio.h>
#ifdef FJ_GPU
#include "gpu.h"
#endif
#include "hw.h"
#include "motion.h"
#ifdef __PS2__
#include <libpad.h>
#endif
#ifdef __PS2__
#include <libkbd.h>
#include <libmouse.h>
#include <sbv_patches.h>
#include <sifrpc.h>
#include <loadfile.h>
#include "usbkbd.h"

/* The drivers, built into the program (CMakeLists.txt), loaded when first asked for. */
extern unsigned char usbd_irx[], ps2kbd_irx[], ps2mouse_irx[];
extern unsigned int size_usbd_irx, size_ps2kbd_irx, size_ps2mouse_irx;

static bool have_kbd, have_mouse;

void plat_set_kbd_mouse(bool on)
{
    static bool started;
    if (on && !started) {
        started = true;
        SifInitRpc(0);
        sbv_patch_enable_lmb();
        int result;
        if (SifExecModuleBuffer(usbd_irx, size_usbd_irx, 0, NULL, &result) >= 0) {
            if (SifExecModuleBuffer(ps2kbd_irx, size_ps2kbd_irx, 0, NULL, &result) >= 0 && PS2KbdInit() > 0) {
                have_kbd = true;
                PS2KbdSetReadmode(PS2KBD_READMODE_RAW);
                PS2KbdSetBlockingMode(PS2KBD_NONBLOCKING);
            }
            if (SifExecModuleBuffer(ps2mouse_irx, size_ps2mouse_irx, 0, NULL, &result) >= 0 && PS2MouseInit() >= 0) {
                have_mouse = true;
                PS2MouseSetReadMode(PS2MOUSE_READMODE_DIFF);
            }
        }
    }
    if (on != kbd_on)
        usb_forget();
    kbd_on = on;
}

static void ps2_read_kbd_mouse(void)
{
    PS2KbdRawKey k;
    for (int i = 0; have_kbd && i < 32 && PS2KbdReadRaw(&k) > 0; i++) {
        const bool down = k.state == PS2KBD_RAWKEY_DOWN;
        if (k.key >= 0xE0 && k.key <= 0xE7) { /* the modifiers */
            static const uint8_t mod[8] = { KEY_CTRL, KEY_LSHIFT, KEY_ALT, 0, KEY_CTRL, KEY_RSHIFT, KEY_ALT, 0 };
            if (mod[k.key - 0xE0])
                kbd_keys[mod[k.key - 0xE0]] = down;
        } else
            usb_key_set(k.key, down);
    }
    PS2MouseData m;
    if (have_mouse && PS2MouseRead(&m) >= 0) {
        mouse_x += m.x;
        mouse_y += m.y;
        mouse_z += m.wheel;
        usb_mouse_button(MOUSE_LEFT, m.buttons & PS2MOUSE_BTN1);
        usb_mouse_button(MOUSE_RIGHT, m.buttons & PS2MOUSE_BTN2);
        usb_mouse_button(MOUSE_MIDDLE, m.buttons & PS2MOUSE_BTN3);
    }
}
#endif
#include "render.h"
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif
#ifdef __PSP__
#include <pspdisplay.h>
#include <pspge.h>
#include <pspkernel.h>
/* The default heap is a few dozen KB: ask for all the memory there is (what
   is left after the system's share), and a stack for the renderer. */
PSP_HEAP_SIZE_KB(-1);
PSP_MAIN_THREAD_STACK_SIZE_KB(512);
#endif
#ifdef __vita__
/* Whether FJONES.CFG leaves the hardware renderer on (as the options will say,
   read later by game.c): it is on unless the file says "hardware = 0". */
static bool vita_wants_hardware(void)
{
    bool on = true;
    char path[600], line[64];
    SDL_snprintf(path, sizeof path, "%sFJONES.CFG", plat_save_dir());
    FILE *f = fopen(path, "r");
    if (f) {
        int v;
        while (fgets(line, sizeof line, f))
            if (SDL_sscanf(line, "hardware = %d", &v) == 1)
                on = v != 0;
        fclose(f);
    }
    return on;
}
/* Room for the SoundFont's samples beside the game, whatever the C library
   would give by itself. */
unsigned int _newlib_heap_size_user = 192 * 1024 * 1024;
#endif
#ifdef __PS2__
#include <kernel.h> /* ChangeThreadPriority */
#include <sys/stat.h> /* mkdir */
#include <malloc.h>
#include <unistd.h> /* sbrk */
#endif
#ifdef __3DS__
#include <sys/stat.h>
#include <stdio.h>
#include <3ds/romfs.h> /* only this one: <3ds.h> would clash with the KEY_ names */
/* The default stack is 32 KB: the hardware renderer's walk of a level's tree
   (r_scene.c) goes deeper than that. */
unsigned int __stacksize__ = 256 * 1024;
#endif

#define ASPECT_H 240 /* SCREEN_H stretched to 4:3 */

static SDL_Window *window;
static SDL_Renderer *renderer;
static int want_gpu;
static bool using_gpu;
#ifdef FJ_GPU
static char api_request[24]; /* from the command line */
static char api_wanted[24];  /* the setting, or that */
static char api_used[24];    /* what the renderer in use was asked for */
#endif
static char shot_path[512]; /* a picture to save at the next plat_present (plat_shot_next) */
static SDL_Texture *screen_tex;  /* tex_w x tex_h, nearest */
static int tex_w, tex_h;
static SDL_Texture *scaled_tex;  /* integer upscale of screen_tex, linear */
static int scaled_w, scaled_h;
static int resolution = RES_320X200;
#if defined(__PSP__) || defined(__vita__) || defined(__PS2__) || defined(FJ_WINXP)
static bool console_vsync = true;
#endif

static uint32_t key_opaque;       /* the colour the 3D view's key index has outside the view */
static uint32_t lut[256];        /* palette as XRGB8888 */
static uint32_t *pixels;         /* tex_w x tex_h */

static uint8_t sdl_to_pc[SDL_SCANCODE_COUNT];
static bool keys[KEY_COUNT];
static bool quit;

static void map_row(const char *letters, uint8_t first_pc)
{
    for (; *letters; letters++, first_pc++) {
        char c = *letters;
        SDL_Scancode sc = (c >= 'a' && c <= 'z') ? (SDL_Scancode)(SDL_SCANCODE_A + (c - 'a'))
                        : (c == '0') ? SDL_SCANCODE_0
                        : (SDL_Scancode)(SDL_SCANCODE_1 + (c - '1'));
        sdl_to_pc[sc] = first_pc;
    }
}

static void init_keymap(void)
{
    map_row("1234567890", 0x02);
    map_row("qwertyuiop", 0x10);
    map_row("asdfghjkl", 0x1E);
    map_row("zxcvbnm", 0x2C);
    sdl_to_pc[SDL_SCANCODE_ESCAPE] = KEY_ESCAPE;
    sdl_to_pc[SDL_SCANCODE_AC_BACK] = KEY_ESCAPE; /* Android's back button */
    sdl_to_pc[SDL_SCANCODE_TAB] = KEY_TAB;
    sdl_to_pc[SDL_SCANCODE_RETURN] = KEY_ENTER;
    sdl_to_pc[SDL_SCANCODE_KP_ENTER] = KEY_ENTER;
    sdl_to_pc[SDL_SCANCODE_SPACE] = KEY_SPACE;
    sdl_to_pc[SDL_SCANCODE_LCTRL] = KEY_CTRL;
    sdl_to_pc[SDL_SCANCODE_RCTRL] = KEY_CTRL;
    sdl_to_pc[SDL_SCANCODE_LALT] = KEY_ALT;
    sdl_to_pc[SDL_SCANCODE_RALT] = KEY_ALT;
    sdl_to_pc[SDL_SCANCODE_LSHIFT] = KEY_LSHIFT;
    sdl_to_pc[SDL_SCANCODE_RSHIFT] = KEY_RSHIFT;
    sdl_to_pc[SDL_SCANCODE_COMMA] = KEY_COMMA;
    sdl_to_pc[SDL_SCANCODE_PERIOD] = KEY_PERIOD;
    for (int i = 0; i < 10; i++)
        sdl_to_pc[SDL_SCANCODE_F1 + i] = (uint8_t)(KEY_F1 + i);
    sdl_to_pc[SDL_SCANCODE_PRINTSCREEN] = KEY_PRTSC;
    sdl_to_pc[SDL_SCANCODE_F11] = KEY_F11;
    sdl_to_pc[SDL_SCANCODE_F12] = KEY_F12;
    sdl_to_pc[SDL_SCANCODE_MINUS] = KEY_MINUS;
    sdl_to_pc[SDL_SCANCODE_EQUALS] = KEY_EQUALS;
    sdl_to_pc[SDL_SCANCODE_RIGHTBRACKET] = KEY_RBRACKET;
    sdl_to_pc[SDL_SCANCODE_SLASH] = KEY_SLASH;
    sdl_to_pc[SDL_SCANCODE_KP_MINUS] = KEY_KP_MINUS;
    sdl_to_pc[SDL_SCANCODE_KP_PLUS] = KEY_KP_PLUS;
    sdl_to_pc[SDL_SCANCODE_BACKSPACE] = KEY_BACKSPACE;
    sdl_to_pc[SDL_SCANCODE_HOME] = KEY_HOME;
    sdl_to_pc[SDL_SCANCODE_END] = KEY_END;
    sdl_to_pc[SDL_SCANCODE_PAGEUP] = KEY_PGUP;
    sdl_to_pc[SDL_SCANCODE_PAGEDOWN] = KEY_PGDN;
    sdl_to_pc[SDL_SCANCODE_UP] = KEY_UP;
    sdl_to_pc[SDL_SCANCODE_DOWN] = KEY_DOWN;
    sdl_to_pc[SDL_SCANCODE_LEFT] = KEY_LEFT;
    sdl_to_pc[SDL_SCANCODE_RIGHT] = KEY_RIGHT;
    /* The rest, so they can be bound to something. */
    static const struct { SDL_Scancode sc; uint8_t pc; } more[] = {
        { SDL_SCANCODE_LEFTBRACKET, 0x1A }, { SDL_SCANCODE_SEMICOLON, 0x27 },
        { SDL_SCANCODE_APOSTROPHE, 0x28 }, { SDL_SCANCODE_GRAVE, 0x29 },
        { SDL_SCANCODE_BACKSLASH, 0x2B }, { SDL_SCANCODE_KP_MULTIPLY, 0x37 },
        { SDL_SCANCODE_CAPSLOCK, 0x3A }, { SDL_SCANCODE_NUMLOCKCLEAR, 0x45 },
        { SDL_SCANCODE_SCROLLLOCK, 0x46 }, { SDL_SCANCODE_KP_5, 0x4C },
        { SDL_SCANCODE_INSERT, 0x52 }, { SDL_SCANCODE_DELETE, KEY_DELETE },
        { SDL_SCANCODE_NONUSBACKSLASH, 0x56 },
        /* The keypad is the arrows and their neighbours, as on a PC. */
        { SDL_SCANCODE_KP_7, KEY_HOME }, { SDL_SCANCODE_KP_8, KEY_UP },
        { SDL_SCANCODE_KP_9, KEY_PGUP }, { SDL_SCANCODE_KP_4, KEY_LEFT },
        { SDL_SCANCODE_KP_6, KEY_RIGHT }, { SDL_SCANCODE_KP_1, KEY_END },
        { SDL_SCANCODE_KP_2, KEY_DOWN }, { SDL_SCANCODE_KP_3, KEY_PGDN },
        { SDL_SCANCODE_KP_0, 0x52 }, { SDL_SCANCODE_KP_PERIOD, KEY_DELETE },
    };
    for (size_t i = 0; i < SDL_arraysize(more); i++)
        sdl_to_pc[more[i].sc] = more[i].pc;
#ifdef __EMSCRIPTEN__
    /* A browser takes Esc (to let go of the mouse, to leave full screen), and
       keeps F5, F6, F9, F11 and F12 for itself: each has a letter that does
       the same, the one under Esc included. (The cover page, web/shell.html,
       lists them; these letters can't be bound to anything else.) */
    sdl_to_pc[SDL_SCANCODE_GRAVE] = KEY_ESCAPE;
    sdl_to_pc[SDL_SCANCODE_F10] = KEY_ESCAPE; /* not every layout has the key under Esc */
    sdl_to_pc[SDL_SCANCODE_H] = KEY_F1 + 4;  /* F5: detail level */
    sdl_to_pc[SDL_SCANCODE_K] = KEY_F1 + 5;  /* F6: quick save */
    sdl_to_pc[SDL_SCANCODE_L] = KEY_F1 + 8;  /* F9: quick load */
    sdl_to_pc[SDL_SCANCODE_G] = KEY_F12;     /* frame rate */
#endif
}

/* A browser reports the mouse in the page's pixels, after the system has
   scaled it: much less than the counts other systems give for the same
   movement of the hand. */
#ifdef __EMSCRIPTEN__
#define MOUSE_SCALE 2.5f
#else
#define MOUSE_SCALE 1.0f
#endif

static bool mouse_captured;
static float mouse_dx, mouse_dy; /* gathered since plat_mouse last took it */
static unsigned mouse_held, mouse_clicked;
static float mouse_wheel;
static bool attention_lost; /* (plat_take_attention_lost) */
static SDL_Gamepad *gamepad; /* the one in use: the last to have a button pressed */

#if defined(__3DS__) || defined(__vita__)
/* --- touch controls --------------------------------------------------------------------------------- */

static bool tap_on;
static int tap_what;           /* what the last tap was, until asked */
static float drag_x, drag_y;   /* dragged, in counts, until asked */
static SDL_FingerID tap_finger;
static bool tap_down;
static float tap_x, tap_y, tap_moved;
static Uint64 tap_at;

void plat_set_touch(bool on)
{
    tap_on = on;
    tap_down = false;
    tap_what = 0;
    drag_x = drag_y = 0;
}

int plat_touch_read(int *dx, int *dy)
{
    *dx = (int)drag_x;
    *dy = (int)drag_y;
    drag_x -= (float)*dx;
    drag_y -= (float)*dy;
    const int what = tap_what;
    tap_what = 0;
    return what;
}

/* One finger at a time, on the screen's front (the Vita's back pad is not used). */
static void tap_event(const SDL_Event *ev)
{
    const SDL_TouchFingerEvent *f = &ev->tfinger;
    if (SDL_GetTouchDeviceType(f->touchID) != SDL_TOUCH_DEVICE_DIRECT)
        return;
    if (ev->type == SDL_EVENT_FINGER_DOWN) {
        if (tap_down)
            return;
        tap_down = true;
        tap_finger = f->fingerID;
        tap_x = f->x;
        tap_y = f->y;
        tap_moved = 0;
        tap_at = SDL_GetTicks();
    } else if (tap_down && f->fingerID == tap_finger) {
        if (ev->type == SDL_EVENT_FINGER_MOTION) {
            drag_x += f->dx * 1200.0f; /* the screen's width turns about 130 degrees */
            drag_y += f->dy * 500.0f;
            tap_moved += SDL_fabsf(f->dx) + SDL_fabsf(f->dy);
            return;
        }
        tap_down = false;
        if (ev->type == SDL_EVENT_FINGER_UP && tap_moved < 0.04f && SDL_GetTicks() - tap_at < 300) {
            if (tap_y > 0.8f)
                tap_what = 1 + SDL_min((int)(tap_x * 6.0f), 5);
            else if (tap_y < 0.25f && tap_x > 0.75f)
                tap_what = PLAT_TAP_MAP;
        }
    }
}
#endif

/* --- aiming by movement ----------------------------------------------------------------------------- */

#if defined(__3DS__) || defined(__vita__) /* the handheld's own gyroscope */
static SDL_Sensor *body_gyro(void)
{
    static SDL_Sensor *gyro;
    static bool looked;
    if (!looked) {
        looked = true;
        int n = 0;
        SDL_SensorID *ids = SDL_InitSubSystem(SDL_INIT_SENSOR) ? SDL_GetSensors(&n) : NULL;
        for (int i = 0; i < n && !gyro; i++)
            if (SDL_GetSensorTypeForID(ids[i]) == SDL_SENSOR_GYRO)
                gyro = SDL_OpenSensor(ids[i]);
        SDL_free(ids);
    }
    return gyro;
}
#endif

bool plat_motion_available(void)
{
#if defined(__3DS__) || defined(__vita__)
    if (body_gyro())
        return true;
#endif
    return gamepad && SDL_GamepadHasSensor(gamepad, SDL_SENSOR_GYRO);
}

void plat_motion(int *dx, int *dy)
{
    static Uint64 before;
    float rate[3] = { 0, 0, 0 }; /* about x (up and down), y (left and right), z */
    bool got = false;
    if (gamepad && SDL_GamepadHasSensor(gamepad, SDL_SENSOR_GYRO)) {
        if (!SDL_GamepadSensorEnabled(gamepad, SDL_SENSOR_GYRO))
            SDL_SetGamepadSensorEnabled(gamepad, SDL_SENSOR_GYRO, true);
        got = SDL_GetGamepadSensorData(gamepad, SDL_SENSOR_GYRO, rate, 3);
    }
#if defined(__3DS__) || defined(__vita__)
    else if (body_gyro())
        got = SDL_GetSensorData(body_gyro(), rate, 3);
#endif
    const Uint64 now = SDL_GetTicksNS();
    const float dt = (float)(now - before) * 1e-9f;
    before = now;
    *dx = *dy = 0;
    if (got)
        motion_counts(rate[1], rate[0], dt, dx, dy);
}

static unsigned button_bit(int button)
{
    return button == SDL_BUTTON_LEFT ? MOUSE_LEFT : button == SDL_BUTTON_RIGHT ? MOUSE_RIGHT
         : button == SDL_BUTTON_MIDDLE ? MOUSE_MIDDLE : 0;
}

void plat_mouse_capture(bool on)
{
    if (on == mouse_captured || !window)
        return;
    mouse_captured = on;
#ifdef __EMSCRIPTEN__
    /* web/shell.html turns the browser letting go of the mouse (Esc) into
       an Esc press for the game, but only if the game wanted the mouse. */
    EM_ASM({ Module.fjWantLock = $0 != 0; }, on);
#endif
    SDL_SetWindowRelativeMouseMode(window, on);
    mouse_dx = mouse_dy = mouse_wheel = 0;
    mouse_held = mouse_clicked = 0;
}

void plat_mouse(plat_mouse_t *m)
{
#ifdef __PS2__
    usb_mouse(m);
    return;
#endif
    m->dx = (int)mouse_dx;
    m->dy = (int)mouse_dy;
    mouse_dx -= (float)m->dx; /* keep the fraction for next time */
    mouse_dy -= (float)m->dy;
    m->buttons = mouse_held | mouse_clicked;
    mouse_clicked = 0;
    m->wheel = (int)mouse_wheel;
    mouse_wheel -= (float)m->wheel;
}

/* --- Touch screens ------------------------------------------------------------------
 *
 * An on-screen gamepad, shown once a finger has touched the screen (from the
 * start on Android) and hidden again when a key or a pad is used. On the left
 * a stick appears wherever the thumb lands; dragging anywhere else on the
 * right looks around; the buttons press the pad's buttons, so the bindings
 * apply to them too. In menus there is a D-pad and OK / Back instead.
 */

enum { T_NONE, T_STICK, T_LOOK, T_BUTTON, T_DRAG };
enum { IC_FIRE, IC_USE, IC_NEXT, IC_PREV, IC_MENU, IC_MAP, IC_UP, IC_DOWN, IC_LEFT, IC_RIGHT,
       IC_OK, IC_BACK, IC_SCORES, IC_CHAT };
typedef struct { float x, y, r; int pad, icon; } touch_button;

/* Positions are fractions of the screen's width and height; the size is a
   fraction of its height. */
static const touch_button play_buttons[] = {
    { 0.87f, 0.66f, 0.15f, PAD_RT, IC_FIRE },  { 0.69f, 0.84f, 0.10f, PAD_A, IC_USE },
    { 0.93f, 0.28f, 0.08f, PAD_RB, IC_NEXT },  { 0.79f, 0.28f, 0.08f, PAD_LB, IC_PREV },
    { 0.50f, 0.08f, 0.07f, PAD_START, IC_MENU }, { 0.62f, 0.08f, 0.07f, PAD_BACK, IC_MAP },
};
static const touch_button play_net_buttons[] = {
    { 0.87f, 0.66f, 0.15f, PAD_RT, IC_FIRE },  { 0.69f, 0.84f, 0.10f, PAD_A, IC_USE },
    { 0.93f, 0.28f, 0.08f, PAD_RB, IC_NEXT },  { 0.79f, 0.28f, 0.08f, PAD_LB, IC_PREV },
    { 0.50f, 0.08f, 0.07f, PAD_START, IC_MENU }, { 0.62f, 0.08f, 0.07f, PAD_BACK, IC_MAP },
    { 0.38f, 0.08f, 0.07f, PAD_LSTICK, IC_SCORES }, { 0.26f, 0.08f, 0.07f, PAD_DOWN, IC_CHAT },
};
static const touch_button menu_buttons[] = {
    { 0.16f, 0.50f, 0.10f, PAD_UP, IC_UP },    { 0.16f, 0.86f, 0.10f, PAD_DOWN, IC_DOWN },
    { 0.06f, 0.68f, 0.10f, PAD_LEFT, IC_LEFT }, { 0.26f, 0.68f, 0.10f, PAD_RIGHT, IC_RIGHT },
    { 0.88f, 0.68f, 0.13f, PAD_A, IC_OK },     { 0.72f, 0.86f, 0.09f, PAD_B, IC_BACK },
};
#define STICK_RADIUS 0.17f /* of the height: how far the thumb goes */
/* Mouse pixels for a pixel of dragging. */
#ifdef __ANDROID__
#define LOOK_SPEED   1.1f /* half a phone's screen is then most of a half turn */
#else
#define LOOK_SPEED   0.45f
#endif
#define MAX_FINGERS  6

static struct {
    bool used;
    SDL_FingerID id;
    int role, button;
    float ox, oy, x, y; /* where it landed, where it is */
} fingers[MAX_FINGERS];
static bool touch_seen;
static int touch_layout = TOUCH_NONE;
#if FJ_TOUCH_MAP
static float drag_x, drag_y;  /* dragged and not yet asked for, in the window's pixels */
static SDL_FRect picture_rect; /* where in the window the game's picture was last drawn */
#endif

static const touch_button *touch_buttons(int *n)
{
    if (touch_layout == TOUCH_PLAY) {
        *n = (int)SDL_arraysize(play_buttons);
        return play_buttons;
    }
    if (touch_layout == TOUCH_PLAY_NET) {
        *n = (int)SDL_arraysize(play_net_buttons);
        return play_net_buttons;
    }
    *n = touch_layout == TOUCH_MENU ? (int)SDL_arraysize(menu_buttons) : 0;
    return menu_buttons;
}

void plat_touch_layout(int layout)
{
    if (layout == touch_layout)
        return;
    touch_layout = layout;
    /* Fingers don't carry over to buttons that aren't there any more. */
    SDL_memset(fingers, 0, sizeof fingers);
}

static float aspect(void)
{
    int w = 1, h = 1;
    if (renderer)
        SDL_GetRenderOutputSize(renderer, &w, &h);
    return (float)w / (float)(h ? h : 1);
}

static void finger_down(const SDL_TouchFingerEvent *f)
{
    touch_seen = true;
    int n;
    const touch_button *b = touch_buttons(&n);
    int slot = -1;
    for (int i = 0; i < MAX_FINGERS; i++)
        if (!fingers[i].used) {
            slot = i;
            break;
        }
    if (slot < 0 || n == 0)
        return;
    int role = T_NONE, button = 0;
    float a = aspect();
    for (int i = 0; i < n; i++) {
        float dx = (f->x - b[i].x) * a, dy = f->y - b[i].y;
        if (dx * dx + dy * dy <= b[i].r * b[i].r * 1.6f) {
            role = T_BUTTON;
            button = b[i].pad;
            break;
        }
    }
    if (role == T_NONE && (touch_layout == TOUCH_PLAY || touch_layout == TOUCH_PLAY_NET))
        role = f->x < 0.42f ? T_STICK : T_LOOK;
#if FJ_TOUCH_MAP
    if (role == T_NONE) /* (beside the menu's buttons: the map, if it is up, is dragged) */
        role = T_DRAG;
#endif
    if (role == T_NONE)
        return;
    fingers[slot].used = true;
    fingers[slot].id = f->fingerID;
    fingers[slot].role = role;
    fingers[slot].button = button;
    fingers[slot].ox = fingers[slot].x = f->x;
    fingers[slot].oy = fingers[slot].y = f->y;
}

static void finger_moved(const SDL_TouchFingerEvent *f)
{
    for (int i = 0; i < MAX_FINGERS; i++) {
        if (!fingers[i].used || fingers[i].id != f->fingerID)
            continue;
        fingers[i].x = f->x;
        fingers[i].y = f->y;
#if FJ_TOUCH_MAP
        if (fingers[i].role == T_DRAG) {
            int w = 1, h = 1;
            SDL_GetRenderOutputSize(renderer, &w, &h);
            drag_x += f->dx * (float)w;
            drag_y += f->dy * (float)h;
        }
#endif
        if (fingers[i].role == T_LOOK) {
            int w = 1, h = 1;
            SDL_GetRenderOutputSize(renderer, &w, &h);
            mouse_dx += f->dx * (float)w * LOOK_SPEED;
            mouse_dy += f->dy * (float)h * LOOK_SPEED;
        }
    }
}

static void finger_up(const SDL_TouchFingerEvent *f)
{
    for (int i = 0; i < MAX_FINGERS; i++)
        if (fingers[i].used && fingers[i].id == f->fingerID)
            fingers[i].used = false;
}

#if FJ_TOUCH_MAP
void plat_touch_drag(int w, int h, float *dx, float *dy)
{
    *dx = picture_rect.w > 0 ? drag_x * (float)w / picture_rect.w : 0;
    *dy = picture_rect.h > 0 ? drag_y * (float)h / picture_rect.h : 0;
    drag_x = drag_y = 0;
}
#endif

/* Adds what the fingers are doing to the pad. */
static void touch_to_pad(plat_pad_t *p)
{
    p->two_sticks = true;
    float a = aspect();
    for (int i = 0; i < MAX_FINGERS; i++) {
        if (!fingers[i].used)
            continue;
        if (fingers[i].role == T_BUTTON) {
            p->buttons |= 1u << fingers[i].button;
        } else if (fingers[i].role == T_STICK) {
            float vx = (fingers[i].x - fingers[i].ox) * a / STICK_RADIUS;
            float vy = (fingers[i].y - fingers[i].oy) / STICK_RADIUS;
            float len = SDL_sqrtf(vx * vx + vy * vy);
            if (len > 1.0f) {
                vx /= len;
                vy /= len;
            }
            p->lx = (int)(vx * PAD_AXIS_MAX);
            p->ly = (int)(vy * PAD_AXIS_MAX);
        }
    }
}

static void tri(float x0, float y0, float x1, float y1, float x2, float y2, SDL_FColor c)
{
    SDL_Vertex v[3] = { { { x0, y0 }, c, { 0, 0 } }, { { x1, y1 }, c, { 0, 0 } },
                        { { x2, y2 }, c, { 0, 0 } } };
    SDL_RenderGeometry(renderer, NULL, v, 3, NULL, 0);
}

static void quad(float x0, float y0, float x1, float y1, SDL_FColor c)
{
    tri(x0, y0, x1, y0, x1, y1, c);
    tri(x0, y0, x1, y1, x0, y1, c);
}

static void disc(float cx, float cy, float r, SDL_FColor c)
{
    enum { SIDES = 28 };
    for (int i = 0; i < SIDES; i++) {
        float a0 = 6.2831853f * (float)i / SIDES, a1 = 6.2831853f * (float)(i + 1) / SIDES;
        tri(cx, cy, cx + r * SDL_cosf(a0), cy + r * SDL_sinf(a0), cx + r * SDL_cosf(a1),
            cy + r * SDL_sinf(a1), c);
    }
}

/* A thick line. */
static void stroke(float x0, float y0, float x1, float y1, float w, SDL_FColor c)
{
    float dx = x1 - x0, dy = y1 - y0, len = SDL_sqrtf(dx * dx + dy * dy);
    if (len <= 0)
        return;
    float nx = -dy / len * w / 2, ny = dx / len * w / 2;
    tri(x0 + nx, y0 + ny, x1 + nx, y1 + ny, x1 - nx, y1 - ny, c);
    tri(x0 + nx, y0 + ny, x1 - nx, y1 - ny, x0 - nx, y0 - ny, c);
}

static void draw_icon(int icon, float x, float y, float r, SDL_FColor c)
{
    float s = r * 0.5f;
    switch (icon) {
    case IC_FIRE:
        disc(x, y, r * 0.2f, c);
        stroke(x - r * 0.62f, y, x - r * 0.32f, y, r * 0.1f, c);
        stroke(x + r * 0.32f, y, x + r * 0.62f, y, r * 0.1f, c);
        stroke(x, y - r * 0.62f, x, y - r * 0.32f, r * 0.1f, c);
        stroke(x, y + r * 0.32f, x, y + r * 0.62f, r * 0.1f, c);
        break;
    case IC_USE: /* an E */
        stroke(x - s * 0.6f, y - s, x - s * 0.6f, y + s, r * 0.14f, c);
        stroke(x - s * 0.6f, y - s, x + s * 0.7f, y - s, r * 0.14f, c);
        stroke(x - s * 0.6f, y, x + s * 0.5f, y, r * 0.14f, c);
        stroke(x - s * 0.6f, y + s, x + s * 0.7f, y + s, r * 0.14f, c);
        break;
    case IC_NEXT:
    case IC_RIGHT:
        tri(x - s * 0.6f, y - s, x - s * 0.6f, y + s, x + s, y, c);
        break;
    case IC_PREV:
    case IC_LEFT:
        tri(x + s * 0.6f, y - s, x + s * 0.6f, y + s, x - s, y, c);
        break;
    case IC_UP:
        tri(x - s, y + s * 0.6f, x + s, y + s * 0.6f, x, y - s, c);
        break;
    case IC_DOWN:
        tri(x - s, y - s * 0.6f, x + s, y - s * 0.6f, x, y + s, c);
        break;
    case IC_MENU: /* pause */
        quad(x - s * 0.7f, y - s, x - s * 0.2f, y + s, c);
        quad(x + s * 0.2f, y - s, x + s * 0.7f, y + s, c);
        break;
    case IC_MAP: /* a grid */
        quad(x - s, y - s, x - s * 0.1f, y - s * 0.1f, c);
        quad(x + s * 0.1f, y - s, x + s, y - s * 0.1f, c);
        quad(x - s, y + s * 0.1f, x - s * 0.1f, y + s, c);
        quad(x + s * 0.1f, y + s * 0.1f, x + s, y + s, c);
        break;
    case IC_SCORES: /* a list */
        quad(x - s, y - s * 0.8f, x + s, y - s * 0.5f, c);
        quad(x - s, y - s * 0.2f, x + s, y + s * 0.1f, c);
        quad(x - s, y + s * 0.4f, x + s * 0.4f, y + s * 0.7f, c);
        break;
    case IC_CHAT: /* a speech bubble */
        quad(x - s, y - s * 0.8f, x + s, y + s * 0.3f, c);
        tri(x - s * 0.5f, y + s * 0.3f, x, y + s * 0.3f, x - s * 0.6f, y + s, c);
        break;
    case IC_OK: /* a tick */
        stroke(x - s, y, x - s * 0.25f, y + s * 0.75f, r * 0.16f, c);
        stroke(x - s * 0.25f, y + s * 0.75f, x + s, y - s * 0.7f, r * 0.16f, c);
        break;
    case IC_BACK: /* a cross */
        stroke(x - s * 0.8f, y - s * 0.8f, x + s * 0.8f, y + s * 0.8f, r * 0.16f, c);
        stroke(x - s * 0.8f, y + s * 0.8f, x + s * 0.8f, y - s * 0.8f, r * 0.16f, c);
        break;
    }
}

static void draw_touch_controls(void)
{
    if (!touch_seen || touch_layout == TOUCH_NONE)
        return;
    int w, h;
    SDL_GetRenderOutputSize(renderer, &w, &h);
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    int n;
    const touch_button *b = touch_buttons(&n);
    for (int i = 0; i < n; i++) {
        bool held = false;
        for (int k = 0; k < MAX_FINGERS; k++)
            if (fingers[k].used && fingers[k].role == T_BUTTON && fingers[k].button == b[i].pad)
                held = true;
        float cx = b[i].x * (float)w, cy = b[i].y * (float)h, r = b[i].r * (float)h;
        SDL_FColor base = b[i].icon == IC_FIRE ? (SDL_FColor){ 0.85f, 0.15f, 0.15f, 0.30f }
                        : b[i].icon == IC_USE ? (SDL_FColor){ 0.90f, 0.70f, 0.10f, 0.30f }
                        : b[i].icon == IC_OK ? (SDL_FColor){ 0.20f, 0.75f, 0.25f, 0.30f }
                        : b[i].icon == IC_BACK ? (SDL_FColor){ 0.80f, 0.25f, 0.25f, 0.30f }
                        : (SDL_FColor){ 0.60f, 0.62f, 0.70f, 0.28f };
        if (held)
            base.a = 0.6f;
        disc(cx, cy, r, base);
        draw_icon(b[i].icon, cx, cy, r, (SDL_FColor){ 1, 1, 1, held ? 0.95f : 0.65f });
    }
    if (touch_layout == TOUCH_PLAY || touch_layout == TOUCH_PLAY_NET) {
        bool active = false;
        for (int k = 0; k < MAX_FINGERS; k++) {
            if (!fingers[k].used || fingers[k].role != T_STICK)
                continue;
            active = true;
            float r = STICK_RADIUS * (float)h;
            disc(fingers[k].ox * (float)w, fingers[k].oy * (float)h, r, (SDL_FColor){ 0.6f, 0.6f, 0.7f, 0.18f });
            float vx = (fingers[k].x - fingers[k].ox) * (float)w, vy = (fingers[k].y - fingers[k].oy) * (float)h;
            float len = SDL_sqrtf(vx * vx + vy * vy);
            if (len > r) {
                vx *= r / len;
                vy *= r / len;
            }
            disc(fingers[k].ox * (float)w + vx, fingers[k].oy * (float)h + vy, r * 0.45f,
                 (SDL_FColor){ 0.9f, 0.9f, 1, 0.45f });
        }
        if (!active) /* where to put the thumb */
            disc(0.17f * (float)w, 0.72f * (float)h, STICK_RADIUS * (float)h * 0.5f,
                 (SDL_FColor){ 0.6f, 0.6f, 0.7f, 0.15f });
    }
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
}

static int style_of(SDL_Gamepad *pad)
{
#if defined(__PSP__) || defined(__vita__) || defined(__PS2__)
    return PAD_STYLE_PLAYSTATION; /* the machine's own buttons */
#elif defined(__3DS__)
    return PAD_STYLE_NINTENDO;
#endif
    switch (pad ? SDL_GetGamepadType(pad) : SDL_GAMEPAD_TYPE_UNKNOWN) {
    case SDL_GAMEPAD_TYPE_PS3:
    case SDL_GAMEPAD_TYPE_PS4:
    case SDL_GAMEPAD_TYPE_PS5:
        return PAD_STYLE_PLAYSTATION;
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR:
        return PAD_STYLE_NINTENDO;
    default:
        return PAD_STYLE_XBOX;
    }
}

int plat_pad_style(void)
{
    return style_of(gamepad);
}

/* The 3DS's two windows take the focus between them: the pad is the console's. */
static bool has_focus(void)
{
#ifdef __3DS__
    return true;
#else
    return (SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS) != 0;
#endif
}

void plat_rumble(unsigned heavy, unsigned light, unsigned ms)
{
    if (gamepad && has_focus())
        SDL_RumbleGamepad(gamepad, (Uint16)heavy, (Uint16)light, ms);
}

#ifdef __3DS__
/* The New 3DS has the C-stick, ZL and ZR (libctru and SDL read them with no more ado). */
/* (libctru's header can't be included here: its KEY_* are ours' namesakes) */
int32_t APT_CheckNew3DS(bool *out);
bool plat_pad_one_stick(void)
{
    static int new_model = -1;
    if (new_model < 0) {
        bool is_new = false;
        APT_CheckNew3DS(&is_new);
        new_model = is_new;
    }
    return !new_model;
}
#endif

#if FJ_SPLITSCREEN
static SDL_JoystickID taken[PLAT_PADS]; /* the other players', in a split screen */
static int num_taken;

#ifdef __PS2__
/* SDL's driver numbers the pads in the order it finds them (those there at the start, by port, then any
   plugged in later), and never says one has gone: both are made up for here, asking the pad library. */
static SDL_JoystickID port_pad[2]; /* the number of the pad on each port, 0 for none seen yet */
static bool port_out[2];

static bool port_connected(int port)
{
    const int state = padGetState(port, 0);
    return state != PAD_STATE_DISCONN && state != PAD_STATE_ERROR;
}

/* A pad SDL has just found: it is on a port that had none. */
static void port_note(SDL_JoystickID id)
{
    for (int i = 0; i < 2; i++)
        if (port_pad[i] == id)
            return;
    for (int i = 0; i < 2; i++)
        if (!port_pad[i] && port_connected(i)) {
            port_pad[i] = id;
            return;
        }
}

/* Whether the pad is plugged in now. One plugged in again starts as a digital pad: its sticks are
   turned back on. */
static bool port_has(SDL_JoystickID id)
{
    for (int i = 0; i < 2; i++)
        if (port_pad[i] == id) {
            if (!port_connected(i)) {
                port_out[i] = true;
                return false;
            }
            if (port_out[i] && padGetState(i, 0) == PAD_STATE_STABLE) {
                padSetMainMode(i, 0, PAD_MMODE_DUALSHOCK, PAD_MMODE_LOCK);
                port_out[i] = false;
            }
            return true;
        }
    return true; /* (one nothing is known of) */
}
#endif

static bool pad_taken(SDL_JoystickID id)
{
    for (int i = 0; i < num_taken; i++)
        if (taken[i] == id)
            return true;
    return false;
}
#endif

/* The sticks and buttons of one gamepad. */
static void read_gamepad(SDL_Gamepad *pad, plat_pad_t *p)
{
    static const SDL_GamepadButton buttons[] = {
        [PAD_A] = SDL_GAMEPAD_BUTTON_SOUTH, [PAD_B] = SDL_GAMEPAD_BUTTON_EAST,
        [PAD_X] = SDL_GAMEPAD_BUTTON_WEST, [PAD_Y] = SDL_GAMEPAD_BUTTON_NORTH,
        [PAD_BACK] = SDL_GAMEPAD_BUTTON_BACK, [PAD_START] = SDL_GAMEPAD_BUTTON_START,
        [PAD_LSTICK] = SDL_GAMEPAD_BUTTON_LEFT_STICK,
        [PAD_RSTICK] = SDL_GAMEPAD_BUTTON_RIGHT_STICK,
        [PAD_LB] = SDL_GAMEPAD_BUTTON_LEFT_SHOULDER,
        [PAD_RB] = SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER,
        [PAD_UP] = SDL_GAMEPAD_BUTTON_DPAD_UP, [PAD_DOWN] = SDL_GAMEPAD_BUTTON_DPAD_DOWN,
        [PAD_LEFT] = SDL_GAMEPAD_BUTTON_DPAD_LEFT, [PAD_RIGHT] = SDL_GAMEPAD_BUTTON_DPAD_RIGHT,
    };
    p->real = true;
    p->two_sticks = !plat_pad_one_stick();
    p->lx = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTX);
    p->ly = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY);
    p->rx = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHTX);
    p->ry = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHTY);
    for (int b = 0; b <= PAD_RIGHT; b++)
        if (SDL_GetGamepadButton(pad, buttons[b]))
            p->buttons |= 1u << b;
    /* The triggers count as buttons once pulled a quarter of the way. */
    if (SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > PAD_AXIS_MAX / 4)
        p->buttons |= 1u << PAD_LT;
    if (SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > PAD_AXIS_MAX / 4)
        p->buttons |= 1u << PAD_RT;
}

bool plat_pad(plat_pad_t *p)
{
    SDL_memset(p, 0, sizeof *p);
    bool touch = touch_seen && touch_layout != TOUCH_NONE;
    /* Nothing while another window has the keyboard. */
    if (!gamepad || !has_focus()) {
        if (touch)
            touch_to_pad(p);
        return touch;
    }
    read_gamepad(gamepad, p);
    if (touch)
        touch_to_pad(p);
    return true;
}

#if FJ_SPLITSCREEN
/* The first connected pad that is nobody else's, or NULL. */
static SDL_Gamepad *first_free_pad(void)
{
    int n = 0;
    SDL_JoystickID *ids = SDL_GetGamepads(&n);
    SDL_Gamepad *found = NULL;
    for (int i = 0; ids && i < n && !found; i++)
        if (!pad_taken(ids[i]))
            found = SDL_GetGamepadFromID(ids[i]);
    SDL_free(ids);
    return found;
}

void plat_pads_arrange(void) {}

int plat_pads(int out[PLAT_PADS])
{
    int n = 0, count = 0;
    SDL_JoystickID *ids = SDL_GetGamepads(&n);
    for (int i = 0; ids && i < n && count < PLAT_PADS; i++)
        if (SDL_GetGamepadFromID(ids[i])) {
#ifdef __PS2__
            port_note(ids[i]);
            if (!port_has(ids[i]))
                continue;
#endif
            out[count++] = (int)ids[i];
        }
    SDL_free(ids);
    return count;
}

bool plat_pad_read(int id, plat_pad_t *p)
{
    SDL_memset(p, 0, sizeof *p);
    SDL_Gamepad *pad = SDL_GetGamepadFromID((SDL_JoystickID)id);
    if (!pad || !SDL_GamepadConnected(pad))
        return false;
#ifdef __PS2__
    if (!port_has((SDL_JoystickID)id))
        return false;
#endif
    if (has_focus())
        read_gamepad(pad, p);
    p->style = style_of(pad);
    return true;
}

void plat_pads_reserve(const int *ids, int n)
{
    num_taken = 0;
    for (int i = 0; i < n && num_taken < PLAT_PADS; i++)
        if (ids[i])
            taken[num_taken++] = (SDL_JoystickID)ids[i];
    if (gamepad && pad_taken(SDL_GetGamepadID(gamepad)))
        gamepad = NULL;
    if (!gamepad)
        gamepad = first_free_pad();
}

void plat_pad_rumble(int id, unsigned heavy, unsigned light, unsigned ms)
{
    SDL_Gamepad *pad = SDL_GetGamepadFromID((SDL_JoystickID)id);
    if (pad)
        SDL_RumbleGamepad(pad, (Uint16)heavy, (Uint16)light, ms);
}
#endif

/* The size the window opens at: 90% of the monitor's, with the monitor's
   proportions (so it is 16:9 on a 16:9 screen), but never more than the
   desktop's usable area. 960x720 where there is no desktop to ask about (the
   consoles and the phones have no window, the browser sizes its canvas). */
static void start_window_size(int *w, int *h)
{
    *w = SCREEN_W * 3;
    *h = ASPECT_H * 3;
#ifdef __EMSCRIPTEN__
    *w = 960; /* web_fit_canvas() takes it from the page */
    *h = 540;
#endif
#if defined(__3DS__)
    *w = 400; /* the upper screen */
    *h = 240;
#elif defined(__PSP__)
    *w = 480;
    *h = 272;
#elif defined(__PS2__)
    *w = 640; /* the whole television picture */
    *h = 448;
#elif defined(__vita__)
    *w = 960;
    *h = 544;
#endif
#if !defined(__ANDROID__) && !defined(__EMSCRIPTEN__) && !defined(__PSP__) && \
    !defined(__vita__) && !defined(__3DS__) && !defined(__PS2__)
    SDL_DisplayID d = SDL_GetPrimaryDisplay();
    SDL_Rect full, usable;
    if (!d || !SDL_GetDisplayBounds(d, &full) || full.w <= 0 || full.h <= 0)
        return;
    int ww = full.w * 9 / 10, hh = full.h * 9 / 10;
    if (SDL_GetDisplayUsableBounds(d, &usable) && usable.w > 0 && usable.h > 0) {
        if (ww > usable.w) {
            hh = hh * usable.w / ww;
            ww = usable.w;
        }
        if (hh > usable.h) {
            ww = ww * usable.h / hh;
            hh = usable.h;
        }
    }
    if (ww >= SCREEN_W && hh >= ASPECT_H) {
        *w = ww;
        *h = hh;
    }
#endif
}

#ifdef __3DS__
static SDL_Window *second;

/* The lower screen is a display of its own: a window as big as it, drawn to
   by plat_present_second (there is no renderer on it). */
static void open_second_screen(void)
{
    int n = 0;
    SDL_DisplayID *ids = SDL_GetDisplays(&n);
    for (int i = 0; ids && i < n && !second; i++) {
        SDL_Rect r;
        if (!SDL_GetDisplayBounds(ids[i], &r) || r.y <= 0)
            continue; /* the upper one starts at 0 */
        SDL_PropertiesID p = SDL_CreateProperties();
        SDL_SetNumberProperty(p, SDL_PROP_WINDOW_CREATE_X_NUMBER, r.x);
        SDL_SetNumberProperty(p, SDL_PROP_WINDOW_CREATE_Y_NUMBER, r.y);
        SDL_SetNumberProperty(p, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, r.w);
        SDL_SetNumberProperty(p, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, r.h);
        SDL_SetBooleanProperty(p, SDL_PROP_WINDOW_CREATE_BORDERLESS_BOOLEAN, true);
        second = SDL_CreateWindowWithProperties(p);
        SDL_DestroyProperties(p);
    }
    SDL_free(ids);
}

bool plat_second_screen(int *w, int *h)
{
    if (!second)
        return false;
    SDL_GetWindowSizeInPixels(second, w, h);
    return *w > 0 && *h > 0;
}

void plat_present_second(const uint8_t *framebuffer, int w, int h, const gfx_color palette[256])
{
    SDL_Surface *s = second ? SDL_GetWindowSurface(second) : NULL;
    if (!s || !SDL_LockSurface(s))
        return;
    Uint32 map[256];
    for (int i = 0; i < 256; i++)
        map[i] = SDL_MapSurfaceRGB(s, palette[i].r, palette[i].g, palette[i].b);
    int bpp = SDL_BYTESPERPIXEL(s->format);
    for (int y = 0; y < h && y < s->h; y++) {
        Uint8 *row = (Uint8 *)s->pixels + y * s->pitch;
        for (int x = 0; x < w && x < s->w; x++) {
            Uint32 c = map[framebuffer[y * w + x]];
            if (bpp == 4) {
                ((Uint32 *)row)[x] = c;
            } else if (bpp == 2) {
                ((Uint16 *)row)[x] = (Uint16)c;
            } else {
                row[x * 3] = (Uint8)c;
                row[x * 3 + 1] = (Uint8)(c >> 8);
                row[x * 3 + 2] = (Uint8)(c >> 16);
            }
        }
    }
    SDL_UnlockSurface(s);
    SDL_UpdateWindowSurface(second);
}
#else
#define PLAT_NONE_SECOND_SCREEN
#endif

void plat_request_gpu(int mode)
{
    want_gpu = mode;
}

int plat_gpu_mode(void)
{
    return using_gpu ? want_gpu : 0;
}

#if defined(__ANDROID__) || defined(FJ_WINXP)
/* A new window in place of the old one, looking the same, with `extra` flags: once one graphics
   interface has drawn to a window, another may get nothing onto it. Android will not give Vulkan a
   surface that OpenGL ES has drawn to (SDL's ordinary renderer); Windows 11 shows nothing that
   OpenGL draws where Direct3D drew before (the Windows XP build). */
static bool new_window(SDL_WindowFlags extra)
{
    char title[128];
    SDL_strlcpy(title, SDL_GetWindowTitle(window), sizeof title);
    const SDL_WindowFlags flags = SDL_GetWindowFlags(window) &
        (SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_FULLSCREEN | SDL_WINDOW_BORDERLESS |
         SDL_WINDOW_MAXIMIZED);
    int w, h, x, y;
    SDL_GetWindowSize(window, &w, &h);
    SDL_GetWindowPosition(window, &x, &y);
    const bool mouse = SDL_GetWindowRelativeMouseMode(window);
    SDL_Window *old = window;
    window = SDL_CreateWindow(title, w, h, flags | extra);
    if (!window) {
        SDL_Log("Could not create window: %s", SDL_GetError());
        window = old;
        return false;
    }
    SDL_DestroyWindow(old);
    SDL_SetWindowMinimumSize(window, SCREEN_W, ASPECT_H);
    if (!(flags & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_MAXIMIZED)))
        SDL_SetWindowPosition(window, x, y);
    SDL_SetWindowRelativeMouseMode(window, mouse);
    return true;
}
#endif

#ifdef FJ_GPU
void plat_gpu_motion_blur(bool on)
{
    gpu_set_motion_blur(on);
}

void plat_request_gpu_api(const char *name)
{
    SDL_strlcpy(api_request, name ? name : "", sizeof api_request);
    SDL_strlcpy(api_wanted, api_request, sizeof api_wanted);
    gpu_set_api(api_wanted);
}

const char *plat_gpu_api_request(void)
{
    return api_request;
}

int plat_gpu_apis(const char **names, int max)
{
    static int count = -1; /* asking the drivers takes a moment: once */
    static const char *found[4];
    if (count < 0)
        count = window ? gpu_apis(found, 4) : 0;
    int n = count < max ? count : max;
    for (int i = 0; i < n; i++)
        names[i] = found[i];
    return n > 1 ? n : 0;
}

const char *plat_gpu_api(void)
{
    return using_gpu ? gpu_api() : "";
}

bool plat_gpu_available(void)
{
    return window != NULL;
}


bool plat_set_gpu(bool on, int texmode, bool mipmaps, bool effects, bool antialias)
{
    if (!window)
        return false;
    if (on == using_gpu) {
        if (using_gpu) {
            want_gpu = 1 + texmode;
            gpu_set_options(texmode, mipmaps, effects, antialias);
        }
        return using_gpu;
    }
    /* The picture textures belong to the renderer they were made with. */
    if (scaled_tex)
        SDL_DestroyTexture(scaled_tex);
    if (screen_tex)
        SDL_DestroyTexture(screen_tex);
    scaled_tex = screen_tex = NULL;
    SDL_free(pixels);
    pixels = NULL;
    tex_w = tex_h = scaled_w = scaled_h = 0;
    if (using_gpu) {
        gpu_shutdown(); /* destroys its renderer too */
        using_gpu = false;
    } else if (renderer) {
        SDL_DestroyRenderer(renderer);
    }
    renderer = NULL;
#ifdef __ANDROID__
    if (on && (SDL_GetWindowFlags(window) & SDL_WINDOW_OPENGL) && !new_window(0))
        return false;
#endif
    if (on) {
        if (gpu_init(window, &renderer)) {
            gpu_start_hooks();
            want_gpu = 1 + texmode;
            using_gpu = true;
            SDL_strlcpy(api_used, api_wanted, sizeof api_used);
            gpu_set_options(texmode, mipmaps, effects, antialias);
        } else {
            renderer = NULL;
        }
    }
    if (!renderer)
        renderer = SDL_CreateRenderer(window, NULL);
    if (!renderer) {
        SDL_Log("Could not make a renderer: %s", SDL_GetError());
        return false;
    }
    SDL_SetRenderVSync(renderer, 1);
    return using_gpu;
}

bool plat_set_gpu_api(const char *name, int texmode, bool mipmaps, bool effects, bool antialias)
{
    SDL_strlcpy(api_wanted, name ? name : "", sizeof api_wanted);
    gpu_set_api(api_wanted);
    if (!using_gpu || SDL_strcmp(api_wanted, api_used) == 0)
        return using_gpu;
    plat_set_gpu(false, texmode, mipmaps, effects, antialias);
    return plat_set_gpu(true, texmode, mipmaps, effects, antialias);
}
#elif defined(FJ_HW)
/* A console's own hardware renderer (hw.h): on or off, nothing to tune. */
void plat_gpu_motion_blur(bool on)
{
    (void)on;
}

bool plat_gpu_available(void)
{
    return window != NULL;
}

bool plat_set_gpu(bool on, int texmode, bool mipmaps, bool effects, bool antialias)
{
    (void)texmode;
    (void)mipmaps;
    (void)effects;
    (void)antialias;
#if defined(__vita__) || defined(FJ_WINXP)
    /* One thing draws the window at a time: SDL's renderer goes while ours is on. */
    if (on == using_gpu)
        return using_gpu;
    if (on) {
        if (screen_tex)
            SDL_DestroyTexture(screen_tex);
        if (scaled_tex)
            SDL_DestroyTexture(scaled_tex);
        scaled_tex = screen_tex = NULL;
        SDL_free(pixels);
        pixels = NULL;
        tex_w = tex_h = scaled_w = scaled_h = 0;
        SDL_DestroyRenderer(renderer);
        renderer = NULL;
#ifdef FJ_WINXP
        if (new_window(SDL_WINDOW_OPENGL)) {
            gl1_window(window);
            using_gpu = hw_start();
        }
#else
        using_gpu = hw_start();
#endif
    } else {
        hw_stop();
        using_gpu = false;
    }
    if (!using_gpu) {
#ifdef FJ_WINXP
        new_window(0); /* (OpenGL's, or one it failed on: see new_window()) */
#endif
        renderer = SDL_CreateRenderer(window, NULL);
        if (renderer)
            SDL_SetRenderVSync(renderer, console_vsync ? 1 : 0);
        else
            SDL_Log("Could not make a renderer: %s", SDL_GetError());
    }
#else
    if (on)
        using_gpu = hw_start();
    else {
        hw_stop();
        using_gpu = false;
    }
#endif
    return using_gpu;
}
#else
void plat_gpu_motion_blur(bool on)
{
    (void)on;
}

bool plat_gpu_available(void)
{
    return false;
}

bool plat_set_gpu(bool on, int texmode, bool mipmaps, bool effects, bool antialias)
{
    (void)on;
    (void)texmode;
    (void)mipmaps;
    (void)effects;
    (void)antialias;
    return false;
}
#endif

#ifndef FJ_GPU
#define PLAT_NONE_GPU_APIS
#endif
#define PLAT_HAS_ATTENTION
#ifdef __PS2__ /* the program sets up the screen, so it may choose the standard */
#define PLAT_HAS_TV_MODES
bool plat_tv_modes(void) { return true; }
void plat_set_tv_mode(int mode) { ps2_tv_mode(mode); }
#endif
#define PLAT_HAS_MOTION
#if defined(__3DS__) || defined(__vita__)
#define PLAT_HAS_TOUCH_OPTION
#endif
#include "plat_none.h"

bool plat_gpu_active(void)
{
    return using_gpu;
}

bool plat_stereo_available(void)
{
#if defined(__3DS__) && defined(FJ_HW)
    return using_gpu;
#else
    return false;
#endif
}

void plat_set_stereo(bool on)
{
#if defined(__3DS__) && defined(FJ_HW)
    hw_set_stereo(on);
#else
    (void)on;
#endif
}

bool plat_gpu_shot(const char *path)
{
#ifdef FJ_GPU
    return using_gpu && gpu_save_scene(path); /* a BMP */
#elif defined(FJ_HW) && (defined(FJ_TEST_DIR) || defined(FJ_WINXP))
    return using_gpu && hwb_shot(path);
#else
    (void)path;
    return false;
#endif
}

bool plat_shot_next(const char *path)
{
#ifdef FJ_GPU
    if (using_gpu && gpu_scene_texture()) {
        SDL_snprintf(shot_path, sizeof shot_path, "%s", path);
        return true;
    }
#endif
    (void)path;
    return false;
}

bool plat_gpu_has_options(void)
{
#ifdef FJ_GPU
    return true;
#else
    return false;
#endif
}

bool plat_gpu_has_filtering(void)
{
    return plat_gpu_has_options();
}

#ifdef _WIN32
int dinput_win_ok(unsigned ms, const char *verdict); /* dinput_win.c: windows.h stays out of this file */
#endif

bool plat_init(const char *title)
{
#ifdef __PS2__
    /* The program starts at the highest priority there is, and the processor is
       never taken from a thread for one of a lower priority: SDL's audio
       threads would only run while the game waited. */
    ChangeThreadPriority(GetThreadId(), 64);
#endif
    /* Fingers are the on-screen pad's, not a mouse. */
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
#ifdef _WIN32
    /* DirectInput asks every HID device for its name; one that never answers hangs the window at
       startup. If it doesn't answer in 3 seconds, pads go through XInput and raw input only. */
    char verdict[1024];
    SDL_snprintf(verdict, sizeof verdict, "%sNODINPUT.TXT", plat_save_dir());
    if (!dinput_win_ok(3000, verdict)) {
        SDL_Log("DirectInput didn't answer: pads without XInput or HID support won't be seen");
        SDL_SetHint(SDL_HINT_JOYSTICK_DIRECTINPUT, "0");
    }
#endif
#ifdef __ANDROID__
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
    touch_seen = true; /* no keyboard to expect */
#endif
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        SDL_Log("SDL_Init failed: %s", SDL_GetError());
        return false;
    }

#ifdef __3DS__
    open_second_screen(); /* before the other: the last one made has the keyboard focus */
#endif
    int win_w, win_h;
    start_window_size(&win_w, &win_h);
#ifdef __EMSCRIPTEN__
    /* One canvas pixel per CSS pixel: web_fit_canvas() sizes it. */
    SDL_WindowFlags win_flags = SDL_WINDOW_RESIZABLE;
#else
    /* The test that compares the renderers (FJ_SHOTS) keeps its window out of
       sight: no taskbar button, no focus, and moved off the screen below. (A
       hidden window can't be presented to, and the GPU renderer then ran into
       gigabytes of memory.) */
    SDL_WindowFlags win_flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY |
                                      (SDL_getenv("FJ_SHOTS") ? SDL_WINDOW_HIDDEN | SDL_WINDOW_UTILITY | SDL_WINDOW_NOT_FOCUSABLE : 0);
#endif
#ifdef __PSP__
    /* No renderer: plat_present writes the screen itself. */
    window = SDL_CreateWindow(title, win_w, win_h, 0);
    sceDisplaySetMode(0, win_w, win_h);
    psp_screen_init();
    const bool made = window != NULL;
#elif defined(__PS2__)
    /* Nor here (hw_ps2.c). */
    window = SDL_CreateWindow(title, win_w, win_h, 0);
    ps2_screen_init();
    const bool made = window != NULL;
#else
#ifdef FJ_GPU
    if (want_gpu) {
        window = SDL_CreateWindow(title, win_w, win_h, win_flags);
        if (window && gpu_init(window, &renderer)) {
            gpu_start_hooks();
            gpu_set_options(want_gpu - 1, true, true, true);
            using_gpu = true;
            SDL_strlcpy(api_used, api_wanted, sizeof api_used);
        } else {
            if (window)
                SDL_DestroyWindow(window);
            window = NULL;
            renderer = NULL;
        }
    }
#endif
#ifdef __vita__
    /* SDL's renderer and ours can't both hold the one graphics context, and
       taking SDL's down again is where Vita3K crashes: with the hardware
       renderer wanted (the default), SDL's is never made. If ours can't start,
       SDL's is made after all. */
    bool made = false;
    if (vita_wants_hardware()) {
        window = SDL_CreateWindow(title, win_w, win_h, win_flags);
        if (window) {
            made = true;
            using_gpu = hw_start();
            if (!using_gpu) {
                renderer = SDL_CreateRenderer(window, NULL);
                if (!renderer)
                    SDL_Log("Could not make a renderer: %s", SDL_GetError());
            }
        }
    } else
        made = SDL_CreateWindowAndRenderer(title, win_w, win_h, win_flags, &window, &renderer);
#else
    const bool made =
        window || SDL_CreateWindowAndRenderer(title, win_w, win_h, win_flags, &window, &renderer);
#endif
#endif
    if (!made) {
        SDL_Log("Could not create window: %s", SDL_GetError());
        SDL_Quit();
        return false;
    }
    SDL_SetWindowMinimumSize(window, SCREEN_W, ASPECT_H);
#if !defined(__EMSCRIPTEN__) && !defined(__PSP__)
    if (SDL_getenv("FJ_SHOTS")) {
        SDL_SetWindowPosition(window, -30000, -30000);
        SDL_ShowWindow(window);
    }
#endif
    if (renderer)
        SDL_SetRenderVSync(renderer, 1);
    /* Without it the game just has no gamepad. Pads already plugged in
       arrive as events. */
    if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD))
        SDL_Log("No gamepad support: %s", SDL_GetError());
    /* The community's list of pads SDL doesn't know by itself, next to the
       game (see controllers/); without the file those just aren't seen. */
    char *db = NULL;
#ifndef __PS2__ /* (its own pads only) */
    if (SDL_asprintf(&db, "%sgamecontrollerdb.txt", plat_base_dir()) >= 0) {
        SDL_AddGamepadMappingsFromFile(db);
        SDL_free(db);
    }
#else
    (void)db;
#endif
    init_keymap();
    return true;
}

/* Size a resolution is shown at: 4:3 for the ones with tall pixels. */
static void display_size(int res, int *w, int *h)
{
    plat_res_size(res, w, h);
    if (*w * 5 == *h * 8)
        *h = *w * 3 / 4;
}

/* The desktop's usable area, in window coordinates. */
static bool desktop_area(SDL_Rect *r)
{
    SDL_DisplayID d = window ? SDL_GetDisplayForWindow(window) : SDL_GetPrimaryDisplay();
    return d && SDL_GetDisplayUsableBounds(d, r);
}

bool plat_res_available(int res)
{
    if (res == RES_ADAPTIVE)
        return true;
    if (res < 0 || res >= NUM_RES)
        return false;
    /* Shown at least 1:1, it has to fit on the desktop. */
    int w, h;
    SDL_Rect area;
    display_size(res, &w, &h);
    return !desktop_area(&area) || (w <= area.w && h <= area.h);
}

bool plat_set_res(int res)
{
    if (!plat_res_available(res))
        return false;
    resolution = res;
    /* In a window, size it to a whole multiple of the resolution, about as
       large as the desktop allows. */
    SDL_Rect area;
    if (res != RES_ADAPTIVE && window && !plat_fullscreen() && desktop_area(&area)) {
        int w, h;
        display_size(res, &w, &h);
        int k = SDL_min(area.w * 85 / 100 / w, area.h * 85 / 100 / h);
        if (k < 1)
            k = 1;
        SDL_SetWindowSize(window, w * k, h * k);
    }
    return true;
}

bool plat_res_needs_confirm(void)
{
    return false; /* the desktop shows any size */
}

void plat_screen_size(int *w, int *h)
{
#if defined(__PSP__) || defined(__vita__) || defined(__PS2__)
    if (resolution == RES_ADAPTIVE && !renderer) { /* its screen: there is no renderer to ask */
#ifdef __PSP__
        *w = 480;
        *h = 272;
#elif defined(__PS2__)
        *w = 640;
        *h = 448;
#else
        *w = 960;
        *h = 544;
#endif
        return;
    }
#endif
#ifdef FJ_WINXP
    if (resolution == RES_ADAPTIVE && !renderer && window) { /* the hardware renderer is on */
        SDL_GetWindowSizeInPixels(window, w, h);
    } else
#endif
    {
        if (resolution != RES_ADAPTIVE || !renderer) {
            plat_res_size(resolution, w, h);
            return;
        }
        SDL_GetRenderOutputSize(renderer, w, h);
    }
    *w &= ~3;
    if (*w < SCREEN_W)
        *w = SCREEN_W;
    if (*h < SCREEN_H)
        *h = SCREEN_H;
}

void plat_set_vsync(bool on)
{
#ifdef __EMSCRIPTEN__
    on = true; /* a browser draws with the screen, whatever the setting */
#endif
#if defined(__PSP__) || defined(__vita__) || defined(__PS2__)
    console_vsync = on;
#endif
#ifdef FJ_WINXP
    console_vsync = on;
    gl1_vsync(on);
#endif
    if (renderer)
        SDL_SetRenderVSync(renderer, on ? 1 : 0);
}

uint32_t plat_free_kb(void)
{
    return UINT32_MAX;
}

void plat_sleep_ms(uint32_t ms)
{
    SDL_Delay(ms);
}

void plat_shutdown(void)
{
    /* Before SDL_Quit, which destroys their streams: the game closes them
       later and would be using what is already freed. */
    plat_music_close();
    plat_sound_close();
    if (gamepad)
        SDL_CloseGamepad(gamepad);
    gamepad = NULL;
    if (scaled_tex) SDL_DestroyTexture(scaled_tex);
    if (screen_tex) SDL_DestroyTexture(screen_tex);
    SDL_free(pixels);
    pixels = NULL;
    tex_w = tex_h = scaled_w = scaled_h = 0;
#ifdef FJ_GPU
    if (using_gpu) {
        gpu_shutdown(); /* it made the renderer, and destroys it */
        renderer = NULL;
        using_gpu = false;
    }
#endif
#ifdef FJ_HW
    hw_stop();
#endif
#ifdef __PSP__
    psp_screen_close();
#endif
    if (renderer) SDL_DestroyRenderer(renderer);
    if (window) SDL_DestroyWindow(window);
    scaled_tex = screen_tex = NULL;
    renderer = NULL;
    window = NULL;
    SDL_Quit();
}

#ifdef __ANDROID__
/* The game's files are inside the app package, where fopen can't read them:
   they are copied to the app's own storage, when they aren't there yet or
   this is another version. */
static void copy_asset(const char *name, const char *dir, bool force)
{
    char path[1024];
    SDL_snprintf(path, sizeof path, "%s%s", dir, name);
    SDL_IOStream *in = SDL_IOFromFile(name, "rb");
    if (!in)
        return;
    SDL_PathInfo info;
    Sint64 size = SDL_GetIOSize(in);
    if (!force && SDL_GetPathInfo(path, &info) && info.size == (Uint64)size) {
        SDL_CloseIO(in);
        return;
    }
    SDL_IOStream *out = SDL_IOFromFile(path, "wb");
    static char buf[1 << 16];
    size_t got;
    while (out && (got = SDL_ReadIO(in, buf, sizeof buf)) > 0)
        SDL_WriteIO(out, buf, got);
    if (out)
        SDL_CloseIO(out);
    SDL_CloseIO(in);
}
#endif

const char *plat_base_dir(void)
{
#ifdef __ANDROID__
    static char dir[512];
    if (!dir[0]) {
        const char *internal = SDL_GetAndroidInternalStoragePath();
        SDL_snprintf(dir, sizeof dir, "%s/", internal ? internal : ".");
        /* A new version of the app brings its files again. */
        char stamp[1024];
        SDL_snprintf(stamp, sizeof stamp, "%sversion.txt", dir);
        char old[64] = "";
        SDL_IOStream *f = SDL_IOFromFile(stamp, "rb");
        if (f) {
            SDL_ReadIO(f, old, sizeof old - 1);
            SDL_CloseIO(f);
        }
        bool force = SDL_strcmp(old, FJ_VERSION " " __DATE__) != 0;
        copy_asset("DATA.PAK", dir, force);
        copy_asset("TIMGM6MB.SF2", dir, force);
        if (force && (f = SDL_IOFromFile(stamp, "wb")) != NULL) {
            SDL_WriteIO(f, FJ_VERSION " " __DATE__, SDL_strlen(FJ_VERSION " " __DATE__));
            SDL_CloseIO(f);
        }
    }
    return dir;
#elif defined(__PS2__)
    /* The disc. (SDL says cdrom0:, where opening a file never returns.) */
    return "cdfs:/";
#elif defined(__3DS__)
#ifdef FJ_TEST_DIR
    romfsInit();
    return FJ_TEST_DIR;
#endif
    /* Installed as a CIA the data is inside the app (romfs:/); as a .3dsx it
       is beside the app on the SD card. SDL always says romfs:/, which only
       the CIA has. */
    static const char *dir;
    if (!dir) {
        dir = "sdmc:/3ds/fjones/";
        romfsInit(); /* fails (harmlessly) without a romfs, or if SDL did it already */
        FILE *f = fopen("romfs:/DATA.PAK", "rb");
        if (f) {
            fclose(f);
            dir = "romfs:/";
        }
    }
    return dir;
#else
    const char *dir = SDL_GetBasePath();
    return dir ? dir : "";
#endif
}

#ifdef __PS2__
/* Copies one of the browser's files from the disc, unless the card has it.
   (The disc's names are in capitals; on the card the case counts.) */
static void ps2_card_file(const char *on_disc, const char *name)
{
    char from[64], to[64];
    SDL_snprintf(from, sizeof from, "%s%s", plat_base_dir(), on_disc);
    SDL_snprintf(to, sizeof to, "mc0:/FJONES/%s", name);
    SDL_PathInfo info;
    size_t size;
    if (SDL_GetPathInfo(to, &info) && info.size > 0)
        return;
    void *data = SDL_LoadFile(from, &size);
    if (data)
        SDL_SaveFile(to, data, size);
    SDL_free(data);
}
#endif

const char *plat_save_dir(void)
{
#ifdef FJ_TEST_DIR
    return FJ_TEST_DIR;
#endif
#ifdef __EMSCRIPTEN__
    return "/save/"; /* kept in the browser's storage: see web/pre.js */
#endif
#ifdef __PS2__
    /* A folder on the memory card in the first slot (without one, nothing is
       saved), with what the console's browser shows for it. */
    static bool made;
    if (!made) {
        made = true;
        mkdir("mc0:/FJONES", 0777);
        ps2_card_file("ICON.SYS", "icon.sys");
        ps2_card_file("FJONES.ICN", "FJONES.ICN");
    }
    return "mc0:/FJONES/";
#endif
#ifdef __3DS__
    /* The romfs of a CIA can't be written to: saves are always on the SD card. */
    static bool made;
    if (!made) {
        made = true;
        mkdir("sdmc:/3ds", 0777);
        mkdir("sdmc:/3ds/fjones", 0777);
    }
    return "sdmc:/3ds/fjones/";
#endif
    static char dir[512];
    if (!dir[0]) {
        /* FJ_SAVE_DIR: the tests keep their saves and logs apart from the player's. */
        const char *own = SDL_getenv("FJ_SAVE_DIR");
        if (own && own[0]) {
            SDL_snprintf(dir, sizeof dir, "%s%s", own, own[SDL_strlen(own) - 1] == '/' || own[SDL_strlen(own) - 1] == '\\' ? "" : "/");
            return dir;
        }
        char *pref = SDL_GetPrefPath(NULL, "Frankie Jones 3D");
        SDL_strlcpy(dir, pref ? pref : plat_base_dir(), sizeof dir);
        SDL_free(pref);
    }
    return dir;
}

const char *plat_language(void)
{
    /* The system's preferred languages, most wanted first, as "ca,es,en":
       the game takes the first one it has a translation for. */
    static char lang[64];
    int count = 0;
    SDL_Locale **locales = SDL_GetPreferredLocales(&count);
    lang[0] = '\0';
    for (int i = 0; locales && i < count && locales[i]; i++) {
        const char *l = locales[i]->language;
        size_t used = SDL_strlen(lang), n = l ? SDL_strlen(l) : 0;
        if (n == 0 || n > 7 || used + n + 2 > sizeof lang)
            continue;
        SDL_snprintf(lang + used, sizeof lang - used, "%s%s", used ? "," : "", l);
    }
    SDL_free(locales);
    return lang[0] ? lang : NULL;
}

void plat_error(const char *message)
{
    SDL_Log("%s", message);
    /* A test run (tools/test_game.py) has no one to click the box away. */
    if (!SDL_getenv("FJ_TEST"))
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Frankie Jones 3D", message, NULL);
}

#ifdef _WIN32
unsigned long mem_win_private_kb(void); /* mem_win.c: windows.h stays out of this file */
#endif

bool plat_user_name(char *buf, size_t size)
{
#if defined(__PSP__) || defined(__vita__) || defined(__3DS__) || defined(__ANDROID__) || defined(__EMSCRIPTEN__) || defined(__PS2__)
    (void)buf;
    (void)size;
    return false;
#else
    /* The environment says it on every desktop system: USERNAME on Windows, USER or LOGNAME elsewhere. */
    const char *name = getenv("USERNAME");
    if (!name || !*name)
        name = getenv("USER");
    if (!name || !*name)
        name = getenv("LOGNAME");
    if (!name || !*name)
        return false;
    snprintf(buf, size, "%s", name);
    return true;
#endif
}

bool plat_has_keyboard(void)
{
#ifdef __PS2__
    return kbd_on;
#endif
#if defined(__PSP__) || defined(__vita__) || defined(__3DS__) || defined(__ANDROID__) || defined(__PS2__)
    return false;
#else
    return true;
#endif
}

void plat_memory(unsigned long *used_kb, unsigned long *free_kb)
{
    *used_kb = *free_kb = 0;
#ifdef _WIN32
    *used_kb = mem_win_private_kb();
#elif defined(__PS2__)
    /* What the heap hands out, and what is left: free blocks in it, and the
       memory it has not yet taken. (The program itself is in neither.) */
    struct mallinfo heap = mallinfo();
    *used_kb = (unsigned long)heap.uordblks / 1024;
    *free_kb = ((unsigned long)heap.fordblks + (unsigned long)((char *)EndOfHeap() - (char *)sbrk(0))) / 1024;
#endif
}

void plat_goodbye(const char *thanks, const char *credits)
{
    (void)credits;
#ifdef __EMSCRIPTEN__
    /* There is no window to close: the page says so. */
    EM_ASM({ Module.fjQuit(UTF8ToString($0)); }, thanks);
#else
    (void)thanks; /* the window just closes */
#endif
}

int plat_fullscreen(void)
{
    return window && (SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) != 0;
}

void plat_set_fullscreen(bool on)
{
    if (window)
        SDL_SetWindowFullscreen(window, on);
}

static void toggle_fullscreen(void)
{
    plat_set_fullscreen(!plat_fullscreen());
}

#ifdef __EMSCRIPTEN__
/* The canvas is stretched over the whole page by the page's CSS, so what is
   drawn has to have the page's proportions or it comes out squashed. It is
   drawn at the page's size, but never with more pixels than a budget
   (960x540, about 800x600, unless the page's ?res=WxH says otherwise): the
   web has no assembly loops and its processor time is shared with the page.
   The browser scales the picture up to the page. */
static void web_fit_canvas(void)
{
    int cw = EM_ASM_INT({ return Module.canvas.clientWidth; });
    int ch = EM_ASM_INT({ return Module.canvas.clientHeight; });
    int budget = EM_ASM_INT({ return Module.fjPixels || 518400; });
    if (cw < 16 || ch < 16 || !window)
        return;
    int w = cw, h = ch;
    if ((double)cw * ch > budget) {
        double k = SDL_sqrt((double)budget / ((double)cw * ch));
        w = (int)(cw * k);
        h = (int)(ch * k);
    }
    w &= ~3;
    if (w < SCREEN_W)
        w = SCREEN_W;
    if (h < SCREEN_H)
        h = SCREEN_H;
    int now_w, now_h;
    SDL_GetWindowSize(window, &now_w, &now_h);
    if (w != now_w || h != now_h)
        SDL_SetWindowSize(window, w, h);
}
#endif

/* The on-screen keyboard: Android's, through SDL's text input. What is typed comes as text events; taking
   back, Enter and Back as keys. */
#ifdef __ANDROID__
static char osk_answer[64];
static size_t osk_max;
static plat_osk_t osk_state = PLAT_OSK_CANCELLED;
static bool osk_on, osk_seen; /* asked for; and seen on the screen */

static void osk_erase(void)
{
    size_t n = SDL_strlen(osk_answer);
    if (n == 0)
        return;
    do
        n--;
    while (n > 0 && ((unsigned char)osk_answer[n] & 0xC0) == 0x80);
    osk_answer[n] = 0;
}

static void osk_end(plat_osk_t how)
{
    osk_state = how;
    osk_on = false;
    SDL_StopTextInput(window);
}

/* True if the event was the keyboard's. */
static bool osk_event(const SDL_Event *ev)
{
    if (!osk_on)
        return false;
    if (ev->type == SDL_EVENT_TEXT_INPUT) {
        size_t n = SDL_strlen(osk_answer), add = SDL_strlen(ev->text.text);
        if (n + add < osk_max) {
            SDL_memcpy(osk_answer + n, ev->text.text, add + 1);
        }
        return true;
    }
    if (ev->type == SDL_EVENT_KEY_DOWN) {
        SDL_Scancode k = ev->key.scancode;
        if (k == SDL_SCANCODE_BACKSPACE)
            osk_erase();
        else if (k == SDL_SCANCODE_RETURN || k == SDL_SCANCODE_KP_ENTER)
            osk_end(PLAT_OSK_DONE);
        else if (k == SDL_SCANCODE_AC_BACK || k == SDL_SCANCODE_ESCAPE)
            osk_end(PLAT_OSK_CANCELLED);
        return true;
    }
    return ev->type == SDL_EVENT_KEY_UP;
}

bool plat_osk_available(void)
{
    return SDL_HasScreenKeyboardSupport();
}

bool plat_osk_open(const char *initial, size_t size)
{
    if (size < 2 || !plat_osk_available())
        return false;
    osk_max = size < sizeof osk_answer ? size : sizeof osk_answer;
    SDL_strlcpy(osk_answer, initial, osk_max);
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetNumberProperty(props, SDL_PROP_TEXTINPUT_TYPE_NUMBER, SDL_TEXTINPUT_TYPE_TEXT_NAME);
    SDL_SetBooleanProperty(props, SDL_PROP_TEXTINPUT_AUTOCORRECT_BOOLEAN, false);
    bool ok = SDL_StartTextInputWithProperties(window, props);
    SDL_DestroyProperties(props);
    if (!ok)
        return false;
    osk_state = PLAT_OSK_OPEN;
    osk_on = true;
    osk_seen = false;
    return true;
}

plat_osk_t plat_osk_poll(char *buf, size_t size)
{
    if (osk_on) {
        /* Put away by the system (its own Back): that is giving up. */
        bool shown = SDL_ScreenKeyboardShown(window);
        if (shown)
            osk_seen = true;
        else if (osk_seen)
            osk_end(PLAT_OSK_CANCELLED);
    }
    SDL_strlcpy(buf, osk_answer, size);
    return osk_state;
}

void plat_osk_close(void)
{
    if (osk_on)
        osk_end(PLAT_OSK_CANCELLED);
}
#else
bool plat_osk_available(void) { return false; }
bool plat_osk_open(const char *initial, size_t size) { (void)initial, (void)size; return false; }
plat_osk_t plat_osk_poll(char *buf, size_t size) { (void)buf, (void)size; return PLAT_OSK_CANCELLED; }
void plat_osk_close(void) {}
#endif

void plat_poll(void)
{
#ifdef __PS2__
    if (kbd_on)
        ps2_read_kbd_mouse();
#endif
#ifdef __EMSCRIPTEN__
    /* Saved games and settings are written in memory; now and then they are
       copied to the browser's storage. */
    static uint64_t synced;
    if (SDL_GetTicks() - synced > 2000) {
        synced = SDL_GetTicks();
        EM_ASM({ Module.fjSync(); });
    }
    web_fit_canvas();
#endif
    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
#ifdef __ANDROID__
        if (osk_event(&ev))
            continue;
#endif
        switch (ev.type) {
        case SDL_EVENT_QUIT:
            quit = true;
            break;
        case SDL_EVENT_WINDOW_FOCUS_LOST:
            /* Key-up events go elsewhere now; don't leave keys stuck. */
            SDL_memset(keys, 0, sizeof keys);
            mouse_held = mouse_clicked = 0;
#ifndef __3DS__ /* (its two windows take the focus between them) */
            attention_lost = true;
#endif
            break;
        case SDL_EVENT_GAMEPAD_ADDED: {
            /* All are kept open, to hear which one is being played with. */
            SDL_Gamepad *added = SDL_OpenGamepad(ev.gdevice.which);
#ifdef __PS2__
            port_note(ev.gdevice.which);
#endif
#if FJ_SPLITSCREEN
            if (added && pad_taken(ev.gdevice.which))
                added = NULL;
#endif
            if (!gamepad)
                gamepad = added;
            break;
        }
        case SDL_EVENT_GAMEPAD_REMOVED: {
            SDL_Gamepad *removed = SDL_GetGamepadFromID(ev.gdevice.which);
            if (!removed)
                break;
            bool in_use = removed == gamepad;
            SDL_CloseGamepad(removed);
            if (in_use) {
                attention_lost = true;
                gamepad = NULL;
                /* Another one may be waiting. */
                int n = 0;
                SDL_JoystickID *ids = SDL_GetGamepads(&n);
                for (int i = 0; ids && i < n && !gamepad; i++)
                    gamepad = SDL_GetGamepadFromID(ids[i]);
                SDL_free(ids);
            }
            break;
        }
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN: {
            SDL_Gamepad *used = SDL_GetGamepadFromID(ev.gbutton.which);
#if FJ_SPLITSCREEN
            if (pad_taken(ev.gbutton.which))
                used = NULL;
#endif
            if (used)
                gamepad = used;
#ifndef __ANDROID__
            touch_seen = false;
#endif
            break;
        }
        case SDL_EVENT_FINGER_DOWN:
        case SDL_EVENT_FINGER_MOTION:
        case SDL_EVENT_FINGER_UP:
        case SDL_EVENT_FINGER_CANCELED:
#if defined(__3DS__) || defined(__vita__)
            if (tap_on) { /* instead of the on-screen gamepad */
                tap_event(&ev);
                break;
            }
#endif
#ifdef __3DS__
            break; /* the lower screen shows the status, there are no touch buttons */
#endif
            if (ev.tfinger.touchID == SDL_MOUSE_TOUCHID || ev.tfinger.touchID == SDL_PEN_TOUCHID)
                break;
            if (ev.type == SDL_EVENT_FINGER_DOWN)
                finger_down(&ev.tfinger);
            else if (ev.type == SDL_EVENT_FINGER_MOTION)
                finger_moved(&ev.tfinger);
            else
                finger_up(&ev.tfinger);
            break;
        case SDL_EVENT_MOUSE_WHEEL:
            if (mouse_captured)
                mouse_wheel += ev.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -ev.wheel.y
                                                                            : ev.wheel.y;
            break;
        case SDL_EVENT_MOUSE_MOTION:
            if (mouse_captured) {
                mouse_dx += ev.motion.xrel * MOUSE_SCALE;
                mouse_dy += ev.motion.yrel * MOUSE_SCALE;
            }
            break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
            if (mouse_captured) {
                mouse_held |= button_bit(ev.button.button);
                mouse_clicked |= button_bit(ev.button.button);
            }
            break;
        case SDL_EVENT_MOUSE_BUTTON_UP:
            mouse_held &= ~button_bit(ev.button.button);
            break;
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP:
#ifndef __ANDROID__
            if (ev.key.down && ev.key.scancode != SDL_SCANCODE_AC_BACK)
                touch_seen = false; /* a keyboard is in use */
#endif
            if (ev.key.down && !ev.key.repeat &&
                (ev.key.scancode == SDL_SCANCODE_F11 ||
                 (ev.key.scancode == SDL_SCANCODE_RETURN && (ev.key.mod & SDL_KMOD_ALT)))) {
                toggle_fullscreen();
                break;
            }
            if (ev.key.scancode < SDL_SCANCODE_COUNT && sdl_to_pc[ev.key.scancode])
                keys[sdl_to_pc[ev.key.scancode]] = ev.key.down;
            break;
        default:
            break;
        }
    }
}

bool plat_take_attention_lost(void)
{
    const bool lost = attention_lost;
    attention_lost = false;
    return lost;
}

bool plat_quit_requested(void)
{
    return quit;
}

bool plat_key_down(int key)
{
#ifdef __PS2__
    return usb_key_down(key);
#endif
    return key > 0 && key < KEY_COUNT && keys[key];
}

void plat_set_palette(const gfx_color palette[256])
{
    for (int i = 0; i < 256; i++) {
#if defined(__PSP__) || defined(__PS2__) /* red in the low byte there */
        lut[i] = 0xFF000000u | ((uint32_t)palette[i].b << 16) |
                 ((uint32_t)palette[i].g << 8) | palette[i].r;
#else
        lut[i] = 0xFF000000u | ((uint32_t)palette[i].r << 16) |
                 ((uint32_t)palette[i].g << 8) | palette[i].b;
#endif
    }
    key_opaque = lut[GPU_KEY_COLOR];
#ifdef FJ_GPU
    if (using_gpu)
        lut[GPU_KEY_COLOR] = 0; /* the 3D view shows through where nothing was drawn over it */
#endif
}

#ifdef __PSP__
/* SDL's renderer left the screen black: the frame is drawn with the graphics
   chip here (hw_psp.c), which also draws the hardware renderer's 3D view. */
void plat_present(const uint8_t *framebuffer, int w, int h)
{
    int view_rows = using_gpu ? (r_view_h < h ? r_view_h : h) : 0;
    psp_present(framebuffer, w, h, lut, view_rows, using_gpu && gfx_dimmed ? gfx_dim_plane : NULL, GPU_KEY_COLOR, console_vsync);
}
#elif defined(__PS2__)
/* There is no SDL renderer: hw_ps2.c draws the screen, over the hardware
   renderer's 3D view when that is on. */
void plat_present(const uint8_t *framebuffer, int w, int h)
{
    int view_rows = using_gpu ? r_page_rows(h) : 0;
    ps2_present(framebuffer, w, h, lut, view_rows, using_gpu && gfx_dimmed ? gfx_dim_plane : NULL, GPU_KEY_COLOR,
                console_vsync);
}
#else
#define FJ_SCREEN_FORMAT SDL_PIXELFORMAT_ARGB8888

/* (Re)creates the framebuffer's texture for a w x h screen. */
static bool ensure_screen_tex(int w, int h)
{
    if (screen_tex && tex_w == w && tex_h == h)
        return true;
    if (screen_tex)
        SDL_DestroyTexture(screen_tex);
    SDL_free(pixels);
    tex_w = tex_h = 0;
    pixels = SDL_malloc(sizeof *pixels * (size_t)w * (size_t)h);
    screen_tex = SDL_CreateTexture(renderer, FJ_SCREEN_FORMAT,
                                   SDL_TEXTUREACCESS_STREAMING, w, h);
    if (!pixels || !screen_tex)
        return false;
    SDL_SetTextureScaleMode(screen_tex, SDL_SCALEMODE_NEAREST);
    if (using_gpu)
        SDL_SetTextureBlendMode(screen_tex, SDL_BLENDMODE_BLEND);
    tex_w = w;
    tex_h = h;
    return true;
}

/* (Re)creates the intermediate texture: the screen scaled by whole
   pixels, k across, and down to at least the final height. */
static bool ensure_scaled_tex(int w, int h)
{
    if (scaled_tex && scaled_w == w && scaled_h == h)
        return true;
    if (scaled_tex)
        SDL_DestroyTexture(scaled_tex);
    scaled_w = scaled_h = 0;
    scaled_tex = SDL_CreateTexture(renderer, FJ_SCREEN_FORMAT,
                                   SDL_TEXTUREACCESS_TARGET, w, h);
    if (!scaled_tex)
        return false;
    SDL_SetTextureScaleMode(scaled_tex, SDL_SCALEMODE_LINEAR);
    if (using_gpu)
        SDL_SetTextureBlendMode(scaled_tex, SDL_BLENDMODE_BLEND);
    scaled_w = w;
    scaled_h = h;
    return true;
}

void plat_present(const uint8_t *framebuffer, int w, int h)
{
#ifdef FJ_WINXP
    if (using_gpu) { /* there is no renderer then */
        gl1_present(framebuffer, w, h, lut, r_view_h < h ? r_view_h : h, gfx_dimmed ? gfx_dim_plane : NULL,
                    GPU_KEY_COLOR);
        return;
    }
#endif
#if defined(__3DS__) && defined(FJ_HW)
    if (using_gpu) { /* the graphics chip draws the whole top screen */
        n3ds_present(framebuffer, w, h, lut, r_view_h < h ? r_view_h : h, gfx_dimmed ? gfx_dim_plane : NULL,
                     GPU_KEY_COLOR);
        return;
    }
#endif
#if defined(__vita__) && defined(FJ_HW)
    if (using_gpu) { /* there is no renderer then */
        vita_present(framebuffer, w, h, lut, r_view_h < h ? r_view_h : h, gfx_dimmed ? gfx_dim_plane : NULL,
                     GPU_KEY_COLOR, console_vsync);
        return;
    }
#endif
    if (!ensure_screen_tex(w, h))
        return;
    for (int i = 0; i < w * h; i++)
        pixels[i] = lut[framebuffer[i]];
#ifdef FJ_GPU
    if (using_gpu) {
        /* Only over the 3D view is the key colour see-through (the status bar may use it as a
           colour); a box dimmed there is black, partly. */
        int view = w * r_page_rows(h);
        for (int i = view; i < w * h; i++)
            if (framebuffer[i] == GPU_KEY_COLOR)
                pixels[i] = key_opaque;
        if (gfx_dim_plane)
            for (int i = 0; i < view; i++)
                if (gfx_dim_plane[i] && framebuffer[i] == GPU_KEY_COLOR)
                    pixels[i] = 0xB2000000u;
    }
#endif
    SDL_UpdateTexture(screen_tex, NULL, pixels, w * (int)sizeof pixels[0]);

    int out_w, out_h;
    SDL_GetRenderOutputSize(renderer, &out_w, &out_h);
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
    SDL_RenderClear(renderer);

    /* Shown at w x disp_h: 4:3 for tall pixels, else as it is. */
    int disp_h = w * 5 == h * 8 ? w * 3 / 4 : h;
    SDL_Texture *src = screen_tex;
    SDL_FRect dst;
    if (resolution == RES_ADAPTIVE) {
        dst = (SDL_FRect){ 0, 0, (float)w, (float)h };
    } else if (out_w < w || out_h < disp_h) {
        /* A window smaller than the screen: shrink to fit. */
        float k = SDL_min((float)out_w / w, (float)out_h / disp_h);
        dst = (SDL_FRect){ (out_w - w * k) / 2, (out_h - disp_h * k) / 2, w * k, disp_h * k };
        SDL_SetTextureScaleMode(screen_tex, SDL_SCALEMODE_LINEAR);
    } else {
        int k = SDL_min(out_w / w, out_h / disp_h);
        /* Smallest whole vertical factor that reaches the final height. */
        int sy = (disp_h * k + h - 1) / h;
        SDL_SetTextureScaleMode(screen_tex, SDL_SCALEMODE_NEAREST);
        if (ensure_scaled_tex(w * k, h * sy)) {
            SDL_SetRenderTarget(renderer, scaled_tex);
            if (using_gpu) {
                SDL_SetRenderDrawColor(renderer, 0, 0, 0, 0);
                SDL_RenderClear(renderer);
                SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
            }
            SDL_RenderTexture(renderer, screen_tex, NULL, NULL);
            SDL_SetRenderTarget(renderer, NULL);
            src = scaled_tex;
        }
        dst = (SDL_FRect){ (float)((out_w - w * k) / 2), (float)((out_h - disp_h * k) / 2),
                           (float)(w * k), (float)(disp_h * k) };
    }
#ifdef FJ_GPU
    if (using_gpu && gpu_scene_texture()) {
        /* The 3D view, under the picture: the top r_view_h rows of the screen. */
        SDL_FRect scene = dst;
        scene.h = dst.h * (float)r_page_rows(h) / (float)h;
        SDL_RenderTexture(renderer, gpu_scene_texture(), NULL, &scene);
    }
#endif
    SDL_RenderTexture(renderer, src, NULL, &dst);
#if FJ_TOUCH_MAP
    picture_rect = dst;
#endif
#ifdef FJ_GPU
    if (shot_path[0]) { /* Print Screen: what is drawn so far, the game's rectangle of it */
        const SDL_Rect area = { (int)dst.x, (int)dst.y, (int)dst.w, (int)dst.h };
        SDL_Surface *shot = SDL_RenderReadPixels(renderer, &area);
        if (shot) {
            SDL_SaveBMP(shot, shot_path);
            SDL_DestroySurface(shot);
        }
        shot_path[0] = 0;
    }
#endif
    draw_touch_controls();
#ifdef FJ_GPU
    if (using_gpu) {
        const char *dir = SDL_getenv("FJ_GPUSHOT"); /* test: the 3D view of the first frames, as BMPs */
        static int shots;
        if (dir && shots < 40) {
            char name[512];
            SDL_snprintf(name, sizeof name, "%s/shot%02d.bmp", dir, shots++);
            gpu_save_scene(name);
            SDL_snprintf(name, sizeof name, "%s/comp%02d.bmp", dir, shots - 1);
            SDL_Surface *comp = SDL_RenderReadPixels(renderer, NULL); /* with the HUD over it */
            if (comp) {
                SDL_SaveBMP(comp, name);
                SDL_DestroySurface(comp);
            }
        }
    }
#endif
    SDL_RenderPresent(renderer);
}
#endif

uint32_t plat_ticks_ms(void)
{
    return (uint32_t)SDL_GetTicks();
}
