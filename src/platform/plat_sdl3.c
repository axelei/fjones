/*
 * SDL3 backend for Windows, Linux and macOS.
 *
 * The 320x200 indexed framebuffer is expanded through the palette into a
 * streaming texture, then shown at 4:3 (as on a CRT, i.e. 320x240) using the
 * largest integer scale that fits, letterboxed. Stretching 200 lines to 240
 * can't be done with whole pixels, so it uses "sharp bilinear": scale up by
 * whole pixels with nearest filtering into an intermediate texture, then
 * linearly resample that down to the final size. Columns stay pixel-exact and
 * only row edges get a one-pixel blend.
 */

#include "platform.h"

#include <SDL3/SDL.h>

#define ASPECT_H 240 /* SCREEN_H stretched to 4:3 */

static SDL_Window *window;
static SDL_Renderer *renderer;
static SDL_Texture *screen_tex;  /* SCREEN_W x SCREEN_H, nearest */
static SDL_Texture *scaled_tex;  /* integer upscale of screen_tex, linear */
static int scaled_k;             /* final scale: SCREEN_W*k x ASPECT_H*k */

static uint32_t lut[256];        /* palette as XRGB8888 */
static uint32_t pixels[SCREEN_W * SCREEN_H];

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
    sdl_to_pc[SDL_SCANCODE_BACKSPACE] = KEY_BACKSPACE;
    sdl_to_pc[SDL_SCANCODE_HOME] = KEY_HOME;
    sdl_to_pc[SDL_SCANCODE_END] = KEY_END;
    sdl_to_pc[SDL_SCANCODE_PAGEUP] = KEY_PGUP;
    sdl_to_pc[SDL_SCANCODE_PAGEDOWN] = KEY_PGDN;
    sdl_to_pc[SDL_SCANCODE_UP] = KEY_UP;
    sdl_to_pc[SDL_SCANCODE_DOWN] = KEY_DOWN;
    sdl_to_pc[SDL_SCANCODE_LEFT] = KEY_LEFT;
    sdl_to_pc[SDL_SCANCODE_RIGHT] = KEY_RIGHT;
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

    screen_tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_XRGB8888,
                                   SDL_TEXTUREACCESS_STREAMING, SCREEN_W, SCREEN_H);
    if (!screen_tex) {
        SDL_Log("Could not create texture: %s", SDL_GetError());
        plat_shutdown();
        return false;
    }
    SDL_SetTextureScaleMode(screen_tex, SDL_SCALEMODE_NEAREST);

    init_keymap();
    return true;
}

void plat_shutdown(void)
{
    if (scaled_tex) SDL_DestroyTexture(scaled_tex);
    if (screen_tex) SDL_DestroyTexture(screen_tex);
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

/* (Re)creates the intermediate texture for final scale k. */
static bool ensure_scaled_tex(int k)
{
    if (scaled_tex && scaled_k == k)
        return true;
    if (scaled_tex)
        SDL_DestroyTexture(scaled_tex);

    /* Smallest whole vertical factor that reaches the final height. */
    int sy = (ASPECT_H * k + SCREEN_H - 1) / SCREEN_H;
    scaled_tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_XRGB8888,
                                   SDL_TEXTUREACCESS_TARGET, SCREEN_W * k, SCREEN_H * sy);
    if (!scaled_tex)
        return false;
    SDL_SetTextureScaleMode(scaled_tex, SDL_SCALEMODE_LINEAR);
    scaled_k = k;
    return true;
}

void plat_present(const uint8_t *framebuffer)
{
    for (int i = 0; i < SCREEN_W * SCREEN_H; i++)
        pixels[i] = lut[framebuffer[i]];
    SDL_UpdateTexture(screen_tex, NULL, pixels, SCREEN_W * (int)sizeof pixels[0]);

    int out_w, out_h;
    SDL_GetRenderOutputSize(renderer, &out_w, &out_h);
    int k = SDL_min(out_w / SCREEN_W, out_h / ASPECT_H);
    if (k < 1)
        k = 1;

    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);

    if (ensure_scaled_tex(k)) {
        SDL_SetRenderTarget(renderer, scaled_tex);
        SDL_RenderTexture(renderer, screen_tex, NULL, NULL);
        SDL_SetRenderTarget(renderer, NULL);
    }

    SDL_FRect dst = {
        (float)((out_w - SCREEN_W * k) / 2), (float)((out_h - ASPECT_H * k) / 2),
        (float)(SCREEN_W * k), (float)(ASPECT_H * k)
    };
    SDL_RenderClear(renderer);
    SDL_RenderTexture(renderer, scaled_tex ? scaled_tex : screen_tex, NULL, &dst);
    SDL_RenderPresent(renderer);
}

uint32_t plat_ticks_ms(void)
{
    return (uint32_t)SDL_GetTicks();
}
