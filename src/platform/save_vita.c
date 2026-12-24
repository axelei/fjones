/*
 * The PS Vita's own save data (Saved Data Management in the system's settings).
 *
 * The game keeps working on plain files in plat_save_dir(): they stay the
 * working copy, and this mirrors them into the system's save data, one entry
 * (slot) for the settings and high scores and one for each saved game, whose
 * title is the save's name. At the start the system's copies are brought back
 * (so a save copied in from another Vita, or restored, is found). Nothing
 * here is needed to play: if the system's save data can't be used for any
 * reason, the plain files carry on as they were.
 *
 * It can't be tried without a Vita, so it guards itself: before each use of the
 * system a marker file is made and removed after, and if the game finds the
 * marker at the next start (the system call crashed or hung) it writes
 * NOSYSSAVE and never tries again. Delete NOSYSSAVE to try again.
 */

#include "platform.h"

#ifdef __vita__

#include <psp2/apputil.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MOUNT      "savedata0:"
#define TITLE      "Frankie Jones 3D"
#define SLOT_SETTINGS 0 /* the settings, the high scores and the achievements */
#define SLOT_SAVE0    1 /* then one for each saved game */
#define NUM_SAVES     6
#define MAX_FILE   (1 << 22)

static bool enabled, started;
static SceAppUtilSaveDataMountPoint mount_point;

static const char *const known[] = { "FJONES.CFG", "FJSCORES.DAT", "FJSAVE0.SAV", "FJSAVE1.SAV",
                                     "FJSAVE2.SAV", "FJSAVE3.SAV", "FJSAVE4.SAV", "FJSAVE5.SAV",
                                     "FJACH.DAT" };

static void local_path(char *buf, size_t size, const char *name)
{
    snprintf(buf, size, "%s%s", plat_save_dir(), name);
}

static bool exists(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (f)
        fclose(f);
    return f != NULL;
}

static int slot_of(const char *name)
{
    if (strncmp(name, "FJSAVE", 6) == 0 && name[6] >= '0' && name[6] < '0' + NUM_SAVES)
        return SLOT_SAVE0 + (name[6] - '0');
    return SLOT_SETTINGS;
}

/* Reads a whole file; NULL if it can't be read. */
static unsigned char *slurp(const char *path, size_t *size)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return NULL;
    unsigned char *buf = NULL;
    if (fseek(f, 0, SEEK_END) == 0) {
        long n = ftell(f);
        if (n > 0 && n < MAX_FILE && fseek(f, 0, SEEK_SET) == 0 && (buf = malloc((size_t)n))) {
            if (fread(buf, 1, (size_t)n, f) == (size_t)n) {
                *size = (size_t)n;
            } else {
                free(buf);
                buf = NULL;
            }
        }
    }
    fclose(f);
    return buf;
}

/* UTF-8 to the UTF-16 the system's strings are (the basic plane only). */
static void to_utf16(SceWChar16 *dst, size_t max, const char *src)
{
    size_t n = 0;
    const unsigned char *s = (const unsigned char *)src;
    while (*s && n + 1 < max) {
        unsigned c = *s++;
        if (c >= 0xC0 && c < 0xE0 && (s[0] & 0xC0) == 0x80) {
            c = (c & 0x1F) << 6 | (s[0] & 0x3F);
            s += 1;
        } else if (c >= 0xE0 && c < 0xF0 && (s[0] & 0xC0) == 0x80 && (s[1] & 0xC0) == 0x80) {
            c = (c & 0x0F) << 12 | (s[0] & 0x3F) << 6 | (s[1] & 0x3F);
            s += 2;
        } else if (c >= 0x80) {
            c = '?';
        }
        dst[n++] = (SceWChar16)c;
    }
    dst[n] = 0;
}

static void marker(const char *name, bool make)
{
    char path[512];
    local_path(path, sizeof path, name);
    if (make) {
        FILE *f = fopen(path, "wb");
        if (f)
            fclose(f);
    } else {
        remove(path);
    }
}

/* Brings the system's copies of the files here, newest word being theirs. */
void plat_save_sync(void)
{
    if (started)
        return;
    started = true;
    char path[512];
    local_path(path, sizeof path, "NOSYSSAVE");
    if (exists(path))
        return;
    local_path(path, sizeof path, "SYSSAVE.TRY");
    if (exists(path)) { /* it didn't come back from the system's calls last time */
        marker("NOSYSSAVE", true);
        marker("SYSSAVE.TRY", false);
        return;
    }
    marker("SYSSAVE.TRY", true);
    SceAppUtilInitParam init;
    SceAppUtilBootParam boot;
    memset(&init, 0, sizeof init);
    memset(&boot, 0, sizeof boot);
    sceAppUtilInit(&init, &boot); /* an error if SDL did it already: harmless */
    memset(&mount_point, 0, sizeof mount_point);
    strcpy((char *)mount_point.data, MOUNT);
    enabled = true;
    for (size_t i = 0; i < sizeof known / sizeof known[0]; i++) {
        char from[96];
        snprintf(from, sizeof from, MOUNT "/%s", known[i]);
        size_t size;
        unsigned char *data = slurp(from, &size);
        if (!data)
            continue;
        local_path(path, sizeof path, known[i]);
        FILE *f = fopen(path, "wb");
        if (f) {
            fwrite(data, 1, size, f);
            fclose(f);
        }
        free(data);
    }
    marker("SYSSAVE.TRY", false);
}

void plat_save_committed(const char *path, const char *description)
{
    if (!started)
        plat_save_sync();
    if (!enabled)
        return;
    const char *name = strrchr(path, '/');
    name = name ? name + 1 : path;
    bool wanted = false;
    for (size_t i = 0; i < sizeof known / sizeof known[0]; i++)
        wanted |= strcmp(name, known[i]) == 0;
    if (!wanted)
        return;
    size_t size;
    unsigned char *data = slurp(path, &size);
    if (!data)
        return;

    int slot = slot_of(name);
    static SceAppUtilSaveDataSlotParam param; /* big: not on the stack */
    memset(&param, 0, sizeof param);
    if (slot == SLOT_SETTINGS) {
        to_utf16(param.title, sizeof param.title / sizeof param.title[0], TITLE);
        to_utf16(param.subTitle, sizeof param.subTitle / sizeof param.subTitle[0],
                 "Settings and high scores");
    } else {
        to_utf16(param.title, sizeof param.title / sizeof param.title[0], TITLE);
        to_utf16(param.subTitle, sizeof param.subTitle / sizeof param.subTitle[0],
                 description && description[0] ? description : "Saved game");
        to_utf16(param.detail, sizeof param.detail / sizeof param.detail[0], "Saved game");
    }

    marker("SYSSAVE.TRY", true);
    sceAppUtilSaveDataSlotCreate((unsigned)slot, &param, &mount_point); /* exists already: fine */
    SceAppUtilSaveDataFileSlot fslot;
    memset(&fslot, 0, sizeof fslot);
    fslot.id = (unsigned)slot;
    fslot.slotParam = &param;
    SceAppUtilSaveDataFile file;
    memset(&file, 0, sizeof file);
    file.filePath = name;
    file.buf = data;
    file.bufSize = (SceSize)size;
    file.mode = SCE_APPUTIL_SAVEDATA_DATA_SAVE_MODE_FILE;
    SceSize required = 0;
    int err = sceAppUtilSaveDataDataSave(&fslot, &file, 1, &mount_point, &required);
    marker("SYSSAVE.TRY", false);
    free(data);
    if (err < 0)
        enabled = false; /* no more tries this time: the plain files are enough */
}

#endif /* __vita__ */
