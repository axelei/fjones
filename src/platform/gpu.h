#ifndef FJ_GPU_H
#define FJ_GPU_H

/*
 * The hardware renderer for the SDL3 builds: an SDL_GPU device (Vulkan on
 * Windows and Linux, Metal on macOS) draws the 3D view into a texture, and
 * the software side (HUD, menus, fonts, the automap) is laid over it by
 * the ordinary SDL renderer, which runs on the same device. Everything in
 * the game but the 3D view stays as it is.
 */

#include <stdbool.h>
#include <SDL3/SDL.h>

/* Makes the device and a renderer for the window on it. False (with nothing
   made) if the machine can't: the caller then uses the ordinary renderer. */
bool gpu_init(SDL_Window *window, SDL_Renderer **renderer);
void gpu_shutdown(void);
bool gpu_active(void);
/* The 3D view, drawn at gpu_scene_scale() times the view's size; NULL until
   the first frame. */
SDL_Texture *gpu_scene_texture(void);
/* Saves the last 3D view as a BMP (the -gpushot option). */
bool gpu_save_scene(const char *path);
/* Makes the renderer's hooks point here (after gpu_init). */
void gpu_start_hooks(void);
/* Textures smoothed (bilinear) rather than crisp texels. */
void gpu_set_filter(bool smooth);
/* The textures' smaller sizes used at a distance. */
void gpu_set_mips(bool on);

#endif
