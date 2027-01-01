/*
 * Status bar: AMMO | HEALTH | face | weapon slots | SCORE | keycards, plus
 * the first-person weapon, messages and the frame counter.
 */

#include "hud.h"
#include "platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "font.h"
#include "gfx.h"
#include "pak.h"
#include "render.h"

/* Game palette colors (see tools/gen_placeholder_art.py). */
#define COL_BLACK  0
#define COL_YELLOW (7 * 16 + 12)

/* Layout of hud/stbar.png, relative to the top of the bar. */
#define BAR_Y        R_VIEW_H
#define AMMO_RIGHT   54
#define HEALTH_X     66
#define NUMBER_Y     4
#define FACE_X       140
#define FACE_Y       2
#define FACE_W       24
#define FACE_H       29
#define ARMS_X       172
#define ARMS_Y       3
#define ICON_W       24
#define ICON_H       12
#define SCORE_RIGHT  298
#define SCORE_Y      7
#define CARDS_X      306
#define CARDS_Y      3
#define CARD_W       10
#define CARD_H       8
#define CARD_STEP    9

/* Face strip: 5 pain levels x these, then the dead face. */
enum { FACE_STRAIGHT, FACE_LEFT, FACE_RIGHT, FACE_GRIN, FACE_RAMPAGE, FACES_PER_LEVEL };
#define PAIN_LEVELS 5
#define FACE_DEAD   (PAIN_LEVELS * FACES_PER_LEVEL)
#define RAMPAGE_TICS (2 * 35)
#define LOOK_TICS    17

typedef struct {
    uint8_t *data;
    int w, h;
    const uint8_t *pixels;
} pic_t;

static pic_t stbar, faces, arms, cards;
static int face_look = FACE_STRAIGHT, face_count;
static unsigned rng = 12345;

static const char *load_pic(const char *name, pic_t *pic)
{
    static char error[96];
    uint32_t size;
    pic->data = pak_load(name, &size);
    if (!pic->data)
        return pak_error();
    pic->w = pic->data[0] | pic->data[1] << 8;
    pic->h = pic->data[2] | pic->data[3] << 8;
    pic->pixels = pic->data + 4;
    if (size != 4 + (uint32_t)pic->w * (uint32_t)pic->h) {
        snprintf(error, sizeof error, "%s is damaged", name);
        return error;
    }
    return NULL;
}

const char *hud_init(void)
{
    const char *err;
    if ((err = load_pic("hud/stbar.pic", &stbar)) ||
        (err = load_pic("hud/faces.pic", &faces)) ||
        (err = load_pic("hud/arms.pic", &arms)) ||
        (err = load_pic("hud/cards.pic", &cards))) {
        hud_free();
        return err;
    }
    if (faces.w < (FACE_DEAD + 1) * FACE_W || faces.h != FACE_H ||
        arms.w < NUMWEAPONS * ICON_W || arms.h != ICON_H ||
        cards.w < NUMCARDS * CARD_W || cards.h != CARD_H) {
        hud_free();
        return "hud/faces, arms or cards has the wrong size";
    }
    return NULL;
}

void hud_free(void)
{
    free(stbar.data);
    free(faces.data);
    free(arms.data);
    free(cards.data);
    stbar.data = faces.data = arms.data = cards.data = NULL;
}

#if FJ_STATUS_SCREEN
static int face_frame(const player_t *pl);
#endif

void hud_tick(const player_t *pl)
{
    /* Idle: glance around now and then. */
    if (--face_count <= 0) {
        rng = rng * 1103515245u + 12345u;
        face_look = (int)((rng >> 16) % 3); /* straight, left or right */
        face_count = LOOK_TICS;
    }
#if FJ_STATUS_SCREEN
    plat_show_status(face_frame(pl), pl->stats.health > 0 ? pl->stats.health : 0);
#else
    (void)pl;
#endif
}

static int face_frame(const player_t *pl)
{
    int health = pl->stats.health;
    if (health <= 0)
        return FACE_DEAD;
    int level = (100 - (health > 100 ? 100 : health)) * PAIN_LEVELS / 101;
    int kind = face_look;
    if (pl->bonustics > 0)
        kind = FACE_GRIN;
    else if (pl->attacktics > RAMPAGE_TICS)
        kind = FACE_RAMPAGE;
    return level * FACES_PER_LEVEL + kind;
}

/* Copies a w x h block from column sx of a pic strip, through cmap, to
   page position (dx, dy). */
static void blit(const pic_t *pic, int sx, int w, int h, int dx, int dy, const uint8_t *cmap)
{
    gfx_draw(dx, dy, w, h, pic->pixels + sx, pic->w, cmap, -1);
}

/* The weapon's size against the rest of the HUD: smaller in a split screen's half. */
static fixed_t weapon_scale(void);

/* Draws a sprite, scaled like the rest of the HUD, with its top-left
   corner at screen pixel (x, y), through a colormap, clipped to the 3D
   view. */
static void draw_sprite_scaled(const sprite_t *spr, int x, int y, const uint8_t *cmap)
{
    if (weapon_scale() == FRACUNIT) {
        /* 1:1, as on the 320x200 screen. */
        /* Each strip of the picture is clipped once, then stepped down the
           screen: nothing is worked out again for every pixel. */
        const int pitch = gfx_width, bottom = r_view_h;
        for (int col = 0; col < spr->width; col++) {
            int sx = x + col;
            if (sx < 0 || sx >= r_view_w)
                continue;
            for (const uint8_t *post = spr->columns[col]; *post != 0xFF; post += post[1] + 2) {
                int top = y + post[0], n = post[1];
                const uint8_t *src = post + 2;
                if (top < 0) {
                    n += top;
                    src -= top;
                    top = 0;
                }
                if (n > bottom - top)
                    n = bottom - top;
                if (n <= 0)
                    continue;
                for (uint8_t *dst = gfx_framebuffer + top * pitch + sx; n > 0; n--, dst += pitch)
                    *dst = cmap[*src++];
            }
        }
        return;
    }
    fixed_t s = weapon_scale();
    fixed_t step = (fixed_t)(((int64_t)FRACUNIT << FRACBITS) / s); /* texels a pixel */
    int x1 = x + (int)(((int64_t)spr->width * s) >> FRACBITS);
    int sx0 = x < 0 ? 0 : x, sx1 = x1 > r_view_w ? r_view_w : x1;
    for (int sx = sx0; sx < sx1; sx++) {
        int col = (int)(((int64_t)(2 * (sx - x) + 1) * step) >> (FRACBITS + 1));
        if (col >= spr->width)
            col = spr->width - 1;
        for (const uint8_t *post = spr->columns[col]; *post != 0xFF; post += post[1] + 2) {
            int top = y + (int)(((int64_t)post[0] * s) >> FRACBITS);
            int bottom = y + (int)(((int64_t)(post[0] + post[1]) * s) >> FRACBITS);
            int sy = top < 0 ? 0 : top;
            if (bottom > r_view_h)
                bottom = r_view_h;
            /* Texel position of row sy within the post, stepping down. */
            fixed_t frac = (fixed_t)(((int64_t)(2 * (sy - top) + 1) * step) >> 1);
            uint8_t *dst = gfx_framebuffer + sy * gfx_width + sx;
            for (; sy < bottom; sy++, dst += gfx_width, frac += step) {
                int k = frac >> FRACBITS;
                *dst = cmap[post[2 + (k < post[1] ? k : post[1] - 1)]];
            }
        }
    }
}

/* Screen position of a weapon sprite pixel at (px, py) on the 320x200
   screen's view: kept centred on the view and on its bottom edge. */
static int weapon_x(int px)
{
    return r_view_w / 2 + (int)(((int64_t)(px - R_VIEW_W / 2) * weapon_scale()) >> FRACBITS);
}

static int weapon_y(int py)
{
    return r_view_h + (int)(((int64_t)(py - R_VIEW_H) * weapon_scale()) >> FRACBITS);
}

/* The weapon's walk, a strut: it swings to the side of the foot just put down, drops with each footfall
   and eases back up. The footfalls are the view's: calc_height's bob is lowest at tic 15 of every 20.
   (Never above where it rests: the arms must still reach the bottom of the view.) */
static void weapon_strut(const player_t *pl, int *x, int *y)
{
    unsigned stride = (leveltime + 25) % 40;           /* 0 as one foot lands, 20 as the other does */
    int since = (int)(stride % 20);                    /* tics since the last footfall */
    int num = since < 17 ? 17 - since : since - 16;    /* settling after it; then falling into the next */
    int den = since < 17 ? 17 : 4;
    fixed_t side = fixed_mul(pl->bob, finecosine[stride * FINEANGLES / 40]);
    *x = (side * 5 / 8) >> FRACBITS;
    *y = (int)(((int64_t)pl->bob * num * num / (den * den)) * 3 / 4 >> FRACBITS);
}

static void draw_weapon(const player_t *pl)
{
    int num = p_weapon_sprite(pl);
    if (num < 0)
        return;
    int bx = 0, by = 0;
    if (pl->psp.phase == PSP_READY)
        weapon_strut(pl, &bx, &by);
    int sy = pl->psp.sy >> FRACBITS;

    /* The flash first: it comes out of the muzzle, so the weapon is in front of it. */
    int flash = p_flash_sprite(pl);
    if (flash >= 0) {
        const sprite_t *f = r_sprite(flash);
        draw_sprite_scaled(f, weapon_x(R_VIEW_W / 2 - f->leftoffset + bx),
                           weapon_y(R_VIEW_H - f->topoffset + sy + by), r_colormap(0));
    }

    const sprite_t *spr = r_sprite(num);
    int x = R_VIEW_W / 2 - spr->leftoffset + bx;
    int y = R_VIEW_H - spr->topoffset + sy + by;
    draw_sprite_scaled(spr, weapon_x(x), weapon_y(y),
                       r_light_colormap(sector_light(pl->mo->subsector->sector)));
}

static void right_text(font_id font, int right, int y, const char *s, tint_id tint)
{
    font_draw(font, right - font_width(font, s), y, s, tint);
}

static void draw_weapon_slots(const player_t *pl, int x0, int y0);
static void draw_cards(const player_t *pl, int x, int y);

static void draw_status_bar(const player_t *pl)
{
    const player_stats_t *s = &pl->stats;
    char buf[16];

    /* At the bottom of the screen, in the middle; wider screens get the
       bar's colour on either side. */
    gfx_ui_anchor(1, 2);
    int top = gfx_ui_y(BAR_Y), left = gfx_ui_x(0), right = gfx_ui_x(SCREEN_W);
    uint8_t side = stbar.pixels[(stbar.h / 2) * stbar.w + 2];
    gfx_fill_screen(0, top, left, gfx_height - top, side);
    gfx_fill_screen(right, top, gfx_width - right, gfx_height - top, side);
    blit(&stbar, 0, stbar.w, stbar.h, 0, BAR_Y, NULL);

    /* (whatever put these numbers here, a bad one must not be an index) */
    ammotype_t ammo = (unsigned)s->readyweapon < NUMWEAPONS ? weaponinfo[s->readyweapon].ammo : AM_NONE;
    if (ammo != AM_NONE && (unsigned)ammo < NUMAMMO) {
        snprintf(buf, sizeof buf, "%d", s->ammo[ammo]);
        right_text(FONT_MEDIUM, AMMO_RIGHT, BAR_Y + NUMBER_Y, buf, TINT_RED);
    }
    snprintf(buf, sizeof buf, "%d%%", s->health);
    right_text(FONT_MEDIUM, HEALTH_X + 64, BAR_Y + NUMBER_Y, buf, TINT_RED);

    blit(&faces, face_frame(pl) * FACE_W, FACE_W, FACE_H, FACE_X, BAR_Y + FACE_Y, NULL);

    draw_weapon_slots(pl, ARMS_X, BAR_Y + ARMS_Y);

    snprintf(buf, sizeof buf, "%ld", s->score);
    right_text(FONT_SMALL, SCORE_RIGHT, BAR_Y + SCORE_Y, buf, TINT_CHROME);

    draw_cards(pl, CARDS_X, BAR_Y + CARDS_Y);
}

void hud_draw_inventory(const player_t *pl, int x, int y)
{
    draw_weapon_slots(pl, x, y);
    draw_cards(pl, x + HUD_INVENTORY_W - CARD_W, y);
}

static void draw_weapon_slots(const player_t *pl, int x0, int y0)
{
    /* Owned icons bright, missing ones dark, the one in hand (or being
       switched to) framed. */
    const player_stats_t *s = &pl->stats;
    weapontype_t current = pl->pendingweapon != WP_NONE ? pl->pendingweapon : s->readyweapon;
    for (int w = 0; w < NUMWEAPONS; w++) {
        int x = x0 + (w % 3) * (ICON_W + 2);
        int y = y0 + (w / 3) * (ICON_H + 2);
        blit(&arms, w * ICON_W, ICON_W, ICON_H, x, y, s->weaponowned[w] ? NULL : r_colormap(24));
        if (w == (int)current) {
            gfx_fill_rect(x - 1, y - 1, ICON_W + 2, 1, COL_YELLOW);
            gfx_fill_rect(x - 1, y + ICON_H, ICON_W + 2, 1, COL_YELLOW);
            gfx_fill_rect(x - 1, y, 1, ICON_H, COL_YELLOW);
            gfx_fill_rect(x + ICON_W, y, 1, ICON_H, COL_YELLOW);
        }
    }
}

static void draw_cards(const player_t *pl, int x, int y)
{
    for (int c = 0; c < NUMCARDS; c++)
        if (pl->cards[c])
            blit(&cards, c * CARD_W, CARD_W, CARD_H, x, y + c * CARD_STEP, NULL);
}

/* One of the icons along the top right of the view, ending at *right,
   which moves left past it. */
static void draw_status_icon(const char *name, int *right)
{
    int num = r_sprite_num(name);
    if (num < 0)
        return;
    const sprite_t *spr = r_sprite(num);
    int w = (int)(((int64_t)spr->width * gfx_ui_scale) >> FRACBITS);
    *right -= w;
    draw_sprite_scaled(spr, *right, gfx_ui_y(14), r_colormap(0));
    *right -= gfx_ui_x(4);
}

/* Below this many points the armour's icon blinks: it is nearly gone. */
#define ARMOR_LOW 25

/* What is protecting the player: invulnerability (blinking in its last
   second), armour while any is left (blinking when little is), the boots
   (blinking as they run out). */
static void draw_status_icons(const player_t *pl)
{
    int right = r_view_w - gfx_ui_x(4);
    if (pl->invulntics > 35 || (pl->invulntics > 0 && (pl->invulntics / 4) % 2 == 0))
        draw_status_icon("iinvuln", &right);
    if (pl->stats.armor >= ARMOR_LOW || (pl->stats.armor > 0 && (leveltime / 6) % 2 == 0))
        draw_status_icon(pl->stats.armorheavy ? "pmegaarm" : "parmor", &right);
    if (pl->bootstics > 0 && (pl->bootstics >= 5 * 35 || (pl->bootstics / 6) % 2 == 0))
        draw_status_icon("pboots", &right);
}

static bool split_screens;

void hud_set_split(bool on)
{
    split_screens = on;
}

void hud_draw_bar(const player_t *pl)
{
    draw_status_bar(pl);
    gfx_ui_anchor(1, 1);
}

void hud_draw(const player_t *pl, int fps)
{
    char buf[32];

    draw_weapon(pl);
    draw_status_icons(pl);
    gfx_ui_anchor(0, 0); /* top left */
    if (fps >= 0) {
        /* Debug output keeps the plain 8x8 font. */
        gfx_ui_anchor(2, 0); /* top right */
        snprintf(buf, sizeof buf, "%d FPS", fps);
        int x = R_VIEW_W - 2 - gfx_text_width(buf, 1);
        gfx_text(x + 1, 3, buf, COL_BLACK, 1);
        gfx_text(x, 2, buf, COL_YELLOW, 1);
    }
    if (!split_screens)
        draw_status_bar(pl);
    gfx_ui_anchor(1, 1);
}

#if FJ_SPLITSCREEN
static bool in_split_view; /* drawing one player's part of a split screen */

static fixed_t weapon_scale(void)
{
    if (!in_split_view)
        return gfx_ui_scale;
    /* As much smaller as the view is than the whole screen's. */
    const fixed_t across = (fixed_t)(((int64_t)r_view_w << FRACBITS) / SCREEN_W);
    const fixed_t down = (fixed_t)(((int64_t)r_view_h << FRACBITS) / R_VIEW_H);
    return across < down ? across : down;
}

void hud_draw_view_weapon(const player_t *pl)
{
    in_split_view = true;
    draw_weapon(pl);
    in_split_view = false;
}

void hud_draw_view(const player_t *pl, int fps)
{
    const player_stats_t *s = &pl->stats;
    char buf[16];

    draw_status_icons(pl);
    if (fps >= 0) {
        gfx_ui_anchor(2, 0); /* top right */
        snprintf(buf, sizeof buf, "%d FPS", fps);
        gfx_text(SCREEN_W - 2 - gfx_text_width(buf, 1), 2, buf, COL_YELLOW, 1);
    }
    const int y = SCREEN_H - font_line_height(FONT_MEDIUM) - 1;
    gfx_ui_anchor(0, 2); /* bottom left: health and armour */
    snprintf(buf, sizeof buf, "%d%%", s->health);
    font_draw(FONT_MEDIUM, 4, y, buf, TINT_RED);
    if (s->armor > 0) {
        snprintf(buf, sizeof buf, "%d%%", s->armor);
        font_draw(FONT_MEDIUM, 56, y, buf, TINT_CHROME);
    }
    gfx_ui_anchor(2, 2); /* bottom right: ammunition and keys */
    ammotype_t ammo = (unsigned)s->readyweapon < NUMWEAPONS ? weaponinfo[s->readyweapon].ammo : AM_NONE;
    if (ammo != AM_NONE && (unsigned)ammo < NUMAMMO) {
        snprintf(buf, sizeof buf, "%d", s->ammo[ammo]);
        right_text(FONT_MEDIUM, SCREEN_W - 4, y, buf, TINT_GOLD);
    }
    draw_cards(pl, SCREEN_W - 48 - CARD_W, y);
    gfx_ui_anchor(1, 1);
}
#else
static fixed_t weapon_scale(void)
{
    return gfx_ui_scale;
}
#endif

/* A row of a subtitle, on black so it reads over anything. */
static void subtitle_row(int y, const char *text)
{
    int w = font_width(FONT_SMALL, text);
    gfx_fill_rect((SCREEN_W - w) / 2 - 3, y - 2, w + 6, font_line_height(FONT_SMALL), COL_BLACK);
    font_draw_centered(FONT_SMALL, y, text, TINT_GOLD);
}

void hud_subtitle(const char *text, int bottom)
{
    int line = font_line_height(FONT_SMALL);
    if (font_width(FONT_SMALL, text) <= R_VIEW_W - 16) {
        subtitle_row(bottom - line, text);
        return;
    }
    /* Two rows, broken at the space nearest the middle. */
    char first[160];
    size_t len = strlen(text), best = 0;
    for (size_t i = 1; i < len; i++)
        if (text[i] == ' ' && (!best || (i > len / 2 ? i - len / 2 : len / 2 - i) <
                                            (best > len / 2 ? best - len / 2 : len / 2 - best)))
            best = i;
    if (!best || best >= sizeof first) {
        subtitle_row(bottom - line, text);
        return;
    }
    memcpy(first, text, best);
    first[best] = '\0';
    subtitle_row(bottom - 2 * line, first);
    subtitle_row(bottom - line, text + best + 1);
}

int hud_view_height(void)
{
    if (split_screens)
        return gfx_height; /* the bar is on the other screen */
    gfx_ui_anchor(1, 2);
    int h = gfx_ui_y(BAR_Y);
    gfx_ui_anchor(1, 1);
    return h;
}
