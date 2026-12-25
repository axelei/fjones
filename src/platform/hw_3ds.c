/* The 3DS's side of hw.h, with citro3d. While it is on it draws the top
   screen: the 3D view and then the rest of the picture over it, in the same
   frame (plat_sdl3.c's renderer is left unused). The lower screen is still
   drawn through SDL. */

#include "hw.h"

#include <3ds.h>
#include <citro3d.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "hw_shader_shbin.h"

#define SCREEN_W3D  400
#define SCREEN_H3D  240
#define MAX_VERTS   65536 /* a frame's: past them, things are left out */
#define PIC_W       512
#define PIC_H       256

const int hwb_max_tex = 512;

struct hw_tex {
    C3D_Tex tex;
};

static C3D_RenderTarget *target, *target_right;
static DVLB_s *dvlb;
static shaderProgram_s program;
static int loc_projection;
static hw_vertex_t *verts;
static int nverts;
static C3D_Tex picture;
static bool in_frame, has_view;

/* Stereoscopic 3D: with two pictures the 3D view's draws are kept, and made
   again for the other eye (n3ds_present), as the vertices stay as they were. */
typedef struct {
    C3D_Tex *tex;
    int first, count;
    bool blend;
} draw_t;
#define MAX_DRAWS 8192
static draw_t *draws;
static int ndraws;
static bool stereo_on = true;     /* the option */
static bool stereo;               /* this frame has two pictures */
static float eye_shift, eye_converge;
static hw_frame_t view_frame;     /* the 3D view of this frame, for the other eye */
static int view_left, view_top, view_w, view_h;

float hwb_stereo_depth(void)
{
#ifdef FJ_TEST_STEREO
    return (float)FJ_TEST_STEREO / 100.0f;
#else
    return osGet3DSliderState();
#endif
}

void hwb_stereo_enable(bool on)
{
    stereo_on = on;
    if (target_right)
        gfxSet3D(on);
}

/* Is there a picture for each eye (the slider is up)? */
static bool two_eyes(void)
{
    return stereo_on && target_right && draws && hwb_stereo_depth() > 0.0f;
}

/* What a target is drawn with: again for the other eye. */
static void setup_state(void)
{
    C3D_BindProgram(&program);
    C3D_AttrInfo *attr = C3D_GetAttrInfo();
    AttrInfo_Init(attr);
    AttrInfo_AddLoader(attr, 0, GPU_FLOAT, 2);
    AttrInfo_AddLoader(attr, 1, GPU_UNSIGNED_BYTE, 4);
    AttrInfo_AddLoader(attr, 2, GPU_FLOAT, 3);
    C3D_BufInfo *buf = C3D_GetBufInfo();
    BufInfo_Init(buf);
    BufInfo_Add(buf, verts, sizeof(hw_vertex_t), 3, 0x210);
    C3D_TexEnv *env = C3D_GetTexEnv(0);
    C3D_TexEnvInit(env);
    C3D_TexEnvSrc(env, C3D_Both, GPU_TEXTURE0, GPU_PRIMARY_COLOR, 0);
    C3D_TexEnvFunc(env, C3D_Both, GPU_MODULATE);
    C3D_CullFace(GPU_CULL_NONE);
    C3D_AlphaTest(true, GPU_GREATER, 0);
}

static void begin_frame(void)
{
    if (in_frame)
        return;
    C3D_FrameBegin(C3D_FRAME_SYNCDRAW); /* waits for the last one to be drawn */
    in_frame = true;
    nverts = 0;
    ndraws = 0;
    stereo = false;
    C3D_RenderTargetClear(target, C3D_CLEAR_ALL, 0x000000FF, 0);
    C3D_FrameDrawOn(target);
    setup_state();
}

bool hwb_init(void)
{
    if (!C3D_Init(C3D_DEFAULT_CMDBUF_SIZE * 4))
        return false;
    /* The screen is on its side: 240 across and 400 down. */
    target = C3D_RenderTargetCreate(SCREEN_H3D, SCREEN_W3D, GPU_RB_RGBA8, GPU_RB_DEPTH24_STENCIL8);
    target_right = C3D_RenderTargetCreate(SCREEN_H3D, SCREEN_W3D, GPU_RB_RGBA8, GPU_RB_DEPTH24_STENCIL8);
    draws = malloc(MAX_DRAWS * sizeof *draws);
    verts = linearAlloc(MAX_VERTS * sizeof *verts);
    dvlb = DVLB_ParseFile((u32 *)hw_shader_shbin, hw_shader_shbin_size);
    bool ok = target && verts && dvlb && C3D_TexInit(&picture, PIC_W, PIC_H, GPU_RGBA5551);
    if (!ok) {
        hwb_shutdown();
        return false;
    }
    u32 out = GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | GX_TRANSFER_RAW_COPY(0) |
              GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) | GX_TRANSFER_OUT_FORMAT(gfxGetScreenFormat(GFX_TOP)) |
              GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO);
    C3D_RenderTargetSetOutput(target, GFX_TOP, GFX_LEFT, out);
    if (target_right && draws) {
        C3D_RenderTargetSetOutput(target_right, GFX_TOP, GFX_RIGHT, out);
        gfxSet3D(stereo_on);
    }
    shaderProgramInit(&program);
    shaderProgramSetVsh(&program, &dvlb->DVLE[0]);
    loc_projection = shaderInstanceGetUniformLocation(program.vertexShader, "projection");
    C3D_TexSetFilter(&picture, GPU_NEAREST, GPU_NEAREST);
    in_frame = has_view = false;
    return true;
}

/* Waits for the graphics chip: before freeing what it may be reading. */
static void wait_drawn(void)
{
    if (in_frame)
        return;
    C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
    C3D_FrameEnd(0); /* nothing drawn: nothing shown */
}

void hwb_shutdown(void)
{
    if (in_frame) {
        C3D_FrameEnd(0);
        in_frame = false;
    }
    if (program.vertexShader) {
        shaderProgramFree(&program);
        memset(&program, 0, sizeof program);
    }
    if (dvlb)
        DVLB_Free(dvlb);
    dvlb = NULL;
    if (picture.data)
        C3D_TexDelete(&picture);
    memset(&picture, 0, sizeof picture);
    linearFree(verts);
    verts = NULL;
    gfxSet3D(false);
    if (target)
        C3D_RenderTargetDelete(target);
    if (target_right)
        C3D_RenderTargetDelete(target_right);
    target = target_right = NULL;
    free(draws);
    draws = NULL;
    C3D_Fini();
}

/* Where a texel is: 8 x 8 blocks, in each the bits of x and y interleaved. */
static inline unsigned texel(unsigned x, unsigned y, unsigned w)
{
    static const uint8_t spread[8] = { 0, 1, 4, 5, 16, 17, 20, 21 };
    return ((y >> 3) * (w >> 3) + (x >> 3)) * 64 + spread[x & 7] + 2u * spread[y & 7];
}

static inline uint16_t rgba5551(unsigned r, unsigned g, unsigned b)
{
    return (uint16_t)((r >> 3) << 11 | (g >> 3) << 6 | (b >> 3) << 1 | 1);
}

hw_tex_t *hwb_tex_new(const uint8_t *pixels, int w, int h, const gfx_color pal[256], bool repeat)
{
    hw_tex_t *t = calloc(1, sizeof *t);
    if (!t || !C3D_TexInit(&t->tex, (u16)w, (u16)h, GPU_RGBA5551)) {
        free(t);
        return NULL;
    }
    uint16_t colour[256];
    for (int i = 0; i < 256; i++)
        colour[i] = rgba5551(pal[i].r, pal[i].g, pal[i].b);
    colour[0xFF] = 0;
    uint16_t *data = t->tex.data;
    for (int y = 0; y < h; y++) { /* the rows go from the bottom up */
        const uint8_t *row = pixels + (size_t)y * (size_t)w;
        for (int x = 0; x < w; x++)
            data[texel((unsigned)x, (unsigned)(h - 1 - y), (unsigned)w)] = colour[row[x]];
    }
    C3D_TexFlush(&t->tex);
    C3D_TexSetFilter(&t->tex, GPU_NEAREST, GPU_NEAREST);
    GPU_TEXTURE_WRAP_PARAM wrap = repeat ? GPU_REPEAT : GPU_CLAMP_TO_EDGE;
    C3D_TexSetWrap(&t->tex, wrap, wrap);
    return t;
}

void hwb_tex_free(hw_tex_t *t)
{
    wait_drawn();
    C3D_TexDelete(&t->tex);
    free(t);
}

/* Where the picture goes: 4:3 for tall pixels, and shrunk if it doesn't fit. */
static void screen_rect(int w, int h, int *left, int *top, int *dw, int *dh)
{
    *dw = w;
    *dh = w * 5 == h * 8 ? w * 3 / 4 : h;
    if (*dw > SCREEN_W3D) {
        *dh = *dh * SCREEN_W3D / *dw;
        *dw = SCREEN_W3D;
    }
    if (*dh > SCREEN_H3D) {
        *dw = *dw * SCREEN_H3D / *dh;
        *dh = SCREEN_H3D;
    }
    *left = (SCREEN_W3D - *dw) / 2;
    *top = (SCREEN_H3D - *dh) / 2;
}

/* Draws into a part of the screen. The target is on its side: its x runs from
   the screen's bottom to its top, its y from the right to the left. */
static void viewport(int left, int top, int w, int h)
{
    C3D_SetViewport((u32)(SCREEN_H3D - top - h), (u32)(SCREEN_W3D - left - w), (u32)h, (u32)w);
}

/* The rows of the projection: from x right, y up, z ahead. For an eye, the
   camera is moved by `shift` to the left (to the right if it is negative) and
   the picture moved back so that what is `converge` away stays in the middle. */
static void project(float tx, float ty, float n, float f, float shift, float converge)
{
    C3D_FVUnifSet(GPU_VERTEX_SHADER, loc_projection + 0, 0.0f, 1.0f / ty, 0.0f, 0.0f);
    C3D_FVUnifSet(GPU_VERTEX_SHADER, loc_projection + 1, -1.0f / tx, 0.0f, shift / (converge * tx), -shift / tx);
    /* The chip's depth goes from -w, near, to 0, far. */
    C3D_FVUnifSet(GPU_VERTEX_SHADER, loc_projection + 2, 0.0f, 0.0f, n / (f - n), -n * f / (f - n));
    C3D_FVUnifSet(GPU_VERTEX_SHADER, loc_projection + 3, 0.0f, 0.0f, 1.0f, 0.0f);
}

void hwb_begin(const hw_frame_t *f)
{
    begin_frame();
    int left, top, dw, dh;
    screen_rect(f->fb_w, f->fb_h, &left, &top, &dw, &dh);
    view_left = left, view_top = top, view_w = dw, view_h = f->view_h * dh / f->fb_h;
    view_frame = *f;
    stereo = f->eye > 0.0f && two_eyes();
    eye_shift = f->eye;
    eye_converge = f->converge;
    viewport(left, top, dw, view_h);
    project(f->tx, f->ty, f->znear, f->zfar, stereo ? eye_shift : 0.0f, eye_converge);
    has_view = true;
}

/* Draws vertices already in the buffer. */
static bool smooth; /* textures: smoothed, not as they are (the menu's Textures) */

void plat_gpu_smooth(bool on) { smooth = on; }

static void issue(const draw_t *d)
{
    if (d->blend) {
        C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_SRC_ALPHA,
                       GPU_ONE_MINUS_SRC_ALPHA);
        C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_COLOR);
    } else {
        C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
        C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_ALL);
    }
    C3D_TexSetFilter(d->tex, smooth ? GPU_LINEAR : GPU_NEAREST, smooth ? GPU_LINEAR : GPU_NEAREST);
    C3D_TexBind(0, d->tex);
    C3D_DrawArrays(GPU_TRIANGLES, d->first, d->count);
}

void hwb_draw(const hw_tex_t *t, const hw_vertex_t *v, int count, bool blend)
{
    if (nverts + count > MAX_VERTS)
        return;
    memcpy(verts + nverts, v, (size_t)count * sizeof *v);
    draw_t d = { (C3D_Tex *)&t->tex, nverts, count, blend };
    nverts += count;
    if (!stereo) {
        issue(&d);
    } else if (ndraws < MAX_DRAWS) {
        draws[ndraws++] = d; /* made for each eye, when the picture is */
    }
}

/* The 3D view, once the vertices are all in: for the eye `eye`. */
static void draw_view_for(int eye)
{
    viewport(view_left, view_top, view_w, view_h);
    project(view_frame.tx, view_frame.ty, view_frame.znear, view_frame.zfar, eye ? -eye_shift : eye_shift,
            eye_converge);
    for (int i = 0; i < ndraws; i++)
        issue(&draws[i]);
}

/* What the second eye is drawn on, from the start. */
static void draw_on_right(void)
{
    C3D_RenderTargetClear(target_right, C3D_CLEAR_ALL, 0x000000FF, 0);
    C3D_FrameDrawOn(target_right);
    setup_state();
}

void hwb_end(void)
{
    /* The frame stays open for the picture over it: n3ds_present. */
}

#ifdef FJ_TEST_DIR
/* One eye's 3D view, copied out of its target untiled, as a PPM. */
static bool save_eye(C3D_RenderTarget *from, const char *path)
{
    static u32 *out;
    const u32 bytes = SCREEN_W3D * SCREEN_H3D * 4;
    if (!out && !(out = linearAlloc(bytes)))
        return false;
    C3D_SyncDisplayTransfer((u32 *)from->frameBuf.colorBuf, GX_BUFFER_DIM(SCREEN_H3D, SCREEN_W3D), out,
                            GX_BUFFER_DIM(SCREEN_H3D, SCREEN_W3D),
                            GX_TRANSFER_OUT_TILED(0) | GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) |
                                GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGBA8));
    GSPGPU_InvalidateDataCache(out, bytes);
    FILE *f = fopen(path, "wb");
    if (!f)
        return false;
    fprintf(f, "P6 %d %d 255\n", view_w, view_h);
    static uint8_t row[SCREEN_W3D * 3];
    for (int y = 0; y < view_h; y++) {
        for (int x = 0; x < view_w; x++) { /* on its side, as the screen is */
            u32 c = out[(view_left + x) * SCREEN_H3D + (SCREEN_H3D - 1 - (view_top + y))];
            row[x * 3] = (uint8_t)(c >> 24);
            row[x * 3 + 1] = (uint8_t)(c >> 16);
            row[x * 3 + 2] = (uint8_t)(c >> 8);
        }
        fwrite(row, 3, (size_t)view_w, f);
    }
    fclose(f);
    return true;
}

/* With two pictures the right one is saved too, in shots-right/ beside shots/. */
bool hwb_shot(const char *path)
{
    const bool both = stereo;
    if (both) { /* the view is still to be drawn: for each eye */
        draw_view_for(0);
        draw_on_right();
        draw_view_for(1);
        stereo = false;
        ndraws = 0;
    }
    /* Draw what there is, wait for it, and copy the targets out. */
    GSPGPU_FlushDataCache(verts, (u32)nverts * sizeof *verts);
    C3D_FrameEnd(0);
    in_frame = false;
    wait_drawn();
    bool ok = save_eye(target, path);
    const char *dir = strstr(path, "shots/");
    if (both && dir) {
        char right[300];
        snprintf(right, sizeof right, "%.*sshots-right/%s", (int)(dir - path), path, dir + 6);
        ok = save_eye(target_right, right) && ok;
    }
    return ok;
}
#endif

void n3ds_present(const uint8_t *framebuffer, int w, int h, const uint32_t lut[256], int view_rows,
                  const uint8_t *dim, uint8_t key)
{
    if (w > PIC_W || h > PIC_H)
        return;
    begin_frame(); /* waits too: the picture's texture is free to write */
    if (!has_view)
        view_rows = 0;

    uint16_t colour[256];
    for (int i = 0; i < 256; i++)
        colour[i] = rgba5551(lut[i] >> 16 & 0xFF, lut[i] >> 8 & 0xFF, lut[i] & 0xFF);
    uint16_t *data = picture.data;
    for (int y = 0; y < h; y++) {
        const uint8_t *row = framebuffer + (size_t)y * (size_t)w;
        for (int x = 0; x < w; x++) {
            uint16_t c = colour[row[x]];
            if (row[x] == key && y < view_rows) /* see-through; a menu box, every other pixel black */
                c = dim && dim[y * w + x] && ((x ^ y) & 1) ? 1 : 0;
            data[texel((unsigned)x, (unsigned)(PIC_H - 1 - y), PIC_W)] = c;
        }
    }
    C3D_TexFlush(&picture);

    /* A quad over the whole picture, 1 away: with tx = ty = 1 that is from
       -1 to 1 both ways. */
    int left, top, dw, dh;
    screen_rect(w, h, &left, &top, &dw, &dh);
    float u = (float)w / PIC_W, v = (float)h / PIC_H;
    const uint32_t white = 0xFFFFFFFFu;
    const hw_vertex_t quad[6] = {
        { 0, 0, white, -1, 1, 1 },  { u, 0, white, 1, 1, 1 },  { u, v, white, 1, -1, 1 },
        { 0, 0, white, -1, 1, 1 },  { u, v, white, 1, -1, 1 }, { 0, v, white, -1, -1, 1 },
    };
    const int quad_first = nverts;
    const bool have_quad = nverts + 6 <= MAX_VERTS;
    if (have_quad) {
        memcpy(verts + nverts, quad, sizeof quad);
        nverts += 6;
    }
    /* With the slider up there is a picture for each eye, the 3D view (kept
       until now) and this over it, the same in both: at the screen's depth. */
    const bool both = stereo || (!has_view && two_eyes());
    for (int eye = 0; eye < (both ? 2 : 1); eye++) {
        if (eye)
            draw_on_right();
        if (stereo)
            draw_view_for(eye);
        viewport(left, top, dw, dh);
        project(1.0f, 1.0f, 0.5f, 2.0f, 0.0f, 1.0f);
        if (!have_quad)
            continue;
        C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
        C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
        C3D_TexBind(0, &picture);
        C3D_DrawArrays(GPU_TRIANGLES, quad_first, 6);
    }
    stereo = false;
    ndraws = 0;

    GSPGPU_FlushDataCache(verts, (u32)nverts * sizeof *verts);
    C3D_FrameEnd(0);
    in_frame = has_view = false;
}
