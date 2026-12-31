#include "pak.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dirent.h>
#endif

#define PAK_MAGIC       "FJPK"
#define PAK_VERSION     2
#define PAK_HEADER_SIZE 16
#define PAK_ENTRY_SIZE  64
#define PAK_NAME_SIZE   56

typedef struct {
    uint32_t offset;
    uint32_t size;
    char name[PAK_NAME_SIZE];
    char *path;                      /* a loose file that stands for it; NULL: the one in the PAK */
    uint32_t base_offset, base_size; /* what it replaces, if in_pak */
    bool in_pak;
} pak_entry;

static FILE *file;
static pak_entry *entries;
static uint32_t entry_count, entry_room;
static char error[128];
static FILE *loose;          /* the last loose file read, kept open: maps are read in pieces */
static const char *loose_path;
static char warning[128];    /* the first loose file not used */
static int warnings;

static uint32_t read_u32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static bool fail(const char *fmt, const char *arg)
{
    snprintf(error, sizeof error, fmt, arg);
    return false;
}

bool pak_has_header(const char *name)
{
    static const char *const ext[] = { ".img", ".pic", ".tex", ".flt", ".spr", ".snd", ".lmp", ".fnt" };
    const char *dot = strrchr(name, '.');
    for (size_t i = 0; dot && i < sizeof ext / sizeof ext[0]; i++)
        if (strcmp(dot, ext[i]) == 0)
            return true;
    return false;
}

bool pak_open(const char *path)
{
    uint8_t header[PAK_HEADER_SIZE];
    uint8_t raw[PAK_ENTRY_SIZE];

    pak_close();

    file = fopen(path, "rb");
    if (!file)
        return fail("cannot open %s", path);

    if (fseek(file, 0, SEEK_END) != 0)
        goto corrupt;
    long file_size = ftell(file);
    if (file_size < PAK_HEADER_SIZE || fseek(file, 0, SEEK_SET) != 0 ||
        fread(header, sizeof header, 1, file) != 1)
        goto corrupt;
    if (memcmp(header, PAK_MAGIC, 4) != 0)
        goto corrupt;
    if (read_u32(header + 4) != PAK_VERSION) {
        pak_close();
        return fail("%s: unsupported version", path);
    }

    entry_count = read_u32(header + 8);
    uint32_t dir_offset = read_u32(header + 12);
    if (dir_offset > (uint32_t)file_size ||
        entry_count > ((uint32_t)file_size - dir_offset) / PAK_ENTRY_SIZE ||
        fseek(file, (long)dir_offset, SEEK_SET) != 0)
        goto corrupt;

    entries = malloc((entry_count ? entry_count : 1) * sizeof *entries);
    if (!entries) {
        pak_close();
        return fail("%s: out of memory", path);
    }

    for (uint32_t i = 0; i < entry_count; i++) {
        pak_entry *e = &entries[i];
        memset(e, 0, sizeof *e);
        e->in_pak = true;
        if (fread(raw, sizeof raw, 1, file) != 1)
            goto corrupt;
        e->offset = read_u32(raw);
        e->size = read_u32(raw + 4);
        memcpy(e->name, raw + 8, PAK_NAME_SIZE);
        if (e->name[PAK_NAME_SIZE - 1] != '\0' ||
            e->offset > (uint32_t)file_size || e->size > (uint32_t)file_size - e->offset)
            goto corrupt;
        if (pak_has_header(e->name)) {
            if (e->size < PAK_FORMAT_HEADER)
                goto corrupt;
            e->offset += PAK_FORMAT_HEADER;
            e->size -= PAK_FORMAT_HEADER;
        }
        /* pak_find relies on the packer's sort order. */
        if (i > 0 && strcmp(entries[i - 1].name, e->name) >= 0)
            goto corrupt;
    }
    return true;

corrupt:
    pak_close();
    return fail("%s is damaged or not a PAK file", path);
}

static void loose_close(void)
{
    if (loose)
        fclose(loose);
    loose = NULL;
    loose_path = NULL;
}

bool pak_is_loose(int index)
{
    return index >= 0 && entries[index].path != NULL;
}

void pak_close(void)
{
    if (file)
        fclose(file);
    loose_close();
    for (uint32_t i = 0; i < entry_count; i++)
        free(entries[i].path);
    warnings = 0;
    entry_room = 0;
    free(entries);
    file = NULL;
    entries = NULL;
    entry_count = 0;
}

const char *pak_error(void)
{
    return error;
}

static char prefix[16];

void pak_set_prefix(const char *p)
{
    prefix[0] = '\0';
    if (p && strlen(p) < sizeof prefix)
        strcpy(prefix, p);
}

static int find_exact(const char *name)
{
    uint32_t lo = 0, hi = entry_count;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        int cmp = strcmp(name, entries[mid].name);
        if (cmp == 0)
            return (int)mid;
        if (cmp < 0)
            hi = mid;
        else
            lo = mid + 1;
    }
    return -1;
}

int pak_find(const char *name)
{
    if (prefix[0] && strlen(prefix) + strlen(name) < 128) {
        char localized[128];
        strcpy(localized, prefix);
        strcat(localized, name);
        int index = find_exact(localized);
        if (index >= 0)
            return index;
    }
    return find_exact(name);
}

int pak_count(void)
{
    return (int)entry_count;
}

const char *pak_name(int index)
{
    return entries[index].name;
}

uint32_t pak_entry_size(int index)
{
    return entries[index].size;
}

bool pak_read(int index, void *dst)
{
    return pak_read_part(index, 0, entries[index].size, dst);
}

bool pak_read_part(int index, uint32_t offset, uint32_t n, void *dst)
{
    const pak_entry *e = &entries[index];
    FILE *from = file;
    if (e->path) {
        if (loose_path != e->path) {
            loose_close();
            loose = fopen(e->path, "rb");
            loose_path = loose ? e->path : NULL;
        }
        from = loose;
    }
    if (!from || offset > e->size || n > e->size - offset ||
        fseek(from, (long)(e->offset + offset), SEEK_SET) != 0 || (n > 0 && fread(dst, n, 1, from) != 1))
        return fail("cannot read %s", e->name);
    return true;
}

void *pak_load(const char *name, uint32_t *size)
{
    int index = pak_find(name);
    if (index < 0) {
        fail("%s not found in DATA.PAK", name);
        return NULL;
    }
    uint32_t n = pak_entry_size(index);
    void *buf = malloc(n ? n : 1);
    if (!buf) {
        fail("out of memory loading %s", name);
        return NULL;
    }
    if (!pak_read(index, buf)) {
        free(buf);
        return NULL;
    }
    if (size)
        *size = n;
    return buf;
}

/* ---- loose files ------------------------------------------------------- */

#define LOOSE_DEPTH 5            /* lang/xx/text/name.txt is 4 */
#define LOOSE_MAX   (4u << 20)   /* bigger than anything of ours: not read */

void pak_warn(const char *name, const char *why)
{
    fprintf(stderr, "mods/%s: not used (%s)\n", name, why);
    if (!warnings++)
        snprintf(warning, sizeof warning, "%s (%s)", name, why);
}

const char *pak_warning(int *count)
{
    *count = warnings;
    return warnings ? warning : NULL;
}

/* Reads and checks one loose file and, if it is good, puts it over the PAK's
   entry of that name or after the last one. `name` is lowercase. */
static void add_loose(const char *path, const char *name, pak_check_t check, uint32_t in_pak)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        pak_warn(name, "cannot be read");
        return;
    }
    long size = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
    uint8_t *data = size >= 0 && (unsigned long)size <= LOOSE_MAX && fseek(f, 0, SEEK_SET) == 0
                  ? malloc((size_t)size + 1) : NULL;
    bool read = data && (size == 0 || fread(data, (size_t)size, 1, f) == 1);
    fclose(f);
    if (!read) {
        free(data);
        pak_warn(name, "cannot be read");
        return;
    }

    /* Only the PAK's own part of the list is sorted while files are added. */
    uint32_t count = entry_count;
    entry_count = in_pak;
    int index = find_exact(name);
    entry_count = count;

    uint8_t head[16] = { 0 };
    uint32_t orig = 0;
    if (index >= 0) {
        orig = entries[index].size;
        uint32_t n = orig < sizeof head ? orig : (uint32_t)sizeof head;
        if (!pak_read_part(index, 0, n, head))
            orig = 0;
    }
    const char *why = check(name, data, (uint32_t)size, index >= 0 ? head : NULL, orig);
    free(data);
    if (why) {
        if (*why) /* "": not one of the game's kinds of file */
            pak_warn(name, why);
        return;
    }
    char *copy = malloc(strlen(path) + 1);
    if (!copy)
        return;
    strcpy(copy, path);
    if (index >= 0) {
        pak_entry *e = &entries[index];
        e->base_offset = e->offset;
        e->base_size = e->size;
    } else {
        if (entry_count == entry_room) {
            uint32_t room = entry_room + 64;
            pak_entry *more = realloc(entries, room * sizeof *entries);
            if (!more) {
                free(copy);
                return;
            }
            entries = more;
            entry_room = room;
        }
        index = (int)entry_count++;
        memset(&entries[index], 0, sizeof entries[index]);
        strcpy(entries[index].name, name);
    }
    entries[index].path = copy;
    const uint32_t skip = pak_has_header(name) ? PAK_FORMAT_HEADER : 0; /* (checked) */
    entries[index].offset = skip;
    entries[index].size = (uint32_t)size - skip;
}

static void scan(const char *dir, const char *rel, int depth, pak_check_t check, uint32_t in_pak);

/* One name found in `dir`: a folder is gone into, a file added. */
static void found(const char *dir, const char *rel, const char *leaf, bool folder, int depth,
                  pak_check_t check, uint32_t in_pak)
{
    char path[640], name[PAK_NAME_SIZE];
    if (leaf[0] == '.')
        return;
    if (snprintf(path, sizeof path, "%s/%s", dir, leaf) >= (int)sizeof path ||
        snprintf(name, sizeof name, "%s%s", rel, leaf) >= (int)sizeof name - 1) {
        pak_warn(leaf, "name too long");
        return;
    }
    for (char *c = name; *c; c++)
        if (*c >= 'A' && *c <= 'Z')
            *c = (char)(*c - 'A' + 'a');
    if (folder) {
        if (depth < LOOSE_DEPTH) {
            strcat(name, "/");
            scan(path, name, depth + 1, check, in_pak);
        }
    } else {
        add_loose(path, name, check, in_pak);
    }
}

static void scan(const char *dir, const char *rel, int depth, pak_check_t check, uint32_t in_pak)
{
#ifdef _WIN32
    char pattern[640];
    WIN32_FIND_DATAA d;
    if (snprintf(pattern, sizeof pattern, "%s/*", dir) >= (int)sizeof pattern)
        return;
    HANDLE h = FindFirstFileA(pattern, &d);
    if (h == INVALID_HANDLE_VALUE)
        return;
    do
        found(dir, rel, d.cFileName, (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0, depth, check, in_pak);
    while (FindNextFileA(h, &d));
    FindClose(h);
#else
    DIR *h = opendir(dir);
    if (!h)
        return;
    struct dirent *d;
    while ((d = readdir(h)) != NULL) {
        /* Not every system says what a name is: a folder is what opens as one. */
        char path[640];
        DIR *sub = NULL;
        if (d->d_name[0] != '.' && snprintf(path, sizeof path, "%s/%s", dir, d->d_name) < (int)sizeof path)
            sub = opendir(path);
        if (sub)
            closedir(sub);
        found(dir, rel, d->d_name, sub != NULL, depth, check, in_pak);
    }
    closedir(h);
#endif
}

static int by_name(const void *a, const void *b)
{
    return strcmp(((const pak_entry *)a)->name, ((const pak_entry *)b)->name);
}

void pak_add_dir(const char *dir, pak_check_t check)
{
    entry_room = entry_count;
    scan(dir, "", 1, check, entry_count);
    qsort(entries, entry_count, sizeof *entries, by_name);
}

bool pak_reject(int index, const char *why)
{
    if (index < 0 || !entries[index].path || !entries[index].in_pak)
        return false;
    pak_entry *e = &entries[index];
    pak_warn(e->name, why);
    loose_close();
    free(e->path);
    e->path = NULL;
    e->offset = e->base_offset;
    e->size = e->base_size;
    return true;
}

void *pak_load_base(const char *name, uint32_t *size)
{
    int index = pak_find(name);
    if (index < 0 || !entries[index].path || !entries[index].in_pak)
        return NULL;
    const pak_entry *e = &entries[index];
    void *buf = malloc((size_t)e->base_size + 1);
    if (!buf || fseek(file, (long)e->base_offset, SEEK_SET) != 0 ||
        (e->base_size && fread(buf, e->base_size, 1, file) != 1)) {
        free(buf);
        return NULL;
    }
    *size = e->base_size;
    return buf;
}

bool pak_has_loose_maps(void)
{
    for (uint32_t i = 0; i < entry_count; i++)
        if (entries[i].path && strncmp(entries[i].name, "maps/", 5) == 0)
            return true;
    return false;
}
