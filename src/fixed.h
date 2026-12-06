#ifndef FJ_FIXED_H
#define FJ_FIXED_H

/* 16.16 fixed-point arithmetic. On 32-bit x86 (the DOS build) the multiply
   and divide use one imul/idiv each instead of 64-bit library calls. */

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

#endif
