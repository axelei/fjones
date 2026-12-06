/*
 * Status bar: AMMO | HEALTH | face | weapon slots | SCORE | keycards, plus
 * the first-person weapon, messages and the frame counter.
 */

#include "hud.h"

#include <stdio.h>
#include <stdlib.h>

#include "gfx.h"
#include "pak.h"
#include "render.h"

/* Game palette colors (see tools/gen_placeholder_art.py). */
#define COL_BLACK  0
#define COL_WHITE  15
#define COL_RED    (5 * 16 + 12)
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
#define CARDS_Y      4
#define CARD_W       10
#define CARD_H       11
#define CARD_STEP    13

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

void hud_tick(const player_t *pl)
{
    /* Idle: glance around now and then. */
    if (--face_count <= 0) {
        rng = rng * 1103515245u + 12345u;
        face_look = (int)((rng >> 16) % 3); /* straight, left or right */
        face_count = LOOK_TICS;
    }
    (void)pl;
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

/* Copies a w x h block from column sx of a pic strip, through cmap. */
static void blit(const pic_t *pic, int sx, int w, int h, int dx, int dy, const uint8_t *cmap)
{
    for (int y = 0; y < h; y++) {
        const uint8_t *src = pic->pixels + y * pic->w + sx;
        uint8_t *dst = gfx_framebuffer + (dy + y) * SCREEN_W + dx;
        for (int x = 0; x < w; x++)
            dst[x] = cmap ? cmap[src[x]] : src[x];
    }
}

/* Draws a sprite unscaled with its top-left corner at (x, y), through a
   colormap, clipped to the 3D view. */
static void draw_sprite_flat(const sprite_t *spr, int x, int y, const uint8_t *cmap)
{
    for (int col = 0; col < spr->width; col++) {
        int sx = x + col;
        if (sx < 0 || sx >= R_VIEW_W)
            continue;
        for (const uint8_t *post = spr->columns[col]; *post != 0xFF; post += post[1] + 2) {
            for (int k = 0; k < post[1]; k++) {
                int sy = y + post[0] + k;
                if (sy >= 0 && sy < R_VIEW_H)
                    gfx_framebuffer[sy * SCREEN_W + sx] = cmap[post[2 + k]];
            }
        }
    }
}

static void draw_weapon(const player_t *pl)
{
    int num = p_weapon_sprite(pl);
    if (num < 0)
        return;
    int bx = 0, by = 0;
    if (pl->psp.phase == PSP_READY) {
        unsigned angle = (128 * leveltime) & FINEMASK;
        bx = fixed_mul(pl->bob, finecosine[angle]) >> FRACBITS;
        by = fixed_mul(pl->bob, finesine[angle & (FINEANGLES / 2 - 1)]) >> FRACBITS;
    }
    int sy = pl->psp.sy >> FRACBITS;

    const sprite_t *spr = r_sprite(num);
    int x = R_VIEW_W / 2 - spr->leftoffset + bx;
    int y = R_VIEW_H - spr->topoffset + sy + by;
    draw_sprite_flat(spr, x, y, r_light_colormap(pl->mo->subsector->sector->lightlevel));

    int flash = p_flash_sprite(pl);
    if (flash >= 0) {
        const sprite_t *f = r_sprite(flash);
        draw_sprite_flat(f, R_VIEW_W / 2 - f->leftoffset + bx, R_VIEW_H - f->topoffset + sy + by,
                         r_colormap(0));
    }
}

static void shadow_text(int x, int y, const char *s, uint8_t color, int scale)
{
    gfx_text(x + scale, y + scale, s, COL_BLACK, scale);
    gfx_text(x, y, s, color, scale);
}

static void right_text(int right, int y, const char *s, uint8_t color, int scale)
{
    shadow_text(right - gfx_text_width(s, scale), y, s, color, scale);
}

static void draw_status_bar(const player_t *pl)
{
    const player_stats_t *s = &pl->stats;
    char buf[16];

    blit(&stbar, 0, stbar.w, stbar.h, 0, BAR_Y, NULL);

    ammotype_t ammo = weaponinfo[s->readyweapon].ammo;
    if (ammo != AM_NONE) {
        snprintf(buf, sizeof buf, "%d", s->ammo[ammo]);
        right_text(AMMO_RIGHT, BAR_Y + NUMBER_Y, buf, COL_RED, 2);
    }
    snprintf(buf, sizeof buf, "%d%%", s->health);
    right_text(HEALTH_X + 64, BAR_Y + NUMBER_Y, buf, COL_RED, 2);

    blit(&faces, face_frame(pl) * FACE_W, FACE_W, FACE_H, FACE_X, BAR_Y + FACE_Y, NULL);

    /* Weapon slots: owned icons bright, missing ones dark, the one in hand
       (or being switched to) framed. */
    weapontype_t current = pl->pendingweapon != WP_NONE ? pl->pendingweapon : s->readyweapon;
    for (int w = 0; w < NUMWEAPONS; w++) {
        int x = ARMS_X + (w % 3) * (ICON_W + 2);
        int y = BAR_Y + ARMS_Y + (w / 3) * (ICON_H + 2);
        blit(&arms, w * ICON_W, ICON_W, ICON_H, x, y, s->weaponowned[w] ? NULL : r_colormap(24));
        if (w == (int)current) {
            gfx_fill_rect(x - 1, y - 1, ICON_W + 2, 1, COL_YELLOW);
            gfx_fill_rect(x - 1, y + ICON_H, ICON_W + 2, 1, COL_YELLOW);
            gfx_fill_rect(x - 1, y, 1, ICON_H, COL_YELLOW);
            gfx_fill_rect(x + ICON_W, y, 1, ICON_H, COL_YELLOW);
        }
    }

    snprintf(buf, sizeof buf, "%ld", s->score);
    right_text(SCORE_RIGHT, BAR_Y + SCORE_Y, buf, COL_WHITE, 1);

    for (int c = 0; c < NUMCARDS; c++)
        if (pl->cards[c])
            blit(&cards, c * CARD_W, CARD_W, CARD_H, CARDS_X, BAR_Y + CARDS_Y + c * CARD_STEP, NULL);
}

void hud_draw(const player_t *pl, int fps)
{
    char buf[32];

    draw_weapon(pl);
    if (pl->message)
        shadow_text(2, 2, pl->message, COL_WHITE, 1);
    if (fps >= 0) {
        snprintf(buf, sizeof buf, "%d FPS", fps);
        shadow_text(R_VIEW_W - 2 - gfx_text_width(buf, 1), 2, buf, COL_YELLOW, 1);
    }
    draw_status_bar(pl);
}
