/*
 * Language files: lines of `key = value`; blank lines and lines starting
 * with '#' or ';' are ignored. In values, \n is a line break and \\ a
 * backslash. tools/mkpak.py checks the files when packing.
 */

#include "lang.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#include "pak.h"
#include "platform.h"

typedef struct {
    char *data;   /* the file, rewritten in place into NUL-terminated strings */
    int count;
    char **keys, **values;
} langfile_t;

static const char *const text_keys[NUM_TEXTS] = {
#define TEXT_KEY(id, key, args) key,
    TEXT_LIST(TEXT_KEY)
#undef TEXT_KEY
};
static const char *const text_args[NUM_TEXTS] = {
#define TEXT_ARGS(id, key, args) args,
    TEXT_LIST(TEXT_ARGS)
#undef TEXT_ARGS
};

static langfile_t english, chosen;
static const char *texts[NUM_TEXTS];
static char code[8] = "en";
static char error_buf[96];

static void free_file(langfile_t *f)
{
    free(f->data);
    free(f->keys);
    free(f->values);
    memset(f, 0, sizeof *f);
}

static char *trim(char *s, char *end)
{
    while (s < end && isspace((unsigned char)*s))
        s++;
    while (end > s && isspace((unsigned char)end[-1]))
        end--;
    *end = '\0';
    return s;
}

/* Loads lang/<lang>.ini. Returns false if the language has no file. */
static bool load_file(langfile_t *f, const char *lang)
{
    char name[32];
    uint32_t size;
    memset(f, 0, sizeof *f);
    strcpy(name, "lang/");
    strcat(name, lang);
    strcat(name, ".ini");
    char *raw = pak_load(name, &size);
    if (!raw)
        return false;
    f->data = malloc(size + 1);
    memcpy(f->data, raw, size);
    f->data[size] = '\0';
    free(raw);

    int lines = 1;
    for (uint32_t i = 0; i < size; i++)
        lines += f->data[i] == '\n';
    f->keys = malloc(sizeof *f->keys * lines);
    f->values = malloc(sizeof *f->values * lines);

    char *p = f->data;
    while (*p) {
        char *eol = strchr(p, '\n');
        char *next = eol ? eol + 1 : p + strlen(p);
        char *end = eol ? eol : next;
        char *line = trim(p, end);
        char *eq = strchr(line, '=');
        if (*line && *line != '#' && *line != ';' && eq) {
            char *key = trim(line, eq);
            char *value = trim(eq + 1, eq + 1 + strlen(eq + 1));
            /* Unescape in place. */
            char *w = value;
            for (char *r = value; *r; r++) {
                if (*r == '\\' && r[1] == 'n') {
                    *w++ = '\n';
                    r++;
                } else if (*r == '\\' && r[1] == '\\') {
                    *w++ = '\\';
                    r++;
                } else {
                    *w++ = *r;
                }
            }
            *w = '\0';
            f->keys[f->count] = key;
            f->values[f->count] = value;
            f->count++;
        }
        p = next;
    }
    return true;
}

static const char *find(const langfile_t *f, const char *key)
{
    for (int i = 0; i < f->count; i++)
        if (strcmp(f->keys[i], key) == 0)
            return f->values[i];
    return NULL;
}

/* Writes the printf conversions of s (length modifier and letter, e.g.
   "dld" for "%02d ... %ld") to out. */
static void conversions(const char *s, char *out, size_t size)
{
    size_t n = 0;
    for (; *s; s++) {
        if (*s != '%')
            continue;
        s++;
        if (*s == '%')
            continue;
        while (*s && strchr("-+ #0123456789.", *s))
            s++;
        while (*s && strchr("hlLzjt", *s) && n + 1 < size)
            out[n++] = *s++;
        if (!*s)
            break;
        if (n + 1 < size)
            out[n++] = *s;
    }
    out[n] = '\0';
}

static bool valid(const char *value, text_id id)
{
    char args[16];
    if (!value)
        return false;
    conversions(value, args, sizeof args);
    return strcmp(args, text_args[id]) == 0;
}

static void normalize(const char *in, char out[8])
{
    int n = 0;
    while (in[n] && n < 7 && isalpha((unsigned char)in[n])) {
        out[n] = (char)tolower((unsigned char)in[n]);
        n++;
    }
    out[n] = '\0';
}

const char *lang_init(const char *requested)
{
    lang_shutdown();
    if (!load_file(&english, "en"))
        return "lang/en.ini is missing from DATA.PAK";

    char want[8] = "";
    if (requested && *requested)
        normalize(requested, want);
    else if (plat_language())
        normalize(plat_language(), want);
    strcpy(code, "en");
    if (*want && strcmp(want, "en") != 0 && load_file(&chosen, want))
        strcpy(code, want);

    for (int i = 0; i < NUM_TEXTS; i++) {
        const char *v = find(&chosen, text_keys[i]);
        if (!valid(v, (text_id)i))
            v = find(&english, text_keys[i]);
        if (!valid(v, (text_id)i)) {
            strcpy(error_buf, "lang/en.ini: missing or bad text ");
            strncat(error_buf, text_keys[i], sizeof error_buf - strlen(error_buf) - 1);
            lang_shutdown();
            return error_buf;
        }
        texts[i] = v;
    }

    char prefix[16];
    strcpy(prefix, "lang/");
    strcat(prefix, code);
    strcat(prefix, "/");
    pak_set_prefix(strcmp(code, "en") != 0 ? prefix : NULL);
    return NULL;
}

void lang_shutdown(void)
{
    free_file(&english);
    free_file(&chosen);
    pak_set_prefix(NULL);
}

const char *lang_code(void)
{
    return code;
}

const char *T(text_id id)
{
    return id >= 0 && id < NUM_TEXTS && texts[id] ? texts[id] : "?";
}

const char *lang_get(const char *key)
{
    const char *v = find(&chosen, key);
    return v ? v : find(&english, key);
}
