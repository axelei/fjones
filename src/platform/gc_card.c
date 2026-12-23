/*
 * The GameCube's memory card as "card:/": the game's few files (no others can be made), each a file of the
 * card's own, packed (lz.c). They are read into memory when the card is mounted, so the game's reading
 * costs nothing; a file written goes to the card when it is closed, and closing fails if it could not.
 *
 * A card file: the comment the console's card screen shows (two lines of 32), its icon, then "FJC1", the
 * size, the packed size, a checksum (all big-endian) and the packed bytes; padded to whole blocks.
 */

#define _DEFAULT_SOURCE 1 /* (-std=c99 hides usleep) */
#include <errno.h>
#include <fcntl.h>
#include <gccore.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/iosupport.h>
#include <sys/stat.h>
#include <unistd.h>

#include "gc_card.h"
#include "gc_icon.h"
#include "lz.h"

#define COMMENT_BYTES 64
#define ICON_AT       COMMENT_BYTES
#define HEAD_AT       (ICON_AT + (int)sizeof gc_icon)
#define DATA_AT       (HEAD_AT + 16)
#define FILE_MAX      (256 * 1024) /* unpacked; a save is some 40 KB */

typedef struct {
    const char *name, *title;
    uint8_t *data; /* NULL: there is no such file */
    size_t size, room;
    bool refused; /* the last write did not reach the card: it still has what it had */
} card_t;

static card_t files[] = {
    { .name = "FJONES.CFG", .title = "Settings" }, { .name = "FJSCORES.DAT", .title = "Best times" },
    { .name = "FJAUTO.SAV", .title = "Autosave" }, { .name = "FJSAVE0.SAV", .title = "Saved game 1" },
    { .name = "FJSAVE1.SAV", .title = "Saved game 2" }, { .name = "FJSAVE2.SAV", .title = "Saved game 3" },
    { .name = "FJSAVE3.SAV", .title = "Saved game 4" }, { .name = "FJSAVE4.SAV", .title = "Saved game 5" },
    { .name = "FJSAVE5.SAV", .title = "Saved game 6" },
};
#define FILES ((int)(sizeof files / sizeof files[0]))

typedef struct {
    card_t *file;
    size_t pos;
    bool written;
} handle_t;

static uint8_t work[CARD_WORKAREA_SIZE] __attribute__((aligned(32)));
static int slot;
static u32 block;

static void put(uint8_t *p, uint32_t v)
{
    p[0] = v >> 24, p[1] = v >> 16, p[2] = v >> 8, p[3] = v;
}

static uint32_t get(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static uint32_t checksum(const uint8_t *p, size_t n)
{
    uint32_t h = 2166136261u; /* (FNV-1a) */
    while (n--)
        h = (h ^ *p++) * 16777619u;
    return h;
}

static void card_name(const card_t *f, char *buf, size_t size)
{
    snprintf(buf, size, "fj_%s", f->name);
}

/* The file as the card has it, into memory; nothing if it isn't there or isn't sound. */
static void load(card_t *f)
{
    free(f->data);
    f->data = NULL;
    f->size = f->room = 0;
    char name[CARD_FILENAMELEN];
    card_name(f, name, sizeof name);
    card_file cf;
    if (CARD_Open(slot, name, &cf) != CARD_ERROR_READY)
        return;
    uint8_t *raw = cf.len >= DATA_AT && cf.len <= FILE_MAX ? memalign(32, cf.len) : NULL;
    if (raw && CARD_Read(&cf, raw, cf.len, 0) == CARD_ERROR_READY && memcmp(raw + HEAD_AT, "FJC1", 4) == 0) {
        uint32_t size = get(raw + HEAD_AT + 4), packed = get(raw + HEAD_AT + 8);
        if (size <= FILE_MAX && packed <= (uint32_t)cf.len - DATA_AT &&
            get(raw + HEAD_AT + 12) == checksum(raw + DATA_AT, packed) && (f->data = malloc(size + 1))) {
            if (lz_unpack(raw + DATA_AT, packed, f->data, size))
                f->size = f->room = size;
            else {
                free(f->data);
                f->data = NULL;
            }
        }
    }
    free(raw);
    CARD_Close(&cf);
}

/* The console's card screen: the two lines and the icon, which it must be told where to find. */
static void describe(card_file *cf)
{
    card_stat st;
    if (CARD_GetStatus(slot, cf->filenum, &st) != CARD_ERROR_READY)
        return;
    st.banner_fmt = 0;
    st.icon_addr = ICON_AT;
    st.comment_addr = 0;
    st.icon_fmt = 0;
    st.icon_speed = 0;
    CARD_SetIconFmt(&st, 0, CARD_ICON_RGB);
    st.icon_speed = CARD_SPEED_SLOW; /* (the first icon's; one icon, so it only has to be shown) */
    CARD_SetStatus(slot, cf->filenum, &st);
}

/* The file in memory, to the card. */
static int store(card_t *f)
{
    size_t room = f->size + f->size / 8 + 64;
    uint8_t *packed = malloc(room);
    size_t n = packed ? lz_pack(f->data, f->size, packed, room) : 0;
    if (!packed || (!n && f->size)) {
        free(packed);
        return ENOMEM;
    }
    size_t bytes = (DATA_AT + n + block - 1) / block * block;
    uint8_t *raw = memalign(32, bytes);
    if (!raw) {
        free(packed);
        return ENOMEM;
    }
    memset(raw, 0, bytes);
    snprintf((char *)raw, 32, "Frankie Jones 3D");
    snprintf((char *)raw + 32, 32, "%s", f->title);
    memcpy(raw + ICON_AT, gc_icon, sizeof gc_icon); /* (the processor is big-endian, as the card's pictures) */
    memcpy(raw + HEAD_AT, "FJC1", 4);
    put(raw + HEAD_AT + 4, (uint32_t)f->size);
    put(raw + HEAD_AT + 8, (uint32_t)n);
    put(raw + HEAD_AT + 12, checksum(packed, n));
    memcpy(raw + DATA_AT, packed, n);
    free(packed);

    char name[CARD_FILENAMELEN];
    card_name(f, name, sizeof name);
    card_file cf;
    int32_t rc = CARD_Open(slot, name, &cf);
    if (rc == CARD_ERROR_READY && (size_t)cf.len < bytes) { /* grown: a bigger file, if there is room for one */
        u16 free_blocks = 0;
        size_t has = cf.len;
        CARD_Close(&cf);
        if (CARD_GetFreeBlocks(slot, &free_blocks) != CARD_ERROR_READY || free_blocks * (size_t)block + has < bytes)
            rc = CARD_ERROR_INSSPACE; /* (the old one is left alone) */
        else if ((rc = CARD_Delete(slot, name)) == CARD_ERROR_READY)
            rc = CARD_ERROR_NOFILE;
    }
    if (rc == CARD_ERROR_NOFILE)
        rc = CARD_Create(slot, name, bytes, &cf);
    if (rc == CARD_ERROR_READY) {
        rc = CARD_Write(&cf, raw, bytes, 0);
        if (rc == CARD_ERROR_READY)
            describe(&cf);
        CARD_Close(&cf);
    }
    free(raw);
    if (rc != CARD_ERROR_READY) {
        fprintf(stderr, "memory card: %s not written (%d)\n", f->name, (int)rc);
        return rc == CARD_ERROR_INSSPACE || rc == CARD_ERROR_NOENT ? ENOSPC : EIO;
    }
    fprintf(stderr, "memory card: %s written, %u bytes in %u\n", f->name, (unsigned)f->size, (unsigned)bytes);
    return 0;
}

static card_t *find(const char *path)
{
    const char *name = strchr(path, ':');
    name = name ? name + 1 : path;
    while (*name == '/')
        name++;
    for (int i = 0; i < FILES; i++)
        if (strcmp(files[i].name, name) == 0)
            return &files[i];
    return NULL;
}

static int card_open(struct _reent *r, void *data, const char *path, int flags, int mode)
{
    handle_t *h = data;
    (void)mode;
    card_t *f = find(path);
    if (!f || (!f->data && !(flags & O_CREAT))) {
        r->_errno = ENOENT;
        return -1;
    }
    if (!f->data) {
        if (!(f->data = malloc(1))) {
            r->_errno = ENOMEM;
            return -1;
        }
        f->size = f->room = 0;
    }
    h->written = false;
    if (flags & O_TRUNC) {
        f->size = 0;
        h->written = true;
    }
    h->file = f;
    h->pos = flags & O_APPEND ? f->size : 0;
    return 0;
}

static int card_close(struct _reent *r, void *fd)
{
    handle_t *h = fd;
    if (!h->written)
        return 0;
    int err = store(h->file);
    h->file->refused = err != 0;
    if (err) {
        r->_errno = err;
        return -1;
    }
    return 0;
}

static ssize_t card_write(struct _reent *r, void *fd, const char *p, size_t n)
{
    handle_t *h = fd;
    card_t *f = h->file;
    size_t end = h->pos + n;
    if (end > FILE_MAX) {
        r->_errno = EFBIG;
        return -1;
    }
    if (end > f->room) {
        uint8_t *m = realloc(f->data, end * 2);
        if (!m) {
            r->_errno = ENOMEM;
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

static ssize_t card_read(struct _reent *r, void *fd, char *p, size_t n)
{
    handle_t *h = fd;
    (void)r;
    size_t left = h->pos < h->file->size ? h->file->size - h->pos : 0;
    if (n > left)
        n = left;
    memcpy(p, h->file->data + h->pos, n);
    h->pos += n;
    return (ssize_t)n;
}

static off_t card_seek(struct _reent *r, void *fd, off_t off, int whence)
{
    handle_t *h = fd;
    int64_t to = (whence == SEEK_CUR ? (int64_t)h->pos : whence == SEEK_END ? (int64_t)h->file->size : 0) + off;
    if (to < 0 || to > FILE_MAX) {
        r->_errno = EINVAL;
        return -1;
    }
    h->pos = (size_t)to;
    return (off_t)to;
}

static int card_fstat(struct _reent *r, void *fd, struct stat *st)
{
    handle_t *h = fd;
    (void)r;
    memset(st, 0, sizeof *st);
    st->st_mode = S_IFREG;
    st->st_size = h->file->size;
    return 0;
}

static int card_unlink(struct _reent *r, const char *path)
{
    card_t *f = find(path);
    if (f && f->refused) { /* the game removing what it failed to write: the card's good one stays */
        f->refused = false;
        load(f);
        return 0;
    }
    if (!f || !f->data) {
        r->_errno = ENOENT;
        return -1;
    }
    char name[CARD_FILENAMELEN];
    card_name(f, name, sizeof name);
    int32_t rc = CARD_Delete(slot, name);
    if (rc != CARD_ERROR_READY && rc != CARD_ERROR_NOFILE) {
        r->_errno = EIO;
        return -1;
    }
    free(f->data);
    f->data = NULL;
    f->size = f->room = 0;
    return 0;
}

static const devoptab_t device = {
    .name = "card",
    .structSize = sizeof(handle_t),
    .open_r = card_open,
    .close_r = card_close,
    .write_r = card_write,
    .read_r = card_read,
    .seek_r = card_seek,
    .fstat_r = card_fstat,
    .unlink_r = card_unlink,
};

static bool mount_slot(int chn)
{
    s32 bytes = 0, sector = 0, rc = CARD_ERROR_BUSY;
    for (int tries = 0; rc == CARD_ERROR_BUSY && tries < 500; tries++) { /* (a card takes a moment to answer) */
        rc = CARD_ProbeEx(chn, &bytes, &sector);
        if (rc == CARD_ERROR_BUSY)
            usleep(1000);
    }
    if (rc != CARD_ERROR_READY || sector <= 0)
        return false;
    rc = CARD_Mount(chn, work, NULL);
    if (rc != CARD_ERROR_READY) { /* a damaged card is the console's card screen's to deal with */
        fprintf(stderr, "memory card: slot %c not mounted (%d)\n", 'A' + chn, (int)rc);
        return false;
    }
    slot = chn;
    block = (u32)sector;
    return true;
}

bool gc_card_mount(void)
{
    CARD_Init("GFJP", "01"); /* the disc's own codes (tools/make_gcm.py) */
    if (!mount_slot(CARD_SLOTA) && !mount_slot(CARD_SLOTB))
        return false;
    int found = 0;
    for (int i = 0; i < FILES; i++) {
        load(&files[i]);
        found += files[i].data != NULL;
    }
    SYS_Report("memory card: slot %c, %d of the game's files on it\n", 'A' + slot, found);
    return AddDevice(&device) >= 0;
}
