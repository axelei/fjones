/*
 * The GameCube disc's files as "dvd:/NAME": the console's own file table (its offset and size are in the
 * disc header at 0x424), flat, read only. tools/make_gcm.py writes it.
 */

#include <errno.h>
#include <fcntl.h>
#include <gccore.h>
#include <ogc/dvd.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/iosupport.h>
#include <sys/stat.h>

#include "gc_disc.h"

/* Read from the drive a block at a time, the last few kept: the game reads DATA.PAK's table and its lumps
   by turns, and a drive is slow to seek. */
#define BLOCK  0x8000
#define BLOCKS 8
#define FST_MAX 1024

typedef struct {
    uint32_t start, size, pos;
} disc_file_t;

static uint8_t cache[BLOCKS][BLOCK] __attribute__((aligned(32)));
static uint32_t cache_at[BLOCKS], cache_used[BLOCKS], cache_clock; /* (a block never used: used 0) */
static uint8_t fst[FST_MAX] __attribute__((aligned(32)));
static dvdcmdblk block;

static uint32_t word(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

/* The block of the disc that starts at `base`: from those kept, or read over the longest unused. */
static const uint8_t *block_at(uint32_t base)
{
    int old = 0;
    for (int i = 0; i < BLOCKS; i++) {
        if (cache_used[i] && cache_at[i] == base) {
            cache_used[i] = ++cache_clock;
            return cache[i];
        }
        if (cache_used[i] < cache_used[old])
            old = i;
    }
    DCInvalidateRange(cache[old], BLOCK);
    if (DVD_ReadPrio(&block, cache[old], BLOCK, base, 2) <= 0) {
        cache_used[old] = 0;
        return NULL;
    }
    cache_at[old] = base;
    cache_used[old] = ++cache_clock;
    return cache[old];
}

static int disc_open(struct _reent *r, void *data, const char *path, int flags, int mode)
{
    disc_file_t *f = data;
    (void)mode;
    const char *name = strchr(path, ':');
    name = name ? name + 1 : path;
    while (*name == '/')
        name++;
    if ((flags & O_ACCMODE) != O_RDONLY) {
        r->_errno = EROFS;
        return -1;
    }
    uint32_t count = word(fst + 8); /* (the root's: how many entries there are, itself included) */
    const char *names = (const char *)fst + count * 12;
    for (uint32_t i = 1; i < count; i++) {
        const uint8_t *e = fst + i * 12;
        if (e[0] == 0 && strcasecmp(names + (word(e) & 0xFFFFFF), name) == 0) {
            f->start = word(e + 4);
            f->size = word(e + 8);
            f->pos = 0;
            return 0;
        }
    }
    r->_errno = ENOENT;
    return -1;
}

static int disc_close(struct _reent *r, void *fd)
{
    (void)r, (void)fd;
    return 0;
}

static ssize_t disc_read(struct _reent *r, void *fd, char *out, size_t len)
{
    disc_file_t *f = fd;
    if (len > f->size - f->pos)
        len = f->size - f->pos;
    size_t done = 0;
    while (done < len) {
        uint32_t at = f->start + f->pos;
        const uint8_t *kept = block_at(at & ~(uint32_t)(BLOCK - 1));
        if (!kept) {
            r->_errno = EIO;
            return -1;
        }
        size_t n = BLOCK - at % BLOCK;
        if (n > len - done)
            n = len - done;
        memcpy(out + done, kept + at % BLOCK, n);
        done += n;
        f->pos += (uint32_t)n;
    }
    return (ssize_t)done;
}

static off_t disc_seek(struct _reent *r, void *fd, off_t off, int whence)
{
    disc_file_t *f = fd;
    int64_t to = (whence == SEEK_CUR ? (int64_t)f->pos : whence == SEEK_END ? (int64_t)f->size : 0) + off;
    if (to < 0 || to > (int64_t)f->size) {
        r->_errno = EINVAL;
        return -1;
    }
    f->pos = (uint32_t)to;
    return (off_t)to;
}

static int disc_fstat(struct _reent *r, void *fd, struct stat *st)
{
    (void)r;
    disc_file_t *f = fd;
    memset(st, 0, sizeof *st);
    st->st_mode = S_IFREG;
    st->st_size = f->size;
    return 0;
}

static const devoptab_t device = {
    .name = "dvd",
    .structSize = sizeof(disc_file_t),
    .open_r = disc_open,
    .close_r = disc_close,
    .read_r = disc_read,
    .seek_r = disc_seek,
    .fstat_r = disc_fstat,
};

bool gc_disc_mount(void)
{
    static uint8_t where[32] __attribute__((aligned(32)));
    DVD_Init();
    if (DVD_Mount() < 0)
        return false;
    DCInvalidateRange(where, sizeof where);
    if (DVD_ReadPrio(&block, where, sizeof where, 0x420, 2) <= 0)
        return false;
    uint32_t at = word(where + 4), size = word(where + 8);
    if (!at || size < 12 || size > FST_MAX - 32)
        return false;
    DCInvalidateRange(fst, sizeof fst);
    if (DVD_ReadPrio(&block, fst, (size + 31) & ~31u, at, 2) <= 0 || word(fst + 8) * 12 > size)
        return false;
    return AddDevice(&device) >= 0;
}
