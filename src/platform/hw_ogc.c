/* The Wii's and the GameCube's side of hw.h (GX): the 3D view is drawn into the graphics chip's own frame
   buffer, the rest of the picture over it (plat_ogc.c calls ogc_present), and the two go out together.
   The textures stay paletted. With hardware off, none of this runs and the processor writes the screen. */

#include "hw.h"

#include <gccore.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FIFO_BYTES (256 * 1024)

const int hwb_max_tex = 512;

struct hw_tex {
    GXTexObj obj;
    uint8_t *data;
};

static GXRModeObj *rmode;
static bool drawn; /* the chip's buffer has a picture that hasn't gone out: its depths are not fresh */
static uint16_t tlut_tex[256] ATTRIBUTE_ALIGN(32); /* the textures': colour 0xFF is see-through */
static const hw_tex_t *bound;
static bool tlut_changed;
static int view_lines; /* the 3D view's height in the chip's buffer */

static uint16_t rgb5a3(gfx_color c)
{
    return (uint16_t)(0x8000 | (c.r >> 3) << 10 | (c.g >> 3) << 5 | c.b >> 3);
}

static uint16_t rgb565(gfx_color c)
{
    return (uint16_t)((c.r >> 3) << 11 | (c.g >> 2) << 5 | c.b >> 3);
}

/* What has been drawn goes to xfb, and the chip's buffer is cleared for the next: its depths too only if they
   may be written at the time. */
static void copy_out(void *xfb)
{
    GX_SetZMode(GX_TRUE, GX_ALWAYS, GX_TRUE);
    GX_CopyDisp(xfb, GX_TRUE);
}

/* How the drawn picture is copied to the television: again for another mode. */
static void copy_setup(void)
{
    GX_SetDispCopySrc(0, 0, rmode->fbWidth, rmode->efbHeight);
    GX_SetDispCopyYScale(GX_GetYScaleFactor(rmode->efbHeight, rmode->xfbHeight));
    GX_SetDispCopyDst(rmode->fbWidth, rmode->xfbHeight);
    /* (no flicker filter: the picture as sharp as the processor's path leaves it) */
    GX_SetCopyFilter(rmode->aa, rmode->sample_pattern, GX_FALSE, rmode->vfilter);
    GX_SetFieldMode(rmode->field_rendering,
                    rmode->viHeight == 2 * rmode->xfbHeight ? GX_ENABLE : GX_DISABLE);
}

static bool started;

void ogc_video_changed(void *mode)
{
    rmode = mode;
    if (started)
        copy_setup();
}

/* Set up once, the first time it is wanted, and kept. */
bool hwb_init(void)
{
    static void *fifo;
    if (fifo)
        return true;
    if (!rmode)
        rmode = VIDEO_GetPreferredMode(NULL);
    fifo = memalign(32, FIFO_BYTES);
    if (!fifo)
        return false;
    memset(fifo, 0, FIFO_BYTES);
    DCFlushRange(fifo, FIFO_BYTES);
    GX_Init(MEM_K0_TO_K1(fifo), FIFO_BYTES);
    GX_SetCopyClear((GXColor){ 0, 0, 0, 255 }, GX_MAX_Z24);
    copy_setup();
    started = true;
    GX_SetPixelFmt(GX_PF_RGB8_Z24, GX_ZC_LINEAR);
    GX_SetDispCopyGamma(GX_GM_1_0);
    GX_SetCullMode(GX_CULL_NONE);
    GX_SetColorUpdate(GX_TRUE);
    GX_SetAlphaUpdate(GX_FALSE);

    GX_ClearVtxDesc();
    GX_SetVtxDesc(GX_VA_POS, GX_DIRECT);
    GX_SetVtxDesc(GX_VA_CLR0, GX_DIRECT);
    GX_SetVtxDesc(GX_VA_TEX0, GX_DIRECT);
    GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_POS, GX_POS_XYZ, GX_F32, 0);
    GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
    GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_TEX0, GX_TEX_ST, GX_F32, 0);
    GX_SetNumChans(1);
    GX_SetChanCtrl(GX_COLOR0A0, GX_DISABLE, GX_SRC_VTX, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
    GX_SetNumTexGens(1);
    GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);
    GX_SetNumTevStages(1);
    GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
    /* See-through texels leave no depth behind them. */
    GX_SetAlphaCompare(GX_GREATER, 0, GX_AOP_AND, GX_ALWAYS, 0);
    GX_SetZCompLoc(GX_FALSE);
    Mtx at;
    guMtxIdentity(at);
    GX_LoadPosMtxImm(at, GX_PNMTX0);
    GX_SetCurrentMtx(GX_PNMTX0);

    copy_out(ogc_back_buffer());
    GX_DrawDone();
    return true;
}

void hwb_shutdown(void)
{
    GX_DrawDone(); /* the processor writes the screen from here on */
}

/* The chip reads an 8-bit texture in blocks of 8 by 4. w and h are multiples of those. */
static void tile(uint8_t *out, const uint8_t *in, int w, int h, int in_stride)
{
    for (int y = 0; y < h; y += 4)
        for (int x = 0; x < w; x += 8)
            for (int row = 0; row < 4; row++, out += 8)
                memcpy(out, in + (size_t)(y + row) * (size_t)in_stride + x, 8);
}

hw_tex_t *hwb_tex_new(const uint8_t *pixels, int w, int h, const gfx_color pal[256], bool repeat)
{
    hw_tex_t *t = memalign(32, sizeof *t);
    uint8_t *data = t ? memalign(32, (size_t)w * (size_t)h) : NULL;
    if (!data) {
        free(t);
        return NULL;
    }
    for (int i = 0; i < 256; i++)
        tlut_tex[i] = rgb5a3(pal[i]);
    tlut_tex[0xFF] = 0;
    DCFlushRange(tlut_tex, sizeof tlut_tex);
    tlut_changed = true;
    tile(data, pixels, w, h, w);
    DCFlushRange(data, (u32)(w * h));
    t->data = data;
    u8 wrap = repeat ? GX_REPEAT : GX_CLAMP;
    GX_InitTexObjCI(&t->obj, data, (u16)w, (u16)h, GX_TF_CI8, wrap, wrap, GX_FALSE, GX_TLUT0);
    GX_InitTexObjLOD(&t->obj, GX_NEAR, GX_NEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
    GX_InvalidateTexAll(); /* (its memory may have been another's) */
    return t;
}

void hwb_tex_free(hw_tex_t *t)
{
    GX_DrawDone(); /* (the chip may still be reading it) */
    if (t == bound)
        bound = NULL;
    free(t->data);
    free(t);
}

static void load_tlut(void *colors, u8 format)
{
    static GXTlutObj obj;
    GX_InitTlutObj(&obj, colors, format, 256);
    GX_LoadTlut(&obj, GX_TLUT0);
}

void hwb_begin(const hw_frame_t *f)
{
    if (drawn && !f->view_index) /* a view that was never shown */
        copy_out(ogc_back_buffer());
    drawn = true;
    int vh = view_lines = f->view_h * rmode->efbHeight / f->fb_h;
    const int x = f->view_x * rmode->fbWidth / f->fb_w, y = f->view_y * rmode->efbHeight / f->fb_h;
    const int vw = f->view_w * rmode->fbWidth / f->fb_w;
    view_lines = y + vh; /* (hwb_shot: down to the last view drawn) */
    GX_SetViewport(x, y, vw, vh, 0, 1);
    GX_SetScissor((u32)x, (u32)y, (u32)vw, (u32)vh);
    Mtx44 proj;
    guFrustum(proj, f->ty * f->znear, -f->ty * f->znear, -f->tx * f->znear, f->tx * f->znear, f->znear, f->zfar);
    GX_LoadProjectionMtx(proj, GX_PERSPECTIVE);
    tlut_changed = true;
    GX_SetTevOp(GX_TEVSTAGE0, GX_MODULATE);
    bound = NULL;
}

static bool smooth; /* textures: smoothed, not as they are (the menu's Textures) */

void plat_gpu_smooth(bool on) { smooth = on; }

void hwb_draw(const hw_tex_t *t, const hw_vertex_t *v, int count, bool blend)
{
    if (tlut_changed) {
        load_tlut(tlut_tex, GX_TL_RGB5A3);
        tlut_changed = false;
        bound = NULL;
    }
    if (t != bound) {
        GXTexObj obj = t->obj;
        if (smooth)
            GX_InitTexObjLOD(&obj, GX_LINEAR, GX_LINEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
        GX_LoadTexObj(&obj, GX_TEXMAP0);
        bound = t;
    }
    GX_SetBlendMode(blend ? GX_BM_BLEND : GX_BM_NONE, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
    GX_SetZMode(GX_TRUE, GX_LEQUAL, blend ? GX_FALSE : GX_TRUE);
    GX_Begin(GX_TRIANGLES, GX_VTXFMT0, (u16)count);
    for (int i = 0; i < count; i++, v++) {
        uint32_t c = v->color; /* red in the lowest byte */
        GX_Position3f32(v->x, v->y, -v->z); /* ahead is -z here */
        GX_Color4u8((u8)c, (u8)(c >> 8), (u8)(c >> 16), (u8)(c >> 24));
        GX_TexCoord2f32(v->u, v->v);
    }
    GX_End();
}

void hwb_end(void)
{
    GX_Flush();
}

#ifdef FJ_TEST_DIR
bool hwb_shot(const char *path)
{
    FILE *f = fopen(path, "wb");
    if (!f)
        return false;
    GX_DrawDone();
    fprintf(f, "P6 %d %d 255\n", rmode->fbWidth, view_lines);
    for (int y = 0; y < view_lines; y++)
        for (int x = 0; x < rmode->fbWidth; x++) {
            GXColor c;
            GX_PeekARGB((u16)x, (u16)y, &c);
            fputc(c.r, f), fputc(c.g, f), fputc(c.b, f);
        }
    fclose(f);
    return true;
}
#endif

/* --- the rest of the picture ------------------------------------------------------------------------- */

#define PIC_W 1024 /* the widest and tallest the chip reads */
#define PIC_H 1024

/* A rectangle of the screen from a rectangle of the texture. */
static void rect(float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1)
{
    const float x[4] = { x0, x1, x1, x0 }, y[4] = { y0, y0, y1, y1 };
    const float u[4] = { u0, u1, u1, u0 }, v[4] = { v0, v0, v1, v1 };
    GX_Begin(GX_QUADS, GX_VTXFMT0, 4);
    for (int i = 0; i < 4; i++) {
        GX_Position3f32(x[i], y[i], -0.5f);
        GX_Color4u8(255, 255, 255, 255);
        GX_TexCoord2f32(u[i], v[i]);
    }
    GX_End();
}

/* The picture over the 3D view, and both sent to xfb. In the top view_rows rows the key colour is
   see-through (every other such pixel black where dim says: a menu box over the view). */
void ogc_present(const uint8_t *framebuffer, int w, int h, const gfx_color pal[256], int view_rows,
                 const uint8_t *dim, uint8_t key, void *xfb)
{
    static uint16_t holed[256] ATTRIBUTE_ALIGN(32), solid[256] ATTRIBUTE_ALIGN(32);
    static uint8_t *picture;
    static size_t room;
    int tw = (w + 7) & ~7, th = (h + 3) & ~3;
    if (w > PIC_W || h > PIC_H)
        return;
    if ((size_t)tw * (size_t)th > room) {
        GX_DrawDone();
        free(picture);
        room = (size_t)tw * (size_t)th;
        picture = memalign(32, room);
        if (!picture) {
            room = 0;
            return;
        }
    }
    uint8_t black = 0;
    for (int i = 0; i < 256; i++) {
        holed[i] = rgb5a3(pal[i]);
        solid[i] = rgb565(pal[i]);
        if (pal[i].r + pal[i].g + pal[i].b < pal[black].r + pal[black].g + pal[black].b)
            black = (uint8_t)i;
    }
    holed[key] = 0;
    DCFlushRange(holed, sizeof holed);
    DCFlushRange(solid, sizeof solid);

    uint8_t *out = picture;
    for (int y = 0; y < h; y += 4) { /* into blocks of 8 by 4, straight from the picture */
        for (int x = 0; x < w; x += 8)
            for (int row = 0; row < 4; row++, out += 8) {
                int yy = y + row;
                if (yy >= h || x + 8 > w) { /* (the last, partial ones) */
                    for (int i = 0; i < 8; i++)
                        out[i] = yy < h && x + i < w ? framebuffer[yy * w + x + i] : 0;
                } else
                    memcpy(out, framebuffer + yy * w + x, 8);
                if (dim && yy < view_rows)
                    for (int i = 0; i < 8 && x + i < w; i++)
                        if (dim[yy * w + x + i] && out[i] == key && ((x + i) ^ yy) & 1)
                            out[i] = black;
            }
    }
    DCFlushRange(picture, (u32)((size_t)tw * (size_t)th));

    float sw = rmode->fbWidth, sh = rmode->efbHeight;
    GX_SetViewport(0, 0, sw, sh, 0, 1);
    GX_SetScissor(0, 0, rmode->fbWidth, rmode->efbHeight);
    Mtx44 proj;
    guOrtho(proj, 0, sh, 0, sw, 0, 1);
    GX_LoadProjectionMtx(proj, GX_ORTHOGRAPHIC);
    GX_SetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
    GX_SetZMode(GX_FALSE, GX_ALWAYS, GX_FALSE);
    GX_SetTevOp(GX_TEVSTAGE0, GX_REPLACE);
    static GXTexObj obj;
    GX_InitTexObjCI(&obj, picture, (u16)tw, (u16)th, GX_TF_CI8, GX_CLAMP, GX_CLAMP, GX_FALSE, GX_TLUT0);
    GX_InitTexObjLOD(&obj, GX_NEAR, GX_NEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
    GX_InvalidateTexAll();
    float u1 = (float)w / (float)tw, split = (float)view_rows / (float)th, end = (float)h / (float)th;
    float line = (float)view_rows * sh / (float)h;
    if (view_rows > 0) {
        load_tlut(holed, GX_TL_RGB5A3);
        GX_LoadTexObj(&obj, GX_TEXMAP0);
        rect(0, 0, sw, line, 0, 0, u1, split);
    }
    if (view_rows < h) {
        load_tlut(solid, GX_TL_RGB565);
        GX_LoadTexObj(&obj, GX_TEXMAP0);
        rect(0, line, sw, sh, 0, split, u1, end);
    }
    bound = NULL;
    copy_out(xfb);
    GX_DrawDone();
    drawn = false;
}
