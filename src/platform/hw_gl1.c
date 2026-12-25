/*
 * Old Windows' side of hw.h: OpenGL 1.1, nothing from later versions and no extensions, so that the
 * cards of the late 1990s on can draw the 3D view. While it is on there is no SDL renderer on the
 * window (plat_sdl3.c): the rest of the picture is drawn here too.
 *
 * Textures are 256x256 at most and uploaded as RGBA: paletted textures are an extension, and that is
 * the biggest a 3dfx card takes.
 */

#include "hw.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_opengl.h>
#include <stdio.h>
#include <string.h>

#define TO_EDGE 0x812F /* GL_CLAMP_TO_EDGE: OpenGL 1.2's, asked for only where there is it */
#define TILE 256       /* the picture goes up in squares of this */

const int hwb_max_tex = 256;

struct hw_tex {
    GLuint id;
};

static SDL_Window *window;
static SDL_GLContext context;
static bool smooth;             /* textures: smoothed, not as they are (the menu's Textures) */
static bool vsync_on = true;
static GLint clamp_mode;
static GLuint picture_tex;
static float proj_tx, proj_ty;
static int view_left, view_bottom, view_width, view_height; /* the 3D view in the window, for hwb_shot */

void plat_gpu_smooth(bool on) { smooth = on; }

void gl1_window(SDL_Window *w) { window = w; }

void gl1_vsync(bool on)
{
    vsync_on = on;
    if (context)
        SDL_GL_SetSwapInterval(on ? 1 : 0);
}

static GLuint new_texture(void)
{
    GLuint id = 0;
    glGenTextures(1, &id);
    glBindTexture(GL_TEXTURE_2D, id);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    return id;
}

bool hwb_init(void)
{
    if (!window)
        return false;
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 16);
    context = SDL_GL_CreateContext(window);
    if (!context) {
        SDL_Log("No OpenGL: %s", SDL_GetError());
        return false;
    }
    const char *name = (const char *)glGetString(GL_RENDERER);
    const char *version = (const char *)glGetString(GL_VERSION);
    SDL_Log("OpenGL %s on %s", version ? version : "?", name ? name : "?");
    /* Windows' own, with no driver for the card: it draws with the processor, far slower than the game. */
    if (name && strstr(name, "GDI Generic") && !SDL_getenv("FJ_GL_ANY")) {
        SDL_GL_DestroyContext(context);
        context = NULL;
        return false;
    }
    clamp_mode = version && (version[0] > '1' || (version[0] == '1' && version[2] >= '2')) ? TO_EDGE : GL_CLAMP;
    SDL_GL_SetSwapInterval(vsync_on ? 1 : 0);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    picture_tex = new_texture();
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, TILE, TILE, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, clamp_mode);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, clamp_mode);
    return true;
}

void hwb_shutdown(void)
{
    if (!context)
        return;
    glDeleteTextures(1, &picture_tex);
    SDL_GL_DestroyContext(context);
    context = NULL;
}

hw_tex_t *hwb_tex_new(const uint8_t *pixels, int w, int h, const gfx_color pal[256], bool repeat)
{
    hw_tex_t *t = SDL_malloc(sizeof *t);
    uint8_t *rgba = t ? SDL_malloc((size_t)w * (size_t)h * 4) : NULL;
    if (!rgba) {
        SDL_free(t);
        return NULL;
    }
    for (int i = 0; i < w * h; i++) {
        const uint8_t c = pixels[i];
        uint8_t *p = rgba + i * 4;
        p[0] = pal[c].r, p[1] = pal[c].g, p[2] = pal[c].b;
        p[3] = c == 0xFF ? 0 : 255;
        if (c == 0xFF) /* smoothing reaches into the holes: black there, not the palette's colour */
            p[0] = p[1] = p[2] = 0;
    }
    t->id = new_texture();
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, repeat ? GL_REPEAT : clamp_mode);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, repeat ? GL_REPEAT : clamp_mode);
    SDL_free(rgba);
    if (glGetError() == GL_OUT_OF_MEMORY) {
        hwb_tex_free(t);
        return NULL;
    }
    return t;
}

void hwb_tex_free(hw_tex_t *t)
{
    glDeleteTextures(1, &t->id);
    SDL_free(t);
}

/* Where the fb_w x fb_h picture goes in the window: 4:3 for tall pixels, by whole steps across if it
   fits, shrunk if not. As plat_sdl3.c places it. */
static void picture_rect(int w, int h, int *left, int *top, int *dw, int *dh, int *out_h)
{
    int ow = w, oh = h;
    SDL_GetWindowSizeInPixels(window, &ow, &oh);
    const int disp_h = w * 5 == h * 8 ? w * 3 / 4 : h;
    if (ow < w || oh < disp_h) {
        const float k = SDL_min((float)ow / (float)w, (float)oh / (float)disp_h);
        *dw = (int)((float)w * k);
        *dh = (int)((float)disp_h * k);
    } else {
        const int k = SDL_min(ow / w, oh / disp_h);
        *dw = w * k;
        *dh = disp_h * k;
    }
    *left = (ow - *dw) / 2;
    *top = (oh - *dh) / 2;
    *out_h = oh;
}

void hwb_begin(const hw_frame_t *f)
{
    int left, top, dw, dh, oh;
    picture_rect(f->fb_w, f->fb_h, &left, &top, &dw, &dh, &oh);
    const int vh = f->view_h * dh / f->fb_h;

    glDisable(GL_SCISSOR_TEST);
    glClearColor(0, 0, 0, 1);
    glDepthMask(GL_TRUE);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glViewport(left, oh - top - vh, dw, vh);
    view_left = left, view_bottom = oh - top - vh, view_width = dw, view_height = vh;

    proj_tx = f->tx, proj_ty = f->ty;
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glFrustum(-proj_tx * f->znear, proj_tx * f->znear, -proj_ty * f->znear, proj_ty * f->znear, f->znear, f->zfar);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glScalef(1.0f, 1.0f, -1.0f); /* ahead is +z here */

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_ALPHA_TEST);
    glAlphaFunc(GL_GREATER, 0.0f);
    glShadeModel(GL_SMOOTH);
    glEnable(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glHint(GL_PERSPECTIVE_CORRECTION_HINT, GL_NICEST);
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
}

void hwb_draw(const hw_tex_t *t, const hw_vertex_t *v, int count, bool blend)
{
    glBindTexture(GL_TEXTURE_2D, t->id);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, smooth ? GL_LINEAR : GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, smooth ? GL_LINEAR : GL_NEAREST);
    if (blend) {
        glEnable(GL_BLEND);
        glDepthMask(GL_FALSE);
    } else {
        glDisable(GL_BLEND);
        glDepthMask(GL_TRUE);
    }
    glTexCoordPointer(2, GL_FLOAT, sizeof *v, &v->u);
    glColorPointer(4, GL_UNSIGNED_BYTE, sizeof *v, &v->color);
    glVertexPointer(3, GL_FLOAT, sizeof *v, &v->x);
    glDrawArrays(GL_TRIANGLES, 0, count);
}

void hwb_end(void)
{
    glDisableClientState(GL_VERTEX_ARRAY);
    glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    glDisableClientState(GL_COLOR_ARRAY);
}

/* The 3D view just drawn, as a PPM (the level test's comparison with the software renderer). */
bool hwb_shot(const char *path)
{
    uint8_t *rgb = view_width > 0 ? SDL_malloc((size_t)view_width * (size_t)view_height * 3) : NULL;
    FILE *f = rgb ? fopen(path, "wb") : NULL;
    if (f) {
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadBuffer(GL_BACK);
        glReadPixels(view_left, view_bottom, view_width, view_height, GL_RGB, GL_UNSIGNED_BYTE, rgb);
        fprintf(f, "P6 %d %d 255\n", view_width, view_height);
        for (int y = view_height - 1; y >= 0; y--) /* the card's rows go up */
            fwrite(rgb + (size_t)y * (size_t)view_width * 3, 3, (size_t)view_width, f);
        fclose(f);
    }
    SDL_free(rgb);
    return f != NULL;
}

void gl1_present(const uint8_t *framebuffer, int w, int h, const uint32_t lut[256], int view_rows,
                 const uint8_t *dim, uint8_t key)
{
    static uint32_t tile[TILE * TILE];
    uint32_t rgba[256];
    for (int i = 0; i < 256; i++) /* the lut is ARGB; the texture takes red first */
        rgba[i] = 0xFF000000u | (lut[i] & 0x00FF00u) | (lut[i] >> 16 & 0xFFu) | (lut[i] & 0xFFu) << 16;

    int left, top, dw, dh, oh;
    picture_rect(w, h, &left, &top, &dw, &dh, &oh);
    int ow = 0, unused = 0;
    SDL_GetWindowSizeInPixels(window, &ow, &unused);
    if (view_rows <= 0) { /* no 3D view under the picture: nothing of the last frame must stay */
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT);
    }
    glViewport(0, 0, ow, oh);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0, ow, oh, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_ALPHA_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    glBindTexture(GL_TEXTURE_2D, picture_tex);

    for (int ty = 0; ty < h; ty += TILE)
        for (int tx = 0; tx < w; tx += TILE) {
            const int tw = SDL_min(TILE, w - tx), th = SDL_min(TILE, h - ty);
            for (int y = 0; y < th; y++) {
                const int row = (ty + y) * w + tx;
                uint32_t *out = tile + y * TILE;
                for (int x = 0; x < tw; x++) {
                    const uint8_t c = framebuffer[row + x];
                    /* Over the 3D view the key colour is see-through, or half black in a dimmed box. */
                    if (c == key && ty + y < view_rows)
                        out[x] = dim && dim[row + x] ? 0xB2000000u : 0;
                    else
                        out[x] = rgba[c];
                }
            }
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, TILE, th, GL_RGBA, GL_UNSIGNED_BYTE, tile);
            const float x0 = (float)(left + tx * dw / w), x1 = (float)(left + (tx + tw) * dw / w);
            const float y0 = (float)(top + ty * dh / h), y1 = (float)(top + (ty + th) * dh / h);
            const float u = (float)tw / TILE, v = (float)th / TILE;
            glBegin(GL_QUADS);
            glTexCoord2f(0, 0), glVertex2f(x0, y0);
            glTexCoord2f(u, 0), glVertex2f(x1, y0);
            glTexCoord2f(u, v), glVertex2f(x1, y1);
            glTexCoord2f(0, v), glVertex2f(x0, y1);
            glEnd();
        }
    SDL_GL_SwapWindow(window);
}
