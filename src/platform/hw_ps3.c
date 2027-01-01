/* The PS3's side of hw.h (the RSX): the 3D view is drawn straight into the screen buffer that is not being
   shown, the rest of the picture over it (plat_ps3.c calls ps3_present), and the two are shown together.
   The chip has no paletted textures, so they are made 32-bit, and swizzled, which it wraps at any of their
   sizes. With hardware off, none of this runs. */

#include "hw.h"

#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ps3_gpu.h"

/* The shader programs (ps3_shaders/, compiled by rsx-cgc and written as arrays by EmbedShaders.cmake). */
extern const unsigned char hw_shader_view_vp[], hw_shader_view_fp[];

#define MAX_VERTS 262144 /* in a frame: far more than a level shows */

/* As the chip reads it. */
typedef struct {
    float u, v;
    uint32_t color; /* bytes in the order red, green, blue, alpha */
    float x, y, z;
} vert_t;

const int hwb_max_tex = 512;

struct hw_tex {
    uint32_t *texels;
    uint32_t offset;
    int w, h;
    bool repeat;
};

static ps3_target_t screen;
static const rsxVertexProgram *vp;
static const rsxFragmentProgram *fp;
static void *vp_code;
static const rsxProgramConst *vp_proj;
static uint32_t fp_offset, depth_offset, verts_offset;
static uint8_t tex_unit;
static vert_t *verts;
static uint32_t *depth, *picture[2];
static uint32_t picture_offset[2], picture_room;
static int used, frame_no, view_lines;
static uint32_t view_x, view_w;
static bool begun; /* the buffer being drawn has been cleared and set up */
static const hw_tex_t *bound;
static uint32_t finish_ref = 1;

/* Waits for the chip to have done all it was given. */
static void idle(void)
{
    rsxFinish(screen.context, ++finish_ref);
}

/* Set up once, the first time it is wanted, and kept. */
bool hwb_init(void)
{
    static bool ready;
    if (ready)
        return true;
    if (!ps3_target(&screen))
        return false;
    vp = (const rsxVertexProgram *)hw_shader_view_vp;
    fp = (const rsxFragmentProgram *)hw_shader_view_fp;
    uint32_t vp_size = 0, fp_size = 0;
    void *fp_code = NULL;
    rsxVertexProgramGetUCode(vp, &vp_code, &vp_size);
    rsxFragmentProgramGetUCode(fp, &fp_code, &fp_size);
    vp_proj = rsxVertexProgramGetConst(vp, "proj");
    int unit = rsxFragmentProgramGetAttribIndex(fp, "tex");
    void *program = rsxMemalign(64, fp_size);
    depth = rsxMemalign(64, screen.width * screen.height * 4);
    verts = rsxMemalign(128, MAX_VERTS * sizeof *verts);
    if (!program || !depth || !verts || !vp_proj || unit < 0) {
        fprintf(stderr, "hardware: could not be set up (%p %p %p %p %d)\n", program, (void *)depth, (void *)verts,
                (const void *)vp_proj, unit);
        return false;
    }
    tex_unit = (uint8_t)unit;
    memcpy(program, fp_code, fp_size);
    rsxAddressToOffset(program, &fp_offset);
    rsxAddressToOffset(depth, &depth_offset);
    rsxAddressToOffset(verts, &verts_offset);
    ready = true;
    return true;
}

void hwb_shutdown(void)
{
    idle();
    begun = false;
}

/* The place of a texel in a swizzled texture: the bits of x and y in turn, and the longer side's on top. */
static uint32_t swizzled(uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    uint32_t at = 0, bit = 0;
    for (uint32_t m = 1; m < w || m < h; m <<= 1) {
        if (m < w)
            at |= (x & m ? 1u : 0u) << bit++;
        if (m < h)
            at |= (y & m ? 1u : 0u) << bit++;
    }
    return at;
}

hw_tex_t *hwb_tex_new(const uint8_t *pixels, int w, int h, const gfx_color pal[256], bool repeat)
{
    hw_tex_t *t = malloc(sizeof *t);
    uint32_t *texels = t ? rsxMemalign(128, (uint32_t)w * (uint32_t)h * 4) : NULL;
    if (!texels) {
        free(t);
        return NULL;
    }
    uint32_t argb[256];
    for (int i = 0; i < 256; i++)
        argb[i] = 0xFF000000u | (uint32_t)pal[i].r << 16 | (uint32_t)pal[i].g << 8 | pal[i].b;
    argb[0xFF] = 0;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            texels[swizzled((uint32_t)x, (uint32_t)y, (uint32_t)w, (uint32_t)h)] = argb[pixels[y * w + x]];
    t->texels = texels;
    t->w = w;
    t->h = h;
    t->repeat = repeat;
    rsxAddressToOffset(texels, &t->offset);
    return t;
}

void hwb_tex_free(hw_tex_t *t)
{
    idle(); /* (the chip may still be reading it) */
    if (t == bound)
        bound = NULL;
    rsxFree(t->texels);
    free(t);
}

static bool smooth; /* textures: smoothed, not as they are (the menu's Textures) */

void plat_gpu_smooth(bool on) { smooth = on; }

static void use_texture(uint32_t offset, int w, int h, uint32_t pitch, uint8_t layout, bool repeat)
{
    gcmTexture t;
    memset(&t, 0, sizeof t);
    t.format = GCM_TEXTURE_FORMAT_A8R8G8B8 | layout;
    t.mipmap = 1;
    t.dimension = GCM_TEXTURE_DIMS_2D;
    t.cubemap = GCM_FALSE;
    t.remap = GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_B_SHIFT |
              GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_G_SHIFT |
              GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_R_SHIFT |
              GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_A_SHIFT |
              GCM_TEXTURE_REMAP_COLOR_B << GCM_TEXTURE_REMAP_COLOR_B_SHIFT |
              GCM_TEXTURE_REMAP_COLOR_G << GCM_TEXTURE_REMAP_COLOR_G_SHIFT |
              GCM_TEXTURE_REMAP_COLOR_R << GCM_TEXTURE_REMAP_COLOR_R_SHIFT |
              GCM_TEXTURE_REMAP_COLOR_A << GCM_TEXTURE_REMAP_COLOR_A_SHIFT;
    t.width = (uint16_t)w;
    t.height = (uint16_t)h;
    t.depth = 1;
    t.location = GCM_LOCATION_RSX;
    t.pitch = pitch;
    t.offset = offset;
    rsxLoadTexture(screen.context, tex_unit, &t);
    rsxTextureControl(screen.context, tex_unit, GCM_TRUE, 0 << 8, 12 << 8, GCM_TEXTURE_MAX_ANISO_1);
    const uint8_t filter = smooth && layout == GCM_TEXTURE_FORMAT_SWZ ? GCM_TEXTURE_LINEAR : GCM_TEXTURE_NEAREST;
    rsxTextureFilter(screen.context, tex_unit, 0, filter, filter, GCM_TEXTURE_CONVOLUTION_QUINCUNX);
    uint8_t wrap = repeat ? GCM_TEXTURE_REPEAT : GCM_TEXTURE_CLAMP_TO_EDGE;
    rsxTextureWrapMode(screen.context, tex_unit, wrap, wrap, GCM_TEXTURE_CLAMP_TO_EDGE, 0, GCM_TEXTURE_ZFUNC_LESS, 0);
}

static void viewport(uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    const f32 scale[4] = { w * 0.5f, h * -0.5f, 0.5f, 0.0f };
    const f32 offset[4] = { x + w * 0.5f, y + h * 0.5f, 0.5f, 0.0f };
    rsxSetViewport(screen.context, (u16)x, (u16)y, (u16)w, (u16)h, 0.0f, 1.0f, scale, offset);
    rsxSetScissor(screen.context, (u16)x, (u16)y, (u16)w, (u16)h);
}

/* Makes the buffer that is not being shown the one drawn into, all black and nothing in front. */
static void begin_buffer(void)
{
    if (begun || !ps3_target(&screen))
        return;
    begun = true;
    frame_no++;
    idle(); /* (the last frame's vertices are free) */
    used = 0;
    bound = NULL;
    gcmContextData *c = screen.context;

    gcmSurface s;
    memset(&s, 0, sizeof s);
    s.type = GCM_SURFACE_TYPE_LINEAR;
    s.antiAlias = GCM_SURFACE_CENTER_1;
    s.colorFormat = GCM_SURFACE_X8R8G8B8;
    s.colorTarget = GCM_SURFACE_TARGET_0;
    for (int i = 0; i < 4; i++) {
        s.colorLocation[i] = GCM_LOCATION_RSX;
        s.colorPitch[i] = 64;
    }
    s.colorOffset[0] = screen.offset;
    s.colorPitch[0] = screen.width * 4;
    s.depthFormat = GCM_SURFACE_ZETA_Z24S8;
    s.depthLocation = GCM_LOCATION_RSX;
    s.depthOffset = depth_offset;
    s.depthPitch = screen.width * 4;
    s.width = (u16)screen.width;
    s.height = (u16)screen.height;
    rsxSetSurface(c, &s);

    rsxSetColorMask(c, GCM_COLOR_MASK_R | GCM_COLOR_MASK_G | GCM_COLOR_MASK_B | GCM_COLOR_MASK_A);
    rsxSetColorMaskMrt(c, 0);
    for (int i = 0; i < 8; i++)
        rsxSetViewportClip(c, (u8)i, (u16)screen.width, (u16)screen.height);
    viewport(0, 0, screen.width, screen.height);
    rsxSetUserClipPlaneControl(c, GCM_USER_CLIP_PLANE_DISABLE, GCM_USER_CLIP_PLANE_DISABLE,
                               GCM_USER_CLIP_PLANE_DISABLE, GCM_USER_CLIP_PLANE_DISABLE,
                               GCM_USER_CLIP_PLANE_DISABLE, GCM_USER_CLIP_PLANE_DISABLE);
    rsxSetZMinMaxControl(c, GCM_TRUE, GCM_FALSE, GCM_FALSE);
    rsxSetCullFaceEnable(c, GCM_FALSE);
    rsxSetShadeModel(c, GCM_SHADE_MODEL_SMOOTH);
    rsxSetDepthWriteEnable(c, GCM_TRUE);
    rsxSetClearColor(c, 0);
    rsxSetClearDepthStencil(c, 0xFFFFFF00);
    rsxClearSurface(c, GCM_CLEAR_R | GCM_CLEAR_G | GCM_CLEAR_B | GCM_CLEAR_A | GCM_CLEAR_Z | GCM_CLEAR_S);

    rsxInvalidateVertexCache(c);
    rsxBindVertexArrayAttrib(c, GCM_VERTEX_ATTRIB_TEX0, 0, verts_offset, sizeof(vert_t), 2,
                             GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
    rsxBindVertexArrayAttrib(c, GCM_VERTEX_ATTRIB_COLOR0, 0, verts_offset + 8, sizeof(vert_t), 4,
                             GCM_VERTEX_DATA_TYPE_U8, GCM_LOCATION_RSX);
    rsxBindVertexArrayAttrib(c, GCM_VERTEX_ATTRIB_POS, 0, verts_offset + 12, sizeof(vert_t), 3,
                             GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
    rsxLoadVertexProgram(c, vp, vp_code);
    rsxLoadFragmentProgramLocation(c, fp, fp_offset, GCM_LOCATION_RSX);
    /* See-through texels leave nothing behind them, depth included. */
    rsxSetAlphaFunc(c, GCM_GREATER, 0);
    rsxSetAlphaTestEnable(c, GCM_TRUE);
    rsxSetBlendFunc(c, GCM_SRC_ALPHA, GCM_ONE_MINUS_SRC_ALPHA, GCM_SRC_ALPHA, GCM_ONE_MINUS_SRC_ALPHA);
    rsxSetBlendEquation(c, GCM_FUNC_ADD, GCM_FUNC_ADD);
}

void hwb_begin(const hw_frame_t *f)
{
    if (!f->view_index)
        begun = false; /* (a view that was never shown is drawn over) */
    begin_buffer();
    if (!begun)
        return;
    ps3_fit(f->fb_w, f->fb_h, &view_x, &view_w);
    view_lines = (int)((uint32_t)f->view_h * screen.height / (uint32_t)f->fb_h);
    viewport(view_x + (uint32_t)f->view_x * view_w / (uint32_t)f->fb_w,
             (uint32_t)f->view_y * screen.height / (uint32_t)f->fb_h,
             (uint32_t)f->view_w * view_w / (uint32_t)f->fb_w, (uint32_t)view_lines);
    view_lines += f->view_y * (int)screen.height / f->fb_h; /* (hwb_shot: down to the last view drawn) */
    const f32 proj[4] = { 1.0f / f->tx, 1.0f / f->ty, (f->zfar + f->znear) / (f->zfar - f->znear),
                          -2.0f * f->zfar * f->znear / (f->zfar - f->znear) };
    rsxSetVertexProgramParameter(screen.context, vp, vp_proj, proj);
    rsxSetDepthTestEnable(screen.context, GCM_TRUE);
    rsxSetDepthFunc(screen.context, GCM_LEQUAL);
}

void hwb_draw(const hw_tex_t *t, const hw_vertex_t *v, int count, bool blend)
{
    if (!begun || count <= 0 || used + count > MAX_VERTS - 6) /* (six are the picture's) */
        return;
    vert_t *out = verts + used;
    for (int i = 0; i < count; i++, v++, out++) {
        out->u = v->u;
        out->v = v->v;
        out->color = __builtin_bswap32(v->color); /* (red is the lowest byte: it has to be the first) */
        out->x = v->x;
        out->y = v->y;
        out->z = v->z;
    }
    if (t != bound) {
        rsxInvalidateTextureCache(screen.context, GCM_INVALIDATE_TEXTURE);
        use_texture(t->offset, t->w, t->h, (uint32_t)t->w * 4, GCM_TEXTURE_FORMAT_SWZ, t->repeat);
        bound = t;
    }
    rsxSetBlendEnable(screen.context, blend ? GCM_TRUE : GCM_FALSE);
    rsxSetDepthWriteEnable(screen.context, blend ? GCM_FALSE : GCM_TRUE);
    rsxDrawVertexArray(screen.context, GCM_TYPE_TRIANGLES, (u32)used, (u32)count);
    used += count;
}

void hwb_end(void)
{
    if (begun)
        rsxFlushBuffer(screen.context);
}

#ifdef FJ_TEST_DIR
bool hwb_shot(const char *path)
{
    if (!begun)
        return false;
    FILE *f = fopen(path, "wb");
    if (!f)
        return false;
    idle();
    fprintf(f, "P6 %d %d 255\n", (int)view_w, view_lines);
    for (int y = 0; y < view_lines; y++)
        for (uint32_t x = 0; x < view_w; x++) {
            uint32_t c = screen.pixels[(uint32_t)y * screen.width + view_x + x];
            fputc(c >> 16 & 0xFF, f), fputc(c >> 8 & 0xFF, f), fputc(c & 0xFF, f);
        }
    fclose(f);
    return true;
}
#endif

/* --- the rest of the picture ------------------------------------------------------------------------- */

/* The picture over the 3D view, and both shown. In the top view_rows rows the key colour is see-through
   (every other such pixel black where dim says: a menu box over the view). */
void ps3_present(const uint8_t *framebuffer, int w, int h, const gfx_color pal[256], int view_rows,
                 const uint8_t *dim, uint8_t key)
{
    begin_buffer();
    if (!begun)
        return;
    uint32_t pitch = (uint32_t)(w * 4 + 63) & ~63u, bytes = pitch * (uint32_t)h;
    if (bytes > picture_room) {
        idle();
        for (int i = 0; i < 2; i++) {
            if (picture[i])
                rsxFree(picture[i]);
            picture[i] = rsxMemalign(128, bytes);
            if (picture[i])
                rsxAddressToOffset(picture[i], &picture_offset[i]);
        }
        picture_room = picture[0] && picture[1] ? bytes : 0;
    }
    if (picture_room) {
        uint32_t holed[256], solid[256];
        for (int i = 0; i < 256; i++)
            holed[i] = solid[i] = 0xFF000000u | (uint32_t)pal[i].r << 16 | (uint32_t)pal[i].g << 8 | pal[i].b;
        holed[key] = 0;
        static uint32_t line[1920]; /* (the widest picture: 1080p) */
        int n = frame_no & 1;
        for (int y = 0; y < h; y++) {
            const uint8_t *in = framebuffer + y * w;
            const uint32_t *colors = y < view_rows ? holed : solid;
            for (int x = 0; x < w; x++)
                line[x] = colors[in[x]];
            if (dim && y < view_rows)
                for (int x = 0; x < w; x++)
                    if (dim[y * w + x] && in[x] == key && (x ^ y) & 1)
                        line[x] = 0xFF000000u;
            memcpy(picture[n] + (size_t)y * (pitch / 4), line, (size_t)w * 4); /* (in whole lines) */
        }
        uint32_t dx, dw;
        ps3_fit(w, h, &dx, &dw);
        viewport(0, 0, screen.width, screen.height);
        const f32 flat[4] = { 1.0f, 1.0f, 0.0f, 0.0f };
        rsxSetVertexProgramParameter(screen.context, vp, vp_proj, flat);
        float x0 = 2.0f * dx / screen.width - 1.0f, x1 = 2.0f * (dx + dw) / screen.width - 1.0f;
        const float x[6] = { x0, x1, x1, x0, x1, x0 }, y[6] = { 1, 1, -1, 1, -1, -1 };
        const float u[6] = { 0, 1, 1, 0, 1, 0 }, v[6] = { 0, 0, 1, 0, 1, 1 };
        vert_t *out = verts + used;
        for (int i = 0; i < 6; i++, out++) {
            out->u = u[i];
            out->v = v[i];
            out->color = 0xFFFFFFFFu;
            out->x = x[i];
            out->y = y[i];
            out->z = 1.0f; /* (the program divides by it) */
        }
        rsxInvalidateTextureCache(screen.context, GCM_INVALIDATE_TEXTURE);
        use_texture(picture_offset[n], w, h, pitch, GCM_TEXTURE_FORMAT_LIN, false);
        rsxSetBlendEnable(screen.context, GCM_FALSE);
        rsxSetDepthTestEnable(screen.context, GCM_FALSE);
        rsxSetDepthWriteEnable(screen.context, GCM_FALSE);
        rsxDrawVertexArray(screen.context, GCM_TYPE_TRIANGLES, (u32)used, 6);
        used += 6;
    }
    bound = NULL;
    begun = false;
    ps3_flip();
}
