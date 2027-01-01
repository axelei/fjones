/*
 * The Dreamcast's side of hw.h (the PowerVR chip, KallistiOS's pvr calls). The chip draws the whole frame at
 * once, from three lists sent one after another: the solid surfaces, those with holes (the chip's
 * "punch-through") and the see-through ones. The solid ones go to it as they come; the other two are kept
 * here until the frame ends, which plat_dc.c's dc_present does, laying the rest of the picture over the 3D
 * view as one more holed surface in front of everything. It has no transforms: the corners are put on the
 * screen here. With hardware off, none of this runs and the processor writes the screen.
 */

#include "hw.h"

#include <dc/pvr.h>
#include <dc/video.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PVR_W 640
#define PVR_H 480
#define VERTEX_BYTES (1024 * 1024) /* of video memory, for each of two frames */

const int hwb_max_tex = 512;

struct hw_tex {
    pvr_ptr_t data;
    int w, h;
    bool repeat, holes;
};

/* A list kept until its turn: headers and corners, both 32 bytes. */
typedef struct {
    uint8_t *data;
    size_t used, room;
} list_t;

static list_t holed, through;
static bool scene_open;
static float mid_x, mid_y, half_w, half_h, tx_inv, ty_inv; /* the 3D view's middle and half size, and 1 over what
                                                             it takes in */
static int bottom; /* the lowest row a view of this frame has */

/* --- the lists ------------------------------------------------------------------------------------------ */

static void *grow(list_t *l, size_t bytes)
{
    if (l->used + bytes > l->room) {
        size_t room = l->room ? l->room * 2 : 32 * 1024;
        while (room < l->used + bytes)
            room *= 2;
        uint8_t *data = memalign(32, room);
        if (!data)
            return NULL;
        if (l->used)
            memcpy(data, l->data, l->used);
        free(l->data);
        l->data = data;
        l->room = room;
    }
    void *at = l->data + l->used;
    l->used += bytes;
    return at;
}

static void open_scene(void)
{
    pvr_wait_ready();
    pvr_scene_begin();
    pvr_list_begin(PVR_LIST_OP_POLY);
    holed.used = through.used = 0;
    scene_open = true;
}

static void send(pvr_list_t which, list_t *l)
{
    pvr_list_begin(which);
    if (l->used)
        pvr_prim(l->data, l->used);
    pvr_list_finish();
    l->used = 0;
}

static void close_scene(void)
{
    if (!scene_open)
        return;
    pvr_list_finish(); /* the solid one */
    send(PVR_LIST_PT_POLY, &holed);
    send(PVR_LIST_TR_POLY, &through);
    pvr_scene_finish();
    scene_open = false;
}

/* Nothing is being drawn from video memory: what is there may be written over or given back. */
static void idle(void)
{
    if (!scene_open) {
        pvr_wait_ready();
        pvr_wait_render_done();
    }
}

/* --- start and stop --------------------------------------------------------------------------------- */

static pvr_ptr_t picture[2];
static size_t picture_bytes;
static int picture_turn;

bool hwb_init(void)
{
    static const pvr_init_params_t params = {
        { PVR_BINSIZE_16, PVR_BINSIZE_0, PVR_BINSIZE_16, PVR_BINSIZE_0, PVR_BINSIZE_16 },
        VERTEX_BYTES, 0 /* no DMA */, 0 /* no antialiasing */, 0 /* the chip sorts what is see-through */, 3, 0
    };
    dc_video(false);
    if (pvr_init(&params) < 0)
        return false;
    pvr_set_pal_format(PVR_PAL_ARGB1555);
    pvr_set_zclip(0.00001f); /* (the depth is 1/distance: the sky is farther than the default) */
    pvr_set_bg_color(0.0f, 0.0f, 0.0f);
    return true;
}

void hwb_shutdown(void)
{
    close_scene();
    idle();
    for (int i = 0; i < 2; i++) {
        if (picture[i])
            pvr_mem_free(picture[i]);
        picture[i] = NULL;
    }
    picture_bytes = 0;
    free(holed.data);
    free(through.data);
    memset(&holed, 0, sizeof holed);
    memset(&through, 0, sizeof through);
    pvr_shutdown();
    dc_screen_lost();
}

/* --- textures ----------------------------------------------------------------------------------------- */

static uint16_t argb1555(gfx_color c)
{
    return (uint16_t)(0x8000 | (c.r >> 3) << 10 | (c.g >> 3) << 5 | c.b >> 3);
}

hw_tex_t *hwb_tex_new(const uint8_t *pixels, int w, int h, const gfx_color pal[256], bool repeat)
{
    hw_tex_t *t = malloc(sizeof *t);
    pvr_ptr_t data = t ? pvr_mem_malloc((size_t)w * (size_t)h) : NULL;
    if (!data) {
        free(t);
        return NULL;
    }
    for (int i = 0; i < 255; i++) /* the chip's first 256 colours; the textures have no others */
        pvr_set_pal_entry((uint32_t)i, argb1555(pal[i]));
    pvr_set_pal_entry(255, 0);
    pvr_txr_load_ex(pixels, data, (uint32_t)w, (uint32_t)h, PVR_TXRLOAD_8BPP);
    *t = (hw_tex_t){ data, w, h, repeat, memchr(pixels, 0xFF, (size_t)w * (size_t)h) != NULL };
    return t;
}

void hwb_tex_free(hw_tex_t *t)
{
    idle();
    pvr_mem_free(t->data);
    free(t);
}

/* --- drawing ------------------------------------------------------------------------------------------ */

void hwb_begin(const hw_frame_t *f)
{
    /* (a split screen's views, each in its place, are all one scene: the chip draws a frame at once) */
    if (!f->view_index) {
        close_scene(); /* (a view that was never shown) */
        bottom = 0;
    }
    half_w = (float)(f->view_w * PVR_W / f->fb_w) / 2.0f;
    half_h = (float)(f->view_h * PVR_H / f->fb_h) / 2.0f;
    mid_x = (float)(f->view_x * PVR_W / f->fb_w) + half_w;
    mid_y = (float)(f->view_y * PVR_H / f->fb_h) + half_h;
    if ((int)(mid_y + half_h) > bottom)
        bottom = (int)(mid_y + half_h);
    tx_inv = 1.0f / f->tx;
    ty_inv = 1.0f / f->ty;
    if (!scene_open)
        open_scene();
}

static bool smooth; /* textures: smoothed, not as they are (the menu's Textures) */

void plat_gpu_smooth(bool on) { smooth = on; }

void hwb_draw(const hw_tex_t *t, const hw_vertex_t *v, int count, bool blend)
{
    pvr_list_t which = blend ? PVR_LIST_TR_POLY : t->holes ? PVR_LIST_PT_POLY : PVR_LIST_OP_POLY;
    pvr_poly_cxt_t cxt;
    pvr_poly_cxt_txr(&cxt, which, PVR_TXRFMT_PAL8BPP | PVR_TXRFMT_8BPP_PAL(0), t->w, t->h, t->data,
                     smooth ? PVR_FILTER_BILINEAR : PVR_FILTER_NONE);
    cxt.gen.culling = PVR_CULLING_NONE;
    if (!t->repeat)
        cxt.txr.uv_clamp = PVR_UVCLAMP_UV;
    pvr_poly_hdr_t hdr __attribute__((aligned(32)));
    pvr_poly_compile(&hdr, &cxt);

    size_t bytes = sizeof hdr + (size_t)count * sizeof(pvr_vertex_t);
    pvr_vertex_t three[3] __attribute__((aligned(32)));
    uint8_t *out = NULL;
    if (which == PVR_LIST_OP_POLY)
        pvr_prim(&hdr, sizeof hdr);
    else {
        out = grow(which == PVR_LIST_PT_POLY ? &holed : &through, bytes);
        if (!out)
            return;
        memcpy(out, &hdr, sizeof hdr);
        out += sizeof hdr;
    }
    for (int i = 0; i + 3 <= count; i += 3) {
        pvr_vertex_t *to = out ? (pvr_vertex_t *)out : three;
        for (int k = 0; k < 3; k++, v++) {
            float near = 1.0f / v->z; /* the chip's depth, and what keeps the texture in perspective */
            uint32_t c = v->color;    /* red in the lowest byte */
            to[k].flags = k < 2 ? PVR_CMD_VERTEX : PVR_CMD_VERTEX_EOL;
            to[k].x = mid_x + v->x * near * tx_inv * half_w;
            to[k].y = mid_y - v->y * near * ty_inv * half_h;
            to[k].z = near;
            to[k].u = v->u;
            to[k].v = v->v;
            to[k].argb = (c & 0xFF00FF00u) | (c & 0xFF) << 16 | (c >> 16 & 0xFF);
            to[k].oargb = 0;
        }
        if (out)
            out += sizeof three;
        else
            pvr_prim(three, sizeof three);
    }
}

void hwb_end(void)
{
    /* (the frame goes on: dc_present adds the rest of the picture) */
}

#ifdef FJ_TEST_DIR
/* The 3D view alone, read back from the screen. */
bool hwb_shot(const char *path)
{
    if (!scene_open)
        return false;
    close_scene();
    pvr_wait_ready();
    pvr_wait_render_done();
    vid_waitvbl();
    vid_waitvbl();
    FILE *f = fopen(path, "wb");
    if (!f)
        return false;
    const uint16_t *screen = (const uint16_t *)(0xA5000000u + (*(volatile uint32_t *)0xA05F8050 & 0x7FFFFF));
    const int rows = bottom;
    fprintf(f, "P6 %d %d 255\n", PVR_W, rows);
    for (int y = 0; y < rows; y++)
        for (int x = 0; x < PVR_W; x++) {
            uint16_t p = screen[y * PVR_W + x];
            fputc((p >> 11) << 3, f), fputc((p >> 5 & 63) << 2, f), fputc((p & 31) << 3, f);
        }
    fclose(f);
    return true;
}
#endif

/* --- the rest of the picture ------------------------------------------------------------------------- */

#define PICTURE_W 1024 /* the widest the chip reads */

/* A rectangle of the screen, the whole width, from rows of the picture, in front of the 3D view. */
static void rows(float y0, float y1, float u1, float v0, float v1)
{
    pvr_vertex_t c[4] __attribute__((aligned(32)));
    memset(c, 0, sizeof c);
    for (int i = 0; i < 4; i++) { /* a strip: left and right, top then bottom */
        c[i].flags = i < 3 ? PVR_CMD_VERTEX : PVR_CMD_VERTEX_EOL;
        c[i].x = i & 1 ? (float)PVR_W : 0.0f;
        c[i].y = i & 2 ? y1 : y0;
        c[i].z = 1.0f;
        c[i].u = i & 1 ? u1 : 0.0f;
        c[i].v = i & 2 ? v1 : v0;
        c[i].argb = 0xFFFFFFFFu;
    }
    pvr_prim(c, sizeof c);
}

/* The picture over the 3D view, and the frame sent. In the top view_rows rows the key colour is see-through
   (every other such pixel black where dim says: a menu box over the view). */
void dc_present(const uint8_t *framebuffer, int w, int h, const gfx_color pal[256], int view_rows,
                const uint8_t *dim, uint8_t key)
{
    static uint16_t lut[256], line[PICTURE_W] __attribute__((aligned(32)));
    if (w > PICTURE_W || h > 512)
        return;
    int tw = w <= 512 ? 512 : PICTURE_W, th = h <= 256 ? 256 : 512;
    if (!scene_open)
        open_scene();
    size_t bytes = (size_t)tw * (size_t)h * 2;
    if (bytes > picture_bytes) {
        pvr_wait_render_done();
        for (int i = 0; i < 2; i++) {
            if (picture[i])
                pvr_mem_free(picture[i]);
            picture[i] = pvr_mem_malloc(bytes);
        }
        picture_bytes = picture[0] && picture[1] ? bytes : 0;
    }
    if (picture_bytes >= bytes) {
        uint8_t black = 0;
        for (int i = 0; i < 256; i++) {
            lut[i] = argb1555(pal[i]);
            if (pal[i].r + pal[i].g + pal[i].b < pal[black].r + pal[black].g + pal[black].b)
                black = (uint8_t)i;
        }
        picture_turn ^= 1; /* (the other may still be on its way to the screen) */
        uint8_t *to = picture[picture_turn];
        for (int y = 0; y < h; y++) {
            const uint8_t *src = framebuffer + y * w;
            for (int x = 0; x < w; x++)
                line[x] = lut[src[x]];
            if (y < view_rows)
                for (int x = 0; x < w; x++)
                    if (src[x] == key)
                        line[x] = dim && dim[y * w + x] && ((x ^ y) & 1) ? lut[black] : 0;
            pvr_txr_load(line, to + (size_t)y * (size_t)tw * 2, ((size_t)w * 2 + 31) & ~(size_t)31);
        }
        pvr_poly_cxt_t cxt;
        pvr_poly_cxt_txr(&cxt, PVR_LIST_PT_POLY, PVR_TXRFMT_ARGB1555 | PVR_TXRFMT_NONTWIDDLED, tw, th, to,
                         PVR_FILTER_NONE);
        cxt.gen.culling = PVR_CULLING_NONE;
        pvr_poly_hdr_t hdr __attribute__((aligned(32)));
        pvr_poly_compile(&hdr, &cxt);
        /* The solid list is done: the holed one, with the picture at its end. */
        pvr_list_finish();
        pvr_list_begin(PVR_LIST_PT_POLY);
        if (holed.used)
            pvr_prim(holed.data, holed.used);
        pvr_prim(&hdr, sizeof hdr);
        rows(0.0f, (float)PVR_H, (float)w / (float)tw, 0.0f, (float)h / (float)th);
        pvr_list_finish();
        send(PVR_LIST_TR_POLY, &through);
        pvr_scene_finish();
        holed.used = 0;
        scene_open = false;
    } else
        close_scene();
}
