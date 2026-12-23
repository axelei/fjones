/*
 * See hw.h and hw_voodoo.h. Glide 3 is used through the driver the DJGPP
 * builds of it make (a DXE, loaded at run time): nothing of it is linked in,
 * and its functions and the few numbers needed are declared here.
 *
 * The screen is 640x480, two buffers and a depth buffer, which is what a card
 * with 2 MB of frame buffer holds. The textures share the first texture unit's
 * memory as a ring: the oldest give way to the new, and hw_scene.c makes them
 * again when they are next seen.
 */

#include "hw.h"

#ifdef FJ_HW

#include <crt0.h>
#include <dlfcn.h>
#include <dpmi.h>
#include <go32.h>
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/dxe.h>
#include <unistd.h>

#include "hw_voodoo.h"
#include "platform.h"

/* --- what the driver takes from the program -------------------------------------------- */

#define NEEDS(X) X(___dj_assert) X(___dj_stdout) X(___dj_stderr) X(___djgpp_base_address) \
    X(___djgpp_nearptr_disable) X(___djgpp_nearptr_enable) X(___dpmi_free_physical_address_mapping) \
    X(___dpmi_physical_address_mapping) X(__crt0_startup_flags) X(_atof) X(_atoi) X(_atol) X(_clock) X(_exit) \
    X(_fclose) X(_fflush) X(_fgetc) X(_fgets) X(_fopen) X(_fprintf) X(_fread) X(_free) X(_fwrite) X(_getc) \
    X(_getenv) X(_int86) X(_malloc) X(_memcpy) X(_memset) X(_pow) X(_printf) X(_putenv) X(_puts) X(_sprintf) \
    X(_sscanf) X(_strcat) X(_strcmp) X(_strcpy) X(_strncat) X(_strncmp) X(_strncpy) X(_strtok) X(_strtoul) \
    X(_usleep) X(_vfprintf) X(_vsprintf) \
    X(_longjmp) X(_setjmp) X(_signal) X(_strlen)
#define DECLARE(s) extern_asm(s);
NEEDS(DECLARE)
#define EXPORT(s) DXE_EXPORT_ASM(s)
DXE_EXPORT_TABLE_AUTO(glide_needs)
NEEDS(EXPORT)
DXE_EXPORT_END

/* --- Glide ----------------------------------------------------------------------------- */

typedef struct {
    int32_t small_lod, large_lod, aspect, format; /* sizes as powers of two */
    void *data;
} tex_info;

typedef struct {
    float x, y;
    uint32_t color; /* A, B, G, R from the highest byte */
    float q, s, t;  /* 1 / depth, and the texture's place times that */
} vertex;

#define GLIDE(X)                                                        \
    X(void, grGlideInit, (void))                                        \
    X(void, grGlideShutdown, (void))                                    \
    X(void, grSstSelect, (int))                                         \
    X(uint32_t, grSstWinOpen, (uint32_t, int, int, int, int, int, int)) \
    X(int, grSstWinClose, (uint32_t))                                   \
    X(void, grVertexLayout, (uint32_t, int, uint32_t))                  \
    X(void, grCoordinateSpace, (int))                                   \
    X(void, grColorCombine, (int, int, int, int, int))                  \
    X(void, grAlphaCombine, (int, int, int, int, int))                  \
    X(void, grAlphaBlendFunction, (int, int, int, int))                 \
    X(void, grTexCombine, (int, int, int, int, int, int, int))          \
    X(void, grTexFilterMode, (int, int, int))                           \
    X(void, grTexClampMode, (int, int, int))                            \
    X(uint32_t, grTexMinAddress, (int))                                 \
    X(uint32_t, grTexMaxAddress, (int))                                 \
    X(void, grTexDownloadTable, (int, void *))                          \
    X(void, grTexDownloadMipMap, (int, uint32_t, uint32_t, tex_info *)) \
    X(void, grTexSource, (int, uint32_t, uint32_t, tex_info *))         \
    X(void, grChromakeyMode, (int))                                     \
    X(void, grChromakeyValue, (uint32_t))                               \
    X(void, grCullMode, (int))                                          \
    X(void, grDepthBufferMode, (int))                                   \
    X(void, grDepthBufferFunction, (int))                               \
    X(void, grDepthMask, (int))                                         \
    X(void, grClipWindow, (uint32_t, uint32_t, uint32_t, uint32_t))     \
    X(void, grBufferClear, (uint32_t, int, uint32_t))                   \
    X(void, grDrawTriangle, (const void *, const void *, const void *)) \
    X(void, grBufferSwap, (uint32_t))                                   \
    X(void, grFinish, (void))

#define POINTER(ret, name, args) static ret(*name) args;
GLIDE(POINTER)

/* Looked for but not needed: a driver without them draws as before, without
   dithering, filtering or mipmaps. */
#define GLIDE_EXTRA(X)                                          \
    X(void, grDitherMode, (int))                                \
    X(void, grTexMipMapMode, (int, int, int))                   \
    X(uint32_t, grTexTextureMemRequired, (uint32_t, tex_info *))
GLIDE_EXTRA(POINTER)

enum {
    PARAM_XY = 0x01, PARAM_Q = 0x04, PARAM_COLOR = 0x30, PARAM_ST = 0x40,
    BLEND_ZERO = 0, BLEND_SRC_ALPHA = 1, BLEND_ONE = 4, BLEND_ONE_MINUS_SRC_ALPHA = 5,
    CMP_LEQUAL = 3, CMP_ALWAYS = 7, DEPTH_W = 2, FORMAT_P8 = 5, TABLE_PALETTE = 2,
    CLAMP_WRAP = 0, CLAMP_CLAMP = 1, BOTH_LODS = 3,
    FILTER_POINT = 0, FILTER_BILINEAR = 1, MIP_DISABLE = 0, MIP_NEAREST = 1, MIP_NEAREST_DITHER = 2,
    DITHER_OFF = 0, DITHER_4X4 = 2
};

/* See-through in a texture: a colour no other palette entry is left with. */
#define KEY_RGB 0x00FF00FF
/* What the machine must give the program, for the driver and the textures on
   top of the levels: a 16 MB one gives about 14 MB, an 8 MB one under 7, which
   is not enough. */
#define LEAST_KB (10u * 1024)
#define PICTURE_BYTES HW_PIXELS /* kept at the end of the texture memory */

struct hw_tex {
    uint32_t addr, size;
    int large, aspect;
    float s, t; /* what 1 across is */
    bool repeat, lost;
    struct hw_tex *next;
    int levels;    /* sizes held, the largest first: more than one for a mipmap */
    bool masked;   /* has see-through pixels: sampled by points, or they would blur into the key colour */
};

static void *driver;
static bool failed, glide_on, frame_drawn;
static uint32_t screen; /* the window Glide has open, or 0 */
/* Its size, or the one to open: 640x480, which every card has, or 800x600
   if this one turns out to have the memory for it. */
static int screen_wide = 640, screen_high = 480;
static bool no_800;
static uint32_t tex_low, tex_high, tex_next, picture_at;
static struct hw_tex *all_tex;
static uint32_t world_pal[256];
static uint8_t *mip_buffer; /* the smaller sizes of a texture, while it is made */
static uint8_t *near_index; /* the mipmaps' palette matches: 32768 of them, then 4096 bytes of bits saying which are known */
static bool near_valid;

/* --- the card and its driver ------------------------------------------------------------ */

/* PCI BIOS: the driver's file for the 3dfx card there is (maker 121Ah), or NULL. */
static const char *card_driver(void)
{
    static const struct { unsigned short id; const char *file; } cards[] = {
        { 1, "VOODOO1.DXE" }, { 2, "VOODOO2.DXE" }, { 3, "VOODOO3.DXE" }, { 5, "VOODOO3.DXE" },
        { 9, "VOODOO4.DXE" }
    };
    static const char *found;
    static bool looked;
    if (looked)
        return found;
    looked = true;
    for (size_t i = 0; i < sizeof cards / sizeof cards[0]; i++) {
        __dpmi_regs r;
        memset(&r, 0, sizeof r);
        r.x.ax = 0xB102; /* find a device */
        r.x.cx = cards[i].id;
        r.x.dx = 0x121A;
        if (__dpmi_int(0x1A, &r) == 0 && !(r.x.flags & 1) && r.h.ah == 0) {
            found = cards[i].file;
            break;
        }
    }
    return found;
}

static bool driver_path(char *out, size_t size)
{
    const char *file = card_driver();
    if (!file)
        return false;
    snprintf(out, size, "%sGLIDE/%s", plat_base_dir(), file);
    return access(out, R_OK) == 0;
}

bool voodoo_available(void)
{
    static int there = -1;
    if (there < 0) {
        char path[300];
        const unsigned long kb = (unsigned long)sbrk(0) / 1024 + _go32_dpmi_remaining_physical_memory() / 1024;
        there = kb >= LEAST_KB && driver_path(path, sizeof path);
    }
    return there && !failed && plat_probe_hardware();
}

static void at_the_end(void)
{
    hwb_shutdown();
    if (glide_on) {
        glide_on = false;
        grGlideShutdown();
    }
}

static bool load_driver(void)
{
    if (driver)
        return true;
    char path[300];
    if (!driver_path(path, sizeof path))
        return false;
    /* Glide reaches the card through near pointers: the program's memory must
       stay where it is when it grows. */
    _crt0_startup_flags |= _CRT0_FLAG_NONMOVE_SBRK;
    driver = dlopen(path, RTLD_GLOBAL);
    if (!driver)
        return false;
    bool ok = true;
#define FETCH(ret, name, args)                \
    *(void **)&name = dlsym(driver, "_" #name); \
    ok = ok && name != NULL;
    GLIDE(FETCH)
#define FETCH_EXTRA(ret, name, args) *(void **)&name = dlsym(driver, "_" #name);
    GLIDE_EXTRA(FETCH_EXTRA)
    if (!ok) {
        dlclose(driver);
        driver = NULL;
    }
    return ok;
}

/* --- the backend ------------------------------------------------------------------------ */

const int hwb_max_tex = 256;

bool hwb_init(void)
{
    if (screen)
        return true;
    if (failed || !load_driver()) {
        failed = true;
        return false;
    }
    if (!glide_on) {
        grGlideInit();
        glide_on = true;
        atexit(at_the_end);
    }
    grSstSelect(0);
    screen = grSstWinOpen(0, screen_wide == 800 ? 8 /* 800x600 */ : 7 /* 640x480 */, 0 /* 60 Hz */,
                          1 /* ABGR */, 0 /* top left */, 2, 1);
    if (!screen && screen_wide == 800) { /* two pictures and their depths don't fit */
        no_800 = true;
        screen_wide = 640, screen_high = 480;
        screen = grSstWinOpen(0, 7, 0, 1, 0, 2, 1);
    }
    if (!screen) {
        failed = true;
        return false;
    }
    grCoordinateSpace(0); /* window coordinates */
    grVertexLayout(PARAM_XY, offsetof(vertex, x), 1);
    grVertexLayout(PARAM_COLOR, offsetof(vertex, color), 1);
    grVertexLayout(PARAM_Q, offsetof(vertex, q), 1);
    grVertexLayout(PARAM_ST, offsetof(vertex, s), 1);
    grColorCombine(3 /* the texture */, 1 /* times the corners' */, 0, 1, 0);
    grAlphaCombine(1 /* the corners' */, 0, 0, 0, 0);
    grTexCombine(0, 1, 0, 1, 0, 0, 0);
    grTexFilterMode(0, 0, 0); /* square pixels, as in software */
    grChromakeyValue(KEY_RGB);
    grCullMode(0);
    grDepthBufferMode(DEPTH_W);
    if (grTexMipMapMode)
        grTexMipMapMode(0, MIP_DISABLE, 0);

    tex_low = (grTexMinAddress(0) + 7) & ~7u;
    tex_high = grTexMaxAddress(0);
    if (tex_high - tex_low > 2u << 20) /* a texture may not cross 2 MB */
        tex_high = tex_low + (2u << 20);
    picture_at = (tex_high - PICTURE_BYTES) & ~7u;
    tex_high = picture_at;
    tex_next = tex_low;
    frame_drawn = false;
    return true;
}

void hwb_shutdown(void)
{
    if (!screen)
        return;
    grSstWinClose(screen);
    screen = 0;
    free(mip_buffer);
    mip_buffer = NULL;
    free(near_index);
    near_index = NULL;
    near_valid = false;
}

bool voodoo_has_size(int w, int h)
{
    return (w == 640 && h == 480) || (w == 800 && h == 600 && !no_800);
}

bool voodoo_shot(const char *path, int view_h, int fb_h)
{
    /* Looked up here: a driver without it still draws. */
    int (*read_region)(int, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, void *) = NULL;
    if (screen)
        *(void **)&read_region = dlsym(driver, "_grLfbReadRegion");
    FILE *f = read_region ? fopen(path, "wb") : NULL;
    if (!f)
        return false;
    const int high = view_h * screen_high / fb_h;
    fprintf(f, "P6 %d %d 255\n", screen_wide, high);
    grFinish();
    bool ok = true;
    for (int y = 0; ok && y < high; y++) {
        uint16_t row[800];
        uint8_t rgb_row[800 * 3];
        ok = read_region(1 /* the back buffer */, 0, (uint32_t)y, (uint32_t)screen_wide, 1,
                         (uint32_t)screen_wide * 2, row) != 0;
        for (int x = 0; x < screen_wide; x++) { /* 5-6-5 */
            rgb_row[x * 3] = (uint8_t)((row[x] >> 11) * 255 / 31);
            rgb_row[x * 3 + 1] = (uint8_t)((row[x] >> 5 & 63) * 255 / 63);
            rgb_row[x * 3 + 2] = (uint8_t)((row[x] & 31) * 255 / 31);
        }
        ok = ok && fwrite(rgb_row, 3, (size_t)screen_wide, f) == (size_t)screen_wide;
    }
    return fclose(f) == 0 && ok;
}

static char next_shot[128];

bool voodoo_shot_next(const char *path)
{
    if (!screen || !dlsym(driver, "_grLfbReadRegion") || strlen(path) >= sizeof next_shot)
        return false;
    strcpy(next_shot, path);
    return true;
}

/* The back buffer, which has everything on it, as a bottom-up 24-bit BMP. */
static void save_next_shot(void)
{
    int (*read_region)(int, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, void *) = NULL;
    *(void **)&read_region = dlsym(driver, "_grLfbReadRegion");
    FILE *f = read_region ? fopen(next_shot, "wb") : NULL;
    next_shot[0] = 0;
    if (!f)
        return;
    const uint32_t w = (uint32_t)screen_wide, h = (uint32_t)screen_high, stride = (w * 3 + 3) & ~3u;
    const uint32_t size = 54 + stride * h;
    const uint32_t fields[] = { size, 0, 54, 40, w, h, 1u | (24u << 16), 0, stride * h, 2835, 2835, 0, 0 };
    static const int at[] = { 2, 6, 10, 14, 18, 22, 26, 30, 34, 38, 42, 46, 50 };
    uint8_t head[54] = { 'B', 'M' };
    for (int i = 0; i < 13; i++)
        for (int b = 0; b < 4; b++)
            head[at[i] + b] = (uint8_t)(fields[i] >> (8 * b));
    grFinish();
    bool ok = fwrite(head, sizeof head, 1, f) == 1;
    for (int y = (int)h - 1; ok && y >= 0; y--) {
        uint16_t row[800];
        uint8_t line[800 * 3 + 4] = { 0 };
        ok = read_region(1 /* the back buffer */, 0, (uint32_t)y, w, 1, w * 2, row) != 0;
        for (uint32_t x = 0; x < w; x++) { /* 5-6-5 to B, G, R */
            line[x * 3] = (uint8_t)((row[x] & 31) * 255 / 31);
            line[x * 3 + 1] = (uint8_t)((row[x] >> 5 & 63) * 255 / 63);
            line[x * 3 + 2] = (uint8_t)((row[x] >> 11) * 255 / 31);
        }
        ok = ok && fwrite(line, stride, 1, f) == 1;
    }
    fclose(f);
}

void voodoo_want_size(int w, int h)
{
    screen_wide = w;
    screen_high = h;
}

bool voodoo_size_is(int w, int h)
{
    return screen_wide == w && screen_high == h;
}

static int log2_of(int n)
{
    int k = 0;
    while ((1 << k) < n)
        k++;
    return k;
}

static uint32_t rgb(gfx_color c)
{
    uint32_t v = (uint32_t)c.r << 16 | (uint32_t)c.g << 8 | c.b;
    return v == KEY_RGB ? v - 8 : v;
}

/* --- how textures are sampled ----------------------------------------------------------- */

/* The options (settings.textures, settings.mipmaps): a bilinear filter on what is farther than
   a pixel a texel (balanced) or everywhere (smooth), none (crisp); mipmaps, which the card picks
   a size from by the distance; and, with either of the first two, dithering of the 3D view's
   16-bit colour. The light of the walls is a gradient, and 5-6-5 colour bands it. */
static int tex_mode;
static bool mip_wanted;

static bool can_mip(void)
{
    return mip_wanted && grTexMipMapMode && grTexTextureMemRequired;
}

void voodoo_set_options(int texmode, bool mipmaps)
{
    const bool changed = mipmaps != mip_wanted;
    tex_mode = texmode;
    mip_wanted = mipmaps;
    if (changed && screen)
        hw_refresh(); /* the textures are made again, with or without their smaller sizes */
}

bool voodoo_has_filtering(void)
{
    return screen != 0;
}

/* Colours in the palette nearest to a 5-5-5 one, found as they are wanted (a table made when the
   first mipmap is: a program that has none doesn't carry it). */
static gfx_color near_pal[256];
#define NEAR_KNOWN (near_index + 32768)

static uint8_t nearest(const gfx_color pal[256], int r, int g, int b)
{
    if (!near_index) {
        near_index = malloc(32768 + 4096);
        if (!near_index) /* no room: the nearest of the first few */
            return 0;
    }
    if (!near_valid || memcmp(near_pal, pal, sizeof near_pal) != 0) {
        memcpy(near_pal, pal, sizeof near_pal);
        memset(NEAR_KNOWN, 0, 4096);
        near_valid = true;
    }
    const int key = (r >> 3) << 10 | (g >> 3) << 5 | (b >> 3);
    if (NEAR_KNOWN[key >> 3] & (1 << (key & 7)))
        return near_index[key];
    const int cr = (r & 0xF8) | 4, cg = (g & 0xF8) | 4, cb = (b & 0xF8) | 4; /* the middle of the cell */
    long best = -1;
    int pick = 0;
    for (int k = 0; k < 255; k++) { /* 255 is the see-through one */
        const long dr = pal[k].r - cr, dg = pal[k].g - cg, db = pal[k].b - cb;
        const long d = 2 * dr * dr + 4 * dg * dg + 3 * db * db;
        if (best < 0 || d < best) {
            best = d;
            pick = k;
        }
    }
    near_index[key] = (uint8_t)pick;
    NEAR_KNOWN[key >> 3] |= (uint8_t)(1 << (key & 7));
    return (uint8_t)pick;
}

/* One size down from `src` (w x h): each pixel the palette's nearest to the average of four. */
static void shrink(const gfx_color pal[256], const uint8_t *src, int w, int h, uint8_t *dst)
{
    for (int y = 0; y < h / 2; y++)
        for (int x = 0; x < w / 2; x++) {
            const uint8_t *a = src + (size_t)(2 * y) * (size_t)w + (size_t)(2 * x), *b = a + w;
            const gfx_color c[4] = { pal[a[0]], pal[a[1]], pal[b[0]], pal[b[1]] };
            dst[y * (w / 2) + x] = nearest(pal, (c[0].r + c[1].r + c[2].r + c[3].r) / 4,
                                           (c[0].g + c[1].g + c[2].g + c[3].g) / 4,
                                           (c[0].b + c[1].b + c[2].b + c[3].b) / 4);
        }
}

/* The sizes a w x h texture gets: itself and some halvings, none smaller than 4 either way. */
static int mip_levels(int w, int h)
{
    int n = 1;
    while (n < 5 && (w >> n) >= 4 && (h >> n) >= 4)
        n++;
    return n;
}

static void hw_tex_info(tex_info *info, int w, int h, int levels, void *data)
{
    info->large_lod = log2_of(w > h ? w : h);
    info->small_lod = info->large_lod - (levels - 1);
    info->aspect = log2_of(w) - log2_of(h);
    info->format = FORMAT_P8;
    info->data = data;
}

/* The largest size's pixels, then each smaller one's, one after the other. */
static void download(uint32_t at, int w, int h, const uint8_t *pixels, int levels)
{
    tex_info info;
    hw_tex_info(&info, w, h, levels, (void *)pixels);
    grTexDownloadMipMap(0, at, BOTH_LODS, &info);
}

hw_tex_t *hwb_tex_new(const uint8_t *pixels, int w, int h, const gfx_color pal[256], bool repeat)
{
    for (int i = 0; i < 255; i++)
        world_pal[i] = rgb(pal[i]);
    world_pal[255] = KEY_RGB;

    /* The card takes no more than 8 to 1: the short side is stretched. */
    int tw = w, th = h;
    if (tw > th * 8)
        th = tw / 8;
    if (th > tw * 8)
        tw = th / 8;
    const uint8_t *from = pixels;
    if (tw != w || th != h) {
        if ((size_t)tw * (size_t)th > HW_SPARE)
            return NULL;
        uint8_t *wide = hw_scratch() + HW_PIXELS;
        from = wide;
        for (int y = 0; y < th; y++)
            for (int x = 0; x < tw; x++)
                wide[y * tw + x] = pixels[(y * h / th) * w + x * w / tw];
    }
    hw_tex_t *t = malloc(sizeof *t);
    bool masked = false;
    for (size_t i = 0, n = (size_t)tw * (size_t)th; i < n && !masked; i++)
        masked = from[i] == 0xFF;
    /* Smaller sizes too, but of what has nothing see-through (blurring a sprite's edge into the key colour
       would leave a fringe). They go after the first one in a buffer of their own. */
    int levels = !masked && can_mip() ? mip_levels(tw, th) : 1;
    if (levels > 1) {
        if (!mip_buffer)
            mip_buffer = malloc(HW_PIXELS * 4 / 3 + 64);
        if (!mip_buffer) {
            levels = 1;
        } else {
            memcpy(mip_buffer, from, (size_t)tw * (size_t)th);
            uint8_t *at = mip_buffer + (size_t)tw * (size_t)th;
            for (int k = 1; k < levels; k++) {
                const int w = tw >> (k - 1), h = th >> (k - 1);
                shrink(pal, at - (size_t)w * (size_t)h, w, h, at);
                at += (size_t)(w / 2) * (size_t)(h / 2);
            }
            from = mip_buffer;
        }
    }
    uint32_t size = ((uint32_t)tw * (uint32_t)th + 7) & ~7u;
    if (levels > 1) {
        tex_info info;
        hw_tex_info(&info, tw, th, levels, NULL);
        size = (grTexTextureMemRequired(BOTH_LODS, &info) + 7) & ~7u;
    }
    if (!t || size > tex_high - tex_low) {
        free(t);
        return NULL;
    }
    if (tex_next + size > tex_high)
        tex_next = tex_low;
    for (hw_tex_t *o = all_tex; o; o = o->next)
        if (o->addr < tex_next + size && tex_next < o->addr + o->size)
            o->lost = true; /* what was there gives way */
    int big = tw > th ? tw : th;
    *t = (hw_tex_t){ tex_next, size, log2_of(big), log2_of(tw) - log2_of(th), 256.0f * (float)tw / (float)big,
                     256.0f * (float)th / (float)big, repeat, false, all_tex, levels, masked };
    all_tex = t;
    tex_next += size;
    download(t->addr, tw, th, from, levels);
    return t;
}

bool hwb_tex_lost(const hw_tex_t *t)
{
    return t->lost;
}

void hwb_tex_free(hw_tex_t *tex)
{
    for (hw_tex_t **p = &all_tex; *p; p = &(*p)->next)
        if (*p == tex) {
            *p = tex->next;
            free(tex);
            return;
        }
}

static float scale_x, scale_y, centre_x, centre_y; /* view space to the screen */

void hwb_begin(const hw_frame_t *f)
{
    const float wide = (float)screen_wide / 2, high = (float)f->view_h * (float)screen_high / (float)f->fb_h;
    centre_x = wide;
    centre_y = high / 2;
    scale_x = wide / f->tx;
    scale_y = high / 2 / f->ty;
    grClipWindow(0, 0, screen_wide, screen_high);
    grDepthMask(1);
    grBufferClear(0, 0, 0xFFFF);
    grTexDownloadTable(TABLE_PALETTE, world_pal);
    grDepthBufferFunction(CMP_LEQUAL);
    grChromakeyMode(1);
    if (grDitherMode)
        grDitherMode(tex_mode ? DITHER_4X4 : DITHER_OFF);
    frame_drawn = true;
}

#define GROW 0.6f /* pixels */

void hwb_draw(const hw_tex_t *tex, const hw_vertex_t *verts, int count, bool blend)
{
    tex_info info = { tex->large - (tex->levels - 1), tex->large, tex->aspect, FORMAT_P8, NULL };
    grTexSource(0, tex->addr, BOTH_LODS, &info);
    if (grTexMipMapMode)
        grTexMipMapMode(0, tex->levels > 1 ? (tex_mode ? MIP_NEAREST_DITHER : MIP_NEAREST) : MIP_DISABLE, 0);
    if (!tex->masked && tex_mode)
        grTexFilterMode(0, FILTER_BILINEAR, tex_mode == 2 ? FILTER_BILINEAR : FILTER_POINT);
    else
        grTexFilterMode(0, FILTER_POINT, FILTER_POINT);
    const int clamp = tex->repeat ? CLAMP_WRAP : CLAMP_CLAMP;
    grTexClampMode(0, clamp, clamp);
    if (blend)
        grAlphaBlendFunction(BLEND_SRC_ALPHA, BLEND_ONE_MINUS_SRC_ALPHA, BLEND_ONE, BLEND_ZERO);
    else
        grAlphaBlendFunction(BLEND_ONE, BLEND_ZERO, BLEND_ONE, BLEND_ZERO);
    grDepthMask(!blend);
    for (int i = 0; i + 2 < count; i += 3) {
        vertex v[3];
        for (int k = 0; k < 3; k++) {
            const hw_vertex_t *a = &verts[i + k];
            const float q = 1.0f / a->z;
            v[k] = (vertex){ centre_x + a->x * q * scale_x, centre_y - a->y * q * scale_y, a->color, q,
                             a->u * tex->s * q, a->v * tex->t * q };
        }
        if (!blend) {
            /* Polygons that meet along an edge leave gaps a pixel wide here and
               there (the card keeps 12.4 bits of the corners, and a polygon cut
               at a distance has a corner the next one's edge does not): each
               goes a little past its edges, which the depth test hides where
               something nearer is, and which closes the gaps. */
            const float cx = (v[0].x + v[1].x + v[2].x) / 3, cy = (v[0].y + v[1].y + v[2].y) / 3;
            for (int k = 0; k < 3; k++) {
                const float dx = v[k].x - cx, dy = v[k].y - cy, len = sqrtf(dx * dx + dy * dy);
                if (len > 0.001f) {
                    v[k].x += dx / len * GROW;
                    v[k].y += dy / len * GROW;
                }
            }
        }
        grDrawTriangle(&v[0], &v[1], &v[2]);
    }
}

void hwb_end(void)
{
}

/* --- the picture ------------------------------------------------------------------------ */

static int pot_of(int n)
{
    int p = 32; /* with 256 the other way, as narrow as the card takes */
    while (p < n && p < 256)
        p *= 2;
    return p;
}

/* The box left to right, top to bottom of pic (w wide, of h shown on the
   whole screen), as tiles through one texture. */
static void draw_box(const uint8_t *pic, int w, int h, int left, int right, int top, int bottom, uint32_t color)
{
    const float sx = (float)screen_wide / (float)w, sy = (float)screen_high / (float)h;
    uint8_t *tile = hw_scratch(); /* free between textures */
    for (int y = top; y < bottom; y += 256)
        for (int x = left; x < right; x += 256) {
            const int cw = right - x < 256 ? right - x : 256, ch = bottom - y < 256 ? bottom - y : 256;
            int tw = pot_of(cw), th = pot_of(ch);
            if (tw > th * 8)
                th = tw / 8;
            if (th > tw * 8)
                tw = th / 8;
            for (int j = 0; j < ch; j++)
                memcpy(tile + j * tw, pic + (size_t)(y + j) * (size_t)w + x, (size_t)cw);
            download(picture_at, tw, th, tile, 1);
            const int big = tw > th ? tw : th;
            tex_info info = { log2_of(big), log2_of(big), log2_of(tw) - log2_of(th), FORMAT_P8, NULL };
            grTexSource(0, picture_at, BOTH_LODS, &info);
            const float unit = 256.0f / (float)big;
            const float x0 = (float)x * sx, x1 = (float)(x + cw) * sx, y0 = (float)y * sy, y1 = (float)(y + ch) * sy;
            const float s1 = (float)cw * unit, t1 = (float)ch * unit;
            const vertex a = { x0, y0, color, 1, 0, 0 }, b = { x1, y0, color, 1, s1, 0 };
            const vertex c = { x1, y1, color, 1, s1, t1 }, d = { x0, y1, color, 1, 0, t1 };
            grDrawTriangle(&a, &b, &c);
            grDrawTriangle(&a, &c, &d);
        }
}

/* The first `rows` rows of a picture that is mostly `clear`, which doesn't
   show: only the boxes with something in them go to the card. Bands of rows
   that follow each other make one box. */
/* Four pixels at once: most of a picture that is looked through is empty. */
static uint32_t four(const uint8_t *p)
{
    uint32_t v;
    memcpy(&v, p, sizeof v);
    return v;
}

static void draw_over(const uint8_t *pic, int w, int h, int rows, uint8_t clear, uint32_t color)
{
    enum { BAND = 8 };
    const uint32_t empty = clear * 0x01010101u;
    int top = -1, left = w, right = 0;
    for (int y = 0; y < rows; y += BAND) {
        const int end = y + BAND < rows ? y + BAND : rows;
        int l = w, r = 0;
        for (int j = y; j < end; j++) {
            const uint8_t *row = pic + (size_t)j * (size_t)w;
            int a = 0, b = w;
            while (a + 4 <= l && four(row + a) == empty)
                a += 4;
            while (a < l && row[a] == clear)
                a++;
            l = a < l ? a : l;
            while (b - 4 >= r && four(row + b - 4) == empty)
                b -= 4;
            while (b > r && row[b - 1] == clear)
                b--;
            r = b > r ? b : r;
        }
        if (l < r) {
            if (top < 0)
                top = y;
            left = l < left ? l : left;
            right = r > right ? r : right;
        } else if (top >= 0) {
            draw_box(pic, w, h, left, right, top, y, color);
            top = -1, left = w, right = 0;
        }
    }
    if (top >= 0)
        draw_box(pic, w, h, left, right, top, rows, color);
}

void voodoo_present(const uint8_t *framebuffer, int w, int h, const gfx_color pal[256], int view_rows,
                    const uint8_t *dim, uint8_t key, bool vsync)
{
    if (!screen)
        return;
    grClipWindow(0, 0, screen_wide, screen_high);
    if (!frame_drawn) {
        grDepthMask(1);
        grBufferClear(0, 0, 0xFFFF);
        view_rows = 0;
    }
    if (view_rows > h)
        view_rows = h;
    uint32_t colors[256];
    for (int i = 0; i < 256; i++)
        colors[i] = rgb(pal[i]);
    const uint32_t opaque = colors[key];
    colors[key] = KEY_RGB;

    grTexFilterMode(0, FILTER_POINT, FILTER_POINT);
    if (grTexMipMapMode)
        grTexMipMapMode(0, MIP_DISABLE, 0);
    if (grDitherMode)
        grDitherMode(DITHER_OFF);
    grDepthBufferFunction(CMP_ALWAYS);
    grDepthMask(0);
    grAlphaBlendFunction(BLEND_ONE, BLEND_ZERO, BLEND_ONE, BLEND_ZERO);
    grTexClampMode(0, CLAMP_CLAMP, CLAMP_CLAMP);
    grTexDownloadTable(TABLE_PALETTE, colors);
    if (view_rows > 0) { /* over the 3D view, which shows through the key */
        grChromakeyMode(1);
        draw_over(framebuffer, w, h, view_rows, key, 0xFFFFFFFF);
    }
    if (view_rows < h) { /* all of it */
        colors[key] = opaque;
        grTexDownloadTable(TABLE_PALETTE, colors);
        grChromakeyMode(0);
        draw_box(framebuffer, w, h, 0, w, view_rows, h, 0xFFFFFFFF);
    }
    if (dim && view_rows > 0) { /* a menu's box over the view: half black */
        uint32_t shade[256] = { KEY_RGB, 0 };
        grTexDownloadTable(TABLE_PALETTE, shade);
        grChromakeyMode(1);
        grAlphaBlendFunction(BLEND_SRC_ALPHA, BLEND_ONE_MINUS_SRC_ALPHA, BLEND_ONE, BLEND_ZERO);
        draw_over(dim, w, h, view_rows, 0, 0x80FFFFFF);
    }
    if (next_shot[0])
        save_next_shot();
    grBufferSwap(vsync ? 1 : 0);
    grFinish();
    frame_drawn = false;
}

#endif
