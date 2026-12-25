#ifndef FJ_VAG_H
#define FJ_VAG_H

/*
 * A sample as the PlayStation 2's sound chip takes it: ADPCM in blocks of 16 bytes for 28 samples, which
 * loops only from a block to a block. A looped sample is stretched (by a little, and played that much faster)
 * until its loop is a whole number of blocks, with silence before it so that the loop starts one.
 */

#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define VAG_BLOCK    28
#define VAG_LOOP_MIN (20 * VAG_BLOCK) /* shorter loops are repeated: the stretch stays small */

#define VAG_END    1 /* go to the loop's start after this block (and fall silent, without VAG_REPEAT) */
#define VAG_REPEAT 2
#define VAG_START  4 /* the loop starts here */

static const int vag_f0[5] = { 0, 60, 115, 98, 122 };
static const int vag_f1[5] = { 0, 0, -52, -55, -60 };

/* One block: every filter and shift tried, the closest kept. h: the two samples decoded before it. */
static void vag_block(const int16_t *in, int h[2], int filters, int flags, uint8_t out[16])
{
    int64_t best = -1;
    int best_h[2] = { 0, 0 };
    for (int f = 0; f < filters; f++)
        for (int shift = 0; shift <= 12; shift++) {
            uint8_t b[16] = { (uint8_t)(shift | f << 4), (uint8_t)flags };
            int h1 = h[0], h2 = h[1];
            int64_t error = 0;
            const int step = 1 << (12 - shift);
            for (int i = 0; i < VAG_BLOCK && (best < 0 || error < best); i++) {
                const int guess = (h1 * vag_f0[f] + h2 * vag_f1[f] + 32) >> 6;
                const int want = in[i] - guess;
                int n = (want + (want >= 0 ? step / 2 : -step / 2)) / step;
                n = n > 7 ? 7 : n < -8 ? -8 : n;
                int s = n * step + guess;
                s = s > 32767 ? 32767 : s < -32768 ? -32768 : s;
                b[2 + i / 2] |= (uint8_t)((n & 15) << (i & 1) * 4);
                error += (int64_t)(in[i] - s) * (in[i] - s);
                h2 = h1;
                h1 = s;
            }
            if (best < 0 || error < best) {
                best = error;
                best_h[0] = h1;
                best_h[1] = h2;
                memcpy(out, b, 16);
            }
        }
    h[0] = best_h[0];
    h[1] = best_h[1];
}

/* The sample encoded (to free()), of `*size` bytes; `*speed` as wave_out.sample's. */
static uint8_t *vag_encode(const int16_t *pcm, uint32_t len, uint32_t loop_start, bool loop, uint32_t *size,
                           uint32_t *speed)
{
    uint32_t period = loop ? len - loop_start : 0, source = len, out_len = len, pad = 0, loop_at = 0;
    if (loop) {
        const uint32_t times = (VAG_LOOP_MIN + period - 1) / period;
        const uint32_t was = times * period;
        const uint32_t now = (was + VAG_BLOCK / 2) / VAG_BLOCK * VAG_BLOCK;
        const uint32_t head = (uint32_t)(((uint64_t)loop_start * now + was / 2) / was);
        pad = (VAG_BLOCK - head % VAG_BLOCK) % VAG_BLOCK;
        loop_at = pad + head;
        out_len = loop_at + now;
        source = loop_start + was; /* the length before the stretch */
        *speed = (uint32_t)((((uint64_t)now << 16) + was / 2) / was);
    } else {
        *speed = 65536;
    }
    const uint32_t blocks = (out_len + VAG_BLOCK - 1) / VAG_BLOCK + (loop ? 0 : 1);
    int16_t *s = calloc(blocks * VAG_BLOCK, sizeof *s);
    uint8_t *out = malloc(blocks * 16);
    if (!s || !out) {
        free(s);
        free(out);
        return NULL;
    }
    if (loop) {
        const uint32_t now = out_len - loop_at, was = source - loop_start, head = loop_at - pad;
        for (uint32_t i = 0; i < head + now; i++) {
            /* In the sample, the loop unrolled: its start lands on the block exactly. */
            const uint64_t at = i < head ? ((uint64_t)i * loop_start << 16) / head
                                         : ((uint64_t)loop_start << 16) + ((uint64_t)(i - head) * was << 16) / now;
            uint32_t a = (uint32_t)(at >> 16), b = a + 1;
            if (a >= len)
                a = loop_start + (a - loop_start) % period;
            if (b >= len)
                b = loop_start + (b - loop_start) % period;
            s[pad + i] = (int16_t)(pcm[a] + (((int64_t)(pcm[b] - pcm[a]) * (int64_t)(at & 0xFFFF)) >> 16));
        }
    } else {
        memcpy(s, pcm, len * sizeof *s);
    }
    int h[2] = { 0, 0 };
    for (uint32_t i = 0; i < blocks; i++) {
        int flags = 0, filters = 5;
        if (loop) {
            if (i * VAG_BLOCK == loop_at) {
                flags |= VAG_START;
                filters = 1; /* no history: it decodes the same each time round */
            }
            if (i == blocks - 1)
                flags |= VAG_END | VAG_REPEAT;
        } else if (i == blocks - 1) { /* a silent block that goes round for ever */
            flags = VAG_START | VAG_END | VAG_REPEAT;
            filters = 1;
        }
        vag_block(s + i * VAG_BLOCK, h, filters, flags, out + i * 16);
    }
    free(s);
    *size = blocks * 16;
    return out;
}

#endif
