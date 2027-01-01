/*
 * The map. Walls are marked as seen (ML_MAPPED) by the renderer when they
 * are drawn, and saved with the game. North is up; the player is an arrow.
 *
 * Colours: solid walls light grey, steps (floor height changes) brown,
 * ceiling height changes dark grey, and what the player can use green:
 * doors, lifts and the exit. Doors locked by a keycard are in its colour.
 *
 * With map hints on (settings.map_hints), of what has been seen: switches are
 * small squares (orange, dimmed once used, or the card's colour), what opens
 * from somewhere else is orange, floors that hurt are outlined in dark red,
 * keycards are diamonds, teleporter pads outlined in a dim purple (with a
 * dot where they send to, once taken). What a switch has just moved blinks, and so does the
 * switch of a shut way that has been tried.
 *
 * Sizes are in pixels of the 320x200 page, scaled to the screen like the
 * HUD's "exact" setting, so the map looks the same at every resolution.
 */

#include "automap.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "font.h"
#include "game.h"
#include "hud.h"
#include "input.h"
#include "lang.h"
#include "menu.h"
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
static fixed_t scale;                  /* screen pixels per map unit, as last drawn */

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

/* --- hints: what has been going on ---------------------------------------- */

#define RECENT_TICS (5 * 35) /* of looking at the map */

static int serial = -1;       /* the level these are of (p_level_serial) */
static int hintlines, hintsectors;
static int16_t *was_switch;   /* each line's switchtics, to see one thrown */
static uint16_t *recent;      /* each sector: tics of blinking left */
static uint8_t *elsewhere;    /* each sector: 1 opens from elsewhere, 2 the same for too high a floor */
static unsigned hintclock, judged;
static const sector_t *asked; /* the shut way last tried: its switches blink */
static const char *was_message;
static fixed_t was_x, was_y;

static bool teleport_line(const line_t *ld)
{
    return ld->special == SPECIAL_TELEPORT ||
           (ld->action == ACT_TELEPORT &&
            (LINE_IS_SWITCH(ld) || ld->special == SPECIAL_WALK || ld->special == SPECIAL_REWALK));
}

static bool switch_line(const line_t *ld)
{
    return LINE_IS_SWITCH(ld) || (ld->special == SPECIAL_SHOOT && !ld->backsector);
}

static void judge(void)
{
    for (int i = 0; i < numsectors; i++)
        elsewhere[i] = sectors[i].tag
                     ? (uint8_t)((p_opens_elsewhere(&sectors[i], false) ? 1 : 0) |
                                 (p_opens_elsewhere(&sectors[i], true) ? 2 : 0))
                     : 0;
    judged = hintclock;
}

/* Whether `sec` shuts the way from `from`, and is opened from somewhere else. */
static bool shut_elsewhere(const sector_t *sec, const sector_t *from)
{
    fixed_t top = sec->ceilingheight < from->ceilingheight ? sec->ceilingheight : from->ceilingheight;
    fixed_t bottom = sec->floorheight > from->floorheight ? sec->floorheight : from->floorheight;
    bool high = sec->floorheight - from->floorheight > MAXSTEP;
    return (high || top - bottom < 56 * FRACUNIT) && (elsewhere[sec - sectors] & (high ? 2 : 1));
}

/* The shut way ahead of the player, if there is one close. */
static const sector_t *facing_shut(const mobj_t *mo)
{
    unsigned fine = mo->angle >> ANGLETOFINESHIFT;
    fixed_t dx = USERANGE * finecosine[fine], dy = USERANGE * finesine[fine];
    lineiter_t li;
    lineiter_segment(&li, mo->x, mo->y, mo->x + dx, mo->y + dy);
    for (line_t *ld; (ld = lineiter_next(&li));) {
        fixed_t t, u;
        if (!ld->backsector || !fixed_ray_line(dx, dy, ld->v1->x - mo->x, ld->v1->y - mo->y, ld->dx, ld->dy, &t, &u) ||
            t < 0 || t > FRACUNIT || u < 0 || u > FRACUNIT)
            continue;
        bool front = point_on_line_side(mo->x, mo->y, ld) == 0;
        const sector_t *near = front ? ld->frontsector : ld->backsector;
        const sector_t *far = front ? ld->backsector : ld->frontsector;
        if (shut_elsewhere(far, near))
            return far;
    }
    return NULL;
}

/* The player has been moved a long way: mark the pad that did it. */
static void note_teleport(void)
{
    line_t *best = NULL;
    int64_t best_d = (int64_t)96 * 96;
    for (int i = 0; i < numlines; i++) {
        line_t *ld = &lines[i];
        if (!teleport_line(ld))
            continue;
        int64_t x = ((int64_t)ld->v1->x + ld->dx / 2 - was_x) >> FRACBITS;
        int64_t y = ((int64_t)ld->v1->y + ld->dy / 2 - was_y) >> FRACBITS;
        if (x * x + y * y < best_d) {
            best_d = x * x + y * y;
            best = ld;
        }
    }
    if (best)
        best->flags |= ML_TELEUSED;
}

static bool hints_reset(const mobj_t *mo)
{
    if (serial == p_level_serial && hintlines == numlines && hintsectors == numsectors)
        return true;
    serial = -1;
    int16_t *s = realloc(was_switch, (size_t)numlines * sizeof *s);
    if (s)
        was_switch = s;
    uint16_t *r = realloc(recent, (size_t)numsectors * sizeof *r);
    if (r)
        recent = r;
    uint8_t *e = realloc(elsewhere, (size_t)numsectors);
    if (e)
        elsewhere = e;
    if (!s || !r || !e)
        return false; /* (no room: no hints) */
    hintlines = numlines;
    hintsectors = numsectors;
    serial = p_level_serial;
    for (int i = 0; i < numlines; i++)
        was_switch[i] = lines[i].switchtics;
    memset(recent, 0, (size_t)numsectors * sizeof *recent);
    asked = NULL;
    was_message = NULL;
    was_x = mo->x;
    was_y = mo->y;
    judge();
    return true;
}

void am_tick(bool looking)
{
    const mobj_t *mo = VIEWPLAYER->mo;
    if (!mo || numsectors <= 0 || !hints_reset(mo))
        return;
    hintclock++;
    if (looking) {
        for (int i = 0; i < numsectors; i++)
            if (recent[i])
                recent[i]--;
        if (hintclock - judged >= 35)
            judge();
    }
    for (int i = 0; i < numlines; i++) {
        const line_t *ld = &lines[i];
        if (ld->switchtics == was_switch[i])
            continue;
        bool thrown = !was_switch[i] && switch_line(ld) && ld->tag && ld->action != ACT_TELEPORT;
        was_switch[i] = ld->switchtics;
        if (!thrown)
            continue;
        for (int k = 0; k < numsectors; k++)
            if (sectors[k].tag == ld->tag && !(sectors[k].flags & SF_SECRET))
                recent[k] = RECENT_TICS;
        judge();
    }
    const char *message = VIEWPLAYER->message;
    if (message != was_message && message == T(TXT_DOOR_ELSEWHERE)) {
        judge();
        const sector_t *found = facing_shut(mo);
        if (found)
            asked = found;
    }
    was_message = message;
    int64_t dx = ((int64_t)mo->x - was_x) >> FRACBITS, dy = ((int64_t)mo->y - was_y) >> FRACBITS;
    if (dx * dx + dy * dy > 100 * 100)
        note_teleport();
    was_x = mo->x;
    was_y = mo->y;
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
#if FJ_TOUCH_MAP
    float dx, dy;
    plat_touch_drag(1, 1, &dx, &dy); /* (what was dragged before the map was up is not for it) */
#endif
    if (hints_reset(VIEWPLAYER->mo))
        judge();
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
#if FJ_TOUCH_MAP
    float dx, dy; /* the map goes with the finger */
    plat_touch_drag(gfx_width, gfx_height, &dx, &dy);
    if (scale > 0) {
        cx -= (fixed_t)(dx * (float)FRACUNIT * (float)FRACUNIT / (float)scale);
        cy += (fixed_t)(dy * (float)FRACUNIT * (float)FRACUNIT / (float)scale);
    }
#endif
    clamp_view();
}

/* --- drawing ------------------------------------------------------------- */

static fixed_t unit;  /* screen pixels per page pixel */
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

/* A filled square (or a diamond) round a map position, r page pixels out. */
static void marker(fixed_t x, fixed_t y, int r, uint8_t c, bool diamond)
{
    int64_t sx = to_sx(x), sy = to_sy(y), reach = (int64_t)r * unit;
    for (int64_t j = -reach; j <= reach; j += (int64_t)brush << FRACBITS) {
        int64_t half = diamond ? reach - (j < 0 ? -j : j) : reach;
        screen_line(sx - half, sy + j, sx + half, sy + j, c);
    }
}

/* Where a teleporter line sends to. */
static bool teleport_goes(const line_t *ld, fixed_t *x, fixed_t *y)
{
    for (int i = 0; i < nummapthings; i++) {
        const mapthing_t *t = &mapthings[i];
        if (strcmp(t->type, "teleportdest") == 0 &&
            point_in_subsector(t->x, t->y)->sector->tag == ld->tag) {
            *x = t->x;
            *y = t->y;
            return true;
        }
    }
    for (int i = 0; i < numlines; i++) /* a line to line teleporter */
        if (&lines[i] != ld && lines[i].special == SPECIAL_NONE && lines[i].tag == ld->tag) {
            *x = lines[i].v1->x + lines[i].dx / 2;
            *y = lines[i].v1->y + lines[i].dy / 2;
            return true;
        }
    return false;
}

static uint8_t card_colour(int lock, uint8_t red, uint8_t yellow, uint8_t blue)
{
    return lock == LOCK_RED ? red : lock == LOCK_YELLOW ? yellow : blue;
}

/* The marks on top of the walls. */
static void draw_hints(const gfx_color *pal)
{
    const uint8_t col_red = (uint8_t)nearest(pal, 235, 40, 40);
    const uint8_t col_yellow = (uint8_t)nearest(pal, 245, 215, 50);
    const uint8_t col_blue = (uint8_t)nearest(pal, 70, 110, 245);
    const uint8_t col_switch = (uint8_t)nearest(pal, 255, 140, 30);
    const uint8_t col_used = (uint8_t)nearest(pal, 120, 85, 55);
    const uint8_t col_tele = (uint8_t)nearest(pal, 125, 80, 150);
    const uint8_t col_blink = (uint8_t)nearest(pal, 80, 235, 235);
    const bool blink = (hintclock / 9) & 1;

    for (int i = 0; i < numlines; i++) {
        const line_t *ld = &lines[i];
        if (ld->flags & ML_SECRET)
            continue;
        fixed_t mx = ld->v1->x + ld->dx / 2, my = ld->v1->y + ld->dy / 2;
        /* what was just moved */
        if (blink && (ld->flags & ML_MAPPED) && !(ld->flags & ML_DONTDRAW) &&
            (recent[ld->frontsector - sectors] || (ld->backsector && recent[ld->backsector - sectors])))
            map_line(ld->v1->x, ld->v1->y, ld->v2->x, ld->v2->y, col_blink);
        /* pads: flat ones are not walls the renderer marks, so by their room */
        if (teleport_line(ld) && !switch_line(ld) && sector_seen(ld->frontsector)) {
            map_line(ld->v1->x, ld->v1->y, ld->v2->x, ld->v2->y, col_tele);
        }
        fixed_t tx, ty;
        if ((ld->flags & ML_TELEUSED) && teleport_goes(ld, &tx, &ty)) {
            marker(tx, ty, 1, col_tele, true);
        }
        if (switch_line(ld) && (ld->flags & ML_MAPPED)) {
            bool wanted = asked && ld->tag == asked->tag && ld->switchtics == 0;
            uint8_t c = ld->switchtics != 0 ? col_used
                      : ld->lock ? card_colour(ld->lock, col_red, col_yellow, col_blue)
                      : ld->action == ACT_TELEPORT ? col_tele : col_switch;
            if (wanted && blink) {
                marker(mx, my, 3, col_blink, false);
                c = col_switch;
            }
            marker(mx, my, 1, c, false);
        }
    }
    for (const mobj_t *mo = mobjs; mo; mo = mo->next) {
        int lock = mo->info->pickup == PICKUP_REDCARD ? LOCK_RED
                 : mo->info->pickup == PICKUP_YELLOWCARD ? LOCK_YELLOW
                 : mo->info->pickup == PICKUP_BLUECARD ? LOCK_BLUE : LOCK_NONE;
        if (lock && mo->subsector && sector_seen(mo->subsector->sector))
            marker(mo->x, mo->y, 2, card_colour(lock, col_red, col_yellow, col_blue), true);
    }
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
    const uint8_t col_far = (uint8_t)nearest(pal, 255, 140, 30);
    const uint8_t col_hurt = (uint8_t)nearest(pal, 150, 30, 30);
    const bool hints = settings.map_hints && VIEWPLAYER->mo && hints_reset(VIEWPLAYER->mo);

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
        bool shut = hints && back && (shut_elsewhere(back, front) || shut_elsewhere(front, back));
        uint8_t c;
        if (disguised || ld->special == SPECIAL_ILLUSORY)
            c = col_wall;
        else if (LINE_IS_SWITCH(ld) && ld->lock)
            c = ld->lock == LOCK_RED ? col_red : ld->lock == LOCK_YELLOW ? col_yellow : col_blue;
        else if (moving)
            c = moving->lock == LOCK_RED ? col_red : moving->lock == LOCK_YELLOW ? col_yellow
              : moving->lock == LOCK_BLUE ? col_blue
              : hints && (shut || ((moving->flags & SF_REMOTE) &&
                                   (moving->type == SECTOR_DOOR || moving->type == SECTOR_LIFT))) ? col_far
              : col_use;
        else if (shut)
            c = col_far;
        else if (!back)
            c = col_wall;
        else if (hints && (front->damage > 0) != (back->damage > 0))
            c = col_hurt;
        else if (front->floorheight != back->floorheight)
            c = col_step;
        else if (front->ceilingheight != back->ceilingheight)
            c = col_ceil;
        else
            continue; /* nothing changes there: no line, as in Doom */
        map_line(ld->v1->x, ld->v1->y, ld->v2->x, ld->v2->y, c);
    }

    if (hints)
        draw_hints(pal);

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
