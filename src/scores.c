/*
 * The high scores (see scores.h). The file is text, a line for each level
 * finished: level score kills treasure secrets seconds.
 */

#include "scores.h"

#include <stdio.h>

#include "game.h"
#include "platform.h"

static record_t records[NUM_LEVELS];
static bool loaded;

static void file_path(char *buf, size_t size)
{
    snprintf(buf, size, "%sFJSCORES.DAT", plat_save_dir());
}

static void load(void)
{
    if (loaded)
        return;
    loaded = true;
    char path[512], line[96];
    file_path(path, sizeof path);
    FILE *f = fopen(path, "r");
    if (!f)
        return;
    while (fgets(line, sizeof line, f)) {
        int n;
        record_t r = { .done = true };
        if (sscanf(line, "%d %ld %d %d %d %d", &n, &r.score, &r.kills, &r.treasure, &r.secrets,
                   &r.seconds) == 6 &&
            n >= 1 && n <= NUM_LEVELS)
            records[n - 1] = r;
    }
    fclose(f);
}

static void store(void)
{
    char path[512];
    file_path(path, sizeof path);
    FILE *f = fopen(path, "w");
    if (!f)
        return;
    for (int i = 0; i < NUM_LEVELS; i++) {
        const record_t *r = &records[i];
        if (r->done)
            fprintf(f, "%d %ld %d %d %d %d\n", i + 1, r->score, r->kills, r->treasure,
                    r->secrets, r->seconds);
    }
    fclose(f);
}

const record_t *scores_get(int n)
{
    static const record_t none;
    load();
    return n >= 1 && n <= NUM_LEVELS ? &records[n - 1] : &none;
}

bool scores_submit(int n, const record_t *run)
{
    if (n < 1 || n > NUM_LEVELS)
        return false;
    load();
    record_t *r = &records[n - 1];
    if (!r->done) {
        *r = *run;
        r->done = true;
        store();
        return false;
    }
    bool beaten = false;
    if (run->score > r->score) {
        r->score = run->score;
        beaten = true;
    }
    if (run->kills > r->kills) {
        r->kills = run->kills;
        beaten = true;
    }
    if (run->treasure > r->treasure) {
        r->treasure = run->treasure;
        beaten = true;
    }
    if (run->secrets > r->secrets) {
        r->secrets = run->secrets;
        beaten = true;
    }
    if (run->seconds < r->seconds) {
        r->seconds = run->seconds;
        beaten = true;
    }
    if (beaten)
        store();
    return beaten;
}
