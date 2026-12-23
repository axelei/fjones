/* The mixer of audio_mixed.h: the part that is the same on every console. */

#include <string.h>

#include "audio_mixed.h"

#define MAX_SOURCES 2
#define SRC_FRAMES  512

struct sw_source {
    bool used;
    sw_fill_fn fill;
    int rate;
    void *lock;
    int16_t buf[SRC_FRAMES * 2];
    int have, pos;            /* frames made / the one being passed */
    uint32_t frac;            /* 16.16: how far between pos and pos + 1 */
    int16_t prev[2];
};

static sw_source_t sources[MAX_SOURCES];
static void *list_lock;
static bool inited;

bool sw_audio_usable(void)
{
    return true;
}

/* One frame of the source at the output rate (linear between its frames). */
static void next_frame(sw_source_t *s, int *l, int *r)
{
    uint32_t step = (uint32_t)(((uint64_t)s->rate << 16) / SW_OUT_RATE);
    if (s->pos >= s->have) { /* the next block */
        audio_out_lock(s->lock);
        s->fill(s->buf, SRC_FRAMES);
        audio_out_unlock(s->lock);
        s->have = SRC_FRAMES;
        s->pos = 0;
    }
    int nl = s->buf[s->pos * 2], nr = s->buf[s->pos * 2 + 1];
    *l = s->prev[0] + (int)(((int64_t)(nl - s->prev[0]) * (int64_t)s->frac) >> 16);
    *r = s->prev[1] + (int)(((int64_t)(nr - s->prev[1]) * (int64_t)s->frac) >> 16);
    s->frac += step;
    while (s->frac >= 0x10000) {
        s->frac -= 0x10000;
        s->prev[0] = (int16_t)nl;
        s->prev[1] = (int16_t)nr;
        s->pos++;
        if (s->pos >= s->have)
            break; /* (the rest of this step is taken from the next block) */
    }
}

static void render(int16_t *out, int frames)
{
    audio_out_lock(list_lock);
    for (int i = 0; i < frames; i++) {
        int l = 0, r = 0;
        for (int k = 0; k < MAX_SOURCES; k++) {
            if (!sources[k].used)
                continue;
            int a, b;
            next_frame(&sources[k], &a, &b);
            l += a;
            r += b;
        }
        out[i * 2] = (int16_t)(l > 32767 ? 32767 : l < -32768 ? -32768 : l);
        out[i * 2 + 1] = (int16_t)(r > 32767 ? 32767 : r < -32768 ? -32768 : r);
    }
    audio_out_unlock(list_lock);
}

sw_source_t *sw_audio_add(sw_fill_fn fill, int rate)
{
    if (!list_lock)
        list_lock = audio_out_new_lock();
    if (!inited && !(inited = audio_out_start(render)))
        return NULL;
    audio_out_lock(list_lock);
    sw_source_t *s = NULL;
    for (int k = 0; k < MAX_SOURCES && !s; k++)
        if (!sources[k].used)
            s = &sources[k];
    if (s) {
        void *lock = s->lock ? s->lock : audio_out_new_lock();
        memset(s, 0, sizeof *s);
        s->lock = lock;
        s->fill = fill;
        s->rate = rate;
        s->used = true;
    }
    audio_out_unlock(list_lock);
    return s;
}

void sw_audio_remove(sw_source_t *s)
{
    if (!s)
        return;
    audio_out_lock(list_lock);
    s->used = false;
    bool any = false;
    for (int k = 0; k < MAX_SOURCES; k++)
        any |= sources[k].used;
    audio_out_unlock(list_lock);
    if (!any && inited) {
        audio_out_stop();
        inited = false;
    }
}

void sw_audio_lock(sw_source_t *s)
{
    audio_out_lock(s->lock);
}

void sw_audio_unlock(sw_source_t *s)
{
    audio_out_unlock(s->lock);
}
