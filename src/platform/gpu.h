#ifndef FJ_GPU_H
#define FJ_GPU_H

/*
 * The hardware renderer for the SDL3 builds: an SDL_GPU device (Vulkan or
 * Direct3D 12 on Windows, Vulkan on Linux, Metal on macOS) draws the 3D view into a texture, and
 * the software side (HUD, menus, fonts, the automap) is laid over it by
 * the ordinary SDL renderer, which runs on the same device. Everything in
 * the game but the 3D view stays as it is.
 */

#include <stdbool.h>
#include <SDL3/SDL.h>

/* Which graphics API the next gpu_init uses: "vulkan", "direct3d12" or "metal"; "" (the first
   of those the machine has, in that order) or one it hasn't, and the best is used. */
void gpu_set_api(const char *name);
/* The one the device in use runs on; "" without one. */
const char *gpu_api(void);
/* The APIs this machine can use (and this build has shaders for): fills names, returns how many. */
int gpu_apis(const char **names, int max);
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
/* How textures are sampled (0 crisp, 1 balanced, 2 smooth), mipmaps, the screen effects (ambient
   occlusion, glow, vignette) and anti-aliasing. */
void gpu_set_options(int texmode, bool mips, bool effects, bool antialias);
/* The picture smeared along a quick turn of the view. */
void gpu_set_motion_blur(bool on);

#endif
