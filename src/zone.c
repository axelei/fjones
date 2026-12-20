#include "zone.h"

#include <stdlib.h>
#include <string.h>

#include "pak.h"

/* The zone is a list of chunks of one size, taken as levels need them and
   kept for the next. In a chunk, blocks lie one after another, each
   starting with this header (16 bytes, so what follows it is aligned for
   anything). */
typedef struct {
    uint32_t size;     /* the whole block, header included */
    uint32_t prevsize; /* the one before it; 0 for a chunk's first */
    uint32_t used;
    uint32_t pad;
} block_t;

#define ALIGN      16u
/* A little under 512 KB, so that the C library's own bookkeeping doesn't
   round it up to the next size. It holds the biggest single thing a level
   needs (the lines of the largest map). */
#define CHUNK      (512u * 1024u - 64u) /* a multiple of ALIGN */
#define MAX_CHUNKS 32

typedef struct {
    uint8_t *start;
    uint8_t *lowest_free; /* no free block starts below this */
} chunk_t;

static chunk_t chunks[MAX_CHUNKS];
static int numchunks;
static size_t spilled;
static size_t peak_ask;
static unsigned asks_128k, asks_256k;

static block_t *at(uint8_t *p) { return (block_t *)p; }

/* Tells the block following the one at p how long that one is. */
static void link_next(const chunk_t *c, uint8_t *p)
{
    uint8_t *next = p + at(p)->size;
    if (next < c->start + CHUNK)
        at(next)->prevsize = at(p)->size;
}

/* `need` bytes (header included) from this chunk, or NULL. */
static void *take(chunk_t *c, uint32_t need)
{
    uint8_t *end = c->start + CHUNK;
    for (uint8_t *p = c->lowest_free; p < end; p += at(p)->size) {
        block_t *b = at(p);
        if (b->used || b->size < need)
            continue;
        if (b->size - need >= sizeof(block_t) + ALIGN) { /* the rest stays free */
            *at(p + need) = (block_t){ b->size - need, need, 0, 0 };
            link_next(c, p + need);
            b->size = need;
        }
        b->used = 1;
        if (p == c->lowest_free)
            while (c->lowest_free < end && at(c->lowest_free)->used)
                c->lowest_free += at(c->lowest_free)->size;
        return p + sizeof(block_t);
    }
    return NULL;
}

void *z_malloc(size_t n)
{
    if (n > peak_ask)
        peak_ask = n;
    if (n > 128 * 1024)
        asks_128k++;
    if (n > 256 * 1024)
        asks_256k++;
    if (n <= CHUNK - sizeof(block_t)) {
        uint32_t need = (uint32_t)(sizeof(block_t) + ((n ? n : 1) + ALIGN - 1) / ALIGN * ALIGN);
        void *p;
        for (int i = 0; i < numchunks; i++)
            if ((p = take(&chunks[i], need)) != NULL)
                return p;
        uint8_t *fresh;
        if (numchunks < MAX_CHUNKS && (fresh = malloc(CHUNK)) != NULL) {
            chunks[numchunks] = (chunk_t){ fresh, fresh };
            *at(fresh) = (block_t){ CHUNK, 0, 0, 0 };
            return take(&chunks[numchunks++], need);
        }
    }
    spilled += n; /* too big for a chunk, or no room for another */
    return malloc(n ? n : 1);
}

void *z_calloc(size_t count, size_t size)
{
    if (size && count > (size_t)-1 / 2 / size)
        return NULL;
    void *p = z_malloc(count * size);
    if (p)
        memset(p, 0, count * size);
    return p;
}

void z_free(void *ptr)
{
    uint8_t *u = ptr;
    chunk_t *c = NULL;
    for (int i = 0; i < numchunks && !c; i++)
        if (u >= chunks[i].start && u < chunks[i].start + CHUNK)
            c = &chunks[i];
    if (!c) {
        free(ptr);
        return;
    }
    uint8_t *p = u - sizeof(block_t);
    at(p)->used = 0;
    uint8_t *next = p + at(p)->size;
    if (next < c->start + CHUNK && !at(next)->used)
        at(p)->size += at(next)->size;
    if (at(p)->prevsize) {
        uint8_t *prev = p - at(p)->prevsize;
        if (!at(prev)->used) {
            at(prev)->size += at(p)->size;
            p = prev;
        }
    }
    link_next(c, p);
    if (p < c->lowest_free)
        c->lowest_free = p;
}

void *z_pak_load(const char *name, uint32_t *size)
{
    int index = pak_find(name);
    if (index < 0)
        return pak_load(name, size); /* fails, saying why */
    uint32_t n = pak_entry_size(index);
    void *buf = z_malloc(n);
    if (!buf || !pak_read(index, buf)) {
        z_free(buf);
        return NULL;
    }
    if (size)
        *size = n;
    return buf;
}

void zone_detail_reset(void)
{
    peak_ask = 0;
    asks_128k = asks_256k = 0;
}

void zone_detail(size_t *in_use, size_t *largest_ask, unsigned *over_128k, unsigned *over_256k)
{
    size_t used = 0;
    for (int i = 0; i < numchunks; i++)
        for (uint8_t *p = chunks[i].start; p < chunks[i].start + CHUNK; p += at(p)->size)
            if (at(p)->used)
                used += at(p)->size;
    *in_use = used;
    *largest_ask = peak_ask;
    *over_128k = asks_128k;
    *over_256k = asks_256k;
}

void zone_stats(size_t *size, size_t *over)
{
    *size = (size_t)numchunks * CHUNK;
    *over = spilled;
}
