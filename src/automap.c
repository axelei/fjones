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

#include <math.h>
#include <stdio.h>

#include "font.h"
#include "game.h"
#include "hud.h"
#include "lang.h"
#include "level.h"
#include "platform.h"
#include "play.h"
#include "render.h"

#define ZOOM_START 0.25 /* page pixels per map unit */
#define ZOOM_MAX   4.0
#define ZOOM_STEP  1.04 /* per tic held: twice as big in half a second */
#define MINI_ZOOM  0.3  /* for am_draw_mini */
#define PAN_SPEED  5.0  /* page pixels per tic (twice with Shift) */

static bool active;
static double cx, cy;               /* map position at the screen's centre */
static double zoom = ZOOM_START;
static double minx, miny, maxx, maxy; /* the level's extent */

static double fit_zoom(void)
{
    double w = maxx - minx, h = maxy - miny;
    double zx = w > 0 ? 300.0 / w : ZOOM_MAX, zy = h > 0 ? 120.0 / h : ZOOM_MAX;
    double z = zx < zy ? zx : zy;
    return z > ZOOM_MAX ? ZOOM_MAX : z;
}

static void clamp_view(void)
{
    double zmin = fit_zoom();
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
    cx = player.mo->x / 65536.0;
    cy = player.mo->y / 65536.0;
}

void am_open(void)
{
    if (numvertices <= 0 || !player.mo)
        return;
    minx = maxx = vertices[0].x / 65536.0;
    miny = maxy = vertices[0].y / 65536.0;
    for (int i = 1; i < numvertices; i++) {
        double x = vertices[i].x / 65536.0, y = vertices[i].y / 65536.0;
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

void am_update(const bool *pressed, const bool *down)
{
    if (pressed[KEY_TAB] || pressed[KEY_ESCAPE]) {
        active = false;
        return;
    }
    if (pressed[KEY_HOME])
        centre_on_player();
    if (pressed[KEY_END]) {
        cx = (minx + maxx) / 2;
        cy = (miny + maxy) / 2;
        zoom = fit_zoom();
    }
    double step = PAN_SPEED / zoom * (down[KEY_LSHIFT] || down[KEY_RSHIFT] ? 2 : 1);
    if (down[KEY_LEFT])  cx -= step;
    if (down[KEY_RIGHT]) cx += step;
    if (down[KEY_UP])    cy += step;
    if (down[KEY_DOWN])  cy -= step;
    if (down[KEY_W] || down[KEY_D] || down[KEY_EQUALS] || down[KEY_RBRACKET] ||
        down[KEY_KP_PLUS] || down[KEY_PGUP])
        zoom *= ZOOM_STEP;
    if (down[KEY_S] || down[KEY_A] || down[KEY_MINUS] || down[KEY_SLASH] ||
        down[KEY_KP_MINUS] || down[KEY_PGDN])
        zoom /= ZOOM_STEP;
    clamp_view();
}

/* --- drawing ------------------------------------------------------------- */

static double unit;  /* screen pixels per page pixel */
static double scale; /* screen pixels per map unit */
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

/* A line between screen positions, clipped to the screen (Liang-Barsky). */
static void screen_line(double x0, double y0, double x1, double y1, uint8_t c)
{
    double xmax = gfx_width - 1, ymax = gfx_height - 1;
    double dx = x1 - x0, dy = y1 - y0, t0 = 0, t1 = 1;
    const double p[4] = { -dx, dx, -dy, dy };
    const double q[4] = { x0, xmax - x0, y0, ymax - y0 };
    for (int i = 0; i < 4; i++) {
        if (p[i] == 0) {
            if (q[i] < 0)
                return;
            continue;
        }
        double t = q[i] / p[i];
        if (p[i] < 0) {
            if (t > t1) return;
            if (t > t0) t0 = t;
        } else {
            if (t < t0) return;
            if (t < t1) t1 = t;
        }
    }
    int ax = (int)(x0 + t0 * dx + 0.5), ay = (int)(y0 + t0 * dy + 0.5);
    int bx = (int)(x0 + t1 * dx + 0.5), by = (int)(y0 + t1 * dy + 0.5);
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

static double to_sx(double x) { return gfx_width / 2.0 + (x - cx) * scale; }
static double to_sy(double y) { return gfx_height / 2.0 - (y - cy) * scale; }

static void map_line(double x0, double y0, double x1, double y1, uint8_t c)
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
    font_draw(FONT_SMALL, 4, 3 + lh, T(TXT_MAP_KEYS), TINT_GRAY);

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
    snprintf(buf, sizeof buf, T(TXT_MAP_SCORE), player.stats.score);
    font_draw(FONT_SMALL, x + 12, y + lh + 2, buf, TINT_GOLD);

    gfx_ui_anchor(2, 2);
    hud_draw_inventory(&player, SCREEN_W - 4 - HUD_INVENTORY_W, SCREEN_H - 4 - HUD_INVENTORY_H);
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

    double ux = gfx_width / (double)SCREEN_W, uy = gfx_height / (double)SCREEN_H;
    unit = ux < uy ? ux : uy;
    if (unit < 1)
        unit = 1;
    scale = zoom * unit;
    brush = (int)unit;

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
        map_line(ld->v1->x / 65536.0, ld->v1->y / 65536.0, ld->v2->x / 65536.0,
                 ld->v2->y / 65536.0, c);
    }

    /* The exit, once the room it is in has been seen. */
    for (const mobj_t *mo = mobjs; mo; mo = mo->next) {
        if (!(mo->flags & MF_EXIT) || !mo->subsector || !sector_seen(mo->subsector->sector))
            continue;
        double r = mo->radius / 65536.0 * scale;
        if (r < 3 * unit)
            r = 3 * unit;
        double x = to_sx(mo->x / 65536.0), y = to_sy(mo->y / 65536.0);
        screen_line(x - r, y - r, x + r, y - r, col_use);
        screen_line(x + r, y - r, x + r, y + r, col_use);
        screen_line(x + r, y + r, x - r, y + r, col_use);
        screen_line(x - r, y + r, x - r, y - r, col_use);
        screen_line(x - r, y - r, x + r, y + r, col_use);
        screen_line(x - r, y + r, x + r, y - r, col_use);
    }

    /* The player: an arrow the way they face, the same size at any zoom. */
    static const double arrow[][4] = {
        { -7, 0, 7, 0 }, { 7, 0, 2, 4 }, { 7, 0, 2, -4 }, { -7, 0, -10, 3 }, { -7, 0, -10, -3 },
    };
    double a = player.mo->angle * (2 * 3.14159265358979 / 4294967296.0);
    double ca = cos(a) * unit, sa = sin(a) * unit;
    double px = to_sx(player.mo->x / 65536.0), py = to_sy(player.mo->y / 65536.0);
    for (unsigned i = 0; i < sizeof arrow / sizeof *arrow; i++) {
        const double *l = arrow[i];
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
    double keep_x = cx, keep_y = cy, keep_zoom = zoom;
    centre_on_player();
    zoom = MINI_ZOOM;
    draw_map(pal);
    cx = keep_x;
    cy = keep_y;
    zoom = keep_zoom;
}
