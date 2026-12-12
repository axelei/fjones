/* See gpu.h. The level's geometry is rebuilt every frame from the sectors
   (so doors, lifts and lights move as they do in the software renderer) and
   drawn in one call: walls from the segs, floors and ceilings from the
   subsectors' polygons, textured from one atlas of all the level's textures
   and flats, lit as the software light tables do. */

#include "gpu.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "gfx.h"
#include "gpu_shaders.h"
#include "level.h"
#include "ambient.h"
#include "marks.h"
#include "play.h"
#include "r_local.h"
#include "render.h"

typedef struct {
    float x, y, z;
    float u, v;
    float rx, ry, rw, rh; /* the texture's rectangle in the atlas */
    float light;
    float alpha;
} vertex_gpu;

typedef struct {
    float m[16];
    float atlas[4];
} vert_uniform;

#define MAX_LIGHTS 16
typedef struct {
    float atlas_size[4];
    float tint[4];
    float light_pos[MAX_LIGHTS][4];
    float light_col[MAX_LIGHTS][4];
} frag_uniform;

typedef struct {
    float x, y, w, h;
} rect_f;

static SDL_GPUDevice *device;
static SDL_Window *gpu_window;
static SDL_Renderer *gpu_renderer;
static SDL_GPUGraphicsPipeline *pipeline;
static SDL_GPUSampler *sampler;
static SDL_GPUTexture *atlas_tex;
static int atlas_w, atlas_h;
static rect_f *tex_rect, *flat_rect;
static int num_tex_rects, num_flat_rects;

static SDL_GPUTexture *scene_gpu, *depth_gpu;
static SDL_Texture *scene_tex;
static int scene_w, scene_h;

static SDL_GPUBuffer *vbuf;
static SDL_GPUTransferBuffer *tbuf;
static Uint32 vbuf_size;
typedef struct {
    vertex_gpu *v;
    int n, cap;
} vlist;
static vlist world, sprites, trans; /* walls and floors (the level's atlas); sprites, decals and marks (theirs) */

#define SPR_ATLAS 2048
#define SPR_SLOTS (1024 * NUMTRANSLATIONS) /* MAX_SPRITES of r_data.c */
static unsigned spr_reset_count;
static SDL_GPUTexture *spr_tex;
static rect_f spr_rect[SPR_SLOTS];   /* by sprite number * NUMTRANSLATIONS + translation: w == 0: not in yet */
static int spr_x, spr_y, spr_row;    /* where the next sprite goes in the atlas */
typedef struct {
    int x, y, w, h;
    uint32_t *pixels;
} pending_t;
static pending_t *pend;
static int num_pend, max_pend;

/* The convex floor of each subsector, found once per level. */
static float *poly_xy;      /* x, y pairs, all the polygons one after the other */
static int *poly_start;     /* per subsector: first pair, and ... */
static int *poly_count;     /* ... how many */
static int poly_total;

static bool ok;
static bool smooth;

void gpu_set_filter(bool on)
{
    smooth = on;
}

static SDL_GPUGraphicsPipeline *sky_pipeline, *blend_pipeline;
static bool use_mips = true;

void gpu_set_mips(bool on)
{
    use_mips = on;
}
static SDL_GPUTexture *sky_tex;
static int sky_w, sky_h;

typedef struct {
    float fwd[4], right[4], up[4], params[4], size[4];
} sky_uniform;

/* --- shaders and pipeline -------------------------------------------------- */

static SDL_GPUShader *make_shader(SDL_GPUShaderStage stage, const unsigned char *spv, size_t spv_size,
                                  const unsigned char *msl, size_t msl_size, Uint32 samplers, Uint32 uniforms)
{
    SDL_GPUShaderCreateInfo info;
    SDL_zero(info);
    SDL_GPUShaderFormat have = SDL_GetGPUShaderFormats(device);
    if (have & SDL_GPU_SHADERFORMAT_SPIRV) {
        info.code = spv;
        info.code_size = spv_size;
        info.entrypoint = "main";
        info.format = SDL_GPU_SHADERFORMAT_SPIRV;
    } else if (have & SDL_GPU_SHADERFORMAT_MSL) {
        info.code = msl;
        info.code_size = msl_size;
        info.entrypoint = "main0";
        info.format = SDL_GPU_SHADERFORMAT_MSL;
    } else {
        return NULL;
    }
    info.stage = stage;
    info.num_samplers = samplers;
    info.num_uniform_buffers = uniforms;
    return SDL_CreateGPUShader(device, &info);
}

static bool make_pipeline(void)
{
    SDL_GPUShader *vs = make_shader(SDL_GPU_SHADERSTAGE_VERTEX, scene_vert_spv, sizeof scene_vert_spv,
                                    scene_vert_msl, sizeof scene_vert_msl, 0, 1);
    SDL_GPUShader *fs = make_shader(SDL_GPU_SHADERSTAGE_FRAGMENT, scene_frag_spv, sizeof scene_frag_spv,
                                    scene_frag_msl, sizeof scene_frag_msl, 1, 1);
    if (!vs || !fs) {
        SDL_Log("GPU shaders: %s", SDL_GetError());
        return false;
    }
    SDL_GPUVertexBufferDescription vb = { .slot = 0, .pitch = sizeof(vertex_gpu),
                                          .input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX };
    SDL_GPUVertexAttribute attrs[5] = {
        { .location = 0, .buffer_slot = 0, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, .offset = 0 },
        { .location = 1, .buffer_slot = 0, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, .offset = 12 },
        { .location = 2, .buffer_slot = 0, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, .offset = 20 },
        { .location = 3, .buffer_slot = 0, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT, .offset = 36 },
        { .location = 4, .buffer_slot = 0, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT, .offset = 40 },
    };
    SDL_GPUColorTargetDescription ct;
    SDL_zero(ct);
    ct.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    SDL_GPUGraphicsPipelineCreateInfo pi;
    SDL_zero(pi);
    pi.vertex_shader = vs;
    pi.fragment_shader = fs;
    pi.vertex_input_state.vertex_buffer_descriptions = &vb;
    pi.vertex_input_state.num_vertex_buffers = 1;
    pi.vertex_input_state.vertex_attributes = attrs;
    pi.vertex_input_state.num_vertex_attributes = 5;
    pi.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    pi.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
    pi.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
    pi.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
    pi.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
    pi.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS;
    pi.depth_stencil_state.enable_depth_test = true;
    pi.depth_stencil_state.enable_depth_write = true;
    pi.target_info.color_target_descriptions = &ct;
    pi.target_info.num_color_targets = 1;
    pi.target_info.depth_stencil_format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
    pi.target_info.has_depth_stencil_target = true;
    pipeline = SDL_CreateGPUGraphicsPipeline(device, &pi);
    /* The same, blending over what is there and leaving the depth alone: for what is see-through. */
    ct.blend_state.enable_blend = true;
    ct.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
    ct.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    ct.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
    ct.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
    ct.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    ct.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
    pi.depth_stencil_state.enable_depth_write = false;
    blend_pipeline = SDL_CreateGPUGraphicsPipeline(device, &pi);
    ct.blend_state.enable_blend = false;
    pi.depth_stencil_state.enable_depth_write = true;
    SDL_ReleaseGPUShader(device, vs);
    SDL_ReleaseGPUShader(device, fs);
    if (!pipeline || !blend_pipeline) {
        SDL_Log("GPU pipeline: %s", SDL_GetError());
        return false;
    }
    {
        SDL_GPUShader *svs = make_shader(SDL_GPU_SHADERSTAGE_VERTEX, sky_vert_spv, sizeof sky_vert_spv,
                                         sky_vert_msl, sizeof sky_vert_msl, 0, 0);
        SDL_GPUShader *sfs = make_shader(SDL_GPU_SHADERSTAGE_FRAGMENT, sky_frag_spv, sizeof sky_frag_spv,
                                         sky_frag_msl, sizeof sky_frag_msl, 1, 1);
        if (!svs || !sfs) {
            SDL_Log("GPU sky shaders: %s", SDL_GetError());
            return false;
        }
        SDL_GPUGraphicsPipelineCreateInfo sp = pi;
        sp.vertex_shader = svs;
        sp.fragment_shader = sfs;
        SDL_zero(sp.vertex_input_state);
        sp.depth_stencil_state.enable_depth_test = false;
        sp.depth_stencil_state.enable_depth_write = false;
        sky_pipeline = SDL_CreateGPUGraphicsPipeline(device, &sp);
        SDL_ReleaseGPUShader(device, svs);
        SDL_ReleaseGPUShader(device, sfs);
        if (!sky_pipeline) {
            SDL_Log("GPU sky pipeline: %s", SDL_GetError());
            return false;
        }
    }
    SDL_GPUSamplerCreateInfo si;
    SDL_zero(si);
    si.min_filter = si.mag_filter = SDL_GPU_FILTER_NEAREST;
    si.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
    si.address_mode_u = si.address_mode_v = si.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    sampler = SDL_CreateGPUSampler(device, &si);
    return sampler != NULL;
}

/* --- device, window, renderer ------------------------------------------------- */

bool gpu_init(SDL_Window *window, SDL_Renderer **renderer)
{
    device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_MSL, false, NULL);
    if (!device) {
        SDL_Log("No GPU device: %s", SDL_GetError());
        return false;
    }
    if (!make_pipeline()) {
        gpu_shutdown();
        return false;
    }
    *renderer = SDL_CreateGPURenderer(device, window);
    if (!*renderer) {
        SDL_Log("No GPU renderer: %s", SDL_GetError());
        gpu_shutdown();
        return false;
    }
    gpu_window = window;
    gpu_renderer = *renderer;
    SDL_Log("GPU renderer: %s", SDL_GetGPUDeviceDriver(device));
    ok = true;
    return true;
}

static void sprites_reset(void);

static void free_level(void)
{
    free(poly_xy);
    free(poly_start);
    free(poly_count);
    poly_xy = NULL;
    poly_start = poly_count = NULL;
    poly_total = 0;
    free(tex_rect);
    free(flat_rect);
    tex_rect = flat_rect = NULL;
    num_tex_rects = num_flat_rects = 0;
    if (atlas_tex && device)
        SDL_ReleaseGPUTexture(device, atlas_tex);
    atlas_tex = NULL;
    if (sky_tex && device)
        SDL_ReleaseGPUTexture(device, sky_tex);
    sky_tex = NULL;
}

void gpu_shutdown(void)
{
    r_gpu_view = NULL;
    r_gpu_level = NULL;
    free_level();
    free(world.v);
    free(sprites.v);
    world = sprites = (vlist){ 0 };
    sprites_reset();
    free(pend);
    pend = NULL;
    max_pend = 0;
    if (device) {
        if (spr_tex)
            SDL_ReleaseGPUTexture(device, spr_tex);
        spr_tex = NULL;
        if (scene_tex) {
            SDL_DestroyTexture(scene_tex);
            scene_tex = NULL;
        }
        if (scene_gpu)
            SDL_ReleaseGPUTexture(device, scene_gpu);
        if (depth_gpu)
            SDL_ReleaseGPUTexture(device, depth_gpu);
        scene_gpu = depth_gpu = NULL;
        if (vbuf)
            SDL_ReleaseGPUBuffer(device, vbuf);
        if (tbuf)
            SDL_ReleaseGPUTransferBuffer(device, tbuf);
        vbuf = NULL;
        tbuf = NULL;
        vbuf_size = 0;
        if (sampler)
            SDL_ReleaseGPUSampler(device, sampler);
        if (pipeline)
            SDL_ReleaseGPUGraphicsPipeline(device, pipeline);
        sampler = NULL;
        pipeline = NULL;
        if (sky_pipeline)
            SDL_ReleaseGPUGraphicsPipeline(device, sky_pipeline);
        sky_pipeline = NULL;
        if (blend_pipeline)
            SDL_ReleaseGPUGraphicsPipeline(device, blend_pipeline);
        blend_pipeline = NULL;
        if (gpu_renderer) {
            SDL_DestroyRenderer(gpu_renderer);
            gpu_renderer = NULL;
        }
        SDL_DestroyGPUDevice(device);
        device = NULL;
    }
    ok = false;
}

bool gpu_active(void)
{
    return ok;
}

SDL_Texture *gpu_scene_texture(void)
{
    return scene_tex;
}

/* --- the atlas ----------------------------------------------------------------- */

typedef struct {
    int x, y, row_h;
} shelf_t;

static bool shelf_place(shelf_t *s, int w, int h, int *x, int *y)
{
    if (s->x + ((w + 15) & ~15) > atlas_w) {
        s->x = 0;
        s->y += s->row_h;
        s->row_h = 0;
    }
    if (s->y + ((h + 15) & ~15) > atlas_h)
        return false;
    *x = s->x;
    *y = s->y;
    /* On a multiple of 16 in both ways, so that the smaller sizes of every picture
       (see the fragment shader) stay inside its own rectangle. */
    s->x += (w + 15) & ~15;
    if (((h + 15) & ~15) > s->row_h)
        s->row_h = (h + 15) & ~15;
    return true;
}

static uint32_t pal32(uint8_t i)
{
    const gfx_color c = gfx_base_palette[i];
    return 0xFF000000u | ((uint32_t)c.b << 16) | ((uint32_t)c.g << 8) | c.r; /* R8G8B8A8 in memory */
}

static bool upload_texture_data(SDL_GPUTexture *tex, const void *pixels, int w, int h)
{
    Uint32 size = (Uint32)w * (Uint32)h * 4;
    SDL_GPUTransferBufferCreateInfo ti = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = size };
    SDL_GPUTransferBuffer *tb = SDL_CreateGPUTransferBuffer(device, &ti);
    if (!tb)
        return false;
    void *map = SDL_MapGPUTransferBuffer(device, tb, false);
    if (!map) {
        SDL_ReleaseGPUTransferBuffer(device, tb);
        return false;
    }
    memcpy(map, pixels, size);
    SDL_UnmapGPUTransferBuffer(device, tb);
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTextureTransferInfo src = { .transfer_buffer = tb, .offset = 0 };
    SDL_GPUTextureRegion dst = { .texture = tex, .w = (Uint32)w, .h = (Uint32)h, .d = 1 };
    SDL_UploadToGPUTexture(copy, &src, &dst, false);
    SDL_EndGPUCopyPass(copy);
    SDL_SubmitGPUCommandBuffer(cmd);
    SDL_ReleaseGPUTransferBuffer(device, tb);
    return true;
}

static bool build_atlas(void)
{
    int nt = r_texture_count(), nf = r_flat_count();
    tex_rect = calloc((size_t)(nt > 0 ? nt : 1), sizeof *tex_rect);
    flat_rect = calloc((size_t)(nf > 0 ? nf : 1), sizeof *flat_rect);
    if (!tex_rect || !flat_rect)
        return false;
    num_tex_rects = nt;
    num_flat_rects = nf;

    for (int size = 1024; size <= 4096; size *= 2) {
        atlas_w = atlas_h = size;
        shelf_t shelf = { 0, 0, 0 };
        bool fits = true;
        for (int i = 0; i < nt && fits; i++) {
            int x = 0, y = 0;
            fits = shelf_place(&shelf, textures[i].width, textures[i].height, &x, &y);
            tex_rect[i] = (rect_f){ (float)x, (float)y, (float)textures[i].width, (float)textures[i].height };
        }
        for (int i = 0; i < nf && fits; i++) {
            int x = 0, y = 0;
            fits = shelf_place(&shelf, 64, 64, &x, &y);
            flat_rect[i] = (rect_f){ (float)x, (float)y, 64.0f, 64.0f };
        }
        if (fits)
            break;
        if (size == 4096)
            return false;
    }

    uint32_t *px = calloc((size_t)atlas_w * (size_t)atlas_h, sizeof *px);
    if (!px)
        return false;
    for (int i = 0; i < nt; i++) {
        const texture_t *t = &textures[i];
        int x0 = (int)tex_rect[i].x, y0 = (int)tex_rect[i].y;
        for (int col = 0; col < t->width; col++)
            for (int row = 0; row < t->height; row++)
                px[(size_t)(y0 + row) * (size_t)atlas_w + (size_t)(x0 + col)] =
                    pal32(t->pixels[col * t->height + row]);
    }
    for (int i = 0; i < nf; i++) {
        const uint8_t *f = r_flat_pixels(i);
        int x0 = (int)flat_rect[i].x, y0 = (int)flat_rect[i].y;
        for (int row = 0; row < 64; row++)
            for (int col = 0; col < 64; col++)
                px[(size_t)(y0 + row) * (size_t)atlas_w + (size_t)(x0 + col)] = pal32(f[row * 64 + col]);
    }
    SDL_GPUTextureCreateInfo ci;
    SDL_zero(ci);
    ci.type = SDL_GPU_TEXTURETYPE_2D;
    ci.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    ci.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET; /* the latter: for mipmaps */
    ci.width = (Uint32)atlas_w;
    ci.height = (Uint32)atlas_h;
    ci.layer_count_or_depth = 1;
    ci.num_levels = 5; /* 1, 1/2 ... 1/16: made here, not in DATA.PAK */
    atlas_tex = SDL_CreateGPUTexture(device, &ci);
    bool done = atlas_tex && upload_texture_data(atlas_tex, px, atlas_w, atlas_h);
    if (done) {
        SDL_GPUCommandBuffer *mc = SDL_AcquireGPUCommandBuffer(device);
        SDL_GenerateMipmapsForGPUTexture(mc, atlas_tex);
        SDL_SubmitGPUCommandBuffer(mc);
    }
    free(px);
    return done;
}

/* --- subsector floors --------------------------------------------------------- */

typedef struct {
    double x, y;
} pt;

/* Clips a polygon to the half plane where side * cross(d, p - o) >= 0. */
static int clip_poly(const pt *in, int n, pt *out, double ox, double oy, double dx, double dy, int side)
{
    int m = 0;
    for (int i = 0; i < n; i++) {
        pt a = in[i], b = in[(i + 1) % n];
        double sa = side * (dx * (a.y - oy) - dy * (a.x - ox));
        double sb = side * (dx * (b.y - oy) - dy * (b.x - ox));
        if (sa >= 0)
            out[m++] = a;
        if ((sa >= 0) != (sb >= 0)) {
            double t = sa / (sa - sb);
            out[m++] = (pt){ a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t };
        }
        if (m > 60)
            break;
    }
    return m;
}

static int poly_cap;

static void store_poly(int subsector, const pt *p, int n)
{
    if (n < 3)
        return;
    if (poly_total + n > poly_cap) {
        poly_cap = poly_cap ? poly_cap * 2 : 4096;
        while (poly_total + n > poly_cap)
            poly_cap *= 2;
        poly_xy = realloc(poly_xy, (size_t)poly_cap * 2 * sizeof *poly_xy);
        if (!poly_xy) {
            poly_cap = 0;
            return;
        }
    }
    poly_start[subsector] = poly_total;
    poly_count[subsector] = n;
    for (int i = 0; i < n; i++) {
        poly_xy[(poly_total + i) * 2] = (float)p[i].x;
        poly_xy[(poly_total + i) * 2 + 1] = (float)p[i].y;
    }
    poly_total += n;
}

/* Walks the BSP: each node cuts the region its subtree holds in two; at a
   subsector the segs' own lines cut off what is outside the level. */
static void walk(unsigned node, const pt *poly, int n, int depth)
{
    pt a[64], b[64];
    if (n < 3 || depth > 200)
        return;
    if (node & NF_SUBSECTOR) {
        int ss = (int)(node & ~NF_SUBSECTOR);
        const subsector_t *s = &subsectors[ss];
        memcpy(a, poly, (size_t)n * sizeof *a);
        for (int k = 0; k < s->numlines && n >= 3; k++) {
            const seg_t *sg = &segs[s->firstline + k];
            double x1 = sg->v1->x / 65536.0, y1 = sg->v1->y / 65536.0;
            double x2 = sg->v2->x / 65536.0, y2 = sg->v2->y / 65536.0;
            /* the front of a seg is its right: cross(d, p - v1) <= 0 */
            n = clip_poly(a, n, b, x1, y1, x2 - x1, y2 - y1, -1);
            memcpy(a, b, (size_t)n * sizeof *a);
        }
        store_poly(ss, a, n);
        return;
    }
    const node_t *nd = &nodes[node];
    double ox = nd->x / 65536.0, oy = nd->y / 65536.0, dx = nd->dx / 65536.0, dy = nd->dy / 65536.0;
    for (int side = 0; side < 2; side++) {
        /* child 0 is the right side (cross <= 0), child 1 the left (cross >= 0) */
        int m = clip_poly(poly, n, b, ox, oy, dx, dy, side ? 1 : -1);
        pt copy[64];
        memcpy(copy, b, (size_t)m * sizeof *copy);
        walk(nd->children[side], copy, m, depth + 1);
    }
}

static void build_polys(void)
{
    poly_start = calloc((size_t)(numsubsectors > 0 ? numsubsectors : 1), sizeof *poly_start);
    poly_count = calloc((size_t)(numsubsectors > 0 ? numsubsectors : 1), sizeof *poly_count);
    poly_xy = NULL;
    poly_cap = poly_total = 0;
    if (!poly_start || !poly_count || numnodes <= 0)
        return;
    double lo_x = 1e30, lo_y = 1e30, hi_x = -1e30, hi_y = -1e30;
    for (int i = 0; i < numvertices; i++) {
        double x = vertices[i].x / 65536.0, y = vertices[i].y / 65536.0;
        lo_x = fmin(lo_x, x); hi_x = fmax(hi_x, x);
        lo_y = fmin(lo_y, y); hi_y = fmax(hi_y, y);
    }
    pt box[4] = { { lo_x - 64, lo_y - 64 }, { hi_x + 64, lo_y - 64 }, { hi_x + 64, hi_y + 64 }, { lo_x - 64, hi_y + 64 } };
    walk(level_root_node(), box, 4, 0);
}

/* The level has been loaded: its textures and flats become the atlas, its
   subsectors their floors. */
static void build_sky(void)
{
    if (skytexture < 0)
        return;
    const texture_t *t = &textures[skytexture];
    SDL_GPUTextureCreateInfo ci;
    SDL_zero(ci);
    ci.type = SDL_GPU_TEXTURETYPE_2D;
    ci.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    ci.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    ci.width = (Uint32)t->width;
    ci.height = (Uint32)t->height;
    ci.layer_count_or_depth = 1;
    ci.num_levels = 1;
    sky_tex = SDL_CreateGPUTexture(device, &ci);
    uint32_t *px = malloc((size_t)t->width * (size_t)t->height * 4);
    if (!sky_tex || !px) {
        free(px);
        return;
    }
    for (int col = 0; col < t->width; col++)
        for (int row = 0; row < t->height; row++)
            px[(size_t)row * (size_t)t->width + (size_t)col] = pal32(t->pixels[col * t->height + row]);
    upload_texture_data(sky_tex, px, t->width, t->height);
    free(px);
    sky_w = t->width;
    sky_h = t->height;
}

static void level_loaded(void)
{
    free_level();
    if (!device)
        return;
    if (!build_atlas())
        SDL_Log("GPU: could not build the texture atlas");
    build_polys();
    build_sky();
    sprites_reset(); /* the pictures are read in again for each level */
}

/* --- geometry ---------------------------------------------------------------------- */

static vertex_gpu *add_verts(vlist *l, int n)
{
    if (l->n + n > l->cap) {
        int cap = l->cap ? l->cap * 2 : 65536;
        while (l->n + n > cap)
            cap *= 2;
        vertex_gpu *p = realloc(l->v, (size_t)cap * sizeof *l->v);
        if (!p)
            return NULL;
        l->v = p;
        l->cap = cap;
    }
    vertex_gpu *v = l->v + l->n;
    l->n += n;
    return v;
}

static inline float fl(fixed_t v)
{
    return (float)v / 65536.0f;
}

static float put_alpha = 1.0f; /* of what is being made now */

static void put(vertex_gpu *v, float x, float y, float z, float u, float tv, rect_f r, float light)
{
    *v = (vertex_gpu){ x, y, z, u, tv, r.x, r.y, r.w, r.h, light, put_alpha };
}

/* A vertical piece from (x1, y1) to (x2, y2), between heights zb and zt; the
   texture's top edge is at world height tex_top, and u1 is its column at the
   start (u2 at the end). */
static void quad_list(vlist *l, float x1, float y1, float x2, float y2, float zb, float zt, float tex_top,
                      float u1, float u2, rect_f r, float light)
{
    vertex_gpu *v = add_verts(l, 6);
    if (!v)
        return;
    float vt = tex_top - zt, vb = tex_top - zb;
    put(&v[0], x1, y1, zt, u1, vt, r, light);
    put(&v[1], x2, y2, zt, u2, vt, r, light);
    put(&v[2], x2, y2, zb, u2, vb, r, light);
    put(&v[3], x1, y1, zt, u1, vt, r, light);
    put(&v[4], x2, y2, zb, u2, vb, r, light);
    put(&v[5], x1, y1, zb, u1, vb, r, light);
}

static void wall_quad(float x1, float y1, float x2, float y2, float zb, float zt, float tex_top, float u1,
                      float u2, rect_f r, float light)
{
    quad_list(&world, x1, y1, x2, y2, zb, zt, tex_top, u1, u2, r, light);
}

/* --- sprites: their atlas is filled as they turn up ---------------------------------- */

static uint32_t pal32_tr(uint8_t i, int tr)
{
    return pal32(tr > 0 ? r_translations[tr][i] : i);
}

static void sprites_reset(void)
{
    spr_reset_count++;
    memset(spr_rect, 0, sizeof spr_rect);
    spr_x = spr_y = spr_row = 0;
    for (int i = 0; i < num_pend; i++)
        free(pend[i].pixels);
    num_pend = 0;
}

/* Where a sprite (without SPR_FLIP) is in the atlas, putting it there first
   if it is new. NULL if there is no room or no such sprite. */
static const rect_f *sprite_slot(int num, int tr)
{
    if (num < 0 || tr < 0 || tr >= NUMTRANSLATIONS || num >= SPR_SLOTS / NUMTRANSLATIONS)
        return NULL;
    rect_f *r = &spr_rect[num * NUMTRANSLATIONS + tr];
    if (r->w > 0)
        return r;
    const sprite_t *spr = r_sprite(num);
    int w = spr->width, h = spr->height;
    if (w <= 0 || h <= 0)
        return NULL;
    int cw = w + 2, ch = h + 2; /* a clear margin round it: filtering must not reach its neighbours */
    if (spr_x + cw > SPR_ATLAS) {
        spr_x = 0;
        spr_y += spr_row;
        spr_row = 0;
    }
    if (spr_y + ch > SPR_ATLAS)
        return NULL;
    if (num_pend == max_pend) {
        int cap = max_pend ? max_pend * 2 : 64;
        pending_t *np = realloc(pend, (size_t)cap * sizeof *np);
        if (!np)
            return NULL;
        pend = np;
        max_pend = cap;
    }
    uint32_t *px = calloc((size_t)cw * (size_t)ch, sizeof *px);
    if (!px)
        return NULL;
    for (int x = 0; x < w; x++)
        for (const uint8_t *post = spr->columns[x]; *post != 0xFF; post += post[1] + 2)
            for (int y = 0; y < post[1]; y++)
                px[(size_t)(post[0] + y + 1) * (size_t)cw + (size_t)(x + 1)] = pal32_tr(post[2 + y], tr);
    pend[num_pend++] = (pending_t){ spr_x, spr_y, cw, ch, px };
    *r = (rect_f){ (float)(spr_x + 1), (float)(spr_y + 1), (float)w, (float)h };
    spr_x += cw;
    if (ch > spr_row)
        spr_row = ch;
    return r;
}

static float thing_light(const sector_t *sec)
{
    int l = sector_light(sec) + r_extralight * 16;
    return (float)(l < 0 ? 0 : l > 255 ? 255 : l);
}

typedef struct {
    float rx, ry; /* the way "right" is on the screen, along the ground */
    float vx, vy; /* the eye */
} billboard_ctx;

typedef struct {
    r_sprite_inst_t in;
    float dist;
} trans_inst;
static trans_inst *tinst;
static int ntinst, max_tinst;

typedef struct {
    float x, y, z, radius, r, g, b, dist;
} dlight;
#define MAX_CANDIDATES 96
static dlight dlights[MAX_CANDIDATES];
static int ndlights;
static float light_rgb[1024][3]; /* the colour a sprite shines, found once */
static bool light_rgb_done[1024];

/* The colour a thing shines: its brightest pixels' colour. */
static void sprite_shine(int num, float out[3])
{
    if (num < 0 || num >= 1024) {
        out[0] = out[1] = out[2] = 1;
        return;
    }
    if (!light_rgb_done[num]) {
        const sprite_t *spr = r_sprite(num);
        double sum[3] = { 0, 0, 0 }, weight = 0;
        for (int x = 0; x < spr->width; x++)
            for (const uint8_t *post = spr->columns[x]; *post != 0xFF; post += post[1] + 2)
                for (int y = 0; y < post[1]; y++) {
                    gfx_color c = gfx_base_palette[post[2 + y]];
                    double l = (c.r * 0.3 + c.g * 0.59 + c.b * 0.11) / 255.0;
                    double w = l * l * l;
                    sum[0] += c.r * w;
                    sum[1] += c.g * w;
                    sum[2] += c.b * w;
                    weight += w;
                }
        float m = 0.01f;
        for (int k = 0; k < 3; k++) {
            light_rgb[num][k] = weight > 0 ? (float)(sum[k] / weight / 255.0) : 1.0f;
            if (light_rgb[num][k] > m)
                m = light_rgb[num][k];
        }
        for (int k = 0; k < 3; k++)
            light_rgb[num][k] /= m; /* as bright as it can go */
        light_rgb_done[num] = true;
    }
    memcpy(out, light_rgb[num], sizeof light_rgb[num]);
}

static void add_light(float x, float y, float z, float radius, const float rgb[3], float strength, float vx,
                      float vy)
{
    if (ndlights >= MAX_CANDIDATES)
        return;
    dlights[ndlights++] = (dlight){ x, y, z, radius, rgb[0] * strength, rgb[1] * strength, rgb[2] * strength,
                                    (x - vx) * (x - vx) + (y - vy) * (y - vy) };
}

/* A thing stands upright, facing the way the view looks (pitch is ignored). */
static void emit_one(const r_sprite_inst_t *in, const billboard_ctx *c)
{
    bool flip = (in->sprite & SPR_FLIP) != 0;
    int num = in->sprite & ~SPR_FLIP;
    const rect_f *r = sprite_slot(num, in->translation);
    if (!r)
        return;
    const sprite_t *spr = r_sprite(num);
    float w = (float)spr->width, h = (float)spr->height;
    float lo = flip ? w - (float)spr->leftoffset : (float)spr->leftoffset;
    float px = fl(in->x), py = fl(in->y), top = fl(in->z) + (float)spr->topoffset;
    float light = in->bright ? -1.0f : thing_light(in->sector);
    quad_list(in->alpha ? &trans : &sprites, px - c->rx * lo, py - c->ry * lo, px + c->rx * (w - lo),
              py + c->ry * (w - lo), top - h, top, top, flip ? w : 0.0f, flip ? 0.0f : w, *r, light);
}

static void emit_sprite(const r_sprite_inst_t *in, void *user)
{
    const billboard_ctx *c = user;
    if (in->glow > 0) {
        const sprite_t *spr = r_sprite(in->sprite & ~SPR_FLIP);
        float rgb[3];
        sprite_shine(in->sprite & ~SPR_FLIP, rgb);
        add_light(fl(in->x), fl(in->y), fl(in->z) + (float)spr->topoffset - (float)spr->height / 2,
                  (float)in->glow * 44.0f, rgb, 0.8f, c->vx, c->vy);
    }
    if (in->alpha > 0) {
        if (ntinst == max_tinst) {
            int cap = max_tinst ? max_tinst * 2 : 128;
            trans_inst *n = realloc(tinst, (size_t)cap * sizeof *n);
            if (!n)
                return;
            tinst = n;
            max_tinst = cap;
        }
        float dx = fl(in->x) - c->vx, dy = fl(in->y) - c->vy;
        tinst[ntinst++] = (trans_inst){ *in, dx * dx + dy * dy };
        return;
    }
    emit_one(in, c);
}

static int far_first(const void *a, const void *b)
{
    float d = ((const trans_inst *)b)->dist - ((const trans_inst *)a)->dist;
    return d > 0 ? 1 : d < 0 ? -1 : 0;
}

/* The see-through things, farthest first. */
static void emit_translucent(const billboard_ctx *c)
{
    qsort(tinst, (size_t)ntinst, sizeof *tinst, far_first);
    for (int i = 0; i < ntinst; i++) {
        put_alpha = (float)tinst[i].in.alpha / 255.0f;
        emit_one(&tinst[i].in, c);
    }
    put_alpha = 1.0f;
    ntinst = 0;
}

/* A square of one colour, made in the sprite atlas when first wanted. */
static const rect_f *solid_slot(uint32_t colour)
{
    static rect_f rect;
    static uint32_t have;
    static int generation = -1;
    if (rect.w > 0 && have == colour && generation == (int)spr_reset_count)
        return &rect;
    if (spr_x + 4 > SPR_ATLAS) {
        spr_x = 0;
        spr_y += spr_row;
        spr_row = 0;
    }
    if (spr_y + 4 > SPR_ATLAS)
        return NULL;
    if (num_pend == max_pend) {
        int cap = max_pend ? max_pend * 2 : 64;
        pending_t *np = realloc(pend, (size_t)cap * sizeof *np);
        if (!np)
            return NULL;
        pend = np;
        max_pend = cap;
    }
    uint32_t *px = calloc(16, sizeof *px);
    if (!px)
        return NULL;
    for (int y = 1; y < 3; y++)
        for (int x = 1; x < 3; x++)
            px[y * 4 + x] = colour;
    pend[num_pend++] = (pending_t){ spr_x, spr_y, 4, 4, px };
    rect = (rect_f){ (float)(spr_x + 1), (float)(spr_y + 1), 2, 2 };
    spr_x += 4;
    if (spr_row < 4)
        spr_row = 4;
    have = colour;
    generation = (int)spr_reset_count;
    return &rect;
}

/* Rain and snow: where each drop is, an upright streak or a speck. */
static void emit_weather(const billboard_ctx *c)
{
    if (!numdrops)
        return;
    bool snow = weather == WEATHER_SNOW;
    const rect_f *r = solid_slot(pal32(p_drop_colour()));
    if (!r)
        return;
    put_alpha = snow ? 0.9f : 0.75f;
    float hw = snow ? 0.9f : 0.5f, len = snow ? 1.8f : 10.0f;
    for (int i = 0; i < numdrops; i++) {
        const drop_t *d = &drops[i];
        if (!d->falling)
            continue;
        float x = fl(d->x), y = fl(d->y), z = fl(d->z);
        quad_list(&trans, x - c->rx * hw, y - c->ry * hw, x + c->rx * hw, y + c->ry * hw, z - len, z, z, 0, 2, *r,
                  -1.0f);
    }
    put_alpha = 1.0f;
}

/* False if the wall under a mark has moved since it was made. */
static bool mark_in_place(const mark_t *m)
{
    return m->sector->floorheight == m->heights[0] && m->sector->ceilingheight == m->heights[1] &&
           (!m->other || (m->other->floorheight == m->heights[2] &&
                          m->other->ceilingheight == m->heights[3]));
}

/* A picture stuck on a wall: its columns A to A+w along the side (a side is
   measured from its own start, plus how far its texture has slid), its middle
   zc above the sector's floor; cut off to the wall part between zlo and zhi
   and the stretch of the side this seg covers. */
static void stick(const seg_t *sg, float slide, int num, float a, float zc, float zlo, float zhi, float light)
{
    const rect_f *r = sprite_slot(num, 0);
    if (!r)
        return;
    float x1 = fl(sg->v1->x), y1 = fl(sg->v1->y), x2 = fl(sg->v2->x), y2 = fl(sg->v2->y);
    float len = hypotf(x2 - x1, y2 - y1);
    if (len <= 0)
        return;
    float su = fl(sg->offset) + slide;
    float w = r->w, h = r->h;
    float lo = fmaxf(a, su), hi = fminf(a + w, su + len);
    if (hi <= lo)
        return;
    float t1 = (lo - su) / len, t2 = (hi - su) / len;
    float nx = (y2 - y1) / len * 0.5f, ny = -(x2 - x1) / len * 0.5f; /* the front is the right side */
    float top = zc + h / 2;
    float zt = fminf(top, zhi), zb = fmaxf(top - h, zlo);
    if (zt <= zb)
        return;
    quad_list(&sprites, x1 + (x2 - x1) * t1 + nx, y1 + (y2 - y1) * t1 + ny, x1 + (x2 - x1) * t2 + nx,
              y1 + (y2 - y1) * t2 + ny, zb, zt, top, lo - a, hi - a, *r, light);
}

/* The decals and marks of a side, on one of its wall parts (zlo to zhi). */
static void part_stickers(const seg_t *sg, const side_t *sd, float zlo, float zhi, float light)
{
    float floor_z = fl(sg->frontsector->floorheight);
    float slide = fl(r_scroll_offset(sd->scrollx));
    for (int i = 0; i < sd->numdecals; i++) {
        const decal_t *d = &sd->decals[i];
        if (d->blood && r_hide_blood)
            continue;
        int pic = d->onpic >= 0 && d->line->switchtics != 0 ? d->onpic : d->pic;
        const sprite_t *spr = r_sprite(pic);
        float a = (float)((d->x >> FRACBITS) - spr->width / 2);
        stick(sg, slide, pic, a, floor_z + fl(d->z), zlo, zhi, light);
    }
    for (const mark_t *m = sd->marks; m; m = m->next) {
        if (!mark_in_place(m) || (r_hide_blood && MARK_IS_BLOOD(m->pic)))
            continue;
        stick(sg, slide, m->sprite, (float)m->left, floor_z + fl(m->y), zlo, zhi, light);
    }
}

/* Marks on the floor: a square's worth of picture, lying flat. */
static void emit_floor_marks(void)
{
    for (int i = 0; i < NUM_MARK_SLOTS; i++) {
        const mark_t *m = &marks[i];
        if (!m->used || m->side || (r_hide_blood && MARK_IS_BLOOD(m->pic)))
            continue;
        const rect_f *r = sprite_slot(m->sprite, 0);
        if (!r)
            continue;
        const sprite_t *spr = r_sprite(m->sprite);
        float size = (float)(spr->width > spr->height ? spr->width : spr->height);
        float x0 = fl(m->x) - size / 2, y0 = fl(m->y) + size / 2;
        float z = fl(m->sector->floorheight) + 0.5f;
        float light = (float)sector_light(m->sector);
        vertex_gpu *v = add_verts(&sprites, 6);
        if (!v)
            return;
        float w = r->w, h = r->h;
        put(&v[0], x0, y0, z, 0, 0, *r, light);
        put(&v[1], x0 + w, y0, z, w, 0, *r, light);
        put(&v[2], x0 + w, y0 - h, z, w, h, *r, light);
        put(&v[3], x0, y0, z, 0, 0, *r, light);
        put(&v[4], x0 + w, y0 - h, z, w, h, *r, light);
        put(&v[5], x0, y0 - h, z, 0, h, *r, light);
    }
}

static void build_walls(void)
{
    for (int i = 0; i < numsegs; i++) {
        const seg_t *sg = &segs[i];
        const side_t *sd = sg->sidedef;
        const line_t *ld = sg->linedef;
        const sector_t *fs = sg->frontsector, *bs = sg->backsector;
        if (!sd || !fs)
            continue;
        float x1 = fl(sg->v1->x), y1 = fl(sg->v1->y), x2 = fl(sg->v2->x), y2 = fl(sg->v2->y);
        float len = hypotf(x2 - x1, y2 - y1);
        float u1 = fl(sd->textureoffset + sg->offset + r_scroll_offset(sd->scrollx));
        float u2 = u1 + len;
        float roff = fl(sd->rowoffset + r_scroll_offset(sd->scrolly));
        float light = (float)sector_light(fs);
        float fc = fl(fs->ceilingheight), ff = fl(fs->floorheight);
        if (!bs) {
            int t = sd->midtexture;
            if (t < 0 || t >= num_tex_rects)
                continue;
            float top = (ld->flags & ML_DONTPEGBOTTOM) ? ff + (float)textures[t].height : fc;
            wall_quad(x1, y1, x2, y2, ff, fc, top + roff, u1, u2, tex_rect[t], light);
            part_stickers(sg, sd, ff, fc, light);
            continue;
        }
        float bc = fl(bs->ceilingheight), bf = fl(bs->floorheight);
        bool both_sky = fs->ceilingpic == FLAT_SKY && bs->ceilingpic == FLAT_SKY;
        if (bc < fc && !both_sky && sd->toptexture >= 0 && sd->toptexture < num_tex_rects) {
            int t = sd->toptexture;
            float top = (ld->flags & ML_DONTPEGTOP) ? fc : bc + (float)textures[t].height;
            wall_quad(x1, y1, x2, y2, bc, fc, top + roff, u1, u2, tex_rect[t], light);
            part_stickers(sg, sd, bc, fc, light);
        }
        if (bf > ff && sd->bottomtexture >= 0 && sd->bottomtexture < num_tex_rects) {
            int t = sd->bottomtexture;
            float top = (ld->flags & ML_DONTPEGBOTTOM) ? fc : bf;
            wall_quad(x1, y1, x2, y2, ff, bf, top + roff, u1, u2, tex_rect[t], light);
            part_stickers(sg, sd, ff, bf, light);
        }
        if (sd->maskedpic >= 0) {
            /* A grate across the opening: hung from the lower ceiling, or standing on
               the higher floor if it is short. */
            const rect_f *r = sprite_slot(sd->maskedpic, 0);
            float top = fminf(fc, bc), bottom = fmaxf(ff, bf);
            if (r && top > bottom) {
                float tex_top = r->h <= 32 ? bottom + r->h : top;
                quad_list(&sprites, x1, y1, x2, y2, fmaxf(tex_top - r->h, bottom), fminf(tex_top, top),
                          tex_top, u1, u2, *r, light);
            }
        }
    }
}

static void build_flats(void)
{
    if (!poly_xy)
        return;
    for (int s = 0; s < numsubsectors; s++) {
        int n = poly_count[s];
        if (n < 3)
            continue;
        const sector_t *sec = subsectors[s].sector;
        const float *p = poly_xy + (size_t)poly_start[s] * 2;
        float light = (float)sector_light(sec);
        float sx = fl(r_scroll_offset(sec->scrollx)), sy = fl(r_scroll_offset(sec->scrolly));
        for (int pass = 0; pass < 2; pass++) {
            int pic = pass ? sec->ceilingpic : sec->floorpic;
            if (pic < 0 || pic >= num_flat_rects)
                continue; /* the sky, or a flat that did not load */
            float z = fl(pass ? sec->ceilingheight : sec->floorheight);
            rect_f r = flat_rect[pic];
            vertex_gpu *v = add_verts(&world, (n - 2) * 3);
            if (!v)
                return;
            for (int k = 0; k < n - 2; k++) {
                int idx[3] = { 0, k + 1, k + 2 };
                for (int c = 0; c < 3; c++) {
                    float x = p[idx[c] * 2], y = p[idx[c] * 2 + 1];
                    put(&v[k * 3 + c], x, y, z, x - sx, -y + sy, r, light);
                }
            }
        }
    }
}

/* --- the frame ---------------------------------------------------------------------- */

static bool ensure_scene(int w, int h)
{
    if (scene_tex && scene_w == w && scene_h == h)
        return true;
    if (scene_tex)
        SDL_DestroyTexture(scene_tex);
    if (scene_gpu)
        SDL_ReleaseGPUTexture(device, scene_gpu);
    if (depth_gpu)
        SDL_ReleaseGPUTexture(device, depth_gpu);
    scene_tex = NULL;
    scene_gpu = depth_gpu = NULL;
    SDL_GPUTextureCreateInfo ci;
    SDL_zero(ci);
    ci.type = SDL_GPU_TEXTURETYPE_2D;
    ci.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    ci.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    ci.width = (Uint32)w;
    ci.height = (Uint32)h;
    ci.layer_count_or_depth = 1;
    ci.num_levels = 1;
    scene_gpu = SDL_CreateGPUTexture(device, &ci);
    ci.format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
    ci.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
    depth_gpu = SDL_CreateGPUTexture(device, &ci);
    if (!scene_gpu || !depth_gpu)
        return false;
    SDL_PropertiesID p = SDL_CreateProperties();
    SDL_SetNumberProperty(p, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, SDL_PIXELFORMAT_RGBA32);
    SDL_SetNumberProperty(p, SDL_PROP_TEXTURE_CREATE_ACCESS_NUMBER, SDL_TEXTUREACCESS_TARGET);
    SDL_SetNumberProperty(p, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, w);
    SDL_SetNumberProperty(p, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, h);
    SDL_SetPointerProperty(p, SDL_PROP_TEXTURE_CREATE_GPU_TEXTURE_POINTER, scene_gpu);
    scene_tex = SDL_CreateTextureWithProperties(gpu_renderer, p);
    SDL_DestroyProperties(p);
    if (!scene_tex)
        return false;
    SDL_SetTextureScaleMode(scene_tex, SDL_SCALEMODE_LINEAR);
    scene_w = w;
    scene_h = h;
    return true;
}

/* Row-major 4x4 times a point's row, written column-major for the shader. */
static void view_proj(float out[16], double ex, double ey, double ez, double angle, double look,
                      double hfov, double aspect)
{
    double pitch = atan(look), cp = cos(pitch), sp = sin(pitch);
    double fx = cos(angle) * cp, fy = sin(angle) * cp, fz = sp;
    double rx = sin(angle), ry = -cos(angle), rz = 0;
    double ux = ry * fz - rz * fy, uy = rz * fx - rx * fz, uz = rx * fy - ry * fx; /* right x forward */
    double tx = tan(hfov / 2), ty = tx / aspect;
    double n = 4.0, f = 20000.0;
    double m[4][4] = {
        { rx / tx, ry / tx, rz / tx, -(rx * ex + ry * ey + rz * ez) / tx },
        { ux / ty, uy / ty, uz / ty, -(ux * ex + uy * ey + uz * ez) / ty },
        { f / (f - n) * fx, f / (f - n) * fy, f / (f - n) * fz,
          -f / (f - n) * (fx * ex + fy * ey + fz * ez) - n * f / (f - n) },
        { fx, fy, fz, -(fx * ex + fy * ey + fz * ez) },
    };
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 4; c++)
            out[c * 4 + r] = (float)m[r][c];
}

static bool ensure_vbuf(Uint32 size)
{
    if (vbuf && vbuf_size >= size)
        return true;
    if (vbuf)
        SDL_ReleaseGPUBuffer(device, vbuf);
    if (tbuf)
        SDL_ReleaseGPUTransferBuffer(device, tbuf);
    vbuf = NULL;
    tbuf = NULL;
    Uint32 cap = vbuf_size ? vbuf_size : 4u << 20;
    while (cap < size)
        cap *= 2;
    SDL_GPUBufferCreateInfo bi = { .usage = SDL_GPU_BUFFERUSAGE_VERTEX, .size = cap };
    SDL_GPUTransferBufferCreateInfo ti = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = cap };
    vbuf = SDL_CreateGPUBuffer(device, &bi);
    tbuf = SDL_CreateGPUTransferBuffer(device, &ti);
    vbuf_size = cap;
    return vbuf && tbuf;
}

static void render_view(fixed_t x, fixed_t y, fixed_t z, angle_t angle, fixed_t look)
{
    if (!ok || !atlas_tex)
        return;
    int win_w, win_h;
    SDL_GetWindowSizeInPixels(gpu_window, &win_w, &win_h);
    int k = win_w / r_view_w;
    if (k < 1)
        k = 1;
    if (k > 6)
        k = 6;
    int w = r_view_w * k, h = r_view_h * k;
    if (!ensure_scene(w, h))
        return;

    if (!spr_tex) {
        SDL_GPUTextureCreateInfo ci;
        SDL_zero(ci);
        ci.type = SDL_GPU_TEXTURETYPE_2D;
        ci.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        ci.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
        ci.width = ci.height = SPR_ATLAS;
        ci.layer_count_or_depth = 1;
        ci.num_levels = 1;
        spr_tex = SDL_CreateGPUTexture(device, &ci);
        if (!spr_tex)
            return;
    }

    world.n = sprites.n = trans.n = 0;
    ndlights = 0;
    build_flats();
    build_walls();
    {
        /* Things stand facing the way the view looks, whatever its pitch. */
        double a = (double)angle * (2.0 * 3.14159265358979 / 4294967296.0);
        billboard_ctx bc = { (float)sin(a), (float)-cos(a), fl(x), fl(y) };
        r_for_each_sprite(emit_sprite, &bc);
        emit_floor_marks();
        if (SDL_getenv("FJ_GPUDEMO")) { /* test: see-through and glowing things in front of the eye */
            static const char *const names[3] = { "plas1", "boom1", "tporb1" };
            static bool rained;
            if (!rained) {
                rained = true;
                weather = WEATHER_RAIN;
                numdrops = MAX_DROPS;
            }
            for (int i = 0; i < numdrops; i++) {
                drops[i].x = x + (fixed_t)(((i * 7919) % 400 - 200) * 65536);
                drops[i].y = y + (fixed_t)(((i * 104729) % 400 - 200) * 65536);
                drops[i].z = z + (fixed_t)(((i * 31) % 120 - 40) * 65536);
                drops[i].floor = 0;
                drops[i].falling = true;
            }
            for (int i = 0; i < 3; i++) {
                int num = r_sprite_num(names[i]);
                if (num < 0)
                    continue;
                r_sprite_inst_t in = { x + (fixed_t)((cos(a) * 120 + bc.rx * (i - 1) * 50) * 65536.0),
                                       y + (fixed_t)((sin(a) * 120 + bc.ry * (i - 1) * 50) * 65536.0),
                                       z - 20 * 65536, num, 0, true, 170, 3, NULL };
                emit_sprite(&in, &bc);
            }
        }
        emit_translucent(&bc);
        emit_weather(&bc);
        if (player.psp.flashtics > 0) { /* the muzzle flash */
            static const float warm[3] = { 1.0f, 0.78f, 0.45f };
            add_light(fl(x), fl(y), fl(z), 230.0f, warm, 0.7f, fl(x), fl(y));
        }
    }
    Uint32 wbytes = (Uint32)world.n * (Uint32)sizeof(vertex_gpu);
    Uint32 sbytes = (Uint32)sprites.n * (Uint32)sizeof(vertex_gpu);
    Uint32 tbytes = (Uint32)trans.n * (Uint32)sizeof(vertex_gpu);
    Uint32 bytes = wbytes + sbytes + tbytes;
    if (bytes == 0 || !ensure_vbuf(bytes))
        return;
    void *map = SDL_MapGPUTransferBuffer(device, tbuf, true);
    if (!map)
        return;
    if (wbytes)
        memcpy(map, world.v, wbytes);
    if (sbytes)
        memcpy((char *)map + wbytes, sprites.v, sbytes);
    if (tbytes)
        memcpy((char *)map + wbytes + sbytes, trans.v, tbytes);
    SDL_UnmapGPUTransferBuffer(device, tbuf);

    /* the sprites that turned up this frame go into their atlas */
    if (num_pend) {
        Uint32 total = 0;
        for (int i = 0; i < num_pend; i++)
            total += (Uint32)(pend[i].w * pend[i].h) * 4u;
        SDL_GPUTransferBufferCreateInfo ti = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = total };
        SDL_GPUTransferBuffer *tb = SDL_CreateGPUTransferBuffer(device, &ti);
        char *m = tb ? SDL_MapGPUTransferBuffer(device, tb, false) : NULL;
        if (m) {
            Uint32 off = 0;
            for (int i = 0; i < num_pend; i++) {
                Uint32 sz = (Uint32)(pend[i].w * pend[i].h) * 4u;
                memcpy(m + off, pend[i].pixels, sz);
                off += sz;
            }
            SDL_UnmapGPUTransferBuffer(device, tb);
            SDL_GPUCommandBuffer *ucmd = SDL_AcquireGPUCommandBuffer(device);
            SDL_GPUCopyPass *up = SDL_BeginGPUCopyPass(ucmd);
            off = 0;
            for (int i = 0; i < num_pend; i++) {
                SDL_GPUTextureTransferInfo src = { .transfer_buffer = tb, .offset = off,
                                                   .pixels_per_row = (Uint32)pend[i].w };
                SDL_GPUTextureRegion dst = { .texture = spr_tex, .x = (Uint32)pend[i].x, .y = (Uint32)pend[i].y,
                                             .w = (Uint32)pend[i].w, .h = (Uint32)pend[i].h, .d = 1 };
                SDL_UploadToGPUTexture(up, &src, &dst, false);
                off += (Uint32)(pend[i].w * pend[i].h) * 4u;
            }
            SDL_EndGPUCopyPass(up);
            SDL_SubmitGPUCommandBuffer(ucmd);
        }
        if (tb)
            SDL_ReleaseGPUTransferBuffer(device, tb);
        for (int i = 0; i < num_pend; i++)
            free(pend[i].pixels);
        num_pend = 0;
    }

    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTransferBufferLocation src = { .transfer_buffer = tbuf, .offset = 0 };
    SDL_GPUBufferRegion dst = { .buffer = vbuf, .offset = 0, .size = bytes };
    SDL_UploadToGPUBuffer(copy, &src, &dst, true);
    SDL_EndGPUCopyPass(copy);

    SDL_GPUColorTargetInfo ct;
    SDL_zero(ct);
    ct.texture = scene_gpu;
    ct.clear_color = (SDL_FColor){ 0.05f, 0.06f, 0.12f, 1.0f };
    ct.load_op = SDL_GPU_LOADOP_CLEAR;
    ct.store_op = SDL_GPU_STOREOP_STORE;
    SDL_GPUDepthStencilTargetInfo ds;
    SDL_zero(ds);
    ds.texture = depth_gpu;
    ds.clear_depth = 1.0f;
    ds.load_op = SDL_GPU_LOADOP_CLEAR;
    ds.store_op = SDL_GPU_STOREOP_DONT_CARE;
    ds.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
    ds.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
    SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(cmd, &ct, 1, &ds);
    vert_uniform vu;
    SDL_zero(vu);
    double hfov = (double)r_fov_degrees() * 3.14159265358979 / 180.0;
    double ang = (double)angle * (2.0 * 3.14159265358979 / 4294967296.0);
    view_proj(vu.m, fl(x), fl(y), fl(z), ang, (double)look / 65536.0, hfov, (double)r_view_w / (double)r_view_h);
    if (sky_tex && sky_pipeline) {
        double pitch = atan((double)look / 65536.0), cp = cos(pitch), sp = sin(pitch);
        double fx = cos(ang) * cp, fy = sin(ang) * cp, fz = sp, rx = sin(ang), ry = -cos(ang);
        double tx = tan(hfov / 2), ty = tx / ((double)r_view_w / (double)r_view_h);
        sky_uniform su = {
            { (float)fx, (float)fy, (float)fz, 0 },
            { (float)rx, (float)ry, 0, 0 },
            { (float)(ry * fz), (float)(-rx * fz), (float)(rx * fy - ry * fx), 0 },
            { (float)tx, (float)ty, (float)(160.0 / tx), 0 },
            { (float)sky_w, (float)sky_h, (float)gfx_tint_red / 256.0f, 0 },
        };
        SDL_BindGPUGraphicsPipeline(pass, sky_pipeline);
        SDL_GPUTextureSamplerBinding kb = { .texture = sky_tex, .sampler = sampler };
        SDL_BindGPUFragmentSamplers(pass, 0, &kb, 1);
        SDL_PushGPUFragmentUniformData(cmd, 0, &su, sizeof su);
        SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    }
    SDL_BindGPUGraphicsPipeline(pass, pipeline);
    SDL_GPUBufferBinding vb = { .buffer = vbuf, .offset = 0 };
    SDL_BindGPUVertexBuffers(pass, 0, &vb, 1);
    SDL_GPUTextureSamplerBinding sb = { .texture = atlas_tex, .sampler = sampler };
    SDL_BindGPUFragmentSamplers(pass, 0, &sb, 1);

    frag_uniform fu;
    SDL_zero(fu);
    fu.atlas_size[0] = (float)atlas_w;
    fu.atlas_size[1] = (float)atlas_h;
    fu.atlas_size[2] = smooth ? 1.0f : 0.0f;
    fu.atlas_size[3] = 1.0f;
    fu.tint[0] = (float)gfx_tint_red / 256.0f;
    fu.tint[1] = use_mips ? 1.0f : 0.0f;
    {
        /* the nearest few lights that move */
        int n = 0;
        while (n < MAX_LIGHTS && n < ndlights) {
            int best = n;
            for (int i = n + 1; i < ndlights; i++)
                if (dlights[i].dist < dlights[best].dist)
                    best = i;
            dlight t = dlights[n];
            dlights[n] = dlights[best];
            dlights[best] = t;
            fu.light_pos[n][0] = dlights[n].x;
            fu.light_pos[n][1] = dlights[n].y;
            fu.light_pos[n][2] = dlights[n].z;
            fu.light_pos[n][3] = dlights[n].radius;
            fu.light_col[n][0] = dlights[n].r;
            fu.light_col[n][1] = dlights[n].g;
            fu.light_col[n][2] = dlights[n].b;
            n++;
        }
        fu.tint[2] = (float)n;
    }
    SDL_PushGPUVertexUniformData(cmd, 0, &vu, sizeof vu);
    SDL_PushGPUFragmentUniformData(cmd, 0, &fu, sizeof fu);
    if (world.n)
        SDL_DrawGPUPrimitives(pass, (Uint32)world.n, 1, 0, 0);
    if (sprites.n) {
        SDL_GPUTextureSamplerBinding sb2 = { .texture = spr_tex, .sampler = sampler };
        SDL_BindGPUFragmentSamplers(pass, 0, &sb2, 1);
        fu.atlas_size[0] = fu.atlas_size[1] = (float)SPR_ATLAS;
        fu.atlas_size[3] = 0; /* no wrapping: they have a clear margin */
        SDL_PushGPUFragmentUniformData(cmd, 0, &fu, sizeof fu);
        SDL_DrawGPUPrimitives(pass, (Uint32)sprites.n, 1, world.n, 0);
    }
    if (trans.n && blend_pipeline) {
        SDL_BindGPUGraphicsPipeline(pass, blend_pipeline);
        SDL_DrawGPUPrimitives(pass, (Uint32)trans.n, 1, world.n + sprites.n, 0);
    }
    SDL_EndGPURenderPass(pass);
    SDL_SubmitGPUCommandBuffer(cmd);
}

/* --- save a picture (for testing without a window to look at) ------------------------- */

bool gpu_save_scene(const char *path)
{
    if (!scene_gpu)
        return false;
    Uint32 size = (Uint32)scene_w * (Uint32)scene_h * 4;
    SDL_GPUTransferBufferCreateInfo ti = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, .size = size };
    SDL_GPUTransferBuffer *tb = SDL_CreateGPUTransferBuffer(device, &ti);
    if (!tb)
        return false;
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTextureRegion src = { .texture = scene_gpu, .w = (Uint32)scene_w, .h = (Uint32)scene_h, .d = 1 };
    SDL_GPUTextureTransferInfo dst = { .transfer_buffer = tb, .offset = 0 };
    SDL_DownloadFromGPUTexture(copy, &src, &dst);
    SDL_EndGPUCopyPass(copy);
    SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    SDL_WaitForGPUFences(device, true, &fence, 1);
    SDL_ReleaseGPUFence(device, fence);
    void *map = SDL_MapGPUTransferBuffer(device, tb, false);
    bool done = false;
    if (map) {
        SDL_Surface *s = SDL_CreateSurfaceFrom(scene_w, scene_h, SDL_PIXELFORMAT_RGBA32, map, scene_w * 4);
        done = s && SDL_SaveBMP(s, path);
        SDL_DestroySurface(s);
        SDL_UnmapGPUTransferBuffer(device, tb);
    }
    SDL_ReleaseGPUTransferBuffer(device, tb);
    return done;
}

void gpu_start_hooks(void)
{
    r_gpu_view = render_view;
    r_gpu_level = level_loaded;
}
