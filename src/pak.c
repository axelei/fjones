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

struct layer {
    char *path;
    uint8_t *mem;
    uint32_t size;
    const char *label;
    struct layer *under;
};

typedef struct {
    uint32_t offset;
    uint32_t size;
    char name[PAK_NAME_SIZE];
    char *path;                      /* a loose file that stands for it; NULL: the one in the PAK */
    uint8_t *mem;                    /* or one got from a host, held in memory (see pak_session_begin) */
    bool hidden;                     /* a mod's new entry, put away for the session */
    const char *label;               /* the mod it is from */
    struct layer *under;             /* texts: the earlier mods' files of the name, which still count */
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
static uint32_t sorted;      /* entries sorted by name; a session's new ones follow */
static pak_entry *saved;     /* as they were before the session, or NULL */
static uint32_t saved_count;

static bool is_loose(const pak_entry *e) { return e->path || e->mem; }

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
    sorted = entry_count;
    return true;

corrupt:
    pak_close();
    return fail("%s is damaged or not a PAK file", path);
}

static void loose_close(void);

static void loose_close(void)
{
    if (loose)
        fclose(loose);
    loose = NULL;
    loose_path = NULL;
}

static void drop_layers(pak_entry *e)
{
    while (e->under) {
        struct layer *l = e->under;
        e->under = l->under;
        free(l->path);
        free(l->mem);
        free(l);
    }
}

bool pak_is_loose(int index)
{
    return index >= 0 && is_loose(&entries[index]);
}

void pak_close(void)
{
    pak_session_end();
    if (file)
        fclose(file);
    loose_close();
    for (uint32_t i = 0; i < entry_count; i++) {
        drop_layers(&entries[i]);
        free(entries[i].path);
        free(entries[i].mem);
    }
    sorted = 0;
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

/* The entry of that name, put away or not. */
static int find_any(const char *name)
{
    uint32_t lo = 0, hi = sorted;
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
    for (uint32_t i = sorted; i < entry_count; i++)
        if (strcmp(name, entries[i].name) == 0)
            return (int)i;
    return -1;
}

static int find_exact(const char *name)
{
    int i = find_any(name);
    return i >= 0 && entries[i].hidden ? -1 : i;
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
    if (e->mem) {
        if (offset > e->size || n > e->size - offset)
            return fail("cannot read %s", e->name);
        memcpy(dst, e->mem + e->offset + offset, n);
        return true;
    }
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
    fprintf(stderr, "mods: %s: not used (%s)\n", name, why);
    if (!warnings++)
        snprintf(warning, sizeof warning, "%s (%s)", name, why);
}

const char *pak_warning(int *count)
{
    *count = warnings;
    return warnings ? warning : NULL;
}

static void warn_in(const char *label, const char *name, const char *why)
{
    char at[96];
    snprintf(at, sizeof at, "%s/%s", label, name);
    pak_warn(at, why);
}

void pak_list(const char *dir, pak_found_t found, void *ctx)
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
        if (d.cFileName[0] != '.')
            found(ctx, d.cFileName, (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0);
    while (FindNextFileA(h, &d));
    FindClose(h);
#else
    DIR *h = opendir(dir);
    if (!h)
        return;
    struct dirent *d;
    while ((d = readdir(h)) != NULL) {
        if (d->d_name[0] == '.')
            continue;
        /* Not every system says what a name is: a folder is what opens as one. */
        char path[640];
        DIR *sub = NULL;
        if (snprintf(path, sizeof path, "%s/%s", dir, d->d_name) < (int)sizeof path)
            sub = opendir(path);
        if (sub)
            closedir(sub);
        found(ctx, d->d_name, sub != NULL);
    }
    closedir(h);
#endif
}

/* Reads from what the PAK itself has for an entry, under any loose file. */
static bool read_original(const pak_entry *e, uint32_t n, void *dst)
{
    return fseek(file, (long)(is_loose(e) ? e->base_offset : e->offset), SEEK_SET) == 0 &&
           (n == 0 || fread(dst, n, 1, file) == 1);
}

static bool is_text(const char *name)
{
    const char *dot = strrchr(name, '.');
    return dot && strcmp(dot, ".ini") == 0;
}

typedef struct {
    pak_check_t check;
    const char *label;
    uint32_t sorted; /* how many entries there were: the sorted ones */
    const char *dir;
    char rel[PAK_NAME_SIZE];
    int depth;
} scan_t;

/* Checks a file of a mod's and, if it is good, puts it over the entry of that
   name or after the last one. It comes as a file on disk (`path`) or in
   memory (`mem`, which is taken over or freed); `data` is its bytes, `name`
   lowercase. `known` is how many entries the search for it goes over. */
static bool put_over(const char *label, const char *name, const char *path, uint8_t *mem, const uint8_t *data,
                     uint32_t size, pak_check_t check, uint32_t known)
{
    uint32_t count = entry_count, in_order = sorted;
    if (!saved) { /* (a folder's own additions are not in order yet) */
        entry_count = known;
        sorted = known;
    }
    int index = find_any(name);
    entry_count = count;
    sorted = in_order;

    uint8_t head[16] = { 0 };
    uint32_t orig = 0;
    if (index >= 0 && entries[index].in_pak) {
        const pak_entry *e = &entries[index];
        orig = is_loose(e) ? e->base_size : e->size;
        if (!read_original(e, orig < sizeof head ? orig : (uint32_t)sizeof head, head))
            orig = 0;
    }
    const char *why = check(name, data, size, index >= 0 && entries[index].in_pak ? head : NULL, orig);
    if (why) {
        if (*why) /* "": not one of the game's kinds of file */
            warn_in(label, name, why);
        free(mem);
        return false;
    }
    char *copy = NULL;
    if (path) {
        copy = malloc(strlen(path) + 1);
        if (!copy)
            return false;
        strcpy(copy, path);
    }
    if (index < 0) {
        if (entry_count == entry_room) {
            uint32_t room = entry_room + 64;
            pak_entry *more = realloc(entries, room * sizeof *entries);
            if (!more) {
                free(copy);
                free(mem);
                return false;
            }
            entries = more;
            entry_room = room;
        }
        index = (int)entry_count++;
        memset(&entries[index], 0, sizeof entries[index]);
        strcpy(entries[index].name, name);
    }
    pak_entry *e = &entries[index];
    const uint32_t skip = pak_has_header(name) ? PAK_FORMAT_HEADER : 0; /* (checked) */
    if (!is_loose(e)) {
        if (!e->hidden) {
            e->base_offset = e->offset;
            e->base_size = e->size;
        }
    } else {
        loose_close(); /* (it may be the one open) */
        struct layer *l = is_text(name) ? malloc(sizeof *l) : NULL;
        if (l) {
            *l = (struct layer){ e->path, e->mem, e->size, e->label, e->under };
            e->under = l;
        } else if (!saved) { /* (in a session, what was there is kept for its end) */
            free(e->path);
            free(e->mem);
        }
    }
    e->path = copy;
    e->mem = mem;
    e->hidden = false;
    e->label = label;
    e->offset = skip;
    e->size = size - skip;
    return true;
}

static void add_loose(const scan_t *scan, const char *path, const char *name)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        warn_in(scan->label, name, "cannot be read");
        return;
    }
    long size = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
    uint8_t *data = size >= 0 && (unsigned long)size <= LOOSE_MAX && fseek(f, 0, SEEK_SET) == 0
                  ? malloc((size_t)size + 1) : NULL;
    bool read = data && (size == 0 || fread(data, (size_t)size, 1, f) == 1);
    fclose(f);
    if (read)
        put_over(scan->label, name, path, NULL, data, (uint32_t)size, scan->check, scan->sorted);
    else
        warn_in(scan->label, name, "cannot be read");
    free(data);
}

/* One name found in a mod's folder: a folder is gone into, a file added. */
static void found_one(void *ctx, const char *leaf, bool folder)
{
    const scan_t *scan = ctx;
    char path[640], name[PAK_NAME_SIZE];
    if (snprintf(path, sizeof path, "%s/%s", scan->dir, leaf) >= (int)sizeof path ||
        snprintf(name, sizeof name, "%s%s", scan->rel, leaf) >= (int)sizeof name - 1) {
        warn_in(scan->label, leaf, "name too long");
        return;
    }
    for (char *c = name; *c; c++)
        if (*c >= 'A' && *c <= 'Z')
            *c = (char)(*c - 'A' + 'a');
    if (!folder) {
        add_loose(scan, path, name);
    } else if (scan->depth < LOOSE_DEPTH) {
        scan_t sub = *scan;
        sub.dir = path;
        sub.depth++;
        snprintf(sub.rel, sizeof sub.rel, "%s/", name);
        pak_list(path, found_one, &sub);
    }
}

static int by_name(const void *a, const void *b)
{
    return strcmp(((const pak_entry *)a)->name, ((const pak_entry *)b)->name);
}

void pak_add_dir(const char *dir, const char *label, pak_check_t check)
{
    entry_room = entry_count;
    scan_t scan = { .check = check, .label = label, .sorted = entry_count, .dir = dir, .depth = 1 };
    pak_list(dir, found_one, &scan);
    qsort(entries, entry_count, sizeof *entries, by_name);
    sorted = entry_count;
}

bool pak_shared(int index)
{
    const char *name = entries[index].name;
    if (strncmp(name, "maps/", 5) == 0 || strcmp(name, "rules.ini") == 0)
        return true;
    return !entries[index].in_pak && (strncmp(name, "textures/", 9) == 0 || strncmp(name, "flats/", 6) == 0 ||
                                      strncmp(name, "sprites/dc", 10) == 0);
}

bool pak_session_begin(void)
{
    if (saved)
        return false;
    saved = malloc((entry_count ? entry_count : 1) * sizeof *saved);
    if (!saved)
        return false;
    memcpy(saved, entries, entry_count * sizeof *saved);
    saved_count = entry_count;
    entry_room = entry_count;
    loose_close();
    for (uint32_t i = 0; i < entry_count; i++) {
        pak_entry *e = &entries[i];
        if (!is_loose(e) || !pak_shared((int)i))
            continue;
        if (e->in_pak) {
            e->offset = e->base_offset;
            e->size = e->base_size;
        } else {
            e->hidden = true;
        }
        e->path = NULL;
        e->mem = NULL;
        e->under = NULL;
    }
    return true;
}

bool pak_session_add(const char *name, void *data, uint32_t size, pak_check_t check)
{
    if (!saved || strlen(name) >= PAK_NAME_SIZE) {
        free(data);
        return false;
    }
    return put_over("host", name, NULL, data, data, size, check, entry_count);
}

bool pak_in_pak(int index)
{
    return index >= 0 && entries[index].in_pak;
}

bool pak_session_active(void)
{
    return saved != NULL;
}

void pak_session_end(void)
{
    if (!saved)
        return;
    loose_close();
    /* What the session brought is freed; what it put away comes back. */
    for (uint32_t i = 0; i < entry_count; i++) {
        pak_entry *e = &entries[i];
        const pak_entry *was = i < saved_count ? &saved[i] : NULL;
        if (!was || e->under != was->under)
            drop_layers(e);
        if (!was || e->path != was->path)
            free(e->path);
        if (!was || e->mem != was->mem)
            free(e->mem);
    }
    memcpy(entries, saved, saved_count * sizeof *saved);
    entry_count = saved_count;
    free(saved);
    saved = NULL;
}

bool pak_reject(int index, const char *why)
{
    /* (a host's maps are not swapped for ours: the two games would not agree) */
    if (index < 0 || saved || !is_loose(&entries[index]) || !entries[index].in_pak)
        return false;
    pak_entry *e = &entries[index];
    warn_in(e->label, e->name, why);
    loose_close();
    drop_layers(e);
    free(e->path);
    free(e->mem);
    e->path = NULL;
    e->mem = NULL;
    e->offset = e->base_offset;
    e->size = e->base_size;
    return true;
}

int pak_layers(int index)
{
    const pak_entry *e = &entries[index];
    int n = e->in_pak + is_loose(e);
    for (const struct layer *l = e->under; l; l = l->under)
        n++;
    return n;
}

void *pak_load_layer(int index, int layer, uint32_t *size, const char **label)
{
    const pak_entry *e = &entries[index];
    const int count = pak_layers(index);
    if (layer < 0 || layer >= count)
        return NULL;
    *label = NULL;
    if (e->in_pak && layer == 0) {
        *size = is_loose(e) ? e->base_size : e->size;
        void *buf = malloc((size_t)*size + 1);
        if (buf && !read_original(e, *size, buf)) {
            free(buf);
            buf = NULL;
        }
        return buf;
    }
    /* The chain goes from the last mod back to the first. */
    const char *path = e->path;
    const uint8_t *mem = e->mem;
    uint32_t n = e->size + (is_loose(e) && pak_has_header(e->name) ? PAK_FORMAT_HEADER : 0);
    *label = e->label;
    const struct layer *l = e->under;
    for (int down = count - 1 - layer; down > 0; down--, l = l->under) {
        path = l->path;
        mem = l->mem;
        n = l->size;
        *label = l->label;
    }
    if (mem) {
        void *buf = malloc((size_t)n + 1);
        if (buf)
            memcpy(buf, mem, n);
        *size = n;
        return buf;
    }
    FILE *f = fopen(path, "rb");
    void *buf = f ? malloc((size_t)n + 1) : NULL;
    if (buf && n && fread(buf, n, 1, f) != 1) {
        free(buf);
        buf = NULL;
    }
    if (f)
        fclose(f);
    *size = n;
    return buf;
}

bool pak_has_loose_maps(void)
{
    for (uint32_t i = 0; i < entry_count; i++)
        if (is_loose(&entries[i]) && strncmp(entries[i].name, "maps/", 5) == 0)
            return true;
    return false;
}
