#ifndef FJ_HW_H
#define FJ_HW_H

/*
 * The hardware renderer of the consoles (PSP, 3DS, Vita, Switch) and of DOS with a
 * Voodoo card. hw_scene.c makes the triangles of the 3D view; a small backend
 * for each machine (hw_psp.c, hw_3ds.c, hw_vita.c, hw_voodoo.c) draws them. It is plainer than the desktop's (gpu.c):
 * walls, floors, sky, sprites, decals, marks and weather, lit by vertex.
 * There are no moving lights, mipmaps or screen effects.
 */

#include <stdbool.h>
#include <stdint.h>

#include "gfx.h"

/* In view space: x to the right, y up, z ahead. Colours are R, G, B, A from
   the lowest byte, and multiply the texture. u and v are in textures: 1 is
   once across. */
typedef struct {
    float u, v;
    uint32_t color;
    float x, y, z;
} hw_vertex_t;

/* The frame: the 3D view is the top view_h rows of a fb_w x fb_h picture.
   What is seen lies within |x| <= z * tx and |y| <= z * ty. */
typedef struct {
    int fb_w, fb_h, view_h;
    float tx, ty, znear, zfar;
    /* Stereoscopic 3D (the 3DS only): 0 for one picture. Else the left eye sees
       the view from `eye` to the left of this one and the right eye from `eye`
       to the right (world units), both turned so that what is `converge` away
       is at the same place in each. What the backend gets is cut to fit both. */
    float eye, converge;
    /* How far the view turned since the last frame (radians): what the motion blur smears along. */
    float dyaw, dpitch;
    /* The view's place in the picture: at 0, 0 and fb_w wide, except in a split screen, where
       view_index counts the frame's views from 0. */
    int view_x, view_y, view_w, view_index;
} hw_frame_t;

typedef struct hw_tex hw_tex_t; /* each backend's own */

/* --- what each backend provides ------------------------------------------------------ */

#ifdef __vita__
/* One colour a polygon, not one a corner: hw_scene.c cuts them finer. */
extern const bool hwb_flat_light;
#else
#define hwb_flat_light false
#endif

extern const int hwb_max_tex; /* the widest or tallest texture it takes */
bool hwb_init(void);
void hwb_shutdown(void);
/* A texture of w x h palette indices, row by row, both powers of two, at
   least 8; index 0xFF is see-through. NULL if there is no memory for it. */
hw_tex_t *hwb_tex_new(const uint8_t *pixels, int w, int h, const gfx_color pal[256], bool repeat);
void hwb_tex_free(hw_tex_t *tex);
#ifdef FJ_PLATFORM_DOS
/* The card's memory was needed for another: it has to be made again. */
bool hwb_tex_lost(const hw_tex_t *tex);
#else
#define hwb_tex_lost(tex) false
#endif
void hwb_begin(const hw_frame_t *frame);
/* count / 3 triangles. Blended ones don't hide what is behind them. */
void hwb_draw(const hw_tex_t *tex, const hw_vertex_t *verts, int count, bool blend);
void hwb_end(void);
#if defined(FJ_TEST_DIR) || defined(FJ_WINXP)
/* The 3D view just drawn, as a PPM (tools/test_hardware.py). */
bool hwb_shot(const char *path);
#endif

/* The 3DS's depth slider, 0 to 1 (0 where there is none). */
#ifdef __3DS__
float hwb_stereo_depth(void);
void hwb_stereo_enable(bool on); /* the option: off, one picture whatever the slider says */
#else
#define hwb_stereo_depth() 0.0f
#define hwb_stereo_enable(on) ((void)(on))
#endif

/* --- the shared side ----------------------------------------------------------------- */

/* While it is on: HW_PIXELS bytes a texture is made in, then HW_SPARE more
   for what it is made from. One buffer for all of them: on DOS a freed block
   is of little use to a request of another size. Together they are just under
   a power of two, which is what its malloc hands out. */
#define HW_PIXELS (256 * 256)
#define HW_SPARE  (256 * 256 - 64)
uint8_t *hw_scratch(void);

/* Starts it: makes the renderer's hooks point here. False if the backend can't. */
bool hw_start(void);
/* Whether the depth slider is followed (the option); off: one picture. */
void hw_set_stereo(bool on);
void hw_stop(void);
bool hw_on(void);
/* Makes every texture again, when the next frame needs it (the backend's options changed). */
void hw_refresh(void);

#ifdef __3DS__
/* Ends the frame hwb_begin started (or makes one): the picture, with the
   palette in lut (ARGB), over the 3D view, and shown on the top screen. As
   psp_present below, but with its own waiting for the screen. */
void n3ds_present(const uint8_t *framebuffer, int w, int h, const uint32_t lut[256], int view_rows,
                  const uint8_t *dim, uint8_t key);
#endif

#ifdef __vita__
/* As n3ds_present, on the Vita's screen. */
void vita_present(const uint8_t *framebuffer, int w, int h, const uint32_t lut[256], int view_rows,
                  const uint8_t *dim, uint8_t key, bool vsync);
#endif

#ifdef __SWITCH__
/* The options (hw_switch.c): how textures are sampled (0 crisp, 1 balanced, 2 smooth) and whether they have
   mipmaps. True if the textures have to be made again (hw_refresh). */
bool hwb_set_options(int texmode, bool mips, bool effects, bool antialias);
void hwb_set_motion(bool on);
/* As n3ds_present, on the Switch's screen (deko3d, hw_switch.c): the picture's palette is pal. */
/* The screen's size (1280x720, or 1920x1080): read when the renderer starts. */
void switch_set_output(int w, int h);
void switch_present(const uint8_t *framebuffer, int w, int h, const gfx_color pal[256], int view_rows,
                    const uint8_t *dim, uint8_t key, bool vsync);
#endif

#ifdef FJ_WINXP
/* Old Windows' OpenGL 1.1 renderer (hw_gl1.c): the window it draws in, before hw_start; then, as
   psp_present, the whole picture: the palette in lut (ARGB), over the 3D view. */
struct SDL_Window;
void gl1_window(struct SDL_Window *window);
void gl1_vsync(bool on);
void gl1_present(const uint8_t *framebuffer, int w, int h, const uint32_t lut[256], int view_rows,
                 const uint8_t *dim, uint8_t key);
#endif

#ifdef GEKKO
/* As n3ds_present, on the Wii's or GameCube's screen (hw_ogc.c): the picture's palette is pal, and both go
   to the frame buffer xfb. ogc_back_buffer (plat_ogc.c) is one that is not on the screen. */
void ogc_present(const uint8_t *framebuffer, int w, int h, const gfx_color pal[256], int view_rows,
                 const uint8_t *dim, uint8_t key, void *xfb);
void *ogc_back_buffer(void);
/* The television's mode changed (plat_ogc.c): the renderer's copy to it follows. */
void ogc_video_changed(void *mode);
#endif

#ifdef __PS2__
/* The PlayStation 2's screen (hw_ps2.c), with or without the hardware renderer. */
void ps2_screen_init(void);
void ps2_tv_mode(int mode);
/* As n3ds_present, on the television. */
void ps2_present(const uint8_t *framebuffer, int w, int h, const uint32_t lut[256], int view_rows,
                 const uint8_t *dim, uint8_t key, bool vsync);
#endif

#ifdef FJ_PLATFORM_PS3
/* As n3ds_present, on the PS3's screen (hw_ps3.c): the picture's palette is pal. */
void ps3_present(const uint8_t *framebuffer, int w, int h, const gfx_color pal[256], int view_rows,
                 const uint8_t *dim, uint8_t key);
#endif

#ifdef FJ_PLATFORM_PS4
/* The driver, started on a screen of this size (once: it keeps the screen); and the screen's size changed
   between frames (false: refused). */
bool ps4_gpu_start(int w, int h);
bool ps4_gpu_resize(int w, int h);
/* As ps3_present, on the PS4's screen (hw_ps4.c). */
void ps4_present(const uint8_t *framebuffer, int w, int h, const gfx_color pal[256], int view_rows,
                 const uint8_t *dim, uint8_t key);
#endif

#ifdef FJ_PLATFORM_DC
/* As n3ds_present, on the Dreamcast's screen (hw_dc.c): the picture's palette is pal. dc_screen_lost
   (plat_dc.c): the chip's mode has to be set again for the processor's own picture. */
void dc_present(const uint8_t *framebuffer, int w, int h, const gfx_color pal[256], int view_rows,
                const uint8_t *dim, uint8_t key);
void dc_screen_lost(void);
/* Sets the television's mode, 640x480 or 320x240, in the standard chosen (plat_set_tv_mode). */
void dc_video(bool small);
#endif

#ifdef __PSP__
/* The PSP's screen is drawn here too, hardware renderer or not (hw_psp.c). */
void psp_screen_init(void);
void psp_screen_close(void);
/* The picture, with the palette in lut (red in the lowest byte), over what
   is in the page: in its top view_rows rows the key colour is see-through
   (and darkened where dim says), for the 3D view behind it. Then it is shown:
   with vsync at the next screen refresh, waiting for it; without, at once. */
void psp_present(const uint8_t *framebuffer, int w, int h, const uint32_t lut[256], int view_rows,
                 const uint8_t *dim, uint8_t key, bool vsync);
#endif

#endif
