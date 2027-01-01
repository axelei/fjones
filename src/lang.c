/*
 * Language files: lines of `key = value`; blank lines and lines starting
 * with '#' or ';' are ignored. In values, \n is a line break and \\ a
 * backslash. tools/mkpak.py checks the files when packing.
 */

#include "lang.h"

#include <ctype.h>
#include <stdio.h>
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

/* Every language loaded so far: files[0] is English. They are kept, so
   that texts handed out before a switch stay valid. */
#define MAX_LANGS 16
static langfile_t files[MAX_LANGS];
static char file_codes[MAX_LANGS][8];
static int numfiles;
static const langfile_t *active; /* the chosen language's, if not English */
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
    uint32_t size = 0;
    memset(f, 0, sizeof *f);
    if (snprintf(name, sizeof name, "lang/%s.ini", lang) >= (int)sizeof name)
        return false;
    /* Ours, then each mod's: theirs need only have the lines they change. */
    int index = pak_find(name);
    if (index < 0)
        return false;
    for (int layer = 0; layer < pak_layers(index); layer++) {
        uint32_t n;
        const char *mod;
        char *raw = pak_load_layer(index, layer, &n, &mod);
        char *more = raw ? realloc(f->data, (size_t)size + n + 2) : NULL;
        if (more) {
            f->data = more;
            memcpy(f->data + size, raw, n);
            size += n;
            f->data[size++] = '\n';
        }
        free(raw);
    }
    if (!f->data)
        return false;
    f->data[size] = '\0';

    int lines = 1;
    for (uint32_t i = 0; i < size; i++)
        lines += f->data[i] == '\n';
    f->keys = malloc(sizeof *f->keys * lines);
    f->values = malloc(sizeof *f->values * lines);
    if (!f->keys || !f->values) {
        free(f->data);
        free(f->keys);
        free(f->values);
        memset(f, 0, sizeof *f);
        return false;
    }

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
    for (int i = f->count - 1; i >= 0; i--) /* (the last one counts) */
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

/* The loaded file of a language, loading it if needed; NULL if it has
   none. */
static langfile_t *get_file(const char *lang)
{
    for (int i = 0; i < numfiles; i++)
        if (strcmp(file_codes[i], lang) == 0)
            return &files[i];
    if (numfiles == MAX_LANGS || !load_file(&files[numfiles], lang))
        return NULL;
    strcpy(file_codes[numfiles], lang);
    return &files[numfiles++];
}

const char *lang_init(const char *requested)
{
    const langfile_t *english = get_file("en"), *chosen = NULL;
    if (!english)
        return "lang/en.ini is missing from DATA.PAK";

    /* -lang or the saved choice, else the system's languages in order of
       preference ("ca,es"): the first with a translation wins. */
    const char *list = requested && *requested ? requested : plat_language();
    strcpy(code, "en");
    while (list && *list) {
        char want[8] = "";
        normalize(list, want);
        while (*list && *list != ',')
            list++;
        if (*list == ',')
            list++;
        if (!*want)
            continue;
        if (strcmp(want, "en") == 0)
            break;
        if ((chosen = get_file(want)) != NULL) {
            strcpy(code, want);
            break;
        }
    }

    for (int i = 0; i < NUM_TEXTS; i++) {
        const char *v = chosen ? find(chosen, text_keys[i]) : NULL;
        if (!valid(v, (text_id)i))
            v = find(english, text_keys[i]);
        if (!valid(v, (text_id)i)) {
            strcpy(error_buf, "lang/en.ini: missing or bad text ");
            strncat(error_buf, text_keys[i], sizeof error_buf - strlen(error_buf) - 1);
            lang_shutdown();
            return error_buf;
        }
        texts[i] = v;
    }
    /* Only English (the fallback, loaded first) and the chosen language stay
       in memory: the language menu would otherwise leave them all there. */
    int keep = 0;
    for (int i = 0; i < numfiles; i++) {
        if (i > 0 && &files[i] != chosen) {
            free_file(&files[i]);
            continue;
        }
        if (keep != i) {
            files[keep] = files[i];
            memcpy(file_codes[keep], file_codes[i], sizeof file_codes[0]);
        }
        keep++;
    }
    numfiles = keep;
    active = chosen ? &files[numfiles - 1] : NULL;

    char prefix[16];
    strcpy(prefix, "lang/");
    strcat(prefix, code);
    strcat(prefix, "/");
    pak_set_prefix(strcmp(code, "en") != 0 ? prefix : NULL);
    return NULL;
}

void lang_shutdown(void)
{
    for (int i = 0; i < numfiles; i++)
        free_file(&files[i]);
    numfiles = 0;
    active = NULL;
    pak_set_prefix(NULL);
}

/* lang/<code>.ini entries, in the pak's (name) order: English comes before
   the others only by luck, so it is counted apart. */
static bool lang_entry(int index, char out[8])
{
    const char *n = pak_name(index);
    if (strncmp(n, "lang/", 5) != 0)
        return false;
    const char *dot = strchr(n + 5, '.');
    if (!dot || strcmp(dot, ".ini") != 0 || strchr(n + 5, '/') || dot - (n + 5) >= 8 ||
        dot == n + 5)
        return false;
    memcpy(out, n + 5, (size_t)(dot - (n + 5)));
    out[dot - (n + 5)] = '\0';
    return true;
}

int lang_count(void)
{
    int n = 1;
    char c[8];
    for (int i = 0; i < pak_count(); i++)
        if (lang_entry(i, c) && strcmp(c, "en") != 0)
            n++;
    return n;
}

const char *lang_code_at(int index)
{
    static char c[8];
    if (index <= 0)
        return "en";
    for (int i = 0; i < pak_count(); i++)
        if (lang_entry(i, c) && strcmp(c, "en") != 0 && --index == 0)
            return c;
    return "en";
}

const char *lang_code(void)
{
    return code;
}

const char *T(text_id id)
{
    return id >= 0 && id < NUM_TEXTS && texts[id] ? texts[id] : "?";
}

text_id lang_find_text(const char *s)
{
    for (int i = 0; i < NUM_TEXTS; i++)
        if (texts[i] == s)
            return (text_id)i;
    return TXT_NONE;
}

const char *lang_get(const char *key)
{
    const char *v = active ? find(active, key) : NULL;
    return v ? v : numfiles ? find(&files[0], key) : NULL;
}
