#ifndef FJ_PS3_GPU_H
#define FJ_PS3_GPU_H

/* What plat_ps3.c, which owns the screen, and hw_ps3.c, which draws into it with the graphics chip, share. */

#include <rsx/rsx.h>

typedef struct {
    gcmContextData *context;
    uint32_t width, height; /* the screen */
    uint32_t offset;        /* the buffer that is not being shown, in the chip's memory */
    uint32_t *pixels;       /* and as the processor sees it */
} ps3_target_t;

/* The buffer to draw into, once the last flip is over. False with no video. */
bool ps3_target(ps3_target_t *t);
/* Shows it. */
void ps3_flip(void);
/* Where on the screen a w x h picture goes: all of its height, and this much across (4:3 pictures have bars). */
void ps3_fit(int w, int h, uint32_t *x, uint32_t *width);

#endif
