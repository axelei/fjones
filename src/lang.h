#ifndef FJ_LANG_H
#define FJ_LANG_H

/*
 * Translated text. Each language is a key = value file in DATA.PAK,
 * lang/<code>.ini (data/lang/<code>.ini), with English (en) as the
 * reference: a key missing from another language falls back to English.
 * Values are UTF-8 (Latin-1 characters, which the fonts have).
 *
 * Resources can be translated too: while a language is active, a lookup
 * of NAME finds lang/<code>/NAME first if it exists (data/lang/<code>/...),
 * so images with words in them can have per-language versions.
 */

/* Texts the code uses: id, key, printf placeholders the value must have
   (in order; checked at load time). */
#define TEXT_LIST(X) \
    X(TXT_PRESS_ENTER,        "prompt.press_enter",       "")    \
    X(TXT_LEVEL_START,        "level.start",              "ds")  \
    X(TXT_LEVEL_DONE,         "level.done",               "")    \
    X(TXT_DETAIL_HIGH,        "detail.high",              "")    \
    X(TXT_DETAIL_LOW,         "detail.low",               "")    \
    X(TXT_DETAIL_POTATO,      "detail.potato",            "")    \
    X(TXT_INTER_COMPLETE,     "intermission.complete",    "d")   \
    X(TXT_INTER_STATS,        "intermission.stats",       "dld") \
    X(TXT_INTER_NEXT,         "intermission.next",        "d")   \
    X(TXT_WIN_CLEARED,        "win.cleared",              "d")   \
    X(TXT_WIN_SCORE,          "win.score",                "ld")  \
    X(TXT_PICKUP_MEDKIT,      "pickup.medkit",            "")    \
    X(TXT_PICKUP_CLIP,        "pickup.clip",              "")    \
    X(TXT_PICKUP_SHELLS,      "pickup.shells",            "")    \
    X(TXT_PICKUP_SHOTGUN,     "pickup.shotgun",           "")    \
    X(TXT_PICKUP_REDCARD,     "pickup.redcard",           "")    \
    X(TXT_PICKUP_YELLOWCARD,  "pickup.yellowcard",        "")    \
    X(TXT_DOOR_NEED_RED,      "door.need_red",            "")    \
    X(TXT_DOOR_NEED_YELLOW,   "door.need_yellow",         "")    \
    X(TXT_DEATH,              "death.restart",            "")

typedef enum {
    TXT_NONE = -1,
#define TEXT_ENUM(id, key, args) id,
    TEXT_LIST(TEXT_ENUM)
#undef TEXT_ENUM
    NUM_TEXTS
} text_id;

/* Picks the language: `requested` (e.g. from -lang; "es", "es_ES" and
   "es-ES" all work) if given, else the system's, else English. A language
   without a file falls back to English. Loads its texts and points
   resource lookups at its folder. Returns NULL or an error message. */
const char *lang_init(const char *requested);
void lang_shutdown(void);

/* The active language's code, e.g. "en". */
const char *lang_code(void);

/* The text for an id (never NULL). */
const char *T(text_id id);
/* The text for any key (e.g. "level.01.name"), or NULL if no language
   has it. */
const char *lang_get(const char *key);

#endif
