/*
 * A small, quick LZ77 packer for where space is scarce, as on a memory card (a save is mostly runs and
 * repeats). The packed bytes are groups: a byte of eight flags, low bit first, then for each either a literal
 * byte (0) or a copy (1) of two bytes: 12 bits of how far back, less one, and 4 of how many, less three;
 * with 15 there, further bytes add to the length, up to one that isn't 255.
 */

#include <string.h>

#include "lz.h"

#define WINDOW 4096
#define MIN_LEN 3
#define HASH 4096

size_t lz_pack(const uint8_t *in, size_t n, uint8_t *out, size_t room)
{
    static uint32_t head[HASH], prev[WINDOW]; /* (positions plus one; 0 is none) */
    memset(head, 0, sizeof head);
    size_t o = 0, flags_at = 0;
    int bit = 8;
    for (size_t i = 0; i < n;) {
        size_t best = 0, dist = 0;
        if (i + MIN_LEN <= n) {
            uint32_t h = (in[i] << 6 ^ in[i + 1] << 3 ^ in[i + 2]) & (HASH - 1);
            uint32_t at = head[h];
            for (int tries = 0; at && i - (at - 1) <= WINDOW && tries < 64; tries++) {
                size_t from = at - 1, len = 0;
                while (i + len < n && in[from + len] == in[i + len])
                    len++;
                if (len > best)
                    best = len, dist = i - from;
                uint32_t older = prev[from % WINDOW];
                if (older >= at)
                    break;
                at = older;
            }
        }
        if (bit == 8) {
            if (o >= room)
                return 0;
            flags_at = o++;
            out[flags_at] = 0;
            bit = 0;
        }
        size_t step = 1;
        if (best >= MIN_LEN) {
            size_t code = best - MIN_LEN < 15 ? best - MIN_LEN : 15;
            if (o + 2 > room)
                return 0;
            out[flags_at] |= (uint8_t)(1 << bit);
            out[o++] = (uint8_t)((dist - 1) >> 4);
            out[o++] = (uint8_t)((dist - 1) << 4 | code);
            if (code == 15) {
                size_t more = best - MIN_LEN - 15;
                for (;; more -= 255) {
                    if (o >= room)
                        return 0;
                    out[o++] = (uint8_t)(more < 255 ? more : 255);
                    if (more < 255)
                        break;
                }
            }
            step = best;
        } else {
            if (o >= room)
                return 0;
            out[o++] = in[i];
        }
        bit++;
        for (; step; step--, i++)
            if (i + MIN_LEN <= n) {
                uint32_t h = (in[i] << 6 ^ in[i + 1] << 3 ^ in[i + 2]) & (HASH - 1);
                prev[i % WINDOW] = head[h];
                head[h] = (uint32_t)i + 1;
            }
    }
    return o;
}

bool lz_unpack(const uint8_t *in, size_t n, uint8_t *out, size_t size)
{
    size_t i = 0, o = 0;
    unsigned flags = 0;
    int bit = 8;
    while (o < size) {
        if (bit == 8) {
            if (i >= n)
                return false;
            flags = in[i++];
            bit = 0;
        }
        if (flags >> bit++ & 1) {
            if (i + 2 > n)
                return false;
            size_t dist = ((size_t)in[i] << 4 | in[i + 1] >> 4) + 1, len = (in[i + 1] & 15) + MIN_LEN;
            i += 2;
            if (len == 15 + MIN_LEN) {
                uint8_t more;
                do {
                    if (i >= n)
                        return false;
                    more = in[i++];
                    len += more;
                } while (more == 255);
            }
            if (dist > o || len > size - o)
                return false;
            for (; len; len--, o++)
                out[o] = out[o - dist];
        } else {
            if (i >= n)
                return false;
            out[o++] = in[i++];
        }
    }
    return true;
}
