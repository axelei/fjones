/* The PS Vita's side of hw.h, with vita2d. While it is on, everything on the
   screen is drawn here (plat_sdl3.c has no renderer then: there is only one
   graphics context). vita2d's ready-made shaders are used, so there is no
   shader compiler to install on the machine, which has two costs: a polygon
   has one shade, not one a corner, and see-through texels still count for the
   depth test, so textures with holes and blended things are drawn last, far to
   near, without writing depth. */

#include "hw.h"

#include <math.h>
#include <psp2/display.h>
#include <psp2/gxm.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vita2d.h>

#define SCREEN_VW   960
#define SCREEN_VH   544
#define POOL_BYTES  (6 * 1024 * 1024) /* a frame's vertices */
#define MAX_LATER   4096              /* triangles with holes a frame */

/* vita2d's own matrix for its textured shader: borrowed for the 3D view. */
extern float _vita2d_ortho_matrix[16];

const int hwb_max_tex = 512;
const bool hwb_flat_light = true;

struct hw_tex {
    vita2d_texture *tex;
    bool holes;
};

typedef struct {
    const hw_tex_t *tex;
    uint32_t color;
    float depth;
    vita2d_texture_vertex v[3];
} later_t;

static vita2d_texture *picture, *solid_palette_owner;
static int picture_w, picture_h;
static later_t *later;
static int nlater;
static bool in_frame, has_view;
static float screen_matrix[16];

bool hwb_init(void)
{
    if (vita2d_init_advanced(POOL_BYTES) < 0)
        return false;
    later = malloc(MAX_LATER * sizeof *later);
    if (!later) {
        vita2d_fini();
        return false;
    }
    picture = solid_palette_owner = NULL;
    picture_w = picture_h = 0;
    in_frame = has_view = false;
    return true;
}

void hwb_shutdown(void)
{
    if (in_frame) {
        vita2d_end_drawing();
        in_frame = false;
    }
    vita2d_wait_rendering_done();
    if (picture)
        vita2d_free_texture(picture);
    if (solid_palette_owner)
        vita2d_free_texture(solid_palette_owner);
    picture = solid_palette_owner = NULL;
    vita2d_fini();
    free(later);
    later = NULL;
}

/* Where a texel is in a swizzled texture: the bits of x and y interleaved, y's
   first, and what is left of the longer side above them. */
static unsigned texel(unsigned x, unsigned y, unsigned w, unsigned h)
{
    unsigned small = w < h ? w : h, out = 0, shift = 0;
    for (unsigned bit = 1; bit < small; bit <<= 1, shift++) {
        if (y & bit)
            out |= 1u << (2 * shift);
        if (x & bit)
            out |= 1u << (2 * shift + 1);
    }
    unsigned rest = w > h ? x >> shift : y >> shift;
    return out | rest << (2 * shift);
}

hw_tex_t *hwb_tex_new(const uint8_t *pixels, int w, int h, const gfx_color pal[256], bool repeat)
{
    hw_tex_t *t = calloc(1, sizeof *t);
    if (t)
        t->tex = vita2d_create_empty_texture_format((unsigned)w, (unsigned)h, SCE_GXM_TEXTURE_FORMAT_P8_ABGR);
    if (!t || !t->tex) {
        free(t);
        return NULL;
    }
    uint8_t *data = vita2d_texture_get_datap(t->tex);
    uint32_t *palette = vita2d_texture_get_palette(t->tex);
    for (int i = 0; i < 256; i++) /* red in the lowest byte */
        palette[i] = 0xFF000000u | (uint32_t)pal[i].b << 16 | (uint32_t)pal[i].g << 8 | pal[i].r;
    palette[0xFF] = 0;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            uint8_t p = pixels[y * w + x];
            t->holes |= p == 0xFF;
            data[texel((unsigned)x, (unsigned)y, (unsigned)w, (unsigned)h)] = p;
        }
    /* vita2d's textures are linear, which can't repeat: swizzled instead. */
    SceGxmTexture *g = &t->tex->gxm_tex;
    sceGxmTextureInitSwizzled(g, data, SCE_GXM_TEXTURE_FORMAT_P8_ABGR, (unsigned)w, (unsigned)h, 0);
    sceGxmTextureSetPalette(g, palette);
    sceGxmTextureSetMinFilter(g, SCE_GXM_TEXTURE_FILTER_POINT);
    sceGxmTextureSetMagFilter(g, SCE_GXM_TEXTURE_FILTER_POINT);
    SceGxmTextureAddrMode wrap = repeat ? SCE_GXM_TEXTURE_ADDR_REPEAT : SCE_GXM_TEXTURE_ADDR_CLAMP;
    sceGxmTextureSetUAddrMode(g, wrap);
    sceGxmTextureSetVAddrMode(g, wrap);
    return t;
}

void hwb_tex_free(hw_tex_t *t)
{
    vita2d_wait_rendering_done();
    vita2d_free_texture(t->tex);
    free(t);
}

static void viewport(int left, int top, int w, int h)
{
    sceGxmSetViewport(vita2d_get_context(), (float)left + (float)w / 2, (float)w / 2, (float)top + (float)h / 2,
                      -(float)h / 2, 0.5f, 0.5f);
}

static void depth(SceGxmDepthFunc func, bool write)
{
    SceGxmContext *ctx = vita2d_get_context();
    sceGxmSetFrontDepthFunc(ctx, func);
    sceGxmSetFrontDepthWriteEnable(ctx, write ? SCE_GXM_DEPTH_WRITE_ENABLED : SCE_GXM_DEPTH_WRITE_DISABLED);
}

static void begin_frame(void)
{
    if (in_frame)
        return;
    vita2d_wait_rendering_done(); /* the textures and the pool are free again */
    vita2d_pool_reset();
    vita2d_start_drawing();
    depth(SCE_GXM_DEPTH_FUNC_ALWAYS, false);
    vita2d_clear_screen();
    in_frame = true;
    nlater = 0;
}

/* Where the picture goes: as large as fits, 4:3 for tall pixels. */
static void screen_rect(int w, int h, int *left, int *top, int *dw, int *dh)
{
    int shown = w * 5 == h * 8 ? w * 3 / 4 : h;
    *dw = SCREEN_VW;
    *dh = shown * SCREEN_VW / w;
    if (*dh > SCREEN_VH) {
        *dh = SCREEN_VH;
        *dw = w * SCREEN_VH / shown;
    }
    *left = (SCREEN_VW - *dw) / 2;
    *top = (SCREEN_VH - *dh) / 2;
}

#ifdef FJ_TEST_DIR
static int shot_left, shot_top, shot_w, shot_h; /* where the view is on the screen */
#endif

void hwb_begin(const hw_frame_t *f)
{
    begin_frame();
    int left, top, dw, dh;
    screen_rect(f->fb_w, f->fb_h, &left, &top, &dw, &dh);
#ifdef FJ_TEST_DIR
    shot_left = left, shot_top = top, shot_w = dw, shot_h = f->view_h * dh / f->fb_h;
#endif
    viewport(left, top, dw, f->view_h * dh / f->fb_h);

    float n = f->znear, z = f->zfar;
    memcpy(screen_matrix, _vita2d_ortho_matrix, sizeof screen_matrix);
    float *m = _vita2d_ortho_matrix; /* columns; z is ahead, and becomes w */
    memset(m, 0, sizeof screen_matrix);
    m[0] = 1.0f / f->tx;
    m[5] = 1.0f / f->ty;
    m[10] = (z + n) / (z - n);
    m[11] = 1.0f;
    m[14] = -2.0f * z * n / (z - n);
    has_view = true;
}

static void draw_now(const hw_tex_t *t, const vita2d_texture_vertex *v, int count, uint32_t color)
{
    vita2d_texture_vertex *mem = vita2d_pool_memalign((unsigned)count * sizeof *mem, sizeof *mem);
    if (!mem)
        return; /* more than the pool holds: left out */
    memcpy(mem, v, (size_t)count * sizeof *mem);
    vita2d_draw_array_textured(t->tex, SCE_GXM_PRIMITIVE_TRIANGLES, mem, (size_t)count, color);
}

static bool smooth; /* textures: smoothed, not as they are (the menu's Textures) */

void plat_gpu_smooth(bool on) { smooth = on; }

/* Where a triangle drawn last comes in the far to near order: by its middle. A
   see-through surface (water) goes by its farthest corner: only what is wholly
   nearer than a thing may be drawn over it, as no depth is written here. */
static float sort_depth(const hw_tex_t *t, const hw_vertex_t *v)
{
    if (t->holes)
        return v[0].z + v[1].z + v[2].z;
    return 3.0f * fmaxf(v[0].z, fmaxf(v[1].z, v[2].z));
}

void hwb_draw(const hw_tex_t *t, const hw_vertex_t *v, int count, bool blend)
{
    const SceGxmTextureFilter filter = smooth ? SCE_GXM_TEXTURE_FILTER_LINEAR : SCE_GXM_TEXTURE_FILTER_POINT;
    sceGxmTextureSetMinFilter(&t->tex->gxm_tex, filter);
    sceGxmTextureSetMagFilter(&t->tex->gxm_tex, filter);
    enum { RUN = 128 * 3 };
    vita2d_texture_vertex run[RUN];
    int n = 0;
    uint32_t color = 0;
    depth(SCE_GXM_DEPTH_FUNC_LESS_EQUAL, true);
    for (int i = 0; i + 2 < count; i += 3) {
        vita2d_texture_vertex tri[3];
        for (int k = 0; k < 3; k++)
            tri[k] = (vita2d_texture_vertex){ v[i + k].x, v[i + k].y, v[i + k].z, v[i + k].u, v[i + k].v };
        if (t->holes || blend) {
            if (nlater < MAX_LATER)
                later[nlater++] = (later_t){ t, v[i].color, sort_depth(t, v + i),
                                             { tri[0], tri[1], tri[2] } };
            continue;
        }
        if (n && (v[i].color != color || n == RUN)) {
            draw_now(t, run, n, color);
            n = 0;
        }
        color = v[i].color;
        memcpy(run + n, tri, sizeof tri);
        n += 3;
    }
    if (n)
        draw_now(t, run, n, color);
}

static int far_first(const void *a, const void *b)
{
    float x = ((const later_t *)a)->depth, y = ((const later_t *)b)->depth;
    return x < y ? 1 : x > y ? -1 : 0;
}

void hwb_end(void)
{
    qsort(later, (size_t)nlater, sizeof *later, far_first);
    depth(SCE_GXM_DEPTH_FUNC_LESS_EQUAL, false);
    for (int i = 0; i < nlater; i++)
        draw_now(later[i].tex, later[i].v, 3, later[i].color);
    nlater = 0;
    memcpy(_vita2d_ortho_matrix, screen_matrix, sizeof screen_matrix);
    viewport(0, 0, SCREEN_VW, SCREEN_VH);
    /* The frame stays open for the picture over it: vita_present. */
}

#ifdef FJ_TEST_DIR
bool hwb_shot(const char *path)
{
    vita2d_end_drawing();
    vita2d_swap_buffers(); /* shown first: only then is it surely all in memory */
    vita2d_wait_rendering_done();
    in_frame = false; /* the present opens another: a test's screen needn't show the view */
    for (int i = 0; i < 3; i++)
        sceDisplayWaitVblankStart();
    SceDisplayFrameBuf fb = { .size = sizeof fb };
    if (sceDisplayGetFrameBuf(&fb, SCE_DISPLAY_SETBUF_IMMEDIATE) < 0 || !fb.base)
        return false;
    const uint32_t *p = fb.base;
    FILE *f = fopen(path, "wb");
    if (!f)
        return false;
    fprintf(f, "P6 %d %d 255\n", shot_w, shot_h);
    static uint8_t row[SCREEN_VW * 3];
    for (int y = 0; y < shot_h; y++) {
        const uint32_t *in = p + (size_t)(shot_top + y) * fb.pitch + shot_left;
        for (int x = 0; x < shot_w; x++) { /* red in the lowest byte */
            row[x * 3] = in[x] & 0xFF;
            row[x * 3 + 1] = in[x] >> 8 & 0xFF;
            row[x * 3 + 2] = in[x] >> 16 & 0xFF;
        }
        fwrite(row, 3, (size_t)shot_w, f);
    }
    fclose(f);
    return true;
}
#endif

/* Rows y0 to y1 of the picture. */
static void picture_part(const vita2d_texture *tex, int y0, int y1, int left, int top, int dw, int dh)
{
    if (y1 <= y0)
        return;
    float x0 = (float)left, x1 = (float)(left + dw);
    float sy0 = (float)(top + y0 * dh / picture_h), sy1 = (float)(top + y1 * dh / picture_h);
    float v0 = (float)y0 / (float)picture_h, v1 = (float)y1 / (float)picture_h;
    vita2d_texture_vertex *q = vita2d_pool_memalign(6 * sizeof *q, sizeof *q);
    if (!q)
        return;
    q[0] = (vita2d_texture_vertex){ x0, sy0, 0.5f, 0, v0 };
    q[1] = (vita2d_texture_vertex){ x1, sy0, 0.5f, 1, v0 };
    q[2] = (vita2d_texture_vertex){ x1, sy1, 0.5f, 1, v1 };
    q[3] = q[0];
    q[4] = q[2];
    q[5] = (vita2d_texture_vertex){ x0, sy1, 0.5f, 0, v1 };
    vita2d_draw_array_textured(tex, SCE_GXM_PRIMITIVE_TRIANGLES, q, 6, 0xFFFFFFFFu);
}

void vita_present(const uint8_t *framebuffer, int w, int h, const uint32_t lut[256], int view_rows,
                  const uint8_t *dim, uint8_t key, bool vsync)
{
    begin_frame();
    if (!has_view)
        view_rows = 0;
    if (w != picture_w || h != picture_h) {
        if (picture)
            vita2d_free_texture(picture);
        if (!solid_palette_owner)
            solid_palette_owner = vita2d_create_empty_texture_format(8, 8, SCE_GXM_TEXTURE_FORMAT_P8_ABGR);
        picture = vita2d_create_empty_texture_format((unsigned)w, (unsigned)h, SCE_GXM_TEXTURE_FORMAT_P8_ABGR);
        picture_w = picture ? w : 0;
        picture_h = picture ? h : 0;
        if (picture)
            vita2d_texture_set_filters(picture, SCE_GXM_TEXTURE_FILTER_POINT, SCE_GXM_TEXTURE_FILTER_POINT);
    }
    if (picture && solid_palette_owner) {
        uint32_t *holed = vita2d_texture_get_palette(picture);
        uint32_t *solid = vita2d_texture_get_palette(solid_palette_owner);
        uint8_t black = 0;
        for (int i = 0; i < 256; i++) { /* lut is ARGB, the palette the other way round */
            uint32_t c = lut[i];
            solid[i] = holed[i] = 0xFF000000u | (c & 0xFF) << 16 | (c & 0xFF00) | (c >> 16 & 0xFF);
            if ((c & 0xFFFFFF) < (lut[black] & 0xFFFFFF))
                black = (uint8_t)i;
        }
        holed[key] = 0;

        uint8_t *data = vita2d_texture_get_datap(picture);
        unsigned stride = vita2d_texture_get_stride(picture);
        for (int y = 0; y < h; y++)
            memcpy(data + (size_t)y * stride, framebuffer + (size_t)y * (size_t)w, (size_t)w);
        if (dim) /* a menu box over the 3D view: every other pixel black */
            for (int y = 0; y < view_rows; y++)
                for (int x = 0; x < w; x++)
                    if (dim[y * w + x] && framebuffer[y * w + x] == key && ((x ^ y) & 1))
                        data[(size_t)y * stride + (size_t)x] = black;

        int left, top, dw, dh;
        screen_rect(w, h, &left, &top, &dw, &dh);
        depth(SCE_GXM_DEPTH_FUNC_ALWAYS, false);
        picture_part(picture, 0, view_rows, left, top, dw, dh);
        vita2d_texture rest = *picture; /* the same texels, with nothing see-through */
        sceGxmTextureSetPalette(&rest.gxm_tex, solid);
        picture_part(&rest, view_rows, h, left, top, dw, dh);
    }
    vita2d_end_drawing();
    vita2d_set_vblank_wait(vsync);
    vita2d_swap_buffers();
    in_frame = has_view = false;
}
