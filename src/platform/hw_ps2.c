/* The PlayStation 2's side of hw.h, and its screen: there is no SDL renderer
   (its own can't share the graphics chip, or draw into a texture), so this
   draws everything. The 3D view goes straight into the back buffer, at the
   television's size; ps2_present (called by plat_present) puts the game's
   picture over it and shows it.

   The chip (the GS) only draws what it is given in screen coordinates, so each
   corner is projected here; hw_scene.c has already cut every polygon to the
   view. Textures stay paletted. They are copied into the chip's 4 MB as they
   are drawn, the oldest making room, in the same stream as the triangles, so
   that everything happens in order.

   gsKit sets the video mode; the drawing is GIF packets of our own. */

#include "hw.h"

#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <dmaKit.h>
#include <gsKit.h>
#include <kernel.h>

#define SCREEN_PW 640
#define SCREEN_PH 448
#define VRAM_END  (4u << 20)
#define PAGE      8192u
#define PICTURE_BYTES (40 * PAGE) /* the game's picture: up to 640 x 512 paletted */
#define PACKET_QW (16 * 1024)     /* 256 KB: more than the largest texture */

/* The chip's registers, as addressed in a packet. */
enum {
    R_PRIM = 0x00, R_RGBAQ = 0x01, R_ST = 0x02, R_UV = 0x03, R_XYZ2 = 0x05, R_TEX0 = 0x06, R_CLAMP = 0x08,
    R_TEX1 = 0x14, R_XYOFFSET = 0x18, R_PRMODECONT = 0x1A, R_TEXFLUSH = 0x3F, R_SCISSOR = 0x40, R_ALPHA = 0x42,
    R_DIMX = 0x44, R_DTHE = 0x45, R_COLCLAMP = 0x46, R_TEST = 0x47, R_PABE = 0x49, R_FBA = 0x4A, R_FRAME = 0x4C,
    R_ZBUF = 0x4E, R_BITBLTBUF = 0x50, R_TRXPOS = 0x51, R_TRXREG = 0x52, R_TRXDIR = 0x53, R_FINISH = 0x61,
};

#define PSM_CT32  0x00
#define PSM_CT16S 0x0A
#define PSM_Z16S  0x0A
#define PSM_T8    0x13

#define PRIM_TRIANGLE (3 | 1 << 3 | 1 << 4) /* shaded between the corners, textured, perspective right */
#define PRIM_SPRITE   6
#define PRIM_TME      (1 << 4)
#define PRIM_ABE      (1 << 6)
#define PRIM_FST      (1 << 8) /* texture coordinates in texels */

/* Alpha test (see-through is 0) and depth test (nearer is larger). */
#define TEST_SCENE ((uint64_t)1 | 6 << 1 | 1 << 16 | (uint64_t)2 << 17)
#define TEST_FLAT  ((uint64_t)1 | 6 << 1 | 1 << 16 | (uint64_t)1 << 17) /* depth ignored */
#define TEST_CLEAR ((uint64_t)1 << 16 | (uint64_t)1 << 17)

typedef struct {
    uint64_t lo, hi;
} quad_t_ps2;

struct hw_tex {
    int w, h, bufw;
    bool repeat;
    uint8_t *data;       /* the copy to upload from */
    uint32_t vram, size; /* where it is on the chip (0: not there), and how much it takes */
    hw_tex_t *next;      /* all of them */
#ifdef FJ_TEST_DIR
    uint32_t frame;      /* the last one that drew it */
#endif
};

const int hwb_max_tex = 256;

static GSGLOBAL *gs;
static int back; /* the buffer being drawn */
static uint32_t picture_at, clut_at[3], ring_from, ring_next; /* clut: textures, picture, picture with holes */
static hw_tex_t *all;

static quad_t_ps2 __attribute__((aligned(64))) packets[2][PACKET_QW];
static int packet, used;

static uint32_t __attribute__((aligned(16))) tex_clut[256];
static bool tex_clut_dirty = true;

/* --- packets --------------------------------------------------------------------------------- */

static void send(void)
{
    if (!used)
        return;
    SyncDCache(packets[packet], (char *)(packets[packet] + used) - 1);
    dmaKit_wait(DMA_CHANNEL_GIF, 0);
    dmaKit_send(DMA_CHANNEL_GIF, packets[packet], used);
    packet ^= 1;
    used = 0;
}

static quad_t_ps2 *room(int qwords)
{
    if (used + qwords > PACKET_QW)
        send();
    quad_t_ps2 *q = packets[packet] + used;
    used += qwords;
    return q;
}

static inline uint64_t giftag(unsigned loops, int format, int regs)
{
    return (uint64_t)loops | (uint64_t)1 << 15 | (uint64_t)format << 58 | (uint64_t)regs << 60;
}

static void reg(unsigned r, uint64_t value)
{
    quad_t_ps2 *q = room(2);
    q[0] = (quad_t_ps2){ giftag(1, 0, 1), 0xE }; /* one address and value */
    q[1] = (quad_t_ps2){ value, r };
}

/* Waits until the chip has drawn everything sent. */
static void finish(void)
{
    *GS_CSR = 2;
    reg(R_FINISH, 0);
    send();
    while (!(*GS_CSR & 2))
        ;
}

/* Copies w x h pixels of `psm` (bytes in all) to the chip. */
static void upload(uint32_t at, int bufw, int psm, int w, int h, const void *data, uint32_t bytes)
{
    reg(R_BITBLTBUF, (uint64_t)(at / 256) << 32 | (uint64_t)(bufw / 64) << 48 | (uint64_t)psm << 56);
    reg(R_TRXPOS, 0);
    reg(R_TRXREG, (uint64_t)w | (uint64_t)h << 32);
    reg(R_TRXDIR, 0);
    const char *from = data;
    while (bytes) {
        uint32_t n = bytes < (PACKET_QW - 1) * 16u ? bytes : (PACKET_QW - 1) * 16u;
        int qw = (int)((n + 15) / 16);
        quad_t_ps2 *q = room(qw + 1);
        q[0] = (quad_t_ps2){ giftag((unsigned)qw, 2, 0), 0 };
        memcpy(q + 1, from, n);
        from += n;
        bytes -= n;
    }
    reg(R_TEXFLUSH, 0);
}

/* A palette of 256 colours (red in the lowest byte, alpha 0x80 opaque), in
   the order the chip looks them up. */
static void upload_clut(uint32_t at, const uint32_t clut[256])
{
    static uint32_t __attribute__((aligned(16))) shuffled[256];
    for (int i = 0; i < 256; i++)
        shuffled[(i & 0xE7) | (i & 0x08) << 1 | (i & 0x10) >> 1] = clut[i];
    upload(at, 64, PSM_CT32, 16, 16, shuffled, sizeof shuffled);
}

static uint64_t tex0(uint32_t at, int bufw, int lw, int lh, uint32_t clut)
{
    return (uint64_t)(at / 256) | (uint64_t)(bufw / 64) << 14 | (uint64_t)PSM_T8 << 20 | (uint64_t)lw << 26 |
           (uint64_t)lh << 30 | (uint64_t)1 << 34 /* with alpha, multiplied by the vertex */ |
           (uint64_t)(clut / 256) << 37 | (uint64_t)1 << 61 /* load the palette */;
}

static int log2_of(int n)
{
    int l = 0;
    while (1 << l < n)
        l++;
    return l;
}

/* --- setting up ------------------------------------------------------------------------------ */

static uint64_t xy_rect(int x0, int y0, int x1, int y1)
{
    return (uint64_t)x0 | (uint64_t)(x1 - 1) << 16 | (uint64_t)y0 << 32 | (uint64_t)(y1 - 1) << 48;
}

static uint64_t xyz(float x, float y, uint32_t z)
{
    return (uint64_t)(uint32_t)(x * 16.0f) | (uint64_t)(uint32_t)(y * 16.0f) << 16 | (uint64_t)z << 32;
}

/* The registers that stay, and the buffer drawn into. */
static void target(void)
{
    reg(R_FRAME, (uint64_t)(gs->ScreenBuffer[back] / PAGE) | (uint64_t)(SCREEN_PW / 64) << 16 |
                     (uint64_t)PSM_CT16S << 24);
    reg(R_XYOFFSET, 0);
    reg(R_PRMODECONT, 1);
    reg(R_COLCLAMP, 1);
    reg(R_PABE, 0);
    reg(R_FBA, 0);
    reg(R_DTHE, 1); /* 16-bit colour, dithered */
    /* The ordered pattern, -4 to 3 (three bits, two's complement, in fours). */
    reg(R_DIMX, 0x0617243506172435ull);
    reg(R_ALPHA, 0x44); /* by the alpha of what is drawn */
}

static void black(int x0, int y0, int x1, int y1)
{
    reg(R_SCISSOR, xy_rect(0, 0, SCREEN_PW, SCREEN_PH));
    reg(R_TEST, TEST_CLEAR);
    reg(R_PRIM, PRIM_SPRITE);
    reg(R_RGBAQ, (uint64_t)0x3F800000u << 32 | 0x80000000u);
    for (int x = x0; x < x1; x += 32) { /* in strips: faster to fill */
        reg(R_XYZ2, xyz((float)x, (float)y0, 0));
        reg(R_XYZ2, xyz((float)(x + 32 < x1 ? x + 32 : x1), (float)y1, 0));
    }
}

/* The television's signal set up, at the start and again for another standard.
   The chip's memory is laid out the same each time, and whatever was in it has
   to be sent again. */
static void start_screen(int mode)
{
    gs->Mode = (short)mode;
    gs->Width = SCREEN_PW;
    gs->Height = SCREEN_PH;
    gs->PSM = GS_PSM_CT16S;
    gs->PSMZ = GS_PSMZ_16S;
    gs->ZBuffering = GS_SETTING_ON;
    gs->DoubleBuffering = GS_SETTING_ON;
    gs->PrimAlphaEnable = GS_SETTING_ON;
    gs->Dithering = GS_SETTING_OFF;
    gsKit_vram_clear(gs);
    gsKit_init_screen(gs);
    gsKit_queue_exec(gs);
    gsKit_finish();

    /* What gsKit left of the chip's memory is ours: the palettes, the picture,
       and the rest for textures. */
    uint32_t at = (gs->CurrentPointer + PAGE - 1) & ~(PAGE - 1);
    for (int i = 0; i < 3; i++, at += PAGE)
        clut_at[i] = at;
    picture_at = at;
    ring_from = ring_next = at + PICTURE_BYTES;

    for (back = 0; back < 2; back++) {
        target();
        black(0, 0, SCREEN_PW, SCREEN_PH);
    }
    finish();
    back = 1;
    GS_SET_DISPFB2(gs->ScreenBuffer[0] / PAGE, SCREEN_PW / 64, gs->PSM, 0, 0);
    for (hw_tex_t *t = all; t; t = t->next)
        t->vram = 0;
    tex_clut_dirty = true;
}

/* Once, from plat_init, in the console's own standard. */
void ps2_screen_init(void)
{
    gs = gsKit_init_global_custom(64 * 1024, 8 * 1024);
    dmaKit_init(D_CTRL_RELE_OFF, D_CTRL_MFD_OFF, D_CTRL_STS_UNSPEC, D_CTRL_STD_OFF, D_CTRL_RCYC_8,
                1 << DMA_CHANNEL_GIF);
    dmaKit_chan_init(DMA_CHANNEL_GIF);
    start_screen(gsKit_check_rom());
}

/* 0 the console's own, 1 PAL (50 Hz), 2 NTSC (60 Hz). */
void ps2_tv_mode(int mode)
{
    const int want = mode == 1 ? GS_MODE_PAL : mode == 2 ? GS_MODE_NTSC : gsKit_check_rom();
    if (!gs || want == gs->Mode)
        return;
    dmaKit_wait(DMA_CHANNEL_GIF, 0);
    start_screen(want);
}

bool hwb_init(void)
{
    return true;
}

void hwb_shutdown(void)
{
}

/* --- textures -------------------------------------------------------------------------------- */

/* How much of the chip's memory a paletted texture takes from its start: it
   is laid out in pages of 128 x 64, each 32 blocks of 16 x 16 in this order. */
static uint32_t tex_bytes(int w, int h, int bufw)
{
    static const uint8_t order[4][8] = {
        { 0, 1, 4, 5, 16, 17, 20, 21 }, { 2, 3, 6, 7, 18, 19, 22, 23 },
        { 8, 9, 12, 13, 24, 25, 28, 29 }, { 10, 11, 14, 15, 26, 27, 30, 31 },
    };
    int last = 0;
    for (int by = 0; by < (h + 15) / 16; by++)
        for (int bx = 0; bx < (w + 15) / 16; bx++) {
            int block = (by / 4 * (bufw / 128) + bx / 8) * 32 + order[by % 4][bx % 8];
            if (block > last)
                last = block;
        }
    return (uint32_t)(last + 1) * 256;
}

hw_tex_t *hwb_tex_new(const uint8_t *pixels, int w, int h, const gfx_color pal[256], bool repeat)
{
    hw_tex_t *t = malloc(sizeof *t);
    uint8_t *data = t ? memalign(16, (size_t)w * (size_t)h) : NULL;
    if (!data) {
        free(t);
        return NULL;
    }
    for (int i = 0; i < 256; i++) {
        uint32_t c = i == 0xFF ? 0 : 0x80000000u | (uint32_t)pal[i].b << 16 | (uint32_t)pal[i].g << 8 | pal[i].r;
        tex_clut_dirty |= tex_clut[i] != c;
        tex_clut[i] = c;
    }
    memcpy(data, pixels, (size_t)w * (size_t)h);
    int bufw = w <= 128 ? 128 : (w + 127) & ~127;
    *t = (hw_tex_t){ w, h, bufw, repeat, data, 0, tex_bytes(w, h, bufw), all };
    all = t;
    return t;
}

void hwb_tex_free(hw_tex_t *t)
{
    for (hw_tex_t **p = &all; *p; p = &(*p)->next)
        if (*p == t) {
            *p = t->next;
            break;
        }
    free(t->data);
    free(t);
}

/* Puts a texture on the chip if it isn't there: in a ring, taking the place
   of whatever it lands on. */
#ifdef FJ_TEST_DIR
/* For the tests' VRAM.TXT: what a frame's textures take, and how much of that
   had to be copied to the chip. */
static uint32_t frame_number, frame_used, frame_copied;
#endif

static void resident(hw_tex_t *t)
{
#ifdef FJ_TEST_DIR
    if (t->frame != frame_number) {
        t->frame = frame_number;
        frame_used += t->size;
        frame_copied += t->vram ? 0 : t->size;
    }
#endif
    if (t->vram)
        return;
    if (ring_next + t->size > VRAM_END)
        ring_next = ring_from;
    for (hw_tex_t *o = all; o; o = o->next)
        if (o->vram && o->vram < ring_next + t->size && ring_next < o->vram + o->size)
            o->vram = 0;
    t->vram = ring_next;
    ring_next += t->size;
    upload(t->vram, t->bufw, PSM_T8, t->w, t->h, t->data, (uint32_t)(t->w * t->h));
}

/* --- the 3D view ----------------------------------------------------------------------------- */

static struct {
    float cx, cy, sx, sy, znear;
    int height; /* of the view on the screen */
} view;
static const hw_tex_t *bound;

static bool smooth; /* textures: smoothed, not as they are (the menu's Textures) */

void plat_gpu_smooth(bool on) { smooth = on; }

void hwb_begin(const hw_frame_t *f)
{
    /* (the view's own place on the screen: all of it, but for a split screen) */
    const int x = f->view_x * SCREEN_PW / f->fb_w, y = f->view_y * SCREEN_PH / f->fb_h;
    const int w = f->view_w * SCREEN_PW / f->fb_w, h = f->view_h * SCREEN_PH / f->fb_h;
    view.height = y + h; /* (hwb_shot: down to the last view drawn) */
    view.cx = (float)x + (float)w / 2.0f;
    view.cy = (float)y + (float)h / 2.0f;
    view.sx = (float)w / 2.0f / f->tx;
    view.sy = (float)h / 2.0f / f->ty;
    view.znear = f->znear;
    bound = NULL;
#ifdef FJ_TEST_DIR
    frame_number++;
    frame_used = frame_copied = 0;
#endif

    target();
    reg(R_ZBUF, (uint64_t)(gs->ZBuffer / PAGE) | (uint64_t)PSM_Z16S << 24);
    black(x, y, x + w, y + h); /* and the depth: nothing is farther than 0 */
    reg(R_SCISSOR, xy_rect(x, y, x + w, y + h));
    reg(R_TEST, TEST_SCENE);
    reg(R_TEX1, smooth ? 1 << 5 | 1 << 6 : 0); /* (the see-through colour is black: smoothed, edges darken) */
    if (tex_clut_dirty) {
        upload_clut(clut_at[0], tex_clut);
        tex_clut_dirty = false;
    }
}

static inline uint32_t floatbits(float f)
{
    union {
        float f;
        uint32_t u;
    } v = { f };
    return v.u;
}

void hwb_draw(const hw_tex_t *tex, const hw_vertex_t *verts, int count, bool blend)
{
    hw_tex_t *t = (hw_tex_t *)tex;
    if (tex_clut_dirty) { /* a new palette since the frame began */
        upload_clut(clut_at[0], tex_clut);
        tex_clut_dirty = false;
        bound = NULL;
    }
    resident(t);
    if (t != bound) {
        reg(R_TEX0, tex0(t->vram, t->bufw, log2_of(t->w), log2_of(t->h), clut_at[0]));
        reg(R_CLAMP, t->repeat ? 0 : 1 | 1 << 2);
        bound = t;
    }
    /* Blended ones leave the depth as it is. */
    reg(R_ZBUF, (uint64_t)(gs->ZBuffer / PAGE) | (uint64_t)PSM_Z16S << 24 | (uint64_t)blend << 32);
    reg(R_PRIM, PRIM_TRIANGLE | (blend ? PRIM_ABE : 0));

    quad_t_ps2 *q = room(1 + count * 3);
    /* Packed: s, t and q; the colour; the place. */
    q[0] = (quad_t_ps2){ giftag((unsigned)count, 0, 3), R_ST | R_RGBAQ << 4 | R_XYZ2 << 8 };
    q++;
    for (int i = 0; i < count; i++, q += 3) {
        const hw_vertex_t *v = &verts[i];
        const float over = 1.0f / v->z;
        float x = view.cx + v->x * over * view.sx, y = view.cy - v->y * over * view.sy;
        x = x < 0 ? 0 : x > 4000 ? 4000 : x;
        y = y < 0 ? 0 : y > 4000 ? 4000 : y;
        float z = 65535.0f * view.znear * over;
        z = z > 65535.0f ? 65535.0f : z < 1.0f ? 1.0f : z;
        /* The chip's 1.0 for a colour is 0x80. */
        const uint32_t c = (v->color >> 1) & 0x7F7F7F7Fu;
        const uint32_t alpha = (v->color >> 24) + 1;
        q[0] = (quad_t_ps2){ (uint64_t)floatbits(v->u * over) | (uint64_t)floatbits(v->v * over) << 32, floatbits(over) };
        q[1] = (quad_t_ps2){ (uint64_t)(c & 0xFF) | (uint64_t)(c >> 8 & 0xFF) << 32,
                          (uint64_t)(c >> 16 & 0xFF) | (uint64_t)(alpha >> 1) << 32 };
        q[2] = (quad_t_ps2){ (uint64_t)(uint32_t)(x * 16.0f) | (uint64_t)(uint32_t)(y * 16.0f) << 32,
                          (uint64_t)(uint32_t)z };
    }
}

void hwb_end(void)
{
    finish();
}

#ifdef FJ_TEST_DIR
/* The view just drawn, read back from the chip: its memory is sent out
   through VIF1, with the bus turned round. */
bool hwb_shot(const char *path)
{
    FILE *log = fopen(FJ_TEST_DIR "VRAM.TXT", "a");
    if (log) {
        fprintf(log, "%lu %lu %lu\n", (unsigned long)frame_used, (unsigned long)frame_copied,
                (unsigned long)(VRAM_END - ring_from));
        fclose(log);
    }
    static uint16_t __attribute__((aligned(64))) pixels[SCREEN_PW * SCREEN_PH];
    const uint32_t bytes = (uint32_t)(SCREEN_PW * view.height) * 2;

    reg(R_BITBLTBUF, (uint64_t)(gs->ScreenBuffer[back] / 256) | (uint64_t)(SCREEN_PW / 64) << 16 |
                         (uint64_t)PSM_CT16S << 24);
    reg(R_TRXPOS, 0);
    reg(R_TRXREG, (uint64_t)SCREEN_PW | (uint64_t)view.height << 32);
    *GS_CSR = 2;
    reg(R_FINISH, 0);
    reg(R_TRXDIR, 1);
    send();
    dmaKit_wait(DMA_CHANNEL_GIF, 0);
    while (!(*GS_CSR & 2))
        ;

    FlushCache(0);
    *(volatile uint32_t *)0x10003C00 = 1u << 23;  /* VIF1_STAT: towards memory */
    *(volatile uint64_t *)0x12001040 = 1;         /* GS_BUSDIR */
    *(volatile uint32_t *)0x10009010 = (uint32_t)pixels & 0x1FFFFFFF; /* D1_MADR */
    *(volatile uint32_t *)0x10009020 = bytes / 16; /* D1_QWC */
    *(volatile uint32_t *)0x10009000 = 0x100;     /* D1_CHCR: start */
    while (*(volatile uint32_t *)0x10009000 & 0x100)
        ;
    *(volatile uint64_t *)0x12001040 = 0;
    *(volatile uint32_t *)0x10003C00 = 0;
    FlushCache(0);

    FILE *f = fopen(path, "wb");
    if (!f)
        return false;
    fprintf(f, "P6 %d %d 255\n", SCREEN_PW, view.height);
    static uint8_t row[SCREEN_PW * 3];
    for (int y = 0; y < view.height; y++) {
        for (int x = 0; x < SCREEN_PW; x++) { /* red in the lowest bits */
            uint16_t p = pixels[y * SCREEN_PW + x];
            for (int c = 0; c < 3; c++) {
                int five = p >> (5 * c) & 31;
                row[x * 3 + c] = (uint8_t)(five << 3 | five >> 2);
            }
        }
        fwrite(row, 1, sizeof row, f);
    }
    fclose(f);
    return true;
}
#endif

/* --- the screen ------------------------------------------------------------------------------ */

/* A rectangle of the picture: its pixels (u, v) stretched to the screen's. */
static void picture_part(int w, int h, int y0, int y1)
{
    if (y1 <= y0)
        return;
    const float top = (float)(y0 * SCREEN_PH / h), bottom = (float)(y1 * SCREEN_PH / h);
    for (int x = 0; x < SCREEN_PW; x += 32) { /* strips */
        const int u0 = x * w * 16 / SCREEN_PW, u1 = (x + 32) * w * 16 / SCREEN_PW;
        reg(R_UV, (uint64_t)u0 | (uint64_t)(y0 * 16) << 16);
        reg(R_XYZ2, xyz((float)x, top, 0));
        reg(R_UV, (uint64_t)u1 | (uint64_t)(y1 * 16) << 16);
        reg(R_XYZ2, xyz((float)(x + 32), bottom, 0));
    }
}

/* The picture (w x h palette indices) over the whole screen; its top view_rows
   are see-through where they have the colour `key`, for the 3D view under it.
   `dim` (or NULL) marks where a menu darkens that view. */
void ps2_present(const uint8_t *framebuffer, int w, int h, const uint32_t lut[256], int view_rows,
                 const uint8_t *dim, uint8_t key, bool vsync)
{
    static uint8_t __attribute__((aligned(16))) dimmed[SCREEN_PW * 512];
    static uint32_t solid[256], holed[256];
    if (w > SCREEN_PW || h > 512)
        return;
    const uint8_t *picture = framebuffer;
    if (dim) { /* a menu box over the 3D view: every other pixel black */
        uint8_t black_index = 0;
        for (int i = 1; i < 256; i++)
            if ((lut[i] & 0xFFFFFF) < (lut[black_index] & 0xFFFFFF))
                black_index = (uint8_t)i;
        memcpy(dimmed, framebuffer, (size_t)w * (size_t)h);
        for (int y = 0; y < view_rows; y++)
            for (int x = 0; x < w; x++)
                if (dim[y * w + x] && framebuffer[y * w + x] == key && ((x ^ y) & 1))
                    dimmed[y * w + x] = black_index;
        picture = dimmed;
    }
    for (int i = 0; i < 256; i++)
        solid[i] = holed[i] = (lut[i] & 0xFFFFFF) | 0x80000000u;
    holed[key] = 0;

    const int bufw = (w + 127) & ~127;
    target();
    upload(picture_at, bufw, PSM_T8, w, h, picture, (uint32_t)(w * h));
    upload_clut(clut_at[1], solid);
    upload_clut(clut_at[2], holed);
    reg(R_SCISSOR, xy_rect(0, 0, SCREEN_PW, SCREEN_PH));
    reg(R_TEST, TEST_FLAT);
    reg(R_ZBUF, (uint64_t)(gs->ZBuffer / PAGE) | (uint64_t)PSM_Z16S << 24 | (uint64_t)1 << 32);
    reg(R_CLAMP, 1 | 1 << 2);
    reg(R_DTHE, 0);
    reg(R_PRIM, PRIM_SPRITE | PRIM_TME | PRIM_FST);
    reg(R_RGBAQ, (uint64_t)0x3F800000u << 32 | 0x80808080u); /* as it is */
    if (view_rows > 0) {
        reg(R_TEX1, 0); /* sharp: smoothing would bleed the see-through colour */
        reg(R_TEX0, tex0(picture_at, bufw, log2_of(w), log2_of(h), clut_at[2]));
        picture_part(w, h, 0, view_rows);
    }
    reg(R_TEX1, 1 << 5 | 1 << 6); /* smoothed, as the sizes rarely divide */
    reg(R_TEX0, tex0(picture_at, bufw, log2_of(w), log2_of(h), clut_at[1]));
    picture_part(w, h, view_rows, h);
    finish();

    if (vsync)
        gsKit_vsync_wait();
    GS_SET_DISPFB2(gs->ScreenBuffer[back] / PAGE, SCREEN_PW / 64, gs->PSM, 0, 0);
    back ^= 1;
}
