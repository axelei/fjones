/* The PSP's side of hw.h: sceGu draws the 3D view straight into the screen
   page that plat_present (plat_sdl3.c) shows next, which then puts the rest
   of the picture over it. The textures stay paletted. */

#include "hw.h"

#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <pspdisplay.h>
#include <pspge.h>
#include <pspgu.h>
#include <pspkernel.h>

#define SCREEN_PW   480
#define SCREEN_PH   272
#define STRIDE      512
#define PAGE_BYTES  (STRIDE * SCREEN_PH * 4)
#define LIST_BYTES  (512 * 1024)

static int page; /* the one on the screen; the next is drawn in the other */

const int hwb_max_tex = 512;

struct hw_tex {
    int w, h;
    bool repeat;
    uint8_t *data; /* swizzled */
};

static unsigned int __attribute__((aligned(16))) list[LIST_BYTES / 4];
static uint32_t __attribute__((aligned(16))) clut[256];
static size_t list_used;
static const hw_tex_t *bound;

void psp_screen_init(void)
{
    sceGuInit();
}

void psp_screen_close(void)
{
    sceGuTerm();
}

/* The graphics chip is always on: it draws the screen. */
bool hwb_init(void)
{
    return true;
}

void hwb_shutdown(void)
{
}

/* The graphics chip reads textures in blocks of 16 bytes by 8 rows. */
static void swizzle(uint8_t *out, const uint8_t *in, int w, int h)
{
    for (int y = 0; y < h; y += 8)
        for (int x = 0; x < w; x += 16)
            for (int row = 0; row < 8; row++, out += 16)
                memcpy(out, in + (size_t)(y + row) * (size_t)w + x, 16);
}

hw_tex_t *hwb_tex_new(const uint8_t *pixels, int w, int h, const gfx_color pal[256], bool repeat)
{
    hw_tex_t *t = malloc(sizeof *t);
    uint8_t *data = t ? memalign(16, (size_t)w * (size_t)h) : NULL;
    if (!data) {
        free(t);
        return NULL;
    }
    for (int i = 0; i < 256; i++) /* red in the lowest byte */
        clut[i] = 0xFF000000u | (uint32_t)pal[i].b << 16 | (uint32_t)pal[i].g << 8 | pal[i].r;
    clut[0xFF] = 0;
    sceKernelDcacheWritebackRange(clut, sizeof clut);
    swizzle(data, pixels, w, h);
    sceKernelDcacheWritebackRange(data, (unsigned)((size_t)w * (size_t)h));
    *t = (hw_tex_t){ w, h, repeat, data };
    return t;
}

void hwb_tex_free(hw_tex_t *t)
{
    free(t->data);
    free(t);
}

/* Where the picture goes: 4:3 for tall pixels, and shrunk if it doesn't fit. */
static void screen_rect(int w, int h, int *left, int *top, int *dw, int *dh)
{
    *dw = w;
    *dh = w * 5 == h * 8 ? w * 3 / 4 : h;
    if (*dw > SCREEN_PW) {
        *dh = *dh * SCREEN_PW / *dw;
        *dw = SCREEN_PW;
    }
    if (*dh > SCREEN_PH) {
        *dw = *dw * SCREEN_PH / *dh;
        *dh = SCREEN_PH;
    }
    *left = (SCREEN_PW - *dw) / 2;
    *top = (SCREEN_PH - *dh) / 2;
}

static void start_list(void)
{
    sceGuStart(GU_DIRECT, list);
    list_used = 0;
}

static bool smooth; /* textures: smoothed, not as they are (the menu's Textures) */

void plat_gpu_smooth(bool on) { smooth = on; }

#ifdef FJ_TEST_DIR
static int shot_left, shot_top, shot_w, shot_h; /* where the view is on the screen */
#endif

void hwb_begin(const hw_frame_t *f)
{
    int left, top, dw, dh;
    screen_rect(f->fb_w, f->fb_h, &left, &top, &dw, &dh);
    int vh = f->view_h * dh / f->fb_h;
#ifdef FJ_TEST_DIR
    shot_left = left, shot_top = top, shot_w = dw, shot_h = vh;
#endif

    sceKernelDcacheWritebackRange(clut, sizeof clut);
    start_list();
    sceGuDrawBuffer(GU_PSM_8888, (void *)(uintptr_t)((page ^ 1) * PAGE_BYTES), STRIDE);
    sceGuDepthBuffer((void *)(uintptr_t)(2 * PAGE_BYTES), STRIDE);
    sceGuOffset(2048 - SCREEN_PW / 2, 2048 - SCREEN_PH / 2);
    sceGuViewport(2048 - SCREEN_PW / 2 + left + dw / 2, 2048 - SCREEN_PH / 2 + top + vh / 2, dw, vh);
    sceGuEnable(GU_SCISSOR_TEST);
    sceGuScissor(left, top, left + dw, top + vh);
    sceGuDepthRange(65535, 0);
    sceGuClearColor(0xFF000000);
    sceGuClearDepth(0);
    sceGuClear(GU_COLOR_BUFFER_BIT | GU_DEPTH_BUFFER_BIT);

    float n = f->znear, z = f->zfar;
    static ScePspFMatrix4 __attribute__((aligned(16))) proj, identity;
    memset(&proj, 0, sizeof proj);
    proj.x.x = 1.0f / f->tx;
    proj.y.y = 1.0f / f->ty;
    proj.z.z = (z + n) / (z - n); /* z is ahead here */
    proj.z.w = 1.0f;
    proj.w.z = -2.0f * z * n / (z - n);
    memset(&identity, 0, sizeof identity);
    identity.x.x = identity.y.y = identity.z.z = identity.w.w = 1.0f;
    sceGuSetMatrix(GU_PROJECTION, &proj);
    sceGuSetMatrix(GU_VIEW, &identity);
    sceGuSetMatrix(GU_MODEL, &identity);

    sceGuEnable(GU_DEPTH_TEST);
    sceGuDepthFunc(GU_GEQUAL);
    sceGuDepthMask(GU_FALSE); /* false: the depth is written */
    sceGuEnable(GU_CLIP_PLANES);
    sceGuDisable(GU_CULL_FACE);
    sceGuDisable(GU_BLEND);
    sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
    sceGuEnable(GU_ALPHA_TEST);
    sceGuAlphaFunc(GU_GREATER, 0, 0xFF);
    sceGuShadeModel(GU_SMOOTH);
    sceGuEnable(GU_TEXTURE_2D);
    sceGuTexFunc(GU_TFX_MODULATE, GU_TCC_RGBA);
    sceGuTexFilter(smooth ? GU_LINEAR : GU_NEAREST, smooth ? GU_LINEAR : GU_NEAREST);
    sceGuTexScale(1.0f, 1.0f);
    sceGuTexOffset(0.0f, 0.0f);
    sceGuClutMode(GU_PSM_8888, 0, 0xFF, 0);
    sceGuClutLoad(256 / 8, clut);
    bound = NULL;
}

void hwb_draw(const hw_tex_t *t, const hw_vertex_t *verts, int count, bool blend)
{
    size_t bytes = (size_t)count * sizeof *verts;
    if (list_used + bytes + 4096 > LIST_BYTES) { /* full: let it catch up, and go on */
        sceGuFinish();
        sceGuSync(GU_SYNC_FINISH, GU_SYNC_WHAT_DONE);
        start_list();
        bound = NULL;
    }
    if (t != bound) {
        sceGuTexMode(GU_PSM_T8, 0, 0, GU_TRUE);
        sceGuTexImage(0, t->w, t->h, t->w, t->data);
        sceGuTexWrap(t->repeat ? GU_REPEAT : GU_CLAMP, t->repeat ? GU_REPEAT : GU_CLAMP);
        sceGuTexFlush();
        bound = t;
    }
    if (blend) {
        sceGuEnable(GU_BLEND);
        sceGuDepthMask(GU_TRUE);
    } else {
        sceGuDisable(GU_BLEND);
        sceGuDepthMask(GU_FALSE);
    }
    void *mem = sceGuGetMemory((int)bytes);
    memcpy(mem, verts, bytes);
    list_used += bytes + 128;
    sceGuDrawArray(GU_TRIANGLES, GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_3D, count, NULL,
                   mem);
}

void hwb_end(void)
{
    sceGuFinish();
    sceGuSync(GU_SYNC_FINISH, GU_SYNC_WHAT_DONE);
}

#ifdef FJ_TEST_DIR
bool hwb_shot(const char *path)
{
    /* The page being drawn, read past the cache. */
    const uint32_t *p = (const uint32_t *)(((uintptr_t)sceGeEdramGetAddr() + (page ^ 1) * PAGE_BYTES) | 0x40000000);
    FILE *f = fopen(path, "wb");
    if (!f)
        return false;
    fprintf(f, "P6 %d %d 255\n", shot_w, shot_h);
    static uint8_t row[SCREEN_PW * 3];
    for (int y = 0; y < shot_h; y++) {
        const uint32_t *in = p + (shot_top + y) * STRIDE + shot_left;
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

/* --- the screen ---------------------------------------------------------------------------- */

#define PIC_W 512 /* the picture as a texture: paletted, its rows this far apart */
#define PIC_H 512

typedef struct {
    float u, v;
    float x, y, z;
} corner_t;

/* A part of the picture, in upright strips: the chip's texture cache is
   small. */
static void picture_part(int w, int h, int x0, int x1, int y0, int y1, int left, int top, int dw, int dh)
{
    if (y1 <= y0)
        return;
    for (int x = x0; x < x1; x += 64) {
        int end = x + 64 < x1 ? x + 64 : x1;
        corner_t *c = sceGuGetMemory(2 * sizeof *c);
        c[0] = (corner_t){ (float)x, (float)y0, (float)(left + x * dw / w), (float)(top + y0 * dh / h), 0 };
        c[1] = (corner_t){ (float)end, (float)y1, (float)(left + end * dw / w), (float)(top + y1 * dh / h), 0 };
        sceGuDrawArray(GU_SPRITES, GU_TEXTURE_32BITF | GU_VERTEX_32BITF | GU_TRANSFORM_2D, 2, NULL, c);
    }
}

/* The view's rows are nearly all see-through (the weapon, the sights, a
   message): only the blocks with something in them are drawn, side by side
   ones together. */
#define BLOCK_W 32
#define BLOCK_H 16
static bool anything(const uint8_t *p, int w, int h, uint8_t key)
{
    const uint32_t all = key * 0x01010101u;
    for (int y = 0; y < h; y++, p += PIC_W) {
        const uint32_t *four = (const uint32_t *)(const void *)p;
        for (int x = 0; x < w / 4; x++) /* blocks start on a multiple of 4 */
            if (four[x] != all)
                return true;
        for (int x = w & ~3; x < w; x++)
            if (p[x] != key)
                return true;
    }
    return false;
}

static void picture_holed(const uint8_t *picture, int w, int h, int view_rows, uint8_t key, int left, int top, int dw,
                          int dh)
{
    for (int y0 = 0; y0 < view_rows; y0 += BLOCK_H) {
        int y1 = y0 + BLOCK_H < view_rows ? y0 + BLOCK_H : view_rows, from = -1;
        for (int x = 0; x < w + BLOCK_W; x += BLOCK_W) {
            bool used = x < w && anything(picture + y0 * PIC_W + x, x + BLOCK_W < w ? BLOCK_W : w - x, y1 - y0, key);
            if (used && from < 0)
                from = x;
            else if (!used && from >= 0) {
                picture_part(w, h, from, x < w ? x : w, y0, y1, left, top, dw, dh);
                from = -1;
            }
        }
    }
}

void psp_present(const uint8_t *framebuffer, int w, int h, const uint32_t lut[256], int view_rows,
                 const uint8_t *dim, uint8_t key, bool vsync)
{
    static uint8_t __attribute__((aligned(16))) picture[PIC_W * SCREEN_PH];
    static uint32_t __attribute__((aligned(16))) solid[256], holed[256];
    if (w > PIC_W || h > SCREEN_PH)
        return;
    for (int y = 0; y < h; y++)
        memcpy(picture + y * PIC_W, framebuffer + y * w, (size_t)w);
    if (dim) { /* a menu box over the 3D view: every other pixel black */
        uint8_t black = 0;
        for (int i = 1; i < 256; i++)
            if ((lut[i] & 0xFFFFFF) < (lut[black] & 0xFFFFFF))
                black = (uint8_t)i;
        for (int y = 0; y < view_rows; y++)
            for (int x = 0; x < w; x++)
                if (dim[y * w + x] && framebuffer[y * w + x] == key && ((x ^ y) & 1))
                    picture[y * PIC_W + x] = black;
    }
    sceKernelDcacheWritebackRange(picture, (unsigned)(h * PIC_W));
    for (int i = 0; i < 256; i++)
        solid[i] = holed[i] = lut[i] | 0xFF000000u;
    holed[key] = 0;
    sceKernelDcacheWritebackRange(solid, sizeof solid);
    sceKernelDcacheWritebackRange(holed, sizeof holed);

    int left, top, dw, dh;
    screen_rect(w, h, &left, &top, &dw, &dh);
    start_list();
    sceGuDrawBuffer(GU_PSM_8888, (void *)(uintptr_t)((page ^ 1) * PAGE_BYTES), STRIDE);
    sceGuOffset(2048 - SCREEN_PW / 2, 2048 - SCREEN_PH / 2);
    sceGuViewport(2048, 2048, SCREEN_PW, SCREEN_PH);
    sceGuEnable(GU_SCISSOR_TEST);
    sceGuDisable(GU_DEPTH_TEST);
    sceGuDisable(GU_BLEND);
    sceGuDisable(GU_CULL_FACE);
    /* Black around it. */
    const int around[4][4] = { { 0, 0, SCREEN_PW, top }, { 0, top + dh, SCREEN_PW, SCREEN_PH },
                               { 0, top, left, top + dh }, { left + dw, top, SCREEN_PW, top + dh } };
    sceGuClearColor(0xFF000000);
    for (int i = 0; i < 4; i++)
        if (around[i][2] > around[i][0] && around[i][3] > around[i][1]) {
            sceGuScissor(around[i][0], around[i][1], around[i][2], around[i][3]);
            sceGuClear(GU_COLOR_BUFFER_BIT);
        }
    sceGuScissor(0, 0, SCREEN_PW, SCREEN_PH);
    sceGuEnable(GU_TEXTURE_2D);
    sceGuEnable(GU_ALPHA_TEST);
    sceGuAlphaFunc(GU_GREATER, 0, 0xFF);
    sceGuTexFunc(GU_TFX_REPLACE, GU_TCC_RGBA);
    sceGuTexFilter(GU_NEAREST, GU_NEAREST);
    sceGuTexWrap(GU_CLAMP, GU_CLAMP);
    sceGuTexMode(GU_PSM_T8, 0, 0, GU_FALSE);
    sceGuTexImage(0, PIC_W, PIC_H, PIC_W, picture);
    sceGuTexFlush();
    sceGuClutMode(GU_PSM_8888, 0, 0xFF, 0);
    if (view_rows > 0) {
        sceGuClutLoad(256 / 8, holed);
        picture_holed(picture, w, h, view_rows, key, left, top, dw, dh);
    }
    sceGuClutLoad(256 / 8, solid);
    picture_part(w, h, 0, w, view_rows, h, left, top, dw, dh);
    bound = NULL;
    sceGuFinish();
    sceGuSync(GU_SYNC_FINISH, GU_SYNC_WHAT_DONE);

    page ^= 1;
    sceDisplaySetFrameBuf((uint8_t *)sceGeEdramGetAddr() + page * PAGE_BYTES, STRIDE, PSP_DISPLAY_PIXEL_FORMAT_8888,
                          vsync ? PSP_DISPLAY_SETBUF_NEXTFRAME : PSP_DISPLAY_SETBUF_IMMEDIATE);
    /* Until the swap the next frame would be drawn into what is on screen. */
    if (vsync)
        sceDisplayWaitVblankStart();
}
