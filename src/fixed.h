#ifndef FJ_FIXED_H
#define FJ_FIXED_H

/* 16.16 fixed-point arithmetic. On 32-bit x86 (the DOS build) the multiply
   and divide use one imul/idiv each instead of 64-bit library calls. */

#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>

typedef int32_t fixed_t;

#define FRACBITS  16
#define FRACUNIT  (1 << FRACBITS)
#define FIXED_MAX INT32_MAX
#define FIXED_MIN INT32_MIN

static inline fixed_t fixed_mul(fixed_t a, fixed_t b)
{
#if defined(__GNUC__) && defined(__i386__)
    fixed_t r;
    __asm__("imull %2\n\t"
            "shrdl $16, %%edx, %%eax"
            : "=a"(r) : "a"(a), "rm"(b) : "edx", "cc");
    return r;
#else
    return (fixed_t)(((int64_t)a * b) >> FRACBITS);
#endif
}

/* a / b, saturating instead of overflowing. */
static inline fixed_t fixed_div(fixed_t a, fixed_t b)
{
    if ((abs(a) >> 14) >= abs(b))
        return (a ^ b) < 0 ? FIXED_MIN : FIXED_MAX;
#if defined(__GNUC__) && defined(__i386__)
    {
        fixed_t r;
        __asm__("cdq\n\t"
                "shldl $16, %%eax, %%edx\n\t"
                "sall $16, %%eax\n\t"
                "idivl %2"
                : "=a"(r) : "a"(a), "rm"(b) : "edx", "cc");
        return r;
    }
#else
    return (fixed_t)(((int64_t)a * FRACUNIT) / b);
#endif
}

/* --- geometry in integers --------------------------------------------------
   For the places that used doubles: on a 386 with its coprocessor emulated
   each of those operations took thousands of cycles. */

/* floor(sqrt(n)). */
static inline uint32_t fixed_isqrt(uint64_t n)
{
    uint64_t root = 0, bit = (uint64_t)1 << 62;
    while (bit > n)
        bit >>= 2;
    while (bit) {
        if (n >= root + bit) {
            n -= root + bit;
            root = (root >> 1) + bit;
        } else {
            root >>= 1;
        }
        bit >>= 2;
    }
    return (uint32_t)root;
}

/* The length of the vector (a, b): all three in 16.16. */
static inline fixed_t fixed_hypot(fixed_t a, fixed_t b)
{
    uint64_t n = (uint64_t)((int64_t)a * a) + (uint64_t)((int64_t)b * b);
    uint32_t r = fixed_isqrt(n);
    return r > (uint32_t)FIXED_MAX ? FIXED_MAX : (fixed_t)r;
}

/* n / d as a 16.16 number, for products of two 16.16 numbers (n and d in units of
   1/65536 squared); saturates. Bits are dropped from both first if n would overflow. */
static inline fixed_t fixed_ratio(int64_t n, int64_t d)
{
    while ((n < 0 ? -n : n) >= ((int64_t)1 << 46) && d != 0) {
        n /= 2;
        d /= 2;
    }
    if (d == 0)
        return n < 0 ? FIXED_MIN : FIXED_MAX;
    int64_t q = n * FRACUNIT / d;
    return q > FIXED_MAX ? FIXED_MAX : q < FIXED_MIN ? FIXED_MIN : (fixed_t)q;
}

/* Where the ray (dx, dy) from a point meets the line (ex, ey) that starts at (qx, qy)
   from the same point: t along the ray and u along the line, 0..1 (FRACUNIT) between
   their ends. False if they are parallel. */
static inline bool fixed_ray_line(fixed_t dx, fixed_t dy, fixed_t qx, fixed_t qy, fixed_t ex, fixed_t ey,
                                  fixed_t *t, fixed_t *u)
{
    int64_t den = (int64_t)dx * ey - (int64_t)dy * ex;
    if (den == 0)
        return false;
    *t = fixed_ratio((int64_t)qx * ey - (int64_t)qy * ex, den);
    *u = fixed_ratio((int64_t)qx * dy - (int64_t)qy * dx, den);
    return true;
}

#endif
