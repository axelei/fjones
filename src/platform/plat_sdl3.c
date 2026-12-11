/*
 * SDL3 backend for Windows, Linux and macOS.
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

#define ASPECT_H 240 /* SCREEN_H stretched to 4:3 */

static SDL_Window *window;
static SDL_Renderer *renderer;
static SDL_Texture *screen_tex;  /* tex_w x tex_h, nearest */
static int tex_w, tex_h;
static SDL_Texture *scaled_tex;  /* integer upscale of screen_tex, linear */
static int scaled_w, scaled_h;
static int resolution = RES_320X200;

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
}

static bool mouse_captured;
static float mouse_dx, mouse_dy; /* gathered since plat_mouse last took it */
static unsigned mouse_held, mouse_clicked;
static float mouse_wheel;
static SDL_Gamepad *gamepad; /* the one in use: the last to have a button pressed */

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
    SDL_SetWindowRelativeMouseMode(window, on);
    mouse_dx = mouse_dy = mouse_wheel = 0;
    mouse_held = mouse_clicked = 0;
}

void plat_mouse(plat_mouse_t *m)
{
    m->dx = (int)mouse_dx;
    m->dy = (int)mouse_dy;
    mouse_dx -= (float)m->dx; /* keep the fraction for next time */
    mouse_dy -= (float)m->dy;
    m->buttons = mouse_held | mouse_clicked;
    mouse_clicked = 0;
    m->wheel = (int)mouse_wheel;
    mouse_wheel -= (float)m->wheel;
}

int plat_pad_style(void)
{
    switch (gamepad ? SDL_GetGamepadType(gamepad) : SDL_GAMEPAD_TYPE_UNKNOWN) {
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

void plat_rumble(unsigned heavy, unsigned light, unsigned ms)
{
    if (gamepad && (SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS))
        SDL_RumbleGamepad(gamepad, (Uint16)heavy, (Uint16)light, ms);
}

bool plat_pad(plat_pad_t *p)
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
    SDL_memset(p, 0, sizeof *p);
    /* Nothing while another window has the keyboard. */
    if (!gamepad || !(SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS))
        return false;
    p->two_sticks = true;
    p->lx = SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_LEFTX);
    p->ly = SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_LEFTY);
    p->rx = SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_RIGHTX);
    p->ry = SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_RIGHTY);
    for (int b = 0; b <= PAD_RIGHT; b++)
        if (SDL_GetGamepadButton(gamepad, buttons[b]))
            p->buttons |= 1u << b;
    /* The triggers count as buttons once pulled a quarter of the way. */
    if (SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > PAD_AXIS_MAX / 4)
        p->buttons |= 1u << PAD_LT;
    if (SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > PAD_AXIS_MAX / 4)
        p->buttons |= 1u << PAD_RT;
    return true;
}

bool plat_init(const char *title)
{
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        SDL_Log("SDL_Init failed: %s", SDL_GetError());
        return false;
    }

    if (!SDL_CreateWindowAndRenderer(title, SCREEN_W * 3, ASPECT_H * 3,
                                     SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY,
                                     &window, &renderer)) {
        SDL_Log("Could not create window: %s", SDL_GetError());
        SDL_Quit();
        return false;
    }
    SDL_SetWindowMinimumSize(window, SCREEN_W, ASPECT_H);
    SDL_SetRenderVSync(renderer, 1);
    /* Without it the game just has no gamepad. Pads already plugged in
       arrive as events. */
    if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD))
        SDL_Log("No gamepad support: %s", SDL_GetError());
    /* The community's list of pads SDL doesn't know by itself, next to the
       game (see controllers/); without the file those just aren't seen. */
    char *db = NULL;
    if (SDL_asprintf(&db, "%sgamecontrollerdb.txt", plat_base_dir()) >= 0) {
        SDL_AddGamepadMappingsFromFile(db);
        SDL_free(db);
    }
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
    if (resolution != RES_ADAPTIVE || !renderer) {
        plat_res_size(resolution, w, h);
        return;
    }
    SDL_GetRenderOutputSize(renderer, w, h);
    *w &= ~3;
    if (*w < SCREEN_W)
        *w = SCREEN_W;
    if (*h < SCREEN_H)
        *h = SCREEN_H;
}

void plat_set_vsync(bool on)
{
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
    if (renderer) SDL_DestroyRenderer(renderer);
    if (window) SDL_DestroyWindow(window);
    scaled_tex = screen_tex = NULL;
    renderer = NULL;
    window = NULL;
    SDL_Quit();
}

const char *plat_base_dir(void)
{
    const char *dir = SDL_GetBasePath();
    return dir ? dir : "";
}

const char *plat_save_dir(void)
{
    static char dir[512];
    if (!dir[0]) {
        char *pref = SDL_GetPrefPath(NULL, "Frankie Jones 3D");
        SDL_strlcpy(dir, pref ? pref : plat_base_dir(), sizeof dir);
        SDL_free(pref);
    }
    return dir;
}

const char *plat_language(void)
{
    static char lang[8];
    int count = 0;
    SDL_Locale **locales = SDL_GetPreferredLocales(&count);
    lang[0] = '\0';
    if (locales && count > 0 && locales[0]->language)
        SDL_strlcpy(lang, locales[0]->language, sizeof lang);
    SDL_free(locales);
    return lang[0] ? lang : NULL;
}

void plat_error(const char *message)
{
    SDL_Log("%s", message);
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Frankie Jones 3D", message, NULL);
}

void plat_goodbye(const char *thanks, const char *credits)
{
    (void)thanks; /* the window just closes */
    (void)credits;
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

void plat_poll(void)
{
    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
        switch (ev.type) {
        case SDL_EVENT_QUIT:
            quit = true;
            break;
        case SDL_EVENT_WINDOW_FOCUS_LOST:
            /* Key-up events go elsewhere now; don't leave keys stuck. */
            SDL_memset(keys, 0, sizeof keys);
            mouse_held = mouse_clicked = 0;
            break;
        case SDL_EVENT_GAMEPAD_ADDED: {
            /* All are kept open, to hear which one is being played with. */
            SDL_Gamepad *added = SDL_OpenGamepad(ev.gdevice.which);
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
            if (used)
                gamepad = used;
            break;
        }
        case SDL_EVENT_MOUSE_WHEEL:
            if (mouse_captured)
                mouse_wheel += ev.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -ev.wheel.y
                                                                            : ev.wheel.y;
            break;
        case SDL_EVENT_MOUSE_MOTION:
            if (mouse_captured) {
                mouse_dx += ev.motion.xrel;
                mouse_dy += ev.motion.yrel;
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

bool plat_quit_requested(void)
{
    return quit;
}

bool plat_key_down(int key)
{
    return key > 0 && key < KEY_COUNT && keys[key];
}

void plat_set_palette(const gfx_color palette[256])
{
    for (int i = 0; i < 256; i++)
        lut[i] = 0xFF000000u | ((uint32_t)palette[i].r << 16) |
                 ((uint32_t)palette[i].g << 8) | palette[i].b;
}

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
    screen_tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_XRGB8888,
                                   SDL_TEXTUREACCESS_STREAMING, w, h);
    if (!pixels || !screen_tex)
        return false;
    SDL_SetTextureScaleMode(screen_tex, SDL_SCALEMODE_NEAREST);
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
    scaled_tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_XRGB8888,
                                   SDL_TEXTUREACCESS_TARGET, w, h);
    if (!scaled_tex)
        return false;
    SDL_SetTextureScaleMode(scaled_tex, SDL_SCALEMODE_LINEAR);
    scaled_w = w;
    scaled_h = h;
    return true;
}

void plat_present(const uint8_t *framebuffer, int w, int h)
{
    if (!ensure_screen_tex(w, h))
        return;
    for (int i = 0; i < w * h; i++)
        pixels[i] = lut[framebuffer[i]];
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
            SDL_RenderTexture(renderer, screen_tex, NULL, NULL);
            SDL_SetRenderTarget(renderer, NULL);
            src = scaled_tex;
        }
        dst = (SDL_FRect){ (float)((out_w - w * k) / 2), (float)((out_h - disp_h * k) / 2),
                           (float)(w * k), (float)(disp_h * k) };
    }
    SDL_RenderTexture(renderer, src, NULL, &dst);
    SDL_RenderPresent(renderer);
}

uint32_t plat_ticks_ms(void)
{
    return (uint32_t)SDL_GetTicks();
}
