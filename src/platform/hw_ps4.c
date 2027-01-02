/* The PS4's side of hw.h: OpenGL ES 2 calls, on the PS4GL_GNM driver (src/third_party/ps4gl). Once
   started the driver owns the screen until the program ends, so from then on every picture goes through
   here, with the hardware renderer on or off (plat_ps4.c calls ps4_present). The chip is given 32-bit
   textures. With the hardware renderer never turned on, none of this runs. */

#include "hw.h"

#include <ps4gl.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The shaders (ps4_shaders/: GLSL, compiled ahead by tools/ps4_shaders.py). */
#include "ps4_shaders/ps4_shaders.h"

#define VIDEO_POOL ((size_t)512 << 20) /* the textures, and room for two 4K screens' buffers and more */

const int hwb_max_tex = 1024;

struct hw_tex {
    GLuint id;
};

static int screen_w = 1920, screen_h = 1080;
static bool begun; /* a 3D view has been drawn into this frame */
static GLuint scene_prog, picture_prog, scene_vbo, picture_vbo;
static GLint scene_pos, scene_uv, scene_color, scene_proj, pic_pos, pic_uv;
static GLuint picture_tex[2]; /* one is written while the chip reads the other */
static int picture_w, picture_h, picture_turn;
static uint32_t *staging;

static GLuint program(const uint8_t *vs, size_t vs_size, const uint8_t *fs, size_t fs_size)
{
    GLuint v = glCreateShader(GL_VERTEX_SHADER), f = glCreateShader(GL_FRAGMENT_SHADER), p = glCreateProgram();
    glShaderBinary(1, &v, 0, vs, (GLsizei)vs_size);
    glShaderBinary(1, &f, 0, fs, (GLsizei)fs_size);
    glAttachShader(p, v);
    glAttachShader(p, f);
    glLinkProgram(p);
    GLint linked = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &linked);
    return linked ? p : 0;
}

bool ps4_gpu_start(int w, int h)
{
    static bool tried, ok;
    if (tried)
        return ok;
    tried = true;
    screen_w = w;
    screen_h = h;
    ps4glSetOutputSize(w, h);
    ok = ps4glInit(VIDEO_POOL) != 0;
    if (ok && !hwb_init()) { /* no shaders, no picture: the screen goes back to the caller */
        ps4glReleaseOutput();
        ok = false;
    }
    return ok;
}

bool ps4_gpu_resize(int w, int h)
{
    if (!ps4glSetOutputSize(w, h))
        return false;
    screen_w = w;
    screen_h = h;
    return true;
}

/* Set up once, the first time it is wanted, and kept. */
bool hwb_init(void)
{
    static bool ready;
    if (ready)
        return true;
    scene_prog = program(ps4_scene_vert_sb, sizeof ps4_scene_vert_sb, ps4_scene_frag_sb, sizeof ps4_scene_frag_sb);
    picture_prog = program(ps4_picture_vert_sb, sizeof ps4_picture_vert_sb, ps4_picture_frag_sb,
                           sizeof ps4_picture_frag_sb);
    if (!scene_prog || !picture_prog) {
        fprintf(stderr, "hardware: the shaders were refused (%u %u)\n", (unsigned)scene_prog, (unsigned)picture_prog);
        return false;
    }
    scene_pos = glGetAttribLocation(scene_prog, "inPos");
    scene_uv = glGetAttribLocation(scene_prog, "inUv");
    scene_color = glGetAttribLocation(scene_prog, "inColor");
    scene_proj = glGetUniformLocation(scene_prog, "proj");
    pic_pos = glGetAttribLocation(picture_prog, "inPos");
    pic_uv = glGetAttribLocation(picture_prog, "inUv");
    if (scene_pos < 0 || scene_uv < 0 || scene_color < 0 || scene_proj < 0 || pic_pos < 0 || pic_uv < 0) {
        fprintf(stderr, "hardware: the shaders are not what was expected\n");
        return false;
    }
    glGenBuffers(1, &scene_vbo);
    glGenBuffers(1, &picture_vbo);
    ready = true;
    return true;
}

void hwb_shutdown(void)
{
    begun = false;
}

static void set_filters(GLenum wrap)
{
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, (GLint)wrap);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, (GLint)wrap);
}

/* The colours as the chip reads them: red is the first byte. */
static void colors(const gfx_color pal[256], uint32_t out[256])
{
    for (int i = 0; i < 256; i++)
        out[i] = 0xFF000000u | (uint32_t)pal[i].b << 16 | (uint32_t)pal[i].g << 8 | pal[i].r;
}

hw_tex_t *hwb_tex_new(const uint8_t *pixels, int w, int h, const gfx_color pal[256], bool repeat)
{
    hw_tex_t *t = malloc(sizeof *t);
    uint32_t *texels = t ? malloc((size_t)w * (size_t)h * 4) : NULL;
    if (!texels) {
        free(t);
        return NULL;
    }
    uint32_t rgba[256];
    colors(pal, rgba);
    rgba[0xFF] = 0; /* see-through */
    for (int i = 0; i < w * h; i++)
        texels[i] = rgba[pixels[i]];
    while (glGetError() != GL_NO_ERROR) /* (only this texture's own are of interest below) */
        ;
    glGenTextures(1, &t->id);
    glBindTexture(GL_TEXTURE_2D, t->id);
    set_filters(repeat ? GL_REPEAT : GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, texels);
    free(texels);
    if (glGetError() != GL_NO_ERROR) {
        glDeleteTextures(1, &t->id);
        free(t);
        return NULL;
    }
    return t;
}

void hwb_tex_free(hw_tex_t *t)
{
    glDeleteTextures(1, &t->id); /* (the driver keeps the memory until the chip is done with it) */
    free(t);
}

/* The picture fills the screen if it has the screen's shape, else it is 4:3 (the game's 320x200 is a 4:3
   picture) with a bar at each side. */
static void fit(int w, int h, int *x, int *width)
{
    *x = 0;
    *width = screen_w;
    if (w * screen_h != h * screen_w) {
        *width = screen_h * 4 / 3;
        *x = (screen_w - *width) / 2;
    }
}

static void clear_screen(void)
{
    glDisable(GL_SCISSOR_TEST);
    glViewport(0, 0, screen_w, screen_h);
    glDepthMask(GL_TRUE);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClearDepthf(1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
}

void hwb_begin(const hw_frame_t *f)
{
    if (!f->view_index || !begun) /* (a split screen's other views go into the same picture) */
        clear_screen();
    begun = true;
    int x, w;
    fit(f->fb_w, f->fb_h, &x, &w);
    const int left = x + f->view_x * w / f->fb_w, width = f->view_w * w / f->fb_w;
    const int top = f->view_y * screen_h / f->fb_h, lines = f->view_h * screen_h / f->fb_h;
    glViewport(left, screen_h - top - lines, width, lines); /* (GL counts from the bottom) */
    glScissor(left, screen_h - top - lines, width, lines);
    glEnable(GL_SCISSOR_TEST);

    glUseProgram(scene_prog);
    const float proj[4] = { 1.0f / f->tx, 1.0f / f->ty, (f->zfar + f->znear) / (f->zfar - f->znear),
                            -2.0f * f->zfar * f->znear / (f->zfar - f->znear) };
    glUniform4fv(scene_proj, 1, proj);
    glActiveTexture(GL_TEXTURE0);
    glBindBuffer(GL_ARRAY_BUFFER, scene_vbo);
    const GLsizei stride = sizeof(hw_vertex_t);
    glVertexAttribPointer((GLuint)scene_uv, 2, GL_FLOAT, GL_FALSE, stride, (const void *)offsetof(hw_vertex_t, u));
    glVertexAttribPointer((GLuint)scene_color, 4, GL_UNSIGNED_BYTE, GL_TRUE, stride,
                          (const void *)offsetof(hw_vertex_t, color));
    glVertexAttribPointer((GLuint)scene_pos, 3, GL_FLOAT, GL_FALSE, stride, (const void *)offsetof(hw_vertex_t, x));
    glEnableVertexAttribArray((GLuint)scene_uv);
    glEnableVertexAttribArray((GLuint)scene_color);
    glEnableVertexAttribArray((GLuint)scene_pos);
    glDisable(GL_CULL_FACE);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
}

static bool smooth; /* textures: smoothed, not as they are (the menu's Textures) */

void plat_gpu_smooth(bool on) { smooth = on; }

void hwb_draw(const hw_tex_t *t, const hw_vertex_t *v, int count, bool blend)
{
    if (!begun || count <= 0)
        return;
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)((size_t)count * sizeof *v), v, GL_STREAM_DRAW);
    glBindTexture(GL_TEXTURE_2D, t->id);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, smooth ? GL_LINEAR : GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, smooth ? GL_LINEAR : GL_NEAREST);
    if (blend)
        glEnable(GL_BLEND);
    else
        glDisable(GL_BLEND);
    glDepthMask(blend ? GL_FALSE : GL_TRUE);
    glDrawArrays(GL_TRIANGLES, 0, count);
}

void hwb_end(void)
{
}

#ifdef FJ_TEST_DIR
bool hwb_shot(const char *path)
{
    (void)path;
    return false;
}
#endif

/* --- the rest of the picture ------------------------------------------------------------------------- */

static bool ensure_picture(int w, int h)
{
    if (w == picture_w && h == picture_h)
        return true;
    free(staging);
    staging = malloc((size_t)w * (size_t)h * 4);
    picture_w = picture_h = 0;
    if (!staging)
        return false;
    for (int i = 0; i < 2; i++) {
        if (!picture_tex[i])
            glGenTextures(1, &picture_tex[i]);
        glBindTexture(GL_TEXTURE_2D, picture_tex[i]);
        set_filters(GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    }
    picture_w = w;
    picture_h = h;
    return true;
}

/* The picture, over the 3D view (or views) if this frame has one, and the frame shown. In the top view_rows rows the
   key colour is see-through (every other such pixel black where dim says: a menu box over the view). */
void ps4_present(const uint8_t *framebuffer, int w, int h, const gfx_color pal[256], int view_rows,
                 const uint8_t *dim, uint8_t key)
{
    if (!hwb_init())
        return;
    if (!begun) {
        clear_screen();
        view_rows = 0;
    }
    begun = false;
    if (ensure_picture(w, h)) {
        uint32_t solid[256], holed[256];
        colors(pal, solid);
        memcpy(holed, solid, sizeof holed);
        holed[key] = 0;
        for (int y = 0; y < h; y++) {
            const uint8_t *in = framebuffer + (size_t)y * (size_t)w;
            const uint32_t *c = y < view_rows ? holed : solid;
            uint32_t *out = staging + (size_t)y * (size_t)w;
            for (int x = 0; x < w; x++)
                out[x] = c[in[x]];
            if (dim && y < view_rows)
                for (int x = 0; x < w; x++)
                    if (dim[(size_t)y * (size_t)w + x] && in[x] == key && (x ^ y) & 1)
                        out[x] = 0xFF000000u;
        }
        picture_turn ^= 1;
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, picture_tex[picture_turn]);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, staging);

        int x, width;
        fit(w, h, &x, &width);
        glDisable(GL_SCISSOR_TEST);
        glViewport(x, 0, width, screen_h);
        glDisable(GL_DEPTH_TEST);
        glDepthMask(GL_FALSE);
        glEnable(GL_BLEND); /* (the holes are clear) */
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glUseProgram(picture_prog);
        static const float quad[6][4] = { /* x, y, u, v: the picture's first row at the top */
                                          { -1, 1, 0, 0 }, { 1, 1, 1, 0 },  { 1, -1, 1, 1 },
                                          { -1, 1, 0, 0 }, { 1, -1, 1, 1 }, { -1, -1, 0, 1 } };
        glBindBuffer(GL_ARRAY_BUFFER, picture_vbo);
        glBufferData(GL_ARRAY_BUFFER, sizeof quad, quad, GL_STREAM_DRAW);
        for (int i = 0; i < 16; i++)
            glDisableVertexAttribArray((GLuint)i);
        glVertexAttribPointer((GLuint)pic_pos, 2, GL_FLOAT, GL_FALSE, sizeof quad[0], (const void *)0);
        glVertexAttribPointer((GLuint)pic_uv, 2, GL_FLOAT, GL_FALSE, sizeof quad[0], (const void *)(2 * sizeof(float)));
        glEnableVertexAttribArray((GLuint)pic_pos);
        glEnableVertexAttribArray((GLuint)pic_uv);
        glDrawArrays(GL_TRIANGLES, 0, 6);
    }
    ps4glSwapBuffers();
}
