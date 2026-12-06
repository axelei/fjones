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
#define COL_TEAL   (10 * 16 + 12)
#define COL_YELLOW (7 * 16 + 12)

static uint8_t *stbar;
static int stbar_w, stbar_h;
static int gun_sprite = -1;

const char *hud_init(void)
{
    uint32_t size;
    stbar = pak_load("hud/stbar.pic", &size);
    if (!stbar)
        return pak_error();
    stbar_w = stbar[0] | stbar[1] << 8;
    stbar_h = stbar[2] | stbar[3] << 8;
    if (size != 4 + (uint32_t)stbar_w * (uint32_t)stbar_h) {
        hud_free();
        return "hud/stbar.pic is damaged";
    }
    if ((gun_sprite = r_sprite_num("gun")) < 0) {
        hud_free();
        return r_error();
    }
    return NULL;
}

void hud_free(void)
{
    free(stbar);
    stbar = NULL;
}

/* Draws a sprite unscaled at (x, y) = its top-left corner, through a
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
    const sprite_t *gun = r_sprite(gun_sprite);
    unsigned angle = (128 * leveltime) & FINEMASK;
    int bx = fixed_mul(pl->bob, finecosine[angle]) >> FRACBITS;
    int by = fixed_mul(pl->bob, finesine[angle & (FINEANGLES / 2 - 1)]) >> FRACBITS;
    const uint8_t *cmap = r_light_colormap(pl->mo->subsector->sector->lightlevel);
    draw_sprite_flat(gun, R_VIEW_W / 2 - gun->leftoffset + bx, R_VIEW_H - gun->height + 6 + by,
                     cmap);
}

static void shadow_text(int x, int y, const char *s, uint8_t color, int scale)
{
    gfx_text(x + scale, y + scale, s, COL_BLACK, scale);
    gfx_text(x, y, s, color, scale);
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

    gfx_blit(0, R_VIEW_H, stbar_w, stbar_h, stbar + 4);
    snprintf(buf, sizeof buf, "%3d%%", pl->health);
    shadow_text(18, R_VIEW_H + 5, buf, COL_RED, 2);
    snprintf(buf, sizeof buf, "%3d%%", pl->armor);
    shadow_text(122, R_VIEW_H + 5, buf, COL_TEAL, 2);
}
