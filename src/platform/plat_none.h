/*
 * The answers of a machine that hasn't got something, written once. A backend (plat_*.c) defines the
 * PLAT_NONE_* of what it lacks and includes this, once: a new port writes only what it has. Included
 * in a .c file only (these are definitions), after platform.h.
 */

#include <string.h>

/* Nothing tells of the player looking away (the desktop's backend does, and says so). */
#ifndef PLAT_HAS_ATTENTION
bool plat_take_attention_lost(void) { return false; }
#endif

/* No gyroscope or pointer to aim with. */
#ifndef PLAT_HAS_MOTION
bool plat_motion_available(void) { return false; }
void plat_motion(int *dx, int *dy) { *dx = *dy = 0; }
#endif

/* No touch controls to choose. */
#ifndef PLAT_HAS_TOUCH_OPTION
void plat_set_touch(bool on) { (void)on; }
int plat_touch_read(int *dx, int *dy) { *dx = *dy = 0; return 0; }
#endif

/* No light on the pad. */
#ifndef PLAT_HAS_PAD_LIGHT
void plat_pad_light(int health) { (void)health; }
#endif

/* The screen's refresh rate is not the program's to choose. */
#ifndef PLAT_HAS_TV_MODES
bool plat_tv_modes(void) { return false; }
void plat_set_tv_mode(int mode) { (void)mode; }
#endif

/* No hardware renderer (yet, or ever): with PLAT_NONE_GPU_APIS too. */
#ifdef PLAT_NONE_GPU
void plat_request_gpu(int mode) { (void)mode; }
int plat_gpu_mode(void) { return 0; }
bool plat_gpu_active(void) { return false; }
bool plat_gpu_available(void) { return false; }
bool plat_gpu_has_options(void) { return false; }
bool plat_gpu_has_filtering(void) { return false; }
void plat_gpu_motion_blur(bool on) { (void)on; }
bool plat_gpu_shot(const char *path) { (void)path; return false; }
bool plat_shot_next(const char *path) { (void)path; return false; }
bool plat_set_gpu(bool on, int texmode, bool mipmaps, bool effects, bool antialias)
{
    (void)on, (void)texmode, (void)mipmaps, (void)effects, (void)antialias;
    return false;
}
#endif

/* The hardware renderer has no choice of graphics API (all but the desktop's). */
#ifdef PLAT_NONE_GPU_APIS
void plat_request_gpu_api(const char *name) { (void)name; }
const char *plat_gpu_api_request(void) { return ""; }
int plat_gpu_apis(const char **names, int max) { (void)names, (void)max; return 0; }
const char *plat_gpu_api(void) { return ""; }
bool plat_set_gpu_api(const char *name, int texmode, bool mipmaps, bool effects, bool antialias)
{
    (void)name, (void)texmode, (void)mipmaps, (void)effects, (void)antialias;
    return plat_gpu_active();
}
#endif

#ifdef PLAT_NONE_STEREO
bool plat_stereo_available(void) { return false; }
void plat_set_stereo(bool on) { (void)on; }
#endif

#ifdef PLAT_NONE_SECOND_SCREEN
bool plat_second_screen(int *w, int *h) { (void)w, (void)h; return false; }
void plat_present_second(const uint8_t *framebuffer, int w, int h, const gfx_color palette[256])
{
    (void)framebuffer, (void)w, (void)h, (void)palette;
}
#endif

/* The game always fills the screen. */
#ifdef PLAT_NONE_WINDOW
int plat_fullscreen(void) { return -1; }
void plat_set_fullscreen(bool on) { (void)on; }
#endif

/* No on-screen keyboard of the system's. */
#ifdef PLAT_NONE_OSK
bool plat_osk_available(void) { return false; }
bool plat_osk_open(const char *initial, size_t size) { (void)initial, (void)size; return false; }
plat_osk_t plat_osk_poll(char *buf, size_t size) { (void)buf, (void)size; return PLAT_OSK_CANCELLED; }
void plat_osk_close(void) {}
#endif

#ifdef PLAT_NONE_KEYBOARD_MOUSE
bool plat_has_keyboard(void) { return false; }
bool plat_key_down(int key) { (void)key; return false; }
void plat_mouse_capture(bool on) { (void)on; }
void plat_mouse(plat_mouse_t *m) { memset(m, 0, sizeof *m); }
#endif

#ifdef PLAT_NONE_USER_NAME
bool plat_user_name(char *buf, size_t size) { (void)buf, (void)size; return false; }
#endif

/* Nothing to say on the way out (DOS has its farewell screen). */
#ifdef PLAT_NONE_GOODBYE
void plat_goodbye(const char *thanks, const char *credits) { (void)thanks, (void)credits; }
#endif
