#include "pak.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PAK_MAGIC       "FJPK"
#define PAK_VERSION     1
#define PAK_HEADER_SIZE 16
#define PAK_ENTRY_SIZE  64
#define PAK_NAME_SIZE   56

typedef struct {
    uint32_t offset;
    uint32_t size;
    char name[PAK_NAME_SIZE];
} pak_entry;

static FILE *file;
static pak_entry *entries;
static uint32_t entry_count;
static char error[128];

static uint32_t read_u32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static bool fail(const char *fmt, const char *arg)
{
    snprintf(error, sizeof error, fmt, arg);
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
        if (fread(raw, sizeof raw, 1, file) != 1)
            goto corrupt;
        e->offset = read_u32(raw);
        e->size = read_u32(raw + 4);
        memcpy(e->name, raw + 8, PAK_NAME_SIZE);
        if (e->name[PAK_NAME_SIZE - 1] != '\0' ||
            e->offset > (uint32_t)file_size || e->size > (uint32_t)file_size - e->offset)
            goto corrupt;
        /* pak_find relies on the packer's sort order. */
        if (i > 0 && strcmp(entries[i - 1].name, e->name) >= 0)
            goto corrupt;
    }
    return true;

corrupt:
    pak_close();
    return fail("%s is damaged or not a PAK file", path);
}

void pak_close(void)
{
    if (file)
        fclose(file);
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
    const pak_entry *e = &entries[index];
    if (fseek(file, (long)e->offset, SEEK_SET) != 0 ||
        (e->size > 0 && fread(dst, e->size, 1, file) != 1))
        return fail("cannot read %s", e->name);
    return true;
}

bool pak_read_part(int index, uint32_t offset, uint32_t n, void *dst)
{
    const pak_entry *e = &entries[index];
    if (offset > e->size || n > e->size - offset || fseek(file, (long)(e->offset + offset), SEEK_SET) != 0 ||
        (n > 0 && fread(dst, n, 1, file) != 1))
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
