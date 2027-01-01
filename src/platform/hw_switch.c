/* The Switch's side of hw.h, with deko3d (Nintendo's own graphics API, in devkitPro's libnx package). While it is
   on, everything on the screen is drawn here: hw_scene.c's triangles for the 3D view, and then the rest of the
   picture over it, in one frame. plat_switch.c has given up the system's framebuffer for the swapchain made here
   (there is only one graphics context on the window).

   What it takes of deko3d: one queue, a swapchain of two 1280x720 images with a depth buffer, four shaders
   (src/platform/switch_shaders, compiled by uam at build time and built into the program), and two descriptor
   sets, one for the textures and one for the two samplers (repeat, clamp). Everything a frame needs is made
   once, in two sets (the one being drawn by the graphics chip and the one being recorded), each protected by a
   fence: vertices, commands, uniforms and the picture's staging memory.

   Textures are RGBA8, with alpha 0 where the palette index is 255: the shader leaves those texels out, so they
   do not count for the depth test either. Walls, floors and sprites are lit by vertex. The 2D picture (menus,
   status bar, what the software renderer draws) is the game's 8-bit picture turned into RGBA on the CPU every
   frame and drawn as one rectangle over the 3D view, with its key colour see-through in the rows of the view. */

#include "hw.h"
#include "../render.h"

#ifdef FJ_HW

#include <deko3d.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>

#define FB_W        out_w       /* the screen: 720p, or 1080p (switch_set_output) */
#define FB_H        out_h
#define NFB         2           /* the images of the swapchain */
#define NSETS       2           /* frames in flight */
#define MAX_TEX     2048        /* texture descriptors (one more is the picture's) */
#define PIC_ID      MAX_TEX
#define VTX_BYTES   (4 * 1024 * 1024)
#define CMD_BYTES   (2 * 1024 * 1024)
#define MAX_DRAWS   8192
#define UNI_SCENE   0x000
#define UNI_PICTURE 0x100
#define STATIC_CMD  (128 * 1024)
#define UP_CMD      (64 * 1024)
#define STAGE_TEX   (HW_PIXELS * 4)

#define IMAGES      (MAX_TEX + 3)   /* the textures, the picture, and the 3D view (colour and distance) */
#define OFF_COLOR   (MAX_TEX + 1)
#define OFF_DIST    (MAX_TEX + 2)
#define UNI_POST    0x200
#define SAMPLERS    3           /* 0 repeat, 1 clamp (both as the options say), 2 the picture's (clamp, crisp) */
#define STAGE_MIPS  (STAGE_TEX * 2)

/* Which way up and round things come out: nothing is turned (clip space x runs right and y up, as tried on a console).
   HWFLIP.TXT in the game's folder (four digits, 3D x, 3D y, picture x, picture y: 1 turns it, 0 doesn't) overrides
   that, for trying. */
static int flip_sx = 0, flip_sy = 0, flip_px = 0, flip_py = 0;

/* The options: how textures are sampled (0 crisp, 1 balanced, 2 smooth) and whether they have mipmaps. */
static int opt_tex;
static bool opt_mips, opt_fx, opt_aa, opt_motion;

const int hwb_max_tex = 512;

extern const unsigned char hw_shader_scene_vsh[], hw_shader_scene_fsh[], hw_shader_picture_vsh[], hw_shader_picture_fsh[],
    hw_shader_scene_fx_fsh[], hw_shader_post_fsh[], hw_shader_postms_fsh[];
extern const unsigned hw_shader_scene_vsh_size, hw_shader_scene_fsh_size, hw_shader_picture_vsh_size,
    hw_shader_picture_fsh_size, hw_shader_scene_fx_fsh_size, hw_shader_post_fsh_size, hw_shader_postms_fsh_size;

struct hw_tex {
    DkMemBlock mem;
    DkImage image;
    uint32_t id;
    bool repeat;
};

typedef struct {
    DkMemBlock vtx, cmd, uni, stage;
    uint32_t vtx_used, stage_size;
    int ndraws;
    DkFence fence;
    bool fenced;
} frame_set_t;

static DkDevice dev;
static DkQueue queue;
static DkSwapchain swap;
static int out_w = 1280, out_h = 720;

void switch_set_output(int w, int h)
{
    out_w = w;
    out_h = h;
}

static DkMemBlock fb_mem, depth_mem, code_mem, desc_mem, static_mem, up_mem, tex_stage, shot_mem, picture_mem;
static DkImage fb_image[NFB], depth_image, picture_image;
static DkCmdList bind_list[NFB];
static DkCmdBuf static_cmd, up_cmd, frame_cmd;
static DkShader sh_scene_v, sh_scene_f, sh_pic_v, sh_pic_f, sh_scene_fx_f, sh_post_f, sh_postms_f;

/* The 3D view drawn off the screen, for the effects and the antialiasing (4 samples a pixel): its colour, the distance
   of each pixel (for the effects), and, with the antialiasing, a depth buffer of its own. */
static DkMemBlock off_color_mem, off_dist_mem, off_depth_mem;
static DkImage off_color, off_dist, off_depth;
static bool off_ok, off_ms, off_has_dist; /* what is built */
static bool off_frame;                    /* this frame's 3D view goes there */
static bool scene_pending;                /* ... and its first list is made, waiting for the second */
static DkCmdList scene_list;
static DkMultisampleState ms_1x, ms_4x;
static DkColorWriteState cw_blend;        /* (the distance is not written by what is see-through) */
static float post_mx, post_my, post_focal;
static int post_vx, post_vy, post_vw, post_vh;
static frame_set_t sets[NSETS];
static int cur;
static bool in_frame, has_view, ready;
static int picture_w, picture_h;
static uint16_t free_ids[MAX_TEX];
static int nfree, next_id;

/* The 3D pass in the frame being recorded. */
static int view_x, view_y, view_w, view_h;
static const hw_tex_t *bound_tex;
static bool cur_blend;
static float proj_scale_x, proj_scale_y;

static DkRasterizerState rast;
static DkColorState color_plain, color_blend;
static DkBlendState blend_state;
static DkColorWriteState color_write;
static DkDepthStencilState depth_solid, depth_soft, depth_off;
static const DkVtxAttribState attribs[] = {
    { 0, 0, offsetof(hw_vertex_t, x), DkVtxAttribSize_3x32, DkVtxAttribType_Float, 0 },
    { 0, 0, offsetof(hw_vertex_t, u), DkVtxAttribSize_2x32, DkVtxAttribType_Float, 0 },
    { 0, 0, offsetof(hw_vertex_t, color), DkVtxAttribSize_4x8, DkVtxAttribType_Unorm, 0 },
};
static const DkVtxBufferState vtx_buffer = { sizeof(hw_vertex_t), 0 };

static uint32_t align_up(uint64_t n, uint32_t a)
{
    return (uint32_t)((n + a - 1) / a * a);
}

static DkMemBlock make_block(uint64_t size, uint32_t flags)
{
    DkMemBlockMaker m;
    dkMemBlockMakerDefaults(&m, dev, align_up(size, DK_MEMBLOCK_ALIGNMENT));
    m.flags = flags;
    return dkMemBlockCreate(&m);
}

static void kill_block(DkMemBlock *b)
{
    if (*b)
        dkMemBlockDestroy(*b);
    *b = NULL;
}

static DkGpuAddr gpu(DkMemBlock b)
{
    return dkMemBlockGetGpuAddr(b);
}

static void *cpu(DkMemBlock b)
{
    return dkMemBlockGetCpuAddr(b);
}

static bool load_shader(DkShader *sh, const unsigned char *data, unsigned size, uint32_t *offset)
{
    uint32_t at = *offset;
    *offset += align_up(size, DK_SHADER_CODE_ALIGNMENT);
    if (*offset > dkMemBlockGetSize(code_mem))
        return false;
    memcpy((uint8_t *)cpu(code_mem) + at, data, size);
    DkShaderMaker sm;
    dkShaderMakerDefaults(&sm, code_mem, at);
    dkShaderInitialize(sh, &sm);
    return dkShaderIsValid(sh);
}

/* Starts a list in the upload command buffer (textures, descriptors, the picture's image): the caller
   records, then upload_done runs it and waits. */
static void upload_begin(void)
{
    dkCmdBufClear(up_cmd);
    dkCmdBufAddMemory(up_cmd, up_mem, 0, UP_CMD);
}

static void upload_done(void)
{
    dkQueueSubmitCommands(queue, dkCmdBufFinishList(up_cmd));
    dkQueueWaitIdle(queue);
}

static void write_image_descriptor(DkCmdBuf cmd, uint32_t id, const DkImage *image)
{
    DkImageView view;
    DkImageDescriptor desc;
    dkImageViewDefaults(&view, image);
    dkImageDescriptorInitialize(&desc, &view, false, false);
    dkCmdBufPushData(cmd, gpu(desc_mem) + (DkGpuAddr)id * sizeof desc, &desc, sizeof desc);
}

/* The samplers: 0 repeats, 1 clamps (what the walls and sprites use, sampled as the options say), 2 is the picture's. */
static void write_samplers(DkCmdBuf cmd)
{
    const DkGpuAddr samplers = gpu(desc_mem) + (DkGpuAddr)IMAGES * sizeof(DkImageDescriptor);
    for (int i = 0; i < SAMPLERS; i++) {
        DkSampler s;
        DkSamplerDescriptor sd;
        dkSamplerDefaults(&s);
        DkWrapMode wrap = i == 0 ? DkWrapMode_Repeat : DkWrapMode_ClampToEdge;
        s.wrapMode[0] = s.wrapMode[1] = s.wrapMode[2] = wrap;
        if (i < 2 && opt_tex > 0) {
            s.minFilter = s.magFilter = DkFilter_Linear;
            if (opt_mips) {
                s.mipFilter = opt_tex == 2 ? DkMipFilter_Linear : DkMipFilter_Nearest;
                if (opt_tex == 2)
                    s.maxAnisotropy = 8.0f;
            }
        } else if (i < 2 && opt_mips) {
            s.mipFilter = DkMipFilter_Nearest; /* crisp, but not shimmering far off */
        }
        dkSamplerDescriptorInitialize(&sd, &s);
        dkCmdBufPushData(cmd, samplers + (DkGpuAddr)i * sizeof sd, &sd, sizeof sd);
    }
}

static void offscreen_update(void);

void hwb_set_motion(bool on)
{
    opt_motion = on;
    if (ready)
        offscreen_update();
}

bool hwb_set_options(int texmode, bool mips, bool effects, bool antialias)
{
    const bool remake = mips != opt_mips;
    const bool changed = remake || texmode != opt_tex;
    opt_tex = texmode;
    opt_mips = mips;
    opt_fx = effects;
    opt_aa = antialias;
    if (ready)
        offscreen_update();
    if (changed && ready) {
        upload_begin();
        write_samplers(up_cmd);
        dkCmdBufBarrier(up_cmd, DkBarrier_Full, DkInvalidateFlags_Descriptors);
        upload_done();
    }
    return remake; /* the textures are made with or without their mipmaps: they are made again */
}

static void free_everything(void);

/* HWFLIP.TXT (see flip_sx): read once, when the renderer starts. */
static void read_flips(void)
{
    FILE *f = fopen("sdmc:/switch/fjones/HWFLIP.TXT", "rb");
    if (f) {
        char d[4] = { '0', '0', '0', '0' };
        if (fread(d, 1, 4, f) == 4) {
            flip_sx = d[0] == '1';
            flip_sy = d[1] == '1';
            flip_px = d[2] == '1';
            flip_py = d[3] == '1';
        }
        fclose(f);
    }
    fprintf(stderr, "hw: flips 3D x%d y%d, picture x%d y%d; textures %d, mipmaps %d\n", flip_sx, flip_sy, flip_px, flip_py,
            opt_tex, (int)opt_mips);
}

bool hwb_init(void)
{
    ready = false;
    read_flips();
    fprintf(stderr, "hw: device\n");
    DkDeviceMaker dm;
    dkDeviceMakerDefaults(&dm);
    dev = dkDeviceCreate(&dm);
    if (!dev)
        return false;
    fprintf(stderr, "hw: queue\n");
    DkQueueMaker qm;
    dkQueueMakerDefaults(&qm, dev);
    qm.flags = DkQueueFlags_Graphics;
    queue = dkQueueCreate(&qm);
    if (!queue) {
        free_everything();
        return false;
    }

    fprintf(stderr, "hw: images\n");
    /* The screen: the swapchain's images, and a depth buffer. */
    DkImageLayoutMaker lm;
    DkImageLayout fb_layout, depth_layout;
    dkImageLayoutMakerDefaults(&lm, dev);
    lm.flags = DkImageFlags_UsageRender | DkImageFlags_UsagePresent | DkImageFlags_HwCompression;
    lm.format = DkImageFormat_RGBA8_Unorm;
    lm.dimensions[0] = FB_W;
    lm.dimensions[1] = FB_H;
    dkImageLayoutInitialize(&fb_layout, &lm);
    uint32_t fb_size = align_up(dkImageLayoutGetSize(&fb_layout), dkImageLayoutGetAlignment(&fb_layout));
    dkImageLayoutMakerDefaults(&lm, dev);
    lm.flags = DkImageFlags_UsageRender | DkImageFlags_HwCompression;
    lm.format = DkImageFormat_Z24S8;
    lm.dimensions[0] = FB_W;
    lm.dimensions[1] = FB_H;
    dkImageLayoutInitialize(&depth_layout, &lm);
    fb_mem = make_block((uint64_t)NFB * fb_size, DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image);
    depth_mem = make_block(dkImageLayoutGetSize(&depth_layout), DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image);
    if (!fb_mem || !depth_mem) {
        free_everything();
        return false;
    }
    DkImage const *fbs[NFB];
    for (int i = 0; i < NFB; i++) {
        dkImageInitialize(&fb_image[i], &fb_layout, fb_mem, (uint32_t)i * fb_size);
        fbs[i] = &fb_image[i];
    }
    dkImageInitialize(&depth_image, &depth_layout, depth_mem, 0);
    fprintf(stderr, "hw: swapchain\n");
    DkSwapchainMaker sm;
    dkSwapchainMakerDefaults(&sm, dev, nwindowGetDefault(), fbs, NFB);
    swap = dkSwapchainCreate(&sm);
    if (!swap) {
        free_everything();
        return false;
    }

    fprintf(stderr, "hw: shaders\n");
    /* The shaders. */
    code_mem = make_block(256 * 1024, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_Code);
    uint32_t at = 0;
    if (!code_mem || !load_shader(&sh_scene_v, hw_shader_scene_vsh, hw_shader_scene_vsh_size, &at) ||
        !load_shader(&sh_scene_f, hw_shader_scene_fsh, hw_shader_scene_fsh_size, &at) ||
        !load_shader(&sh_pic_v, hw_shader_picture_vsh, hw_shader_picture_vsh_size, &at) ||
        !load_shader(&sh_pic_f, hw_shader_picture_fsh, hw_shader_picture_fsh_size, &at) ||
        !load_shader(&sh_scene_fx_f, hw_shader_scene_fx_fsh, hw_shader_scene_fx_fsh_size, &at) ||
        !load_shader(&sh_post_f, hw_shader_post_fsh, hw_shader_post_fsh_size, &at) ||
        !load_shader(&sh_postms_f, hw_shader_postms_fsh, hw_shader_postms_fsh_size, &at)) {
        free_everything();
        return false;
    }

    fprintf(stderr, "hw: memory\n");
    /* Memory and command buffers. */
    const uint32_t shared = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached;
    static_mem = make_block(STATIC_CMD, shared);
    up_mem = make_block(UP_CMD, shared);
    tex_stage = make_block(STAGE_MIPS, shared);
    desc_mem = make_block((uint64_t)(IMAGES + SAMPLERS) * sizeof(DkImageDescriptor), shared);
    bool ok = static_mem && up_mem && tex_stage && desc_mem;
    for (int i = 0; i < NSETS && ok; i++) {
        sets[i].vtx = make_block(VTX_BYTES, shared);
        sets[i].cmd = make_block(CMD_BYTES, shared);
        sets[i].uni = make_block(0x1000, shared);
        ok = sets[i].vtx && sets[i].cmd && sets[i].uni;
    }
    DkCmdBufMaker cm;
    dkCmdBufMakerDefaults(&cm, dev);
    static_cmd = dkCmdBufCreate(&cm);
    up_cmd = dkCmdBufCreate(&cm);
    frame_cmd = dkCmdBufCreate(&cm);
    if (!ok || !static_cmd || !up_cmd || !frame_cmd) {
        free_everything();
        return false;
    }

    fprintf(stderr, "hw: states\n");
    /* The states that never change. */
    dkRasterizerStateDefaults(&rast);
    rast.cullMode = DkFace_None;
    dkColorStateDefaults(&color_plain);
    color_blend = color_plain;
    dkColorStateSetBlendEnable(&color_blend, 0, true);
    dkBlendStateDefaults(&blend_state);
    dkColorWriteStateDefaults(&color_write);
    dkDepthStencilStateDefaults(&depth_solid);
    depth_solid.depthCompareOp = DkCompareOp_Lequal;
    depth_soft = depth_solid; /* blended things don't hide what is behind them */
    depth_soft.depthWriteEnable = false;
    depth_off = depth_solid;
    depth_off.depthTestEnable = false;
    depth_off.depthWriteEnable = false;
    cw_blend = color_write;
    dkColorWriteStateSetMask(&cw_blend, 1, 0);
    dkMultisampleStateDefaults(&ms_1x);
    ms_4x = ms_1x;
    ms_4x.mode = ms_4x.rasterizerMode = DkMsMode_4x;
    {
        const DkSampleLocation loc[4] = { { 0.375f, 0.125f }, { 0.875f, 0.375f }, { 0.125f, 0.625f }, { 0.625f, 0.875f } };
        dkMultisampleStateSetLocations(&ms_4x, loc, 4);
    }

    fprintf(stderr, "hw: setup lists\n");
    /* Once: the samplers, and the lists that bind each image of the swapchain. */
    dkCmdBufAddMemory(static_cmd, static_mem, 0, STATIC_CMD);
    write_samplers(static_cmd);
    DkCmdList setup = dkCmdBufFinishList(static_cmd);
    fprintf(stderr, "hw: samplers recorded\n");
    for (int i = 0; i < NFB; i++) {
        DkImageView color, depth;
        dkImageViewDefaults(&color, &fb_image[i]);
        dkImageViewDefaults(&depth, &depth_image);
        dkCmdBufBindRenderTarget(static_cmd, &color, &depth);
        bind_list[i] = dkCmdBufFinishList(static_cmd);
    }
    fprintf(stderr, "hw: submit setup\n");
    dkQueueSubmitCommands(queue, setup);
    fprintf(stderr, "hw: wait setup\n");
    dkQueueWaitIdle(queue);
    fprintf(stderr, "hw: setup done\n");

    fprintf(stderr, "hw: done\n");
    nfree = next_id = 0;
    cur = 0;
    in_frame = has_view = false;
    picture_w = picture_h = 0;
    bound_tex = NULL;
    off_ok = off_frame = scene_pending = false;
    ready = true;
    offscreen_update();
    return true;
}

static void free_everything(void)
{
    if (queue)
        dkQueueWaitIdle(queue);
    if (frame_cmd)
        dkCmdBufDestroy(frame_cmd);
    if (up_cmd)
        dkCmdBufDestroy(up_cmd);
    if (static_cmd)
        dkCmdBufDestroy(static_cmd);
    frame_cmd = up_cmd = static_cmd = NULL;
    for (int i = 0; i < NSETS; i++) {
        kill_block(&sets[i].vtx);
        kill_block(&sets[i].cmd);
        kill_block(&sets[i].uni);
        kill_block(&sets[i].stage);
        sets[i].stage_size = 0;
        sets[i].fenced = false;
    }
    kill_block(&off_color_mem);
    kill_block(&off_dist_mem);
    kill_block(&off_depth_mem);
    off_ok = false;
    kill_block(&picture_mem);
    kill_block(&shot_mem);
    kill_block(&tex_stage);
    kill_block(&desc_mem);
    kill_block(&up_mem);
    kill_block(&static_mem);
    kill_block(&code_mem);
    if (swap)
        dkSwapchainDestroy(swap);
    swap = NULL;
    kill_block(&depth_mem);
    kill_block(&fb_mem);
    if (queue)
        dkQueueDestroy(queue);
    queue = NULL;
    if (dev)
        dkDeviceDestroy(dev);
    dev = NULL;
    picture_w = picture_h = 0;
}

void hwb_shutdown(void)
{
    if (!ready)
        return;
    ready = false;
    in_frame = false;
    free_everything();
}

/* --- textures -------------------------------------------------------------------------------------- */

hw_tex_t *hwb_tex_new(const uint8_t *pixels, int w, int h, const gfx_color pal[256], bool repeat)
{
    if (!ready || (!nfree && next_id >= MAX_TEX) || (long)w * h > HW_PIXELS)
        return NULL;
    hw_tex_t *t = calloc(1, sizeof *t);
    if (!t)
        return NULL;
    int levels = 1;
    if (opt_mips)
        for (int m = w > h ? w : h; m > 1 && levels < 9; m >>= 1)
            levels++;
    DkImageLayoutMaker lm;
    DkImageLayout layout;
    dkImageLayoutMakerDefaults(&lm, dev);
    lm.flags = 0;
    lm.format = DkImageFormat_RGBA8_Unorm;
    lm.dimensions[0] = (uint32_t)w;
    lm.dimensions[1] = (uint32_t)h;
    lm.mipLevels = (uint32_t)levels;
    dkImageLayoutInitialize(&layout, &lm);
    t->mem = make_block(align_up(dkImageLayoutGetSize(&layout), dkImageLayoutGetAlignment(&layout)),
                        DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image);
    if (!t->mem) {
        free(t);
        return NULL;
    }
    t->id = nfree ? free_ids[--nfree] : (uint32_t)next_id++;
    t->repeat = repeat;
    dkImageInitialize(&t->image, &layout, t->mem, 0);

    uint32_t lut[256];
    for (int i = 0; i < 256; i++) /* red in the lowest byte */
        lut[i] = 0xFF000000u | (uint32_t)pal[i].b << 16 | (uint32_t)pal[i].g << 8 | pal[i].r;
    lut[0xFF] = 0;
    uint32_t *out = cpu(tex_stage);
    for (int i = 0; i < w * h; i++)
        out[i] = lut[pixels[i]];
    if (opt_tex > 0 || levels > 1) {
        /* Filtered, a hole's black would creep into the edge of what is next to it: holes take the colour of
           the nearest texel to the left (or the right) in their row. */
        for (int y = 0; y < w * h; y += w) {
            uint32_t last = 0;
            for (int x = w - 1; x >= 0; x--)
                if (pixels[y + x] != 0xFF)
                    last = out[y + x] & 0xFFFFFFu;
            for (int x = 0; x < w; x++) {
                if (pixels[y + x] != 0xFF)
                    last = out[y + x] & 0xFFFFFFu;
                else
                    out[y + x] = last;
            }
        }
    }
    /* The mipmaps, one after the other after the picture: each texel the mean of four, in proportion to their alpha. */
    size_t level_at[9] = { 0 };
    {
        int lw = w, lh = h;
        size_t at = (size_t)w * h;
        for (int l = 1; l < levels; l++) {
            const int nw = lw > 1 ? lw / 2 : 1, nh = lh > 1 ? lh / 2 : 1;
            const uint32_t *in = out + level_at[l - 1];
            uint32_t *dst = out + at;
            level_at[l] = at;
            for (int y = 0; y < nh; y++)
                for (int x = 0; x < nw; x++) {
                    unsigned sum[4] = { 0, 0, 0, 0 }, weight = 0;
                    for (int k = 0; k < 4; k++) {
                        const int sx = x * 2 + (k & 1 && lw > 1), sy = y * 2 + (k >> 1 && lh > 1);
                        const uint32_t p = in[sy * lw + sx], a = p >> 24;
                        sum[0] += (p & 0xFF) * a;
                        sum[1] += (p >> 8 & 0xFF) * a;
                        sum[2] += (p >> 16 & 0xFF) * a;
                        sum[3] += a;
                        weight += a;
                    }
                    uint32_t r = 0, g = 0, b = 0;
                    if (weight) {
                        r = sum[0] / weight;
                        g = sum[1] / weight;
                        b = sum[2] / weight;
                    }
                    dst[y * nw + x] = r | g << 8 | b << 16 | (sum[3] / 4) << 24;
                }
            at += (size_t)nw * nh;
            lw = nw;
            lh = nh;
        }
    }

    static int made;
    if (made < 2)
        fprintf(stderr, "hw: first texture (%d): %dx%d\n", made, w, h);
    made++;
    upload_begin();
    for (int l = 0; l < levels; l++) {
        DkImageView view;
        DkCopyBuf src = { gpu(tex_stage) + (DkGpuAddr)level_at[l] * 4, 0, 0 };
        DkImageRect rect = { 0, 0, 0, (uint32_t)(w >> l > 0 ? w >> l : 1), (uint32_t)(h >> l > 0 ? h >> l : 1), 1 };
        dkImageViewDefaults(&view, &t->image);
        view.mipLevelOffset = (uint8_t)l;
        view.mipLevelCount = 1;
        dkCmdBufCopyBufferToImage(up_cmd, &src, &view, &rect, 0);
    }
    write_image_descriptor(up_cmd, t->id, &t->image);
    dkCmdBufBarrier(up_cmd, DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_Descriptors);
    upload_done();
    if (made <= 2)
        fprintf(stderr, "hw: texture made\n");
    return t;
}

void hwb_tex_free(hw_tex_t *t)
{
    if (!t)
        return;
    if (queue)
        dkQueueWaitIdle(queue); /* the chip may still be drawing with it */
    kill_block(&t->mem);
    free_ids[nfree++] = (uint16_t)t->id;
    free(t);
}

/* --- frames ---------------------------------------------------------------------------------------- */

/* Where the picture goes on the screen: all of it if it is 16:9, else 4:3 (the 320x200 picture has tall
   pixels), in the middle. */
static void screen_rect(int w, int h, int *left, int *top, int *dw, int *dh)
{
    *top = 0;
    *dh = FB_H;
    *dw = FB_W;
    *left = 0;
    if (w * FB_H != h * FB_W) {
        *dw = FB_H * 4 / 3;
        *left = (FB_W - *dw) / 2;
    }
}

static void bind_sets(DkCmdBuf cmd)
{
    dkCmdBufBindImageDescriptorSet(cmd, gpu(desc_mem), IMAGES);
    dkCmdBufBindSamplerDescriptorSet(cmd, gpu(desc_mem) + (DkGpuAddr)IMAGES * sizeof(DkImageDescriptor), SAMPLERS);
}

static void set_viewport(int x, int y, int w, int h)
{
    DkViewport vp = { (float)x, (float)y, (float)w, (float)h, 0.0f, 1.0f };
    DkScissor sc = { (uint32_t)x, (uint32_t)y, (uint32_t)w, (uint32_t)h };
    dkCmdBufSetViewports(frame_cmd, 0, &vp, 1);
    dkCmdBufSetScissors(frame_cmd, 0, &sc, 1);
}

/* (Re)makes what the effects and the antialiasing draw into, or lets it go when they are all off. */
static bool make_target(DkImage *img, DkMemBlock *mem, DkImageFormat fmt, bool ms)
{
    DkImageLayoutMaker lm;
    DkImageLayout layout;
    dkImageLayoutMakerDefaults(&lm, dev);
    lm.flags = DkImageFlags_UsageRender;
    lm.format = fmt;
    lm.type = ms ? DkImageType_2DMS : DkImageType_2D;
    lm.msMode = ms ? DkMsMode_4x : DkMsMode_1x;
    lm.dimensions[0] = FB_W;
    lm.dimensions[1] = FB_H;
    dkImageLayoutInitialize(&layout, &lm);
    *mem = make_block(align_up(dkImageLayoutGetSize(&layout), dkImageLayoutGetAlignment(&layout)),
                      DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image);
    if (!*mem)
        return false;
    dkImageInitialize(img, &layout, *mem, 0);
    return true;
}

static void offscreen_update(void)
{
    const bool want = opt_fx || opt_aa || opt_motion;
    if (!ready || in_frame)
        return; /* (not while a frame is being made: the next call does it) */
    if (off_ok && want && off_ms == opt_aa && off_has_dist == opt_fx)
        return;
    dkQueueWaitIdle(queue);
    kill_block(&off_color_mem);
    kill_block(&off_dist_mem);
    kill_block(&off_depth_mem);
    off_ok = false;
    if (!want)
        return;
    off_ms = opt_aa;
    off_has_dist = opt_fx;
    bool ok = make_target(&off_color, &off_color_mem, DkImageFormat_RGBA8_Unorm, off_ms);
    if (ok && off_has_dist)
        ok = make_target(&off_dist, &off_dist_mem, DkImageFormat_R32_Float, off_ms);
    if (ok && off_ms)
        ok = make_target(&off_depth, &off_depth_mem, DkImageFormat_Z24S8, true);
    if (!ok) {
        fprintf(stderr, "hw: no memory for the effects' pictures\n");
        kill_block(&off_color_mem);
        kill_block(&off_dist_mem);
        kill_block(&off_depth_mem);
        return;
    }
    upload_begin();
    write_image_descriptor(up_cmd, OFF_COLOR, &off_color);
    write_image_descriptor(up_cmd, OFF_DIST, off_has_dist ? &off_dist : &off_color);
    dkCmdBufBarrier(up_cmd, DkBarrier_Full, DkInvalidateFlags_Descriptors);
    upload_done();
    off_ok = true;
    fprintf(stderr, "hw: effects' pictures made (%s, distances %s)\n", off_ms ? "4 samples" : "1 sample",
            off_has_dist ? "yes" : "no");
}

static void begin_frame(bool off)
{
    if (in_frame)
        return;
    frame_set_t *fs = &sets[cur];
    if (fs->fenced) {
        dkFenceWait(&fs->fence, -1);
        fs->fenced = false;
    }
    fs->vtx_used = 0;
    fs->ndraws = 0;
    dkCmdBufClear(frame_cmd);
    dkCmdBufAddMemory(frame_cmd, fs->cmd, 0, CMD_BYTES);
    bind_sets(frame_cmd);
    dkCmdBufBarrier(frame_cmd, DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_Descriptors);
    set_viewport(0, 0, FB_W, FB_H);
    off_frame = off;
    scene_pending = false;
    if (off) {
        DkImageView c0, c1, d;
        dkImageViewDefaults(&c0, &off_color);
        if (off_has_dist)
            dkImageViewDefaults(&c1, &off_dist);
        dkImageViewDefaults(&d, off_ms ? &off_depth : &depth_image);
        const DkImageView *cols[2] = { &c0, &c1 };
        dkCmdBufBindRenderTargets(frame_cmd, cols, off_has_dist ? 2 : 1, &d);
        dkCmdBufBindMultisampleState(frame_cmd, off_ms ? &ms_4x : &ms_1x);
        set_viewport(0, 0, FB_W, FB_H);
        dkCmdBufClearColorFloat(frame_cmd, 0, DkColorMask_RGBA, 0.0f, 0.0f, 0.0f, 1.0f);
        if (off_has_dist)
            dkCmdBufClearColorFloat(frame_cmd, 1, DkColorMask_RGBA, 1.0e6f, 0.0f, 0.0f, 0.0f);
        dkCmdBufClearDepthStencil(frame_cmd, true, 1.0f, 0xFF, 0);
    } else {
        dkCmdBufBindMultisampleState(frame_cmd, &ms_1x);
        dkCmdBufClearColorFloat(frame_cmd, 0, DkColorMask_RGBA, 0.0f, 0.0f, 0.0f, 1.0f);
        dkCmdBufClearDepthStencil(frame_cmd, true, 1.0f, 0xFF, 0);
    }
    in_frame = true;
    has_view = false;
    bound_tex = NULL;
}

/* The frame's commands go to the chip, with the image of the swapchain they draw on, and it is shown
   (present) or not. Returns the image's slot. */
static int submit_frame(bool present)
{
    static int frames; /* what the first frames do goes to the log (FJLOG.TXT): if the console stops, it says where */
    frame_set_t *fs = &sets[cur];
    if (frames < 3)
        fprintf(stderr, "hw: frame %d: %d draws, %u bytes of vertices\n", frames, fs->ndraws, (unsigned)fs->vtx_used);
    DkCmdList list = dkCmdBufFinishList(frame_cmd);
    if (frames < 3)
        fprintf(stderr, "hw: frame %d: acquiring\n", frames);
    int slot = dkQueueAcquireImage(queue, swap);
    if (frames < 3)
        fprintf(stderr, "hw: frame %d: slot %d, submitting\n", frames, slot);
    if (scene_pending) /* the 3D view first, off the screen */
        dkQueueSubmitCommands(queue, scene_list);
    scene_pending = false;
    dkQueueSubmitCommands(queue, bind_list[slot]);
    dkQueueSubmitCommands(queue, list);
    dkQueueSignalFence(queue, &fs->fence, true);
    fs->fenced = true;
    if (present)
        dkQueuePresentImage(queue, swap, slot);
    cur = (cur + 1) % NSETS;
    in_frame = false;
    if (frames < 3)
        fprintf(stderr, "hw: frame %d: shown\n", frames);
    frames++;
    return slot;
}

void hwb_begin(const hw_frame_t *f)
{
    if (!ready)
        return;
    offscreen_update();
    begin_frame(off_ok && !r_split.on); /* (the effects work on one view: a split screen is drawn without them) */
    frame_set_t *fs = &sets[cur];
    int left, top, dw, dh;
    screen_rect(f->fb_w, f->fb_h, &left, &top, &dw, &dh);
    view_x = left;
    view_y = top;
    view_w = dw;
    view_h = f->view_h * dh / f->fb_h;
    set_viewport(view_x + f->view_x * dw / f->fb_w, view_y + f->view_y * dh / f->fb_h, f->view_w * dw / f->fb_w,
                 view_h);
    const int drawn_h = view_h;
    view_h += f->view_y * dh / f->fb_h; /* (hwb_shot: down to the last view drawn) */

    /* clip x = x / tx, y = y / ty (up the screen), z = z * a + b (0 to 1), w = z */
    const float n = f->znear, z = f->zfar;
    const float proj[4] = { (flip_sx ? -1.0f : 1.0f) / f->tx, (flip_sy ? -1.0f : 1.0f) / f->ty, z / (z - n),
                            -z * n / (z - n) };
    DkGpuAddr uni = gpu(fs->uni);
    dkCmdBufPushConstants(frame_cmd, uni + UNI_SCENE, 0x100, 0, sizeof proj, proj);
    dkCmdBufBindUniformBuffer(frame_cmd, DkStage_Vertex, 0, uni + UNI_SCENE, 0x100);
    post_vx = view_x;
    post_vy = view_y;
    post_vw = view_w;
    post_vh = drawn_h;
    post_focal = (float)drawn_h * 0.5f / f->ty;
    {
        /* the turn since the last frame, as pixels (quick turns only smear a little: at most 4% of the width) */
        const float focal = (float)view_w * 0.5f / f->tx;
        float mx = f->dyaw * focal, my = f->dpitch * focal;
        const float len = sqrtf(mx * mx + my * my), most = 0.04f * (float)view_w;
        if (len > most) {
            mx *= most / len;
            my *= most / len;
        }
        post_mx = mx * 0.7f;
        post_my = my * 0.7f;
    }
    const DkShader *shaders[] = { &sh_scene_v, off_frame && off_has_dist ? &sh_scene_fx_f : &sh_scene_f };
    dkCmdBufBindShaders(frame_cmd, DkStageFlag_GraphicsMask, shaders, 2);
    dkCmdBufBindRasterizerState(frame_cmd, &rast);
    dkCmdBufBindColorState(frame_cmd, &color_plain);
    dkCmdBufBindColorWriteState(frame_cmd, &color_write);
    dkCmdBufBindBlendState(frame_cmd, 0, &blend_state);
    dkCmdBufBindDepthStencilState(frame_cmd, &depth_solid);
    dkCmdBufBindVtxAttribState(frame_cmd, attribs, 3);
    dkCmdBufBindVtxBufferState(frame_cmd, &vtx_buffer, 1);
    cur_blend = false;
    bound_tex = NULL;
    has_view = true;
}

void hwb_draw(const hw_tex_t *t, const hw_vertex_t *v, int count, bool blend)
{
    frame_set_t *fs = &sets[cur];
    if (!ready || !in_frame || !has_view || count < 3)
        return;
    const uint32_t bytes = (uint32_t)count * sizeof *v;
    if (fs->vtx_used + bytes > VTX_BYTES || fs->ndraws >= MAX_DRAWS)
        return; /* more than a frame has room for: left out */
    memcpy((uint8_t *)cpu(fs->vtx) + fs->vtx_used, v, bytes);
    if (blend != cur_blend) {
        cur_blend = blend;
        dkCmdBufBindColorState(frame_cmd, blend ? &color_blend : &color_plain);
        dkCmdBufBindColorWriteState(frame_cmd, blend ? &cw_blend : &color_write);
        dkCmdBufBindDepthStencilState(frame_cmd, blend ? &depth_soft : &depth_solid);
    }
    if (t != bound_tex) {
        bound_tex = t;
        dkCmdBufBindTexture(frame_cmd, DkStage_Fragment, 0, dkMakeTextureHandle(t->id, t->repeat ? 0 : 1));
    }
    dkCmdBufBindVtxBuffer(frame_cmd, 0, gpu(fs->vtx) + fs->vtx_used, bytes);
    dkCmdBufDraw(frame_cmd, DkPrimitive_Triangles, (uint32_t)(count / 3 * 3), 1, 0, 0);
    fs->vtx_used = align_up(fs->vtx_used + bytes, 16);
    fs->ndraws++;
}

void hwb_end(void)
{
    /* The frame stays open for the picture over it: switch_present. Off the screen, what is drawn so far is one list,
       to run before the screen's. */
    if (ready && in_frame && off_frame && !scene_pending) {
        scene_list = dkCmdBufFinishList(frame_cmd);
        scene_pending = true;
    }
}

#ifdef FJ_TEST_DIR
/* The 3D view, read back from the image it was drawn on, as a PPM. */
bool hwb_shot(const char *path)
{
    if (!ready || !in_frame || !has_view || off_frame)
        return false;
    const int w = view_w, h = view_h, x = view_x, y = view_y;
    int slot = submit_frame(false);
    if (!shot_mem)
        shot_mem = make_block((uint64_t)FB_W * FB_H * 4, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
    if (!shot_mem)
        return false;
    upload_begin();
    DkImageView view;
    DkImageRect rect = { (uint32_t)x, (uint32_t)y, 0, (uint32_t)w, (uint32_t)h, 1 };
    DkCopyBuf dst = { gpu(shot_mem), 0, 0 };
    dkImageViewDefaults(&view, &fb_image[slot]);
    dkCmdBufBarrier(up_cmd, DkBarrier_Full, 0);
    dkCmdBufCopyImageToBuffer(up_cmd, &view, &rect, &dst, 0);
    upload_done();
    dkQueuePresentImage(queue, swap, slot);
    FILE *f = fopen(path, "wb");
    if (!f)
        return false;
    fprintf(f, "P6 %d %d 255\n", w, h);
    const uint8_t *in = cpu(shot_mem);
    static uint8_t row[1920 * 3];
    for (int j = 0; j < h; j++) {
        for (int i = 0; i < w; i++) {
            row[i * 3] = in[((size_t)j * w + i) * 4];
            row[i * 3 + 1] = in[((size_t)j * w + i) * 4 + 1];
            row[i * 3 + 2] = in[((size_t)j * w + i) * 4 + 2];
        }
        fwrite(row, 3, (size_t)w, f);
    }
    fclose(f);
    return true;
}
#endif

/* --- the picture ----------------------------------------------------------------------------------- */

static bool ensure_picture(int w, int h)
{
    if (w == picture_w && h == picture_h)
        return true;
    DkImageLayoutMaker lm;
    DkImageLayout layout;
    dkQueueWaitIdle(queue);
    kill_block(&picture_mem);
    picture_w = picture_h = 0;
    dkImageLayoutMakerDefaults(&lm, dev);
    lm.flags = 0;
    lm.format = DkImageFormat_RGBA8_Unorm;
    lm.dimensions[0] = (uint32_t)w;
    lm.dimensions[1] = (uint32_t)h;
    dkImageLayoutInitialize(&layout, &lm);
    picture_mem = make_block(align_up(dkImageLayoutGetSize(&layout), dkImageLayoutGetAlignment(&layout)),
                             DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image);
    if (!picture_mem)
        return false;
    dkImageInitialize(&picture_image, &layout, picture_mem, 0);
    upload_begin();
    write_image_descriptor(up_cmd, PIC_ID, &picture_image);
    dkCmdBufBarrier(up_cmd, DkBarrier_Full, DkInvalidateFlags_Descriptors);
    upload_done();
    picture_w = w;
    picture_h = h;
    return true;
}

void switch_present(const uint8_t *framebuffer, int w, int h, const gfx_color pal[256], int view_rows,
                    const uint8_t *dim, uint8_t key, bool vsync)
{
    (void)vsync;
    if (!ready)
        return;
    begin_frame(false);
    frame_set_t *fs = &sets[cur];
    if (scene_pending) {
        /* The effects: the picture off the screen (and its distances) into the one on it. */
        bind_sets(frame_cmd);
        dkCmdBufBarrier(frame_cmd, DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_Descriptors);
        dkCmdBufBindMultisampleState(frame_cmd, &ms_1x);
        set_viewport(0, 0, FB_W, FB_H);
        dkCmdBufClearColorFloat(frame_cmd, 0, DkColorMask_RGBA, 0.0f, 0.0f, 0.0f, 1.0f);
        DkScissor sc = { (uint32_t)post_vx, (uint32_t)post_vy, (uint32_t)post_vw, (uint32_t)post_vh };
        dkCmdBufSetScissors(frame_cmd, 0, &sc, 1);
        const float quad[8] = { -1.0f, -1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f };
        const float post[16] = { (float)post_vw, (float)post_vh, opt_fx && off_has_dist ? 1.0f : 0.0f, post_focal,
                                 0.75f, 0.55f, 0.32f, 0.0f,
                                 post_mx, post_my, 0.0f, opt_motion ? 1.0f : 0.0f,
                                 (float)post_vx, (float)post_vy, 0.0f, 0.0f };
        DkGpuAddr uni = gpu(fs->uni);
        dkCmdBufPushConstants(frame_cmd, uni + UNI_PICTURE, 0x100, 0, sizeof quad, quad);
        dkCmdBufBindUniformBuffer(frame_cmd, DkStage_Vertex, 0, uni + UNI_PICTURE, 0x100);
        dkCmdBufPushConstants(frame_cmd, uni + UNI_POST, 0x100, 0, sizeof post, post);
        dkCmdBufBindUniformBuffer(frame_cmd, DkStage_Fragment, 0, uni + UNI_POST, 0x100);
        const DkShader *shaders[] = { &sh_pic_v, off_ms ? &sh_postms_f : &sh_post_f };
        dkCmdBufBindShaders(frame_cmd, DkStageFlag_GraphicsMask, shaders, 2);
        dkCmdBufBindRasterizerState(frame_cmd, &rast);
        dkCmdBufBindColorState(frame_cmd, &color_plain);
        dkCmdBufBindColorWriteState(frame_cmd, &color_write);
        dkCmdBufBindBlendState(frame_cmd, 0, &blend_state);
        dkCmdBufBindDepthStencilState(frame_cmd, &depth_off);
        dkCmdBufBindTexture(frame_cmd, DkStage_Fragment, 0, dkMakeTextureHandle(OFF_COLOR, 2));
        dkCmdBufBindTexture(frame_cmd, DkStage_Fragment, 1, dkMakeTextureHandle(OFF_DIST, 2));
        dkCmdBufDraw(frame_cmd, DkPrimitive_Triangles, 6, 1, 0, 0);
        dkCmdBufBarrier(frame_cmd, DkBarrier_Full, 0);
    }
    if (!has_view)
        view_rows = 0;
    if (view_rows > h)
        view_rows = h;
    const uint32_t bytes = (uint32_t)(w * h * 4);
    if (fs->stage_size < bytes) { /* (this set's last frame is done: begin_frame waited for it) */
        kill_block(&fs->stage);
        fs->stage = make_block(bytes, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
        fs->stage_size = fs->stage ? align_up(bytes, DK_MEMBLOCK_ALIGNMENT) : 0;
    }
    if (fs->stage && ensure_picture(w, h)) {
        uint32_t lut[256];
        for (int i = 0; i < 256; i++)
            lut[i] = 0xFF000000u | (uint32_t)pal[i].b << 16 | (uint32_t)pal[i].g << 8 | pal[i].r;
        uint32_t *out = cpu(fs->stage);
        const int view = w * view_rows;
        for (int i = 0; i < view; i++) { /* the key colour is see-through over the view (where dim says, darkened) */
            uint8_t p = framebuffer[i];
            out[i] = p == key ? (dim && dim[i] ? 0xB2000000u : 0u) : lut[p];
        }
        for (int i = view; i < w * h; i++)
            out[i] = lut[framebuffer[i]];

        DkImageView view_img;
        DkCopyBuf src = { gpu(fs->stage), 0, 0 };
        DkImageRect rect = { 0, 0, 0, (uint32_t)w, (uint32_t)h, 1 };
        dkImageViewDefaults(&view_img, &picture_image);
        dkCmdBufBarrier(frame_cmd, DkBarrier_Full, 0);
        dkCmdBufCopyBufferToImage(frame_cmd, &src, &view_img, &rect, 0);
        dkCmdBufBarrier(frame_cmd, DkBarrier_Full, DkInvalidateFlags_Image);

        int left, top, dw, dh;
        screen_rect(w, h, &left, &top, &dw, &dh);
        set_viewport(0, 0, FB_W, FB_H);
        /* the rectangle in clip space (y up the screen: the top of the picture is the high y), the picture's texels */
        float x0 = (float)left * 2.0f / FB_W - 1.0f, x1 = (float)(left + dw) * 2.0f / FB_W - 1.0f;
        float y0 = 1.0f - (float)top * 2.0f / FB_H, y1 = 1.0f - (float)(top + dh) * 2.0f / FB_H;
        if (flip_px) {
            const float s = x0;
            x0 = x1;
            x1 = s;
        }
        if (flip_py) {
            const float s = y0;
            y0 = y1;
            y1 = s;
        }
        const float quad[8] = { x0, y0, x1, y1, 0.0f, 0.0f, 1.0f, 1.0f };
        DkGpuAddr uni = gpu(fs->uni);
        dkCmdBufPushConstants(frame_cmd, uni + UNI_PICTURE, 0x100, 0, sizeof quad, quad);
        dkCmdBufBindUniformBuffer(frame_cmd, DkStage_Vertex, 0, uni + UNI_PICTURE, 0x100);
        const DkShader *shaders[] = { &sh_pic_v, &sh_pic_f };
        dkCmdBufBindShaders(frame_cmd, DkStageFlag_GraphicsMask, shaders, 2);
        dkCmdBufBindRasterizerState(frame_cmd, &rast);
        dkCmdBufBindColorState(frame_cmd, &color_blend);
        dkCmdBufBindColorWriteState(frame_cmd, &color_write);
        dkCmdBufBindBlendState(frame_cmd, 0, &blend_state);
        dkCmdBufBindDepthStencilState(frame_cmd, &depth_off);
        dkCmdBufBindTexture(frame_cmd, DkStage_Fragment, 0, dkMakeTextureHandle(PIC_ID, 2));
        dkCmdBufDraw(frame_cmd, DkPrimitive_Triangles, 6, 1, 0, 0);
    }
    submit_frame(true);
    has_view = false;
}

#endif /* FJ_HW */
