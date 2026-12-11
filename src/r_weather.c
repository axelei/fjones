/*
 * Rain and snow (ambient.h), painted over the finished view: a drop is a
 * short upright streak, a flake a dot.
 */

#include "r_local.h"

#include "ambient.h"

#define NEAR_DROP (24 * FRACUNIT) /* closer than this it would be huge */
#define STREAK    10              /* a raindrop's length, units */

void r_draw_weather(void)
{
    if (!numdrops)
        return;
    bool snow = weather == WEATHER_SNOW;
    uint8_t colour = p_drop_colour();
    int width = 1 << detailshift;
    for (int i = 0; i < numdrops; i++) {
        const drop_t *d = &drops[i];
        if (!d->falling)
            continue;
        fixed_t dx = d->x - viewx, dy = d->y - viewy;
        fixed_t depth = fixed_mul(dx, viewcos) + fixed_mul(dy, viewsin);
        if (depth < NEAR_DROP)
            continue;
        fixed_t side = fixed_mul(dx, viewsin) - fixed_mul(dy, viewcos);
        if (side > depth * 2 || side < -depth * 2)
            continue;
        fixed_t scale = fixed_div(projection, depth); /* columns a unit */
        int x = centerx + (fixed_mul(side, scale) >> FRACBITS);
        if (x < 0 || x >= viewwidth)
            continue;
        fixed_t rows = scale << detailshift;          /* rows a unit */
        int y = (centeryfrac - fixed_mul(d->z - viewz, rows)) >> FRACBITS;
        int length = snow ? 1 + (depth < 96 * FRACUNIT) : 1 + ((STREAK * rows) >> FRACBITS);
        int y2 = y + length;
        if (y < 0)
            y = 0;
        if (y2 > viewheight)
            y2 = viewheight;
        for (; y < y2; y++) {
            uint8_t *dest = ylookup[y] + columnofs[x];
            for (int k = 0; k < width; k++)
                dest[k] = colour;
        }
    }
}
