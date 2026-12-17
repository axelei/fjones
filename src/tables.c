#include "tables.h"

#ifdef FJ_BAKED_TABLES
/* Computed when the game is built (tools/build_tables.py). */
#include <stdint.h>
#define FJ_BAKE_TRIG
#define FJ_BAKE_GAMMA
#include "tables_baked.h"

fixed_t *const finecosine = &finesine[FINEANGLES / 4];

void tables_init(void)
{
}
#else
#include <math.h>

fixed_t finesine[5 * FINEANGLES / 4];
fixed_t *const finecosine = &finesine[FINEANGLES / 4];
fixed_t finetangent[FINEANGLES / 2];
angle_t tantoangle[SLOPERANGE + 1];

void tables_init(void)
{
    const double pi = 3.14159265358979323846;

    for (int i = 0; i < 5 * FINEANGLES / 4; i++)
        finesine[i] = (fixed_t)floor(sin((i + 0.5) * 2 * pi / FINEANGLES) * FRACUNIT + 0.5);
    for (int i = 0; i < FINEANGLES / 2; i++)
        finetangent[i] = (fixed_t)floor(tan((i - FINEANGLES / 4 + 0.5) * 2 * pi / FINEANGLES)
                                        * FRACUNIT + 0.5);
    for (int i = 0; i <= SLOPERANGE; i++)
        tantoangle[i] = (angle_t)(atan((double)i / SLOPERANGE) / (2 * pi) * 4294967296.0);
}
#endif

const uint8_t *tables_gamma(int level)
{
#ifdef FJ_BAKED_TABLES
    return gamma_baked + 256 * (level < 0 ? 0 : level > 4 ? 4 : level);
#else
    static const float gammas[5] = { 1.0f, 1.15f, 1.3f, 1.5f, 1.75f };
    static uint8_t table[256];
    static int made = -1;
    if (level < 0 || level > 4)
        level = 0;
    if (made != level) {
        made = level;
        for (int i = 0; i < 256; i++) /* gamma 1.0 leaves every level as it is: no pow() for the default */
            table[i] = level ? (uint8_t)(pow(i / 255.0, 1.0 / gammas[level]) * 255.0 + 0.5) : (uint8_t)i;
    }
    return table;
#endif
}

/* num / den scaled to 0..SLOPERANGE, for num <= den. */
static unsigned slope_div(unsigned num, unsigned den)
{
    while (num >= 0x20000000u) {
        num >>= 1;
        den >>= 1;
    }
    if (den < 512)
        return SLOPERANGE;
    unsigned ans = (num << 3) / (den >> 8);
    return ans <= SLOPERANGE ? ans : SLOPERANGE;
}

angle_t vector_to_angle(fixed_t x, fixed_t y)
{
    if (x == 0 && y == 0)
        return 0;

    /* Reduce to the first octant, then look up atan. */
    if (x >= 0) {
        if (y >= 0) {
            if (x > y)
                return tantoangle[slope_div((unsigned)y, (unsigned)x)];
            return ANG90 - 1 - tantoangle[slope_div((unsigned)x, (unsigned)y)];
        }
        y = -y;
        if (x > y)
            return 0u - tantoangle[slope_div((unsigned)y, (unsigned)x)];
        return ANG270 + tantoangle[slope_div((unsigned)x, (unsigned)y)];
    }
    x = -x;
    if (y >= 0) {
        if (x > y)
            return ANG180 - 1 - tantoangle[slope_div((unsigned)y, (unsigned)x)];
        return ANG90 + tantoangle[slope_div((unsigned)x, (unsigned)y)];
    }
    y = -y;
    if (x > y)
        return ANG180 + tantoangle[slope_div((unsigned)y, (unsigned)x)];
    return ANG270 - 1 - tantoangle[slope_div((unsigned)x, (unsigned)y)];
}

fixed_t approx_distance(fixed_t dx, fixed_t dy)
{
    dx = abs(dx);
    dy = abs(dy);
    return dx < dy ? dx + dy - (dx >> 1) : dx + dy - (dy >> 1);
}
