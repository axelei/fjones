/*
 * A gyroscope's (or a pointer's) turning rate made into plat_motion's counts. For the platform files.
 */

#ifndef FJ_MOTION_H
#define FJ_MOTION_H

#define MOTION_COUNTS 521.0f /* a radian: about nine a degree, as a mouse at its middle sensitivity */

/* Turning left and looking up at these rates (radians a second) for dt seconds. What is less than a
   count is kept for the next time. */
static inline void motion_counts(float left, float up, float dt, int *dx, int *dy)
{
    static float x, y;
    if (dt > 0.1f) /* (not asked for a while: nothing was aimed) */
        dt = 0, x = y = 0;
    x -= left * dt * MOTION_COUNTS;
    y -= up * dt * MOTION_COUNTS;
    *dx = (int)x;
    *dy = (int)y;
    x -= (float)*dx;
    y -= (float)*dy;
}

#endif
