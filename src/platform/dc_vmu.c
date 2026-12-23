/*
 * The Dreamcast's memory unit (VMU) as "/card/": the game's few files (card_files.h), each a file of the
 * unit's own, packed (lz.c): it holds 100 KB in all. They are read into memory when it is mounted, so the
 * game's reading costs nothing; a file written goes to the unit when it is closed, and closing fails if it
 * could not.
 *
 * A file of the unit: the header the console's file manager shows (two descriptions and an icon), then the
 * unpacked size (little-endian) and the packed bytes; in blocks of 512.
 */

#include <errno.h>
#include <dc/maple.h>
#include <dc/vmu_pkg.h>
#include <dc/vmufs.h>
#include <kos/fs.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "card_files.h"
#include "dc_icon.h"
#include "dc_vmu.h"
#include "lz.h"

#define BLOCK    512
#define FILE_MAX (256 * 1024) /* unpacked; a save is some 40 KB */

typedef struct {
    const char *name, *title;
    uint8_t *data; /* NULL: there is no such file */
    size_t size, room;
    int blocks;   /* what it takes on the unit */
    bool refused; /* the last write did not reach the unit: it still has what it had */
} card_t;

static card_t files[] = { CARD_FILE_LIST };
#define FILES ((int)(sizeof files / sizeof files[0]))

typedef struct {
    card_t *file;
    size_t pos;
    bool written;
} handle_t;

static maple_device_t *unit;

/* The file as the unit has it, into memory; nothing if it isn't there or isn't sound. */
static void load(card_t *f)
{
    void *raw = NULL;
    int bytes = 0;
    if (vmufs_read(unit, f->name, &raw, &bytes) < 0 || !raw)
        return;
    vmu_pkg_t pkg;
    if (vmu_pkg_parse(raw, (size_t)bytes, &pkg) == 0 && pkg.data_len >= 4) {
        const uint8_t *d = pkg.data;
        uint32_t size = d[0] | d[1] << 8 | d[2] << 16 | (uint32_t)d[3] << 24;
        if (size <= FILE_MAX && (f->data = malloc(size + 1))) {
            if (lz_unpack(d + 4, (size_t)pkg.data_len - 4, f->data, size))
                f->size = f->room = size;
            else {
                free(f->data);
                f->data = NULL;
            }
        }
    }
    f->blocks = bytes / BLOCK;
    free(raw);
}

/* The file in memory, to the unit. */
static int store(card_t *f)
{
    size_t room = f->size + f->size / 8 + 64;
    uint8_t *packed = malloc(4 + room);
    size_t n = packed ? lz_pack(f->data, f->size, packed + 4, room) : 0;
    if (!packed || (!n && f->size)) {
        free(packed);
        return ENOMEM;
    }
    packed[0] = f->size, packed[1] = f->size >> 8, packed[2] = f->size >> 16, packed[3] = f->size >> 24;

    vmu_pkg_t pkg;
    memset(&pkg, 0, sizeof pkg);
    snprintf(pkg.desc_short, sizeof pkg.desc_short, "%s", f->title);
    snprintf(pkg.desc_long, sizeof pkg.desc_long, "Frankie Jones 3D");
    snprintf(pkg.app_id, sizeof pkg.app_id, "FJONES");
    pkg.icon_cnt = 1;
    memcpy(pkg.icon_pal, dc_icon_palette, sizeof pkg.icon_pal);
    pkg.icon_data = (uint8_t *)dc_icon;
    pkg.data = packed;
    pkg.data_len = (int)(4 + n);
    uint8_t *built = NULL;
    int size = 0;
    int err = vmu_pkg_build(&pkg, &built, &size) < 0 ? ENOMEM : 0;
    free(packed);
    if (err)
        return err;
    int blocks = (size + BLOCK - 1) / BLOCK;
    uint8_t *raw = calloc((size_t)blocks, BLOCK);
    if (raw)
        memcpy(raw, built, (size_t)size);
    free(built);
    if (!raw)
        return ENOMEM;
    int free_blocks = vmufs_free_blocks(unit);
    if (free_blocks < 0 || free_blocks + f->blocks < blocks)
        err = free_blocks < 0 ? EIO : ENOSPC; /* (the old one is left alone) */
    else if (vmufs_write(unit, f->name, raw, blocks * BLOCK, VMUFS_OVERWRITE) < 0)
        err = EIO;
    else
        f->blocks = blocks;
    free(raw);
    if (err)
        fprintf(stderr, "memory unit: %s not written (%d)\n", f->name, err);
    else
        fprintf(stderr, "memory unit: %s written, %u bytes in %d blocks\n", f->name, (unsigned)f->size, blocks);
    return err;
}

static card_t *find(const char *path)
{
    while (*path == '/')
        path++;
    for (int i = 0; i < FILES; i++)
        if (strcasecmp(files[i].name, path) == 0)
            return &files[i];
    return NULL;
}

static void *card_open(vfs_handler_t *vfs, const char *path, int mode)
{
    (void)vfs;
    card_t *f = find(path);
    if (!f || (mode & O_DIR) || (!f->data && !(mode & O_CREAT))) {
        errno = ENOENT;
        return NULL;
    }
    handle_t *h = calloc(1, sizeof *h);
    if (!h || (!f->data && !(f->data = malloc(1)))) {
        free(h);
        errno = ENOMEM;
        return NULL;
    }
    h->file = f;
    if (mode & O_TRUNC) {
        f->size = 0;
        h->written = true;
    }
    h->pos = mode & O_APPEND ? f->size : 0;
    return h;
}

static int card_close(void *fd)
{
    handle_t *h = fd;
    int err = 0;
    if (h->written) {
        err = store(h->file);
        h->file->refused = err != 0;
    }
    free(h);
    if (err) {
        errno = err;
        return -1;
    }
    return 0;
}

static ssize_t card_write(void *fd, const void *p, size_t n)
{
    handle_t *h = fd;
    card_t *f = h->file;
    size_t end = h->pos + n;
    if (end > FILE_MAX) {
        errno = EFBIG;
        return -1;
    }
    if (end > f->room) {
        uint8_t *m = realloc(f->data, end * 2);
        if (!m) {
            errno = ENOMEM;
            return -1;
        }
        f->data = m;
        f->room = end * 2;
    }
    if (h->pos > f->size)
        memset(f->data + f->size, 0, h->pos - f->size);
    memcpy(f->data + h->pos, p, n);
    h->pos = end;
    if (end > f->size)
        f->size = end;
    h->written = true;
    return (ssize_t)n;
}

static ssize_t card_read(void *fd, void *p, size_t n)
{
    handle_t *h = fd;
    size_t left = h->pos < h->file->size ? h->file->size - h->pos : 0;
    if (n > left)
        n = left;
    memcpy(p, h->file->data + h->pos, n);
    h->pos += n;
    return (ssize_t)n;
}

static off_t card_seek(void *fd, off_t off, int whence)
{
    handle_t *h = fd;
    int64_t to = (whence == SEEK_CUR ? (int64_t)h->pos : whence == SEEK_END ? (int64_t)h->file->size : 0) + off;
    if (to < 0 || to > FILE_MAX) {
        errno = EINVAL;
        return -1;
    }
    h->pos = (size_t)to;
    return (off_t)to;
}

static off_t card_tell(void *fd)
{
    return (off_t)((handle_t *)fd)->pos;
}

static size_t card_total(void *fd)
{
    return ((handle_t *)fd)->file->size;
}

static int card_unlink(vfs_handler_t *vfs, const char *path)
{
    (void)vfs;
    card_t *f = find(path);
    if (!f || !f->data) {
        errno = ENOENT;
        return -1;
    }
    /* The game removes a file it could not write: what the unit still has of it is kept. */
    if (!f->refused) {
        if (f->blocks && vmufs_delete(unit, f->name) < 0) {
            errno = EIO;
            return -1;
        }
        f->blocks = 0;
    }
    f->refused = false;
    free(f->data);
    f->data = NULL;
    f->size = f->room = 0;
    return 0;
}

static int card_stat(vfs_handler_t *vfs, const char *path, struct stat *st, int flag)
{
    (void)vfs, (void)flag;
    card_t *f = find(path);
    if (!f || !f->data) {
        errno = ENOENT;
        return -1;
    }
    memset(st, 0, sizeof *st);
    st->st_mode = S_IFREG | 0666;
    st->st_size = (off_t)f->size;
    st->st_nlink = 1;
    return 0;
}

static vfs_handler_t handler = {
    .nmmgr = { "/card", 0, 0x00010000, 0, NMMGR_TYPE_VFS, NMMGR_LIST_INIT },
    .open = card_open,
    .close = card_close,
    .read = card_read,
    .write = card_write,
    .seek = card_seek,
    .tell = card_tell,
    .total = card_total,
    .unlink = card_unlink,
    .stat = card_stat,
};

bool dc_vmu_mount(void)
{
    unit = maple_enum_type(0, MAPLE_FUNC_MEMCARD);
    if (!unit)
        return false;
    int found = 0;
    for (int i = 0; i < FILES; i++) {
        load(&files[i]);
        found += files[i].data != NULL;
    }
    fprintf(stderr, "memory unit: %c%d, %d of the game's files on it, %d blocks free\n", 'A' + unit->port,
            unit->unit, found, vmufs_free_blocks(unit));
    return nmmgr_handler_add(&handler.nmmgr) == 0;
}
