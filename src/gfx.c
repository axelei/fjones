#include "gfx.h"
#include "platform/caps.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "font8x8.h"

/* The starting screen, also used if allocating a larger one fails. */
static uint8_t base_framebuffer[SCREEN_W * SCREEN_H];
static int base_cols[SCREEN_W];

uint8_t *gfx_framebuffer = base_framebuffer;
int gfx_width = SCREEN_W, gfx_height = SCREEN_H;
gfx_color gfx_palette[256];
gfx_color gfx_base_palette[256];
uint8_t *gfx_dim_plane;
uint8_t gfx_key;
bool gfx_dimmed;
static size_t dim_cap;

void gfx_key_end(void)
{
    free(gfx_dim_plane);
    gfx_dim_plane = NULL;
    dim_cap = 0;
}

/* Room for `rows` rows of what is dimmed over the 3D view, none of it yet. */
static void key_plane(int rows, uint8_t key)
{
    size_t n = (size_t)gfx_width * (size_t)rows;
    if (n > dim_cap) {
        free(gfx_dim_plane);
        gfx_dim_plane = malloc(n);
        dim_cap = gfx_dim_plane ? n : 0;
    }
    gfx_key = key;
    gfx_dimmed = false;
    if (gfx_dim_plane)
        memset(gfx_dim_plane, 0, n);
}

void gfx_key_begin(int rows, uint8_t key)
{
    key_plane(rows, key);
    if (gfx_dim_plane)
        memset(gfx_framebuffer, key, (size_t)gfx_width * (size_t)rows);
}

void gfx_key_over(int rows, uint8_t key)
{
    key_plane(rows, key);
}
int gfx_tint_red;

fixed_t gfx_ui_scale = FRACUNIT;
static fixed_t ui_inv = FRACUNIT; /* 1 / gfx_ui_scale */
static int ui_mode = UI_SCALE_INTEGER;
static int ui_ox, ui_oy; /* screen position of the page's top left corner */
static int *cols = base_cols; /* gfx_draw's source column per screen column */

static void set_scale(void)
{
    fixed_t sx = (fixed_t)(((int64_t)gfx_width << FRACBITS) / SCREEN_W);
    fixed_t sy = (fixed_t)(((int64_t)gfx_height << FRACBITS) / SCREEN_H);
    fixed_t s = sx < sy ? sx : sy;
    if (ui_mode == UI_SCALE_NONE || s < FRACUNIT)
        s = FRACUNIT;
    else if (ui_mode == UI_SCALE_INTEGER)
        s &= ~(FRACUNIT - 1);
    gfx_ui_scale = s;
    ui_inv = (fixed_t)(((int64_t)FRACUNIT << FRACBITS) / s);
    gfx_ui_anchor(1, 1);
}

bool gfx_set_size(int w, int h)
{
    if (w < SCREEN_W)
        w = SCREEN_W;
    if (h < SCREEN_H)
        h = SCREEN_H;
    if (w != gfx_width || h != gfx_height) {
        uint8_t *fb = base_framebuffer;
        int *c = base_cols;
        if (w != SCREEN_W || h != SCREEN_H) {
            fb = malloc((size_t)w * h);
            c = malloc(sizeof *c * (size_t)w);
            if (!fb || !c) {
                free(fb);
                free(c);
                return false;
            }
        }
        if (gfx_framebuffer != base_framebuffer) {
            free(gfx_framebuffer);
            free(cols);
        }
        gfx_framebuffer = fb;
        cols = c;
        gfx_width = w;
        gfx_height = h;
        memset(gfx_framebuffer, 0, (size_t)w * h);
    }
    set_scale();
    return true;
}

static struct {
    uint8_t *fb;
    int *cols;
    int w, h, ox, oy;
    fixed_t scale, inv;
} saved;
static int side_cols[SCREEN_W];

void gfx_target_begin(uint8_t *buffer, int w, int h)
{
    saved.fb = gfx_framebuffer;
    saved.cols = cols;
    saved.w = gfx_width;
    saved.h = gfx_height;
    saved.ox = ui_ox;
    saved.oy = ui_oy;
    saved.scale = gfx_ui_scale;
    saved.inv = ui_inv;
    gfx_framebuffer = buffer;
    cols = side_cols;
    gfx_width = w > SCREEN_W ? SCREEN_W : w;
    gfx_height = h;
    set_scale();
}

#if FJ_SPLITSCREEN
static struct {
    uint8_t *fb;
    int w, h;
} whole;

void gfx_view_begin(uint8_t *buffer, int w, int h)
{
    whole.fb = gfx_framebuffer;
    whole.w = gfx_width;
    whole.h = gfx_height;
    gfx_framebuffer = buffer;
    gfx_width = w;
    gfx_height = h;
    set_scale();
    if (w < SCREEN_W) { /* narrower than the page: the page is drawn smaller */
        gfx_ui_scale = (fixed_t)(((int64_t)w << FRACBITS) / SCREEN_W);
        ui_inv = (fixed_t)(((int64_t)FRACUNIT << FRACBITS) / gfx_ui_scale);
        gfx_ui_anchor(1, 1);
    }
}

void gfx_view_end(void)
{
    gfx_framebuffer = whole.fb;
    gfx_width = whole.w;
    gfx_height = whole.h;
    set_scale();
}
#endif

void gfx_target_end(void)
{
    gfx_framebuffer = saved.fb;
    cols = saved.cols;
    gfx_width = saved.w;
    gfx_height = saved.h;
    ui_ox = saved.ox;
    ui_oy = saved.oy;
    gfx_ui_scale = saved.scale;
    ui_inv = saved.inv;
}

void gfx_set_ui_scaling(int mode)
{
    ui_mode = mode >= 0 && mode < UI_SCALE_COUNT ? mode : UI_SCALE_INTEGER;
    set_scale();
}

void gfx_ui_anchor(int ax, int ay)
{
    int pw = (int)(((int64_t)SCREEN_W * gfx_ui_scale) >> FRACBITS);
    int ph = (int)(((int64_t)SCREEN_H * gfx_ui_scale) >> FRACBITS);
    ui_ox = (gfx_width - pw) * ax / 2;
    ui_oy = (gfx_height - ph) * ay / 2;
}

int gfx_ui_x(int x)
{
    return ui_ox + (int)(((int64_t)x * gfx_ui_scale) >> FRACBITS);
}

int gfx_ui_y(int y)
{
    return ui_oy + (int)(((int64_t)y * gfx_ui_scale) >> FRACBITS);
}

/* The page position whose pixel covers the middle of screen pixel s
   (no division: slow on a 486). */
static int page_x(int s)
{
    int64_t d = (int64_t)(2 * (s - ui_ox) + 1) * ui_inv;
    return (int)(d >> (FRACBITS + 1)); /* rounds down, negatives too */
}

static int page_y(int s)
{
    int64_t d = (int64_t)(2 * (s - ui_oy) + 1) * ui_inv;
    return (int)(d >> (FRACBITS + 1)); /* rounds down, negatives too */
}

/* A page rectangle in screen pixels, clipped. False if nothing is left. */
static bool screen_rect(int x, int y, int w, int h, int *x0, int *y0, int *x1, int *y1)
{
    *x0 = gfx_ui_x(x);
    *y0 = gfx_ui_y(y);
    *x1 = gfx_ui_x(x + w);
    *y1 = gfx_ui_y(y + h);
    if (*x0 < 0) *x0 = 0;
    if (*y0 < 0) *y0 = 0;
    if (*x1 > gfx_width) *x1 = gfx_width;
    if (*y1 > gfx_height) *y1 = gfx_height;
    return *x0 < *x1 && *y0 < *y1;
}

void gfx_clear(uint8_t color)
{
    memset(gfx_framebuffer, color, (size_t)gfx_width * gfx_height);
}

#define STAR_POINTS 10 /* five tips and the five corners between them */
#define STAR_WAIST  0.5f /* the corners' distance from the middle, of the tips' */

typedef struct {
    float x[STAR_POINTS], y[STAR_POINTS], slope[STAR_POINTS];
} star_t;

static void make_star(star_t *s, float radius, float turn, float squash)
{
    for (int i = 0; i < STAR_POINTS; i++) {
        float a = turn + (float)i * (6.2831853f / STAR_POINTS);
        float r = i & 1 ? radius * STAR_WAIST : radius;
        s->x[i] = gfx_width * 0.5f + r * (float)sin(a);
        s->y[i] = gfx_height * 0.5f - r * (float)cos(a) * squash;
    }
    for (int i = 0; i < STAR_POINTS; i++) {
        int j = (i + 1) % STAR_POINTS;
        float dy = s->y[j] - s->y[i];
        s->slope[i] = dy != 0 ? (s->x[j] - s->x[i]) / dy : 0;
    }
}

/* The stretches of row y inside the star, left to right, as pairs of
   columns (from, to); how many columns that is. */
static int star_row(const star_t *s, float y, int *cut)
{
    int n = 0;
    for (int i = 0; i < STAR_POINTS; i++) {
        int j = (i + 1) % STAR_POINTS;
        if ((s->y[i] <= y) == (s->y[j] <= y))
            continue;
        float x = s->x[i] + (y - s->y[i]) * s->slope[i];
        int c = x < 0 ? 0 : x > gfx_width ? gfx_width : (int)x;
        int k = n++;
        for (; k > 0 && cut[k - 1] > c; k--)
            cut[k] = cut[k - 1];
        cut[k] = c;
    }
    return n;
}

void gfx_star_curtain(int open, int full, uint8_t outside, uint8_t rim)
{
    if (open >= full)
        return;
    if (open <= 0) {
        gfx_clear(outside);
        return;
    }
#ifdef FJ_BEST_EFFORT
    /* No star on a 386: with the coprocessor emulated, each frame of it
       takes seconds. */
    return;
#endif
    float t = (float)open / full;
    /* 320x200 and 640x400 fill a 4:3 screen: their pixels are tall. */
    float squash = gfx_width * 10 == gfx_height * 16 ? 5.0f / 6.0f : 1.0f;
    float w = gfx_width * 0.5f, h = gfx_height * 0.5f / squash;
    /* Wide open, even the star's corners are past the screen's. It grows
       slowly at first, while it is small enough to be seen whole. */
    float radius = (float)sqrt(w * w + h * h) / STAR_WAIST * 1.15f * t * t;
    float band = 2.0f + gfx_width / 80.0f;
    float turn = (1.0f - t) * 2.5f;
    star_t inner, outer;
    make_star(&inner, radius, turn, squash);
    make_star(&outer, radius + band / STAR_WAIST, turn, squash);

    uint8_t *row = gfx_framebuffer;
    for (int y = 0; y < gfx_height; y++, row += gfx_width) {
        int in[STAR_POINTS], out[STAR_POINTS];
        int ni = star_row(&inner, y + 0.5f, in);
        int no = star_row(&outer, y + 0.5f, out);
        /* Black outside the outer star... */
        int x = 0;
        for (int k = 0; k + 1 < no; k += 2) {
            memset(row + x, outside, (size_t)(out[k] - x));
            x = out[k + 1];
        }
        memset(row + x, outside, (size_t)(gfx_width - x));
        /* ...and the rim between the two. */
        for (int k = 0; k + 1 < no; k += 2) {
            int from = out[k];
            for (int m = 0; m + 1 < ni; m += 2) {
                if (in[m + 1] <= from || in[m] >= out[k + 1])
                    continue;
                if (in[m] > from)
                    memset(row + from, rim, (size_t)(in[m] - from));
                from = in[m + 1];
            }
            if (out[k + 1] > from)
                memset(row + from, rim, (size_t)(out[k + 1] - from));
        }
    }
}

void gfx_fill_screen(int x, int y, int w, int h, uint8_t color)
{
    int x1 = x + w, y1 = y + h;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x1 > gfx_width) x1 = gfx_width;
    if (y1 > gfx_height) y1 = gfx_height;
    for (; y < y1 && x < x1; y++)
        memset(&gfx_framebuffer[y * gfx_width + x], color, (size_t)(x1 - x));
}

void gfx_pixel(int x, int y, uint8_t color)
{
    gfx_fill_rect(x, y, 1, 1, color);
}

void gfx_fill_rect(int x, int y, int w, int h, uint8_t color)
{
    int x0, y0, x1, y1;
    if (!screen_rect(x, y, w, h, &x0, &y0, &x1, &y1))
        return;
    for (; y0 < y1; y0++)
        memset(&gfx_framebuffer[y0 * gfx_width + x0], color, (size_t)(x1 - x0));
}

void gfx_draw(int x, int y, int w, int h, const uint8_t *pixels, int pitch,
              const uint8_t *map, int transparent)
{
    int x0, y0, x1, y1;
    if (w <= 0 || h <= 0 || !screen_rect(x, y, w, h, &x0, &y0, &x1, &y1))
        return;
    int n = x1 - x0;
    if (gfx_ui_scale == FRACUNIT) {
        /* 1:1, as on the 320x200 screen: no lookups. */
        const uint8_t *src = pixels + (y0 - gfx_ui_y(y)) * pitch + (x0 - gfx_ui_x(x));
        uint8_t *dst = gfx_framebuffer + y0 * gfx_width + x0;
        for (; y0 < y1; y0++, src += pitch, dst += gfx_width) {
            if (!map && transparent < 0) {
                memcpy(dst, src, (size_t)n);
            } else {
                for (int i = 0; i < n; i++) {
                    uint8_t c = src[i];
                    if (c != transparent)
                        dst[i] = map ? map[c] : c;
                }
            }
        }
        return;
    }
    /* Which source column and row each screen pixel shows. */
    for (int sx = x0; sx < x1; sx++) {
        int c = page_x(sx) - x;
        cols[sx - x0] = c < 0 ? 0 : c >= w ? w - 1 : c;
    }
    for (int sy = y0; sy < y1; sy++) {
        int r = page_y(sy) - y;
        const uint8_t *src = pixels + (r < 0 ? 0 : r >= h ? h - 1 : r) * pitch;
        uint8_t *dst = gfx_framebuffer + sy * gfx_width + x0;
        if (!map && transparent < 0) {
            for (int i = 0; i < n; i++)
                dst[i] = src[cols[i]];
        } else {
            for (int i = 0; i < n; i++) {
                uint8_t c = src[cols[i]];
                if (c != transparent)
                    dst[i] = map ? map[c] : c;
            }
        }
    }
}

void gfx_blit(int x, int y, int w, int h, const uint8_t *pixels)
{
    gfx_draw(x, y, w, h, pixels, w, NULL, -1);
}

void gfx_blit_masked(int x, int y, int w, int h, const uint8_t *pixels)
{
    gfx_draw(x, y, w, h, pixels, w, NULL, 0);
}

void gfx_remap_rect(int x, int y, int w, int h, const uint8_t *map)
{
    int x0, y0, x1, y1;
    if (!screen_rect(x, y, w, h, &x0, &y0, &x1, &y1))
        return;
    for (; y0 < y1; y0++) {
        uint8_t *p = gfx_framebuffer + y0 * gfx_width;
        if (gfx_dim_plane && (size_t)(y0 + 1) * (size_t)gfx_width <= dim_cap) {
            uint8_t *d = gfx_dim_plane + y0 * gfx_width;
            gfx_dimmed = true;
            for (int i = x0; i < x1; i++) {
                if (p[i] == gfx_key)
                    d[i] = 1; /* over the 3D view: dimmed by the platform */
                else
                    p[i] = map[p[i]];
            }
            continue;
        }
        for (int i = x0; i < x1; i++)
            p[i] = map[p[i]];
    }
}

void gfx_text(int x, int y, const char *text, uint8_t color, int scale)
{
    for (; *text; text++, x += FONT8X8_W * scale) {
        const uint8_t *glyph = font8x8[(unsigned char)*text & 0x7F];
        for (int row = 0; row < FONT8X8_H; row++) {
            for (int col = 0; col < FONT8X8_W; col++) {
                if (glyph[row] & (1 << col))
                    gfx_fill_rect(x + col * scale, y + row * scale, scale, scale, color);
            }
        }
    }
}

int gfx_text_width(const char *text, int scale)
{
    return (int)strlen(text) * FONT8X8_W * scale;
}
