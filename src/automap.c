/*
 * The map. Walls are marked as seen (ML_MAPPED) by the renderer when they
 * are drawn, and saved with the game. North is up; the player is an arrow.
 *
 * Colours: solid walls light grey, steps (floor height changes) brown,
 * ceiling height changes dark grey, and what the player can use green:
 * doors, lifts and the exit. Doors locked by a keycard are in its colour.
 *
 * Sizes are in pixels of the 320x200 page, scaled to the screen like the
 * HUD's "exact" setting, so the map looks the same at every resolution.
 */

#include "automap.h"

#include <stdio.h>
#include <stdlib.h>

#include "font.h"
#include "game.h"
#include "hud.h"
#include "input.h"
#include "lang.h"
#include "padicons.h"
#include "level.h"
#include "platform.h"
#include "play.h"
#include "render.h"

/* All in 16.16 fixed point, as Doom's map was: with an emulated coprocessor (the 386
   build) doubles made every frame of the map take seconds. */
#define ZOOM_START (FRACUNIT / 4)   /* page pixels per map unit */
#define ZOOM_MAX   (4 * FRACUNIT)
#define ZOOM_STEP  68157            /* 1.04 per tic held: twice as big in half a second */
#define MINI_ZOOM  19661            /* 0.3, for am_draw_mini */
#define PAN_SPEED  (5 * FRACUNIT)   /* page pixels per tic (twice with Shift) */

static bool active;
static fixed_t cx, cy;                /* map position at the screen's centre */
static fixed_t zoom = ZOOM_START;
static fixed_t minx, miny, maxx, maxy; /* the level's extent */

static fixed_t fit_zoom(void)
{
    int64_t w = (int64_t)maxx - minx, h = (int64_t)maxy - miny; /* a level can be 64000 units wide */
    fixed_t zx = w > 0 ? fixed_div(300 * FRACUNIT, w > FIXED_MAX ? FIXED_MAX : (fixed_t)w) : ZOOM_MAX;
    fixed_t zy = h > 0 ? fixed_div(120 * FRACUNIT, h > FIXED_MAX ? FIXED_MAX : (fixed_t)h) : ZOOM_MAX;
    fixed_t z = zx < zy ? zx : zy;
    return z > ZOOM_MAX ? ZOOM_MAX : z;
}

static void clamp_view(void)
{
    fixed_t zmin = fit_zoom();
    if (zoom < zmin)
        zoom = zmin;
    if (zoom > ZOOM_MAX)
        zoom = ZOOM_MAX;
    if (cx < minx) cx = minx;
    if (cx > maxx) cx = maxx;
    if (cy < miny) cy = miny;
    if (cy > maxy) cy = maxy;
}

static void centre_on_player(void)
{
    cx = VIEWPLAYER->mo->x;
    cy = VIEWPLAYER->mo->y;
}

void am_open(void)
{
    if (numvertices <= 0 || !VIEWPLAYER->mo)
        return;
    minx = maxx = vertices[0].x;
    miny = maxy = vertices[0].y;
    for (int i = 1; i < numvertices; i++) {
        fixed_t x = vertices[i].x, y = vertices[i].y;
        if (x < minx) minx = x;
        if (x > maxx) maxx = x;
        if (y < miny) miny = y;
        if (y > maxy) maxy = y;
    }
    centre_on_player();
    clamp_view();
    active = true;
}

void am_close(void)
{
    active = false;
}

bool am_active(void)
{
    return active;
}

/* A gamepad: the left stick or the d-pad move the map (the stick as far as it is pushed), the shoulder buttons
   or the right stick zoom (R and up: in). */
static void pad_view(fixed_t step)
{
    const plat_pad_t *p = input_pad();
    const int far = PAD_AXIS_MAX / 4;
    int mx = abs(p->lx) > far ? p->lx : 0, my = abs(p->ly) > far ? p->ly : 0;
    if (input_down(IN_PAD + PAD_LEFT)) mx = -PAD_AXIS_MAX;
    if (input_down(IN_PAD + PAD_RIGHT)) mx = PAD_AXIS_MAX;
    if (input_down(IN_PAD + PAD_UP)) my = -PAD_AXIS_MAX; /* (a stick's down is positive) */
    if (input_down(IN_PAD + PAD_DOWN)) my = PAD_AXIS_MAX;
    cx += (fixed_t)((int64_t)step * mx / PAD_AXIS_MAX);
    cy -= (fixed_t)((int64_t)step * my / PAD_AXIS_MAX);
    if (input_down(IN_PAD + PAD_RB) || p->ry < -PAD_AXIS_MAX / 2)
        zoom = fixed_mul(zoom, ZOOM_STEP);
    if (input_down(IN_PAD + PAD_LB) || p->ry > PAD_AXIS_MAX / 2)
        zoom = fixed_div(zoom, ZOOM_STEP);
}

void am_update(const bool *pressed, const bool *down)
{
    if (pressed[KEY_TAB] || pressed[KEY_ESCAPE]) {
        active = false;
        return;
    }
    if (pressed[KEY_HOME])
        centre_on_player();
    if (pressed[KEY_END]) {
        cx = minx / 2 + maxx / 2;
        cy = miny / 2 + maxy / 2;
        zoom = fit_zoom();
    }
    fixed_t step = fixed_div(PAN_SPEED, zoom) * (down[KEY_LSHIFT] || down[KEY_RSHIFT] ? 2 : 1);
    /* WASD moves the map; the arrows zoom (up and right in, down and left out). */
    if (down[KEY_A]) cx -= step;
    if (down[KEY_D]) cx += step;
    if (down[KEY_W]) cy += step;
    if (down[KEY_S]) cy -= step;
    if (down[KEY_UP] || down[KEY_RIGHT] || down[KEY_EQUALS] || down[KEY_RBRACKET] ||
        down[KEY_KP_PLUS] || down[KEY_PGUP])
        zoom = fixed_mul(zoom, ZOOM_STEP);
    if (down[KEY_DOWN] || down[KEY_LEFT] || down[KEY_MINUS] || down[KEY_SLASH] ||
        down[KEY_KP_MINUS] || down[KEY_PGDN])
        zoom = fixed_div(zoom, ZOOM_STEP);
    /* A notch of the mouse wheel zooms by six tics' worth: up in, down out. */
    if (input_pressed(IN_WHEEL_UP))
        for (int i = 0; i < 6; i++)
            zoom = fixed_mul(zoom, ZOOM_STEP);
    if (input_pressed(IN_WHEEL_DOWN))
        for (int i = 0; i < 6; i++)
            zoom = fixed_div(zoom, ZOOM_STEP);
    pad_view(step);
    clamp_view();
}

/* --- drawing ------------------------------------------------------------- */

static fixed_t unit;  /* screen pixels per page pixel */
static fixed_t scale; /* screen pixels per map unit */
static int brush;    /* line thickness in screen pixels */

static int nearest(const gfx_color *pal, int r, int g, int b)
{
    int best = 0;
    long best_d = -1;
    for (int i = 0; i < 256; i++) {
        long dr = pal[i].r - r, dg = pal[i].g - g, db = pal[i].b - b;
        long d = 3 * dr * dr + 4 * dg * dg + 2 * db * db;
        if (best_d < 0 || d < best_d) {
            best_d = d;
            best = i;
        }
    }
    return best;
}

static void plot(int x, int y, uint8_t c)
{
    for (int j = 0; j < brush; j++) {
        if (y + j >= gfx_height)
            break;
        uint8_t *row = gfx_framebuffer + (y + j) * gfx_width;
        for (int i = 0; i < brush && x + i < gfx_width; i++)
            row[x + i] = c;
    }
}

/* Screen positions are 16.16 in pixels (int64: a zoomed-in map has lines far off the
   screen); the line is clipped in 24.8 (Cohen-Sutherland, as Doom did) and drawn
   with Bresenham. */
#define SUB 8

static int32_t to_sub(int64_t v)
{
    v >>= FRACBITS - SUB;
    return v > INT32_MAX / 2 ? INT32_MAX / 2 : v < INT32_MIN / 2 ? INT32_MIN / 2 : (int32_t)v;
}

enum { OUT_LEFT = 1, OUT_RIGHT = 2, OUT_TOP = 4, OUT_BOTTOM = 8 };

static int outcode(int32_t x, int32_t y, int32_t xmax, int32_t ymax)
{
    return (x < 0 ? OUT_LEFT : x > xmax ? OUT_RIGHT : 0) | (y < 0 ? OUT_TOP : y > ymax ? OUT_BOTTOM : 0);
}

static void screen_line(int64_t fx0, int64_t fy0, int64_t fx1, int64_t fy1, uint8_t c)
{
    int32_t x0 = to_sub(fx0), y0 = to_sub(fy0), x1 = to_sub(fx1), y1 = to_sub(fy1);
    const int32_t xmax = (gfx_width - 1) << SUB, ymax = (gfx_height - 1) << SUB;
    int c0 = outcode(x0, y0, xmax, ymax), c1 = outcode(x1, y1, xmax, ymax);
    for (;;) {
        if (!(c0 | c1))
            break;
        if (c0 & c1)
            return;
        int out = c0 ? c0 : c1;
        int32_t x, y;
        if (out & OUT_BOTTOM) {
            y = ymax;
            x = (int32_t)(x0 + ((int64_t)x1 - x0) * (ymax - y0) / ((int64_t)y1 - y0));
        } else if (out & OUT_TOP) {
            y = 0;
            x = (int32_t)(x0 + ((int64_t)x1 - x0) * (0 - y0) / ((int64_t)y1 - y0));
        } else if (out & OUT_RIGHT) {
            x = xmax;
            y = (int32_t)(y0 + ((int64_t)y1 - y0) * (xmax - x0) / ((int64_t)x1 - x0));
        } else {
            x = 0;
            y = (int32_t)(y0 + ((int64_t)y1 - y0) * (0 - x0) / ((int64_t)x1 - x0));
        }
        if (out == c0) {
            x0 = x;
            y0 = y;
            c0 = outcode(x0, y0, xmax, ymax);
        } else {
            x1 = x;
            y1 = y;
            c1 = outcode(x1, y1, xmax, ymax);
        }
    }
    int ax = (x0 + (1 << (SUB - 1))) >> SUB, ay = (y0 + (1 << (SUB - 1))) >> SUB;
    int bx = (x1 + (1 << (SUB - 1))) >> SUB, by = (y1 + (1 << (SUB - 1))) >> SUB;
    int sx = ax < bx ? 1 : -1, sy = ay < by ? 1 : -1;
    int ex = bx > ax ? bx - ax : ax - bx, ey = by > ay ? by - ay : ay - by;
    int err = ex - ey;
    for (;;) {
        plot(ax, ay, c);
        if (ax == bx && ay == by)
            break;
        int e2 = 2 * err;
        if (e2 > -ey) { err -= ey; ax += sx; }
        if (e2 < ex)  { err += ex; ay += sy; }
    }
}

/* A map position on the screen, in 16.16 pixels. */
static int64_t to_sx(fixed_t x) { return ((int64_t)gfx_width << (FRACBITS - 1)) + ((int64_t)(x - cx) * scale >> FRACBITS); }
static int64_t to_sy(fixed_t y) { return ((int64_t)gfx_height << (FRACBITS - 1)) - ((int64_t)(y - cy) * scale >> FRACBITS); }

static void map_line(fixed_t x0, fixed_t y0, fixed_t x1, fixed_t y1, uint8_t c)
{
    screen_line(to_sx(x0), to_sy(y0), to_sx(x1), to_sy(y1), c);
}

static bool sector_seen(const sector_t *sec)
{
    for (int i = 0; i < sec->linecount; i++)
        if (sec->lines[i]->flags & ML_MAPPED)
            return true;
    return false;
}

/* Darkens whole screen rows, for text over the map. */
static void darken_rows(int y0, int y1)
{
    const uint8_t *map = r_colormap(22);
    if (y0 < 0) y0 = 0;
    if (y1 > gfx_height) y1 = gfx_height;
    for (int y = y0; y < y1; y++) {
        uint8_t *p = gfx_framebuffer + y * gfx_width;
        for (int x = 0; x < gfx_width; x++)
            p[x] = map[p[x]];
    }
}

static void draw_text(int level, const char *level_name)
{
    char buf[96];
    int lh = font_line_height(FONT_SMALL);
    int kills, total_kills, items, total_items;
    p_level_counts(&kills, &total_kills, &items, &total_items);

    /* Top: the level and the keys. */
    gfx_ui_anchor(0, 0);
    darken_rows(0, gfx_ui_y(4 + 2 * lh));
    snprintf(buf, sizeof buf, T(TXT_LEVEL_START), level, level_name);
    font_draw(FONT_SMALL, 4, 3, buf, TINT_GOLD);
    if (input_pad_style()) {
        padicons_palette(gfx_palette);
        padhint_draw(FONT_SMALL, 4, 3 + lh, T(TXT_MAP_KEYS_PAD), TINT_GRAY);
    } else {
        font_draw(FONT_SMALL, 4, 3 + lh, T(TXT_MAP_KEYS), TINT_GRAY);
    }

    /* Bottom: the stats, and what the player carries. */
    gfx_ui_anchor(0, 2);
    int top = SCREEN_H - HUD_INVENTORY_H - 8;
    darken_rows(gfx_ui_y(top), gfx_height);
    int y = top + 4;
    unsigned secs = leveltime / GAME_TICK_HZ;
    snprintf(buf, sizeof buf, T(TXT_MAP_KILLS), kills, total_kills);
    int x = font_draw(FONT_SMALL, 4, y, buf, TINT_CHROME);
    snprintf(buf, sizeof buf, T(TXT_MAP_ITEMS), items, total_items);
    font_draw(FONT_SMALL, x + 12, y, buf, TINT_CHROME);
    snprintf(buf, sizeof buf, T(TXT_MAP_TIME), (int)(secs / 60), (int)(secs % 60));
    x = font_draw(FONT_SMALL, 4, y + lh + 2, buf, TINT_CHROME);
    snprintf(buf, sizeof buf, T(TXT_MAP_SCORE), VIEWPLAYER->stats.score);
    font_draw(FONT_SMALL, x + 12, y + lh + 2, buf, TINT_GOLD);

    gfx_ui_anchor(2, 2);
    hud_draw_inventory(VIEWPLAYER, SCREEN_W - 4 - HUD_INVENTORY_W, SCREEN_H - 4 - HUD_INVENTORY_H);
    gfx_ui_anchor(1, 1);
}

static void draw_map(const gfx_color *pal)
{
    const uint8_t col_wall = (uint8_t)nearest(pal, 200, 200, 200);
    const uint8_t col_step = (uint8_t)nearest(pal, 150, 110, 70);
    const uint8_t col_ceil = (uint8_t)nearest(pal, 95, 95, 105);
    const uint8_t col_use = (uint8_t)nearest(pal, 60, 225, 60);
    const uint8_t col_red = (uint8_t)nearest(pal, 235, 40, 40);
    const uint8_t col_yellow = (uint8_t)nearest(pal, 245, 215, 50);
    const uint8_t col_blue = (uint8_t)nearest(pal, 70, 110, 245);
    const uint8_t col_player = (uint8_t)nearest(pal, 255, 255, 255);

    fixed_t ux = fixed_div(gfx_width * FRACUNIT, SCREEN_W * FRACUNIT);
    fixed_t uy = fixed_div(gfx_height * FRACUNIT, SCREEN_H * FRACUNIT);
    unit = ux < uy ? ux : uy;
    if (unit < FRACUNIT)
        unit = FRACUNIT;
    scale = fixed_mul(zoom, unit);
    brush = unit >> FRACBITS;

    gfx_clear(0);

    for (int i = 0; i < numlines; i++) {
        const line_t *ld = &lines[i];
        if (!(ld->flags & ML_MAPPED) || (ld->flags & ML_DONTDRAW))
            continue;
        const sector_t *front = ld->frontsector, *back = ld->backsector;
        if (ld->flags & ML_SECRET)
            back = NULL; /* looks like a solid wall */
        const sector_t *moving = front && front->type != SECTOR_NORMAL ? front
                               : back && back->type != SECTOR_NORMAL   ? back
                                                                       : NULL;
        /* A hidden door, or a wall that can be blown up, is a plain wall on the
           map until it has been opened. */
        bool disguised = moving && (moving->flags & (SF_HIDDEN | SF_BREAKABLE)) &&
                         !moving->mover && moving->ceilingheight <= moving->floorheight;
        uint8_t c;
        if (disguised || ld->special == SPECIAL_ILLUSORY)
            c = col_wall;
        else if (LINE_IS_SWITCH(ld) && ld->lock)
            c = ld->lock == LOCK_RED ? col_red : ld->lock == LOCK_YELLOW ? col_yellow : col_blue;
        else if (moving)
            c = moving->lock == LOCK_RED ? col_red : moving->lock == LOCK_YELLOW ? col_yellow
              : moving->lock == LOCK_BLUE ? col_blue : col_use;
        else if (!back)
            c = col_wall;
        else if (front->floorheight != back->floorheight)
            c = col_step;
        else if (front->ceilingheight != back->ceilingheight)
            c = col_ceil;
        else
            continue; /* nothing changes there: no line, as in Doom */
        map_line(ld->v1->x, ld->v1->y, ld->v2->x, ld->v2->y, c);
    }

    /* The exit, once the room it is in has been seen. */
    for (const mobj_t *mo = mobjs; mo; mo = mo->next) {
        if (!(mo->flags & MF_EXIT) || !mo->subsector || !sector_seen(mo->subsector->sector))
            continue;
        int64_t r = fixed_mul(mo->radius, scale);
        if (r < 3 * unit)
            r = 3 * unit;
        int64_t x = to_sx(mo->x), y = to_sy(mo->y);
        screen_line(x - r, y - r, x + r, y - r, col_use);
        screen_line(x + r, y - r, x + r, y + r, col_use);
        screen_line(x + r, y + r, x - r, y + r, col_use);
        screen_line(x - r, y + r, x - r, y - r, col_use);
        screen_line(x - r, y - r, x + r, y + r, col_use);
        screen_line(x - r, y + r, x + r, y - r, col_use);
    }

    /* The player: an arrow the way they face, the same size at any zoom. */
    static const int arrow[][4] = {
        { -7, 0, 7, 0 }, { 7, 0, 2, 4 }, { 7, 0, 2, -4 }, { -7, 0, -10, 3 }, { -7, 0, -10, -3 },
    };
    unsigned fine = VIEWPLAYER->mo->angle >> ANGLETOFINESHIFT;
    int64_t ca = fixed_mul(finecosine[fine], unit), sa = fixed_mul(finesine[fine], unit);
    int64_t px = to_sx(VIEWPLAYER->mo->x), py = to_sy(VIEWPLAYER->mo->y);
    for (unsigned i = 0; i < sizeof arrow / sizeof *arrow; i++) {
        const int *l = arrow[i];
        screen_line(px + l[0] * ca - l[1] * sa, py - (l[0] * sa + l[1] * ca),
                    px + l[2] * ca - l[3] * sa, py - (l[2] * sa + l[3] * ca), col_player);
    }
}

void am_draw(const gfx_color *pal, int level, const char *level_name)
{
    draw_map(pal);
    draw_text(level, level_name);
}

void am_draw_mini(const gfx_color *pal)
{
    /* Round the player, at a set zoom; the map's own view is left as it was. */
    fixed_t keep_x = cx, keep_y = cy, keep_zoom = zoom;
    centre_on_player();
    zoom = MINI_ZOOM;
    draw_map(pal);
    cx = keep_x;
    cy = keep_y;
    zoom = keep_zoom;
}
