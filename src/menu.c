#include "mods.h"
#include "achievements.h"
#include "game.h"
#include "bots.h"
#include "scores.h"
#include "menu.h"
#include "net_proto.h"
#include "net_browse.h"
#include "net_upnp.h"
#include "net_server.h"
#include "textpad.h"
#if FJ_SERIAL_LINK
#include "net_serial.h"
#endif
#include "padicons.h"
#include "music.h"
#include "sound.h"
#include "split.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "font.h"
#include "gfx.h"
#include "image.h"
#include "input.h"
#include "lang.h"
#include "pak.h"
#include "platform.h"
#include "marks.h"
#include "play.h"
#include "render.h"

#define ITEM_STEP   18 /* main and options menus: rows apart */
#define SLOT_STEP   20 /* load and save screens */
#define REPEAT_WAIT 12 /* tics a key is held before it repeats */
#define REPEAT_RATE 3
#define BLINK       8  /* text cursor blink, tics */

/* Game palette only (see tools/gen_placeholder_art.py). */
enum { COL_PANEL = 13 * 16 + 2 };

typedef enum {
    M_CLOSED, M_MAIN, M_LOAD, M_SAVE, M_EDIT, M_OPTIONS, M_SOUND, M_VIDEO, M_CONTROLS, M_CONFIRM_NEW,
    M_SKILL, M_CONFIRM_QUIT, M_CONFIRM_RES, M_TEXT, M_CONFIRM_QSAVE, M_CONFIRM_QLOAD, M_CONFIRM_LOAD, M_CONFIRM_OVER, M_SCORES,
    M_GAME, M_KEYS, M_PAD, M_LEVELS, M_MULTI, M_HOST, M_NETEDIT, M_BROWSE, M_KICK, M_MODS
#if FJ_SPLITSCREEN
    , M_JOIN, M_PADLOST
#endif
} menu_state;

typedef enum {
    ITEM_RESUME, ITEM_NEW, ITEM_MULTI, ITEM_LOAD, ITEM_SAVE, ITEM_OPTIONS, ITEM_HELP, ITEM_STORY, ITEM_SCORES, ITEM_QUIT, ITEM_KICK
} item_id;

typedef enum {
    OPT_DETAIL, OPT_RUN, OPT_FPS, OPT_FULLSCREEN, OPT_SOUND_SETUP,
    OPT_MUSIC, OPT_MUSIC_VOLUME, OPT_SOUND, OPT_SOUND_VOLUME, OPT_SOUND_CHANNELS, OPT_SOUND_RATE,
    OPT_SOUND_STEREO, OPT_VIDEO_SETUP, OPT_RESOLUTION, OPT_TV_MODE, OPT_HUD_SCALE, OPT_LANGUAGE, OPT_MODS,
    OPT_CONTROLS_SETUP, OPT_MOUSE, OPT_MOUSE_LOOK, OPT_SENSITIVITY, OPT_MOUSE_INVERT, OPT_CROSSHAIR,
    OPT_FRANKIE, OPT_GAME_SETUP, OPT_KEYS, OPT_GAMEPAD, OPT_PAD_SENSITIVITY, OPT_AUTO_AIM,
    OPT_AUTO_SWITCH, OPT_CROSSHAIR_COLOR, OPT_BLOOD, OPT_MAP_HINTS, OPT_GAMMA, OPT_FOV, OPT_VSYNC, OPT_FPS_CAP,
    OPT_VOICE_VOLUME, OPT_SUBTITLES,
    OPT_MARKS, OPT_RUMBLE, OPT_MOTION_AIM, OPT_KBD_MOUSE, OPT_TOUCH, OPT_PAD_LIGHT, OPT_PAD_SETUP, OPT_PAD_LOOK, OPT_PAD_INVERT, OPT_PAD_STICKS,
    OPT_PAD_DEADZONE, OPT_FLOORS, OPT_WALLS, OPT_RENDERER, OPT_GPU_API, OPT_TEXTURES, OPT_MIPMAPS, OPT_EFFECTS, OPT_ANTIALIAS,
    OPT_MOTION, OPT_3D,
    OPT_NET_NAME, OPT_NET_COLOR, OPT_NET_LINK, OPT_NET_FIND, OPT_NET_ADDRESS, OPT_NET_PASSWORD, OPT_NET_JOIN, OPT_NET_HOST, OPT_NET_MODE, OPT_NET_PLAYERS, OPT_NET_SKILL,
    OPT_NET_RESPAWN, OPT_NET_DELAY, OPT_NET_TIME, OPT_NET_FRAGS, OPT_NET_MAP, OPT_NET_FF, OPT_NET_BOTS, OPT_NET_BOT_SKILL, OPT_NET_BOT_CHATTER, OPT_NET_UPNP, OPT_NET_START,
    OPT_SPLIT, OPT_SPLIT_VIEWS,
    NUM_OPTIONS
} option_id;

#define OPTION_ROWS 8 /* of a long page, shown at once */
#define KEY_ROWS    12

#define MOD_ROWS 6 /* of the list of mods, shown at once */

static menu_state state;
static int mod_sel;
static item_id items[ITEM_KICK + 1]; /* (every item at once) */
static int numitems, item;
static option_id options[NUM_OPTIONS];
static int numoptions, option;

static int skill_sel = SKILL_NORMAL; /* difficulty picked for a new game */
static int slot;
static int quick_slot = -1; /* F6 and F9: the slot last saved or loaded, if any */
static bool slot_used[SAVE_SLOTS];
static char slot_desc[SAVE_SLOTS][SAVE_DESC_LEN];
static int slot_level[SAVE_SLOTS];
static char edit[SAVE_DESC_LEN];
static textpad_t savepad; /* the same name, typed with a gamepad */
static void draw_osk_hint(int y);
static bool osk_on;                 /* the system's on-screen keyboard is typing a name */
static char osk_text[64], osk_was[64]; /* as it stands, and what was there before */

static char *story, *help, *help_shown;
static const char *page_text;
static text_id page_title;
static int page_scroll, page_max;

static unsigned tics;
static int confirm_from, confirm_tics; /* resolution to go back to, time left */
static bool confirm_tv;                /* ... or a TV mode */
#define CONFIRM_TICS (10 * 35)
/* Quitting is asked with a taunt, as in Doom: quit.01 .. in the language
   files. */
#define QUIT_MESSAGES 16
static int quit_message;
static int held[KEY_COUNT];
static const bool *pressed_keys, *down_keys;

static image skull;
static image monitor; /* behind the high scores and the mods */
static int score_sel, score_top; /* the level picked there, the first shown */
static int score_skill;          /* whose table is up */
static int level_sel, level_top; /* the level cheat's list */
static bool level_wait;          /* until the buttons that opened it are let go */
#define LEVEL_ROWS 10
static int key_sel, key_top;     /* the action picked in the key bindings */
static bool key_waiting;         /* for what to bind to it */
#define SCORE_ROWS 9
/* For the palette showing: darker versions of each color, and the
   skull's colors. */
static gfx_color mapped_palette[256];
static bool mapped;
static uint8_t dim[256], skull_map[256];
static uint8_t col_light, col_dark;
static uint8_t col_bar; /* behind the picked row of the high scores */

/* --- text files -------------------------------------------------------------------- */

static char *load_text(const char *name)
{
    uint32_t size;
    uint8_t *data = pak_load(name, &size);
    if (!data)
        return NULL;
    char *text = malloc(size + 1);
    if (text) {
        size_t n = 0;
        for (uint32_t i = 0; i < size; i++)
            if (data[i] != '\r')
                text[n++] = (char)data[i];
        text[n] = '\0';
    }
    free(data);
    return text;
}

const char *menu_init(void)
{
    const char *err = image_load("gfx/skull.img", &skull);
    if (err)
        return err;
    if (!(story = load_text("text/story.txt")) || !(help = load_text("text/help.txt")))
        return pak_error();
    return NULL;
}

void menu_reload_texts(void)
{
    char *s = load_text("text/story.txt"), *h = load_text("text/help.txt");
    if (s && h) {
        free(story);
        free(help);
        story = s;
        help = h;
    } else {
        free(s);
        free(h);
    }
}

void menu_shutdown(void)
{
    image_free(&skull);
    image_free(&monitor);
    free(story);
    free(help);
    free(help_shown);
    story = help = help_shown = NULL;
}

/* --- state ------------------------------------------------------------------------ */

bool menu_active(void)
{
    return state != M_CLOSED;
}

bool menu_fullscreen(void)
{
    return state == M_TEXT || state == M_SCORES || state == M_KEYS || state == M_MODS;
}

bool menu_capturing(void)
{
    return state == M_KEYS && key_waiting;
}

const gfx_color *menu_palette(const gfx_color *game)
{
    return (state == M_SCORES || state == M_MODS) && monitor.pixels ? monitor.palette : game;
}

void menu_open(void)
{
    sound_start(NULL, SFX_MENU_OPEN);
    numitems = 0;
    if (game_in_level())
        items[numitems++] = ITEM_RESUME;
    items[numitems++] = ITEM_NEW;
    if (!game_in_level() || !game_networked()) /* (where none can be hosted: a game with bots) */
        items[numitems++] = ITEM_MULTI;
    else if (game_net_hosting() && sv_num_guests() > 0)
        items[numitems++] = ITEM_KICK; /* (a host, with someone to put out) */
    if (!game_has_others()) /* (a saved game would pull the level away from the other players) */
        items[numitems++] = ITEM_LOAD;
    items[numitems++] = ITEM_SAVE;
    items[numitems++] = ITEM_OPTIONS;
    items[numitems++] = ITEM_HELP;
    items[numitems++] = ITEM_STORY;
    items[numitems++] = ITEM_SCORES;
    if (FJ_CAN_QUIT)
        items[numitems++] = ITEM_QUIT;
    item = 0;
    state = M_MAIN;
    memset(held, 0, sizeof held);
}

/* The monitor's picture is only in memory while the high scores are up
   (the DOS build has little to spare in the bigger levels). */
static void open_scores(void)
{
    if (image_load("gfx/scores.img", &monitor))
        return;
    score_sel = score_top = 0;
    score_skill = p_skill; /* the difficulty last played */
    state = M_SCORES;
}

static void close_scores(void)
{
    image_free(&monitor);
    state = M_MAIN;
}

/* The mods are listed on the same monitor (without its picture, a plain page). */
static void open_mods(void)
{
    image_load("gfx/scores.img", &monitor);
    mod_sel = 0;
    state = M_MODS;
}

static void close_mods(void)
{
    image_free(&monitor);
    state = M_OPTIONS;
}

void menu_open_level_select(void)
{
    sound_start(NULL, SFX_MENU_OPEN);
    level_sel = game_level_number() - 1;
    if (level_sel < 0)
        level_sel = 0;
    level_top = level_sel - LEVEL_ROWS / 2;
    if (level_top > num_levels - LEVEL_ROWS)
        level_top = num_levels - LEVEL_ROWS;
    if (level_top < 0)
        level_top = 0;
    level_wait = true;
    state = M_LEVELS;
    memset(held, 0, sizeof held);
}

void menu_close(void)
{
    if (osk_on) {
        plat_osk_close();
        osk_on = false;
    }
    if (state == M_SCORES)
        close_scores();
    if (state == M_MODS)
        close_mods();
    if (state == M_BROWSE)
        browse_stop();
    key_waiting = false;
    state = M_CLOSED;
}

static void read_slots(void)
{
    for (int i = 0; i < SAVE_SLOTS; i++) {
        char path[512];
        game_save_path(i, path, sizeof path);
        slot_used[i] = p_save_info(path, slot_desc[i], &slot_level[i]);
    }
}

/* F6: saves over the quick slot after asking; with none yet, shows the
   slots to pick one. */
void menu_quick_save(void)
{
    read_slots();
    if (quick_slot < 0 || !slot_used[quick_slot]) {
        menu_open();
        slot = quick_slot >= 0 ? quick_slot : 0;
        state = M_SAVE;
        return;
    }
    sound_start(NULL, SFX_MENU_OPEN);
    memset(held, 0, sizeof held);
    state = M_CONFIRM_QSAVE;
}

/* F9: false if there is no quick slot to load. */
bool menu_quick_load(void)
{
    read_slots();
    if (quick_slot < 0 || !slot_used[quick_slot])
        return false;
    sound_start(NULL, SFX_MENU_OPEN);
    memset(held, 0, sizeof held);
    state = M_CONFIRM_QLOAD;
    return true;
}

static void open_page(text_id title, const char *text)
{
    state = M_TEXT;
    page_title = title;
    page_text = text;
    page_scroll = 0;
}

/* A button as the help page names it: the one bound to the action called name (or, for "ok", "back" and
   "menu", the one the menus use). NULL if there is no such action. */
static const char *help_button(const char *name)
{
    static const struct { const char *name; action_t act; } acts[] = {
        { "fire", ACT_FIRE }, { "use", ACT_USE }, { "run", ACT_RUN }, { "prev", ACT_PREV_WEAPON },
        { "next", ACT_NEXT_WEAPON }, { "ahead", ACT_LOOK_AHEAD }, { "map", ACT_MAP },
    };
    int style = input_pad_style();
    if (!strcmp(name, "ok"))
        return padicon_name(style, PAD_A);
    if (!strcmp(name, "back"))
        return padicon_name(style, PAD_B);
    if (!strcmp(name, "menu"))
        return padicon_name(style, PAD_START);
    for (size_t i = 0; i < sizeof acts / sizeof acts[0]; i++)
        if (!strcmp(name, acts[i].name)) {
            int code = input_binding(acts[i].act, BIND_PAD);
            return code >= IN_PAD && code < IN_PAD + PAD_BUTTONS ? padicon_name(style, code - IN_PAD) : "-";
        }
    return NULL;
}

/* The help as it reads for what the player holds: the lines between [keys] and [/keys] are for a keyboard,
   those between [pad] and [/pad] for a gamepad, and {name|words} is the words with a keyboard and the
   button's name with a pad. */
static const char *expand_help(void)
{
    bool pad = input_pad_style() != PAD_STYLE_NONE, skip = false;
    /* Room to spare: button names are short, and there are few places for them. */
    size_t size = strlen(help) + 1024, n = 0;
    free(help_shown);
    if (!(help_shown = malloc(size)))
        return help;
    for (const char *p = help; *p;) {
        if (*p == '[') {
            size_t len = strcspn(p, "\r\n");
            bool mark = true;
            if (len == 6 && !strncmp(p, "[keys]", len))
                skip = pad;
            else if (len == 5 && !strncmp(p, "[pad]", len))
                skip = !pad;
            else if ((len == 7 && !strncmp(p, "[/keys]", len)) || (len == 6 && !strncmp(p, "[/pad]", len)))
                skip = false;
            else
                mark = false;
            if (mark) { /* the whole line goes */
                p += len;
                p += *p == '\r';
                p += *p == '\n';
                continue;
            }
        }
        const char *close = *p == '{' ? strchr(p, '}') : NULL;
        if (close && !skip) {
            const char *bar = memchr(p + 1, '|', (size_t)(close - p - 1));
            const char *end = bar ? bar : close;
            char name[8];
            snprintf(name, sizeof name, "%.*s", (int)(end - p - 1), p + 1);
            const char *button = help_button(name);
            if (button) {
                const char *words = pad ? button : bar ? bar + 1 : "";
                size_t len = pad ? strlen(button) : (size_t)(close - words);
                if (n + len < size) {
                    memcpy(help_shown + n, words, len);
                    n += len;
                }
                p = close + 1;
                continue;
            }
        }
        if (!skip && n + 1 < size)
            help_shown[n++] = *p;
        p++;
    }
    help_shown[n] = '\0';
    return help_shown;
}

/* --- input ------------------------------------------------------------------------ */

/* Pressed now, or held long enough to repeat. */
static bool hit(int key)
{
    return pressed_keys[key] ||
           (held[key] > REPEAT_WAIT && (held[key] - REPEAT_WAIT) % REPEAT_RATE == 0);
}

static bool accept(void)
{
    return pressed_keys[KEY_ENTER] || pressed_keys[KEY_SPACE];
}

/* The character a key types (scan code set 1, US layout), or 0. */
char key_char(int key, bool shift)
{
    static const char *const rows[] = {
        "\0\0" "1234567890-",  /* 0x00.. */
        "qwertyuiop",          /* 0x10.. */
        "asdfghjkl",           /* 0x1E.. */
        "zxcvbnm,.",           /* 0x2C.. */
    };
    static const int starts[] = { 0x00, 0x10, 0x1E, 0x2C };
    static const int lens[] = { 13, 10, 9, 9 };
    if (key == KEY_SPACE)
        return ' ';
    for (int r = 0; r < 4; r++) {
        if (key >= starts[r] && key < starts[r] + lens[r]) {
            char c = rows[r][key - starts[r]];
            if (c >= 'a' && c <= 'z')
                c = (char)(c - 'a' + 'A'); /* the small font has capitals only */
            if (shift && c == '-')
                c = '_';
            return c;
        }
    }
    return 0;
}

/* Opens the system's keyboard on a name of at most size - 1 bytes. */
static void osk_start(const char *text, size_t size)
{
    snprintf(osk_was, sizeof osk_was, "%s", text);
    snprintf(osk_text, sizeof osk_text, "%s", text);
    osk_on = plat_osk_open(text, size < sizeof osk_text ? size : sizeof osk_text);
}

/* What the keyboard has, without what the game's font can't write (anything past Latin-1). */
static void osk_take(char *out, size_t size)
{
    size_t n = 0;
    for (const unsigned char *p = (const unsigned char *)osk_text; *p;) {
        size_t len = *p < 0x80 ? 1 : *p < 0xE0 ? 2 : *p < 0xF0 ? 3 : 4;
        bool drawn = (len == 1 && *p >= 0x20 && *p < 0x7F) || (len == 2 && (*p == 0xC2 || *p == 0xC3) && p[1]);
        if (drawn && n + len < size) {
            memcpy(out + n, p, len);
            n += len;
        }
        for (size_t i = 0; i < len && *p; i++)
            p++;
    }
    out[n] = '\0';
}

/* The keyboard, while it is up: true when it has just been closed with an answer. Given up, the name is what
   it was. */
static bool osk_run(char *out, size_t size, bool *given_up)
{
    plat_osk_t s = plat_osk_poll(osk_text, sizeof osk_text);
    if (s == PLAT_OSK_OPEN && pressed_keys[KEY_ESCAPE]) { /* (the touch screen's Back) */
        plat_osk_close();
        s = PLAT_OSK_CANCELLED;
    }
    *given_up = s == PLAT_OSK_CANCELLED;
    if (*given_up)
        snprintf(out, size, "%.*s", (int)size - 1, osk_was);
    else
        osk_take(out, size);
    if (s != PLAT_OSK_OPEN)
        osk_on = false;
    return s == PLAT_OSK_DONE;
}

/* The pad's Y asks for the keyboard. */
static bool osk_asked(void)
{
    return plat_osk_available() && input_pressed(IN_PAD + PAD_Y);
}

/* Whether a name is typed with a gamepad (textpad.h): there is no keyboard, or the pad is what is in use. */
static bool pad_typing(void)
{
    return !plat_has_keyboard() || input_pad_style() != PAD_STYLE_NONE;
}

static void update_edit(void)
{
    size_t len = strlen(edit);
    if (osk_on) {
        bool given_up;
        bool done = osk_run(edit, SAVE_DESC_LEN, &given_up);
        while (edit[0] && font_width(FONT_SMALL, edit) > 170) {
            size_t n = strlen(edit) - 1;
            while (n > 0 && ((unsigned char)edit[n] & 0xC0) == 0x80)
                n--;
            edit[n] = '\0';
        }
        if (done && edit[0]) {
            menu_close();
            quick_slot = slot;
            game_save(slot, edit);
        } else if (given_up && !input_pad()->real) {
            state = M_SAVE; /* by touch there is no picking letters instead */
        }
        return;
    }
    if (osk_asked()) {
        osk_start(edit, SAVE_DESC_LEN);
        return;
    }
    if (pad_typing()) {
        bool keys[KEY_COUNT];
        memcpy(keys, pressed_keys, sizeof keys);
        keys[KEY_UP] = hit(KEY_UP); /* (held, these go on) */
        keys[KEY_DOWN] = hit(KEY_DOWN);
        keys[KEY_LEFT] = hit(KEY_LEFT);
        if (pressed_keys[KEY_DELETE]) /* the pad's X: all of it away */
            edit[0] = '\0';
        textpad_result_t r = textpad_update(&savepad, edit, SAVE_DESC_LEN, keys);
        if (r == TEXTPAD_CANCELLED) {
            state = M_SAVE;
        } else if (r == TEXTPAD_DONE && edit[0]) {
            menu_close();
            quick_slot = slot;
            game_save(slot, edit);
        } else if (font_width(FONT_SMALL, edit) > 170) {
            edit[strlen(edit) - 1] = '\0'; /* (only the letter just added can make it too long) */
        }
        return;
    }
    if (pressed_keys[KEY_ESCAPE]) {
        state = M_SAVE;
        return;
    }
    if (pressed_keys[KEY_ENTER]) {
        if (len > 0) {
            menu_close();
            quick_slot = slot;
            game_save(slot, edit);
        }
        return;
    }
    if (hit(KEY_BACKSPACE) && len > 0) {
        /* Remove a whole UTF-8 character. */
        do
            len--;
        while (len > 0 && ((unsigned char)edit[len] & 0xC0) == 0x80);
        edit[len] = '\0';
        return;
    }
    bool shift = down_keys[KEY_LSHIFT] || down_keys[KEY_RSHIFT];
    for (int k = 0; k < KEY_COUNT; k++) {
        if (!pressed_keys[k])
            continue;
        char c = key_char(k, shift);
        if (c && len + 1 < SAVE_DESC_LEN) {
            edit[len++] = c;
            edit[len] = '\0';
            if (font_width(FONT_SMALL, edit) > 170)
                edit[--len] = '\0';
        }
    }
}

/* The name a save is given: the level's number and name, and the time spent
   on it ("27 Cave of Echoes 12:34"). The name is cut short if it doesn't fit. */
static void default_desc(char *out)
{
    unsigned secs = leveltime / GAME_TICK_HZ;
    char head[12], tail[16];
    snprintf(head, sizeof head, "%d ", game_level_number());
    snprintf(tail, sizeof tail, " %u:%02u", secs / 60, secs % 60);
    const char *name = game_level_name();
    size_t n = strlen(name);
    for (;;) {
        int len = snprintf(out, SAVE_DESC_LEN, "%s%.*s%s", head, (int)n, name, tail);
        if ((len < SAVE_DESC_LEN && font_width(FONT_SMALL, out) <= 170) || n == 0)
            break;
        /* One character less, not half of a UTF-8 one. */
        do
            n--;
        while (n > 0 && ((unsigned char)name[n] & 0xC0) == 0x80);
    }
}

static void start_edit(void)
{
    default_desc(edit);
    textpad_start(&savepad); /* for a gamepad: the name offered is kept with one more press of A */
    state = M_EDIT;
    if (!input_pad()->real && plat_osk_available())
        osk_start(edit, SAVE_DESC_LEN); /* by touch: the system's keyboard at once */
}

/* The sound setup page: what this machine can change. */
static void sound_page(void)
{
    numoptions = 0;
    options[numoptions++] = OPT_MUSIC;
    options[numoptions++] = OPT_MUSIC_VOLUME;
    options[numoptions++] = OPT_SOUND;
    if (sound_device_name()) {
        options[numoptions++] = OPT_SOUND_VOLUME;
        if (!sound_device_tones())
            options[numoptions++] = OPT_SOUND_CHANNELS;
        if (!sound_device_mixes())
            options[numoptions++] = OPT_SOUND_RATE;
        if (sound_can_stereo())
            options[numoptions++] = OPT_SOUND_STEREO;
    }
    options[numoptions++] = OPT_FRANKIE;
    if (sound_device_name() && !sound_device_tones())
        options[numoptions++] = OPT_VOICE_VOLUME;
    options[numoptions++] = OPT_SUBTITLES;
    option = 0;
    state = M_SOUND;
}

/* The video setup page. */
static void video_page(void)
{
    numoptions = 0;
    options[numoptions++] = OPT_RESOLUTION;
    if (plat_tv_modes())
        options[numoptions++] = OPT_TV_MODE;
    options[numoptions++] = OPT_HUD_SCALE;
    if (!settings.hardware) { /* the software renderer's own ways to go faster */
        options[numoptions++] = OPT_DETAIL;
        options[numoptions++] = OPT_FLOORS;
        options[numoptions++] = OPT_WALLS;
    }
    options[numoptions++] = OPT_MARKS;
    if (plat_fullscreen() >= 0) {
        options[numoptions++] = OPT_FULLSCREEN;
        settings.fullscreen = plat_fullscreen() == 1; /* F11 may have changed it */
    }
    options[numoptions++] = OPT_FPS;
    options[numoptions++] = OPT_FOV;
    options[numoptions++] = OPT_GAMMA;
    options[numoptions++] = OPT_VSYNC;
    options[numoptions++] = OPT_FPS_CAP;
    if (plat_gpu_available()) {
        options[numoptions++] = OPT_RENDERER;
        const char *apis[4];
        if (settings.hardware && plat_gpu_apis(apis, 4) > 1)
            options[numoptions++] = OPT_GPU_API;
        if (settings.hardware && FJ_GPU_SMOOTH_ONLY)
            options[numoptions++] = OPT_TEXTURES;
        if (settings.hardware && plat_gpu_has_filtering()) {
            options[numoptions++] = OPT_TEXTURES;
            options[numoptions++] = OPT_MIPMAPS;
        }
        if (settings.hardware && plat_gpu_has_options()) {
#if FJ_GPU_ANTIALIAS_ONLY /* (the Switch's renderer: effects cost too much there, and motion blur is not done) */
            options[numoptions++] = OPT_ANTIALIAS;
#else
            options[numoptions++] = OPT_EFFECTS;
            options[numoptions++] = OPT_ANTIALIAS;
            options[numoptions++] = OPT_MOTION;
#endif
        }
        if (settings.hardware && plat_stereo_available())
            options[numoptions++] = OPT_3D;
    }
    option = 0;
    state = M_VIDEO;
}

/* The page again, after the renderer changed which rows it has. */
static void video_page_keep(void)
{
    /* The cursor stays on its row, wherever that is now. */
    int o = option;
    option_id on = options[o];
    video_page();
    option = o < numoptions ? o : numoptions - 1;
    for (int i = 0; i < numoptions; i++)
        if (options[i] == on)
            option = i;
}

/* The controls page. */
static void controls_page(void)
{
    numoptions = 0;
    options[numoptions++] = OPT_KEYS;
    options[numoptions++] = OPT_RUN;
    options[numoptions++] = OPT_MOUSE;
    options[numoptions++] = OPT_MOUSE_LOOK;
    options[numoptions++] = OPT_SENSITIVITY;
    options[numoptions++] = OPT_MOUSE_INVERT;
    options[numoptions++] = OPT_PAD_SETUP;
    if (FJ_KBD_OPTION)
        options[numoptions++] = OPT_KBD_MOUSE;
    if (FJ_TOUCH_OPTION)
        options[numoptions++] = OPT_TOUCH;
    option = 0;
    state = M_CONTROLS;
}

/* The gamepad's own page, under the controls. A DOS joystick has one stick
   and no motors, so less to set. */
static void pad_page(void)
{
    numoptions = 0;
    options[numoptions++] = OPT_GAMEPAD;
    options[numoptions++] = OPT_PAD_SENSITIVITY;
#if FJ_PAD_FULL
    options[numoptions++] = OPT_PAD_LOOK;
    options[numoptions++] = OPT_PAD_INVERT;
    options[numoptions++] = OPT_PAD_STICKS;
#endif
    options[numoptions++] = OPT_PAD_DEADZONE;
#if FJ_PAD_FULL
    options[numoptions++] = OPT_RUMBLE;
    if (plat_motion_available())
        options[numoptions++] = OPT_MOTION_AIM;
    if (FJ_PAD_LIGHT_OPTION)
        options[numoptions++] = OPT_PAD_LIGHT;
#endif
    option = 0;
    state = M_PAD;
}

/* How the game plays and shows it. */
static void game_page(void)
{
    numoptions = 0;
    options[numoptions++] = OPT_AUTO_AIM;
    options[numoptions++] = OPT_AUTO_SWITCH;
    options[numoptions++] = OPT_CROSSHAIR;
    options[numoptions++] = OPT_CROSSHAIR_COLOR;
    options[numoptions++] = OPT_BLOOD;
    options[numoptions++] = OPT_MAP_HINTS;
    option = 0;
    state = M_GAME;
}

/* Switches to the next resolution this system has; on DOS the new one has
   to be confirmed. */
static void change_resolution(int dir)
{
    /* By size, the adaptive one after the sizes the DOS game has. */
    static const uint8_t order[] = { RES_320X200, RES_320X240, RES_640X400, RES_640X480, RES_800X600, RES_ADAPTIVE,
                                     RES_400X240, RES_480X272, RES_960X544, RES_1280X720, RES_1920X1080,
                                     RES_3840X2160 };
    int was = settings.resolution, r = was, i = 0;
    while (i < NUM_RES - 1 && order[i] != was)
        i++;
    do {
        i = (i + NUM_RES + dir) % NUM_RES;
        r = order[i];
    } while (r != was && !plat_res_available(r));
    if (r == was)
        return;
    bool confirm = plat_res_needs_confirm();
    game_resolution_on_trial(confirm ? was : -1);
    settings.resolution = r;
    game_apply_settings();
    if (confirm && settings.resolution == r) {
        confirm_from = was;
        confirm_tv = false;
        confirm_tics = CONFIRM_TICS;
        state = M_CONFIRM_RES;
    } else {
        game_resolution_on_trial(-1);
    }
}

/* The next TV mode. A television may not show it, so it has to be confirmed. */
static void change_tv_mode(int dir)
{
    int was = settings.tv_mode;
    game_tv_mode_on_trial(was);
    settings.tv_mode = (was + 3 + dir) % 3;
    game_apply_settings();
    confirm_from = was;
    confirm_tv = true;
    confirm_tics = CONFIRM_TICS;
    state = M_CONFIRM_RES;
}

/* The answer to "keep this screen mode?". */
static void end_confirm(bool keep)
{
    if (!keep) {
        if (confirm_tv)
            settings.tv_mode = confirm_from;
        else
            settings.resolution = confirm_from;
    }
    game_resolution_on_trial(-1);
    game_tv_mode_on_trial(-1);
    game_apply_settings();
    state = M_VIDEO;
}

/* The next mixing rate the card can play (with the stereo setting), or
   the same one. */
static int next_rate(int rate, int dir)
{
    int i = 0;
    while (i < SOUND_NUM_RATES - 1 && sound_rates[i] < rate)
        i++;
    for (int j = i + dir; j >= 0 && j < SOUND_NUM_RATES; j += dir)
        if (sound_rate_ok(sound_rates[j], settings.sound_stereo))
            return sound_rates[j];
    return rate;
}

static const int fps_caps[] = { 0, 35, 60, 70, 120, 144 };
#define NUM_FPS_CAPS ((int)(sizeof fps_caps / sizeof fps_caps[0]))

static int clamp(int v, int lo, int hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

static void change_option(int dir)
{
    switch (options[option]) {
    case OPT_SOUND_SETUP:
        sound_page();
        return;
    case OPT_VIDEO_SETUP:
        video_page();
        return;
    case OPT_CONTROLS_SETUP:
        controls_page();
        return;
    case OPT_PAD_SETUP:
        pad_page();
        return;
    case OPT_GAME_SETUP:
        game_page();
        return;
    case OPT_KEYS:
        key_sel = key_top = 0;
        key_waiting = false;
        state = M_KEYS;
        return;
    case OPT_GAMEPAD:
        settings.gamepad = !settings.gamepad;
        break;
    case OPT_PAD_LOOK:
        settings.pad_look = clamp(settings.pad_look + dir, 1, MOUSE_SENSITIVITY_MAX);
        break;
    case OPT_PAD_INVERT:
        settings.pad_invert = !settings.pad_invert;
        break;
    case OPT_PAD_STICKS:
        settings.pad_swap = !settings.pad_swap;
        break;
    case OPT_PAD_DEADZONE:
        settings.pad_deadzone = clamp(settings.pad_deadzone + dir, 1, PAD_DEADZONE_MAX);
        break;
    case OPT_KBD_MOUSE:
#if FJ_KBD_OPTION
        settings.kbd_mouse = !settings.kbd_mouse;
        plat_set_kbd_mouse(settings.kbd_mouse);
#endif
        break;
    case OPT_TOUCH:
        settings.touch_controls = !settings.touch_controls;
        plat_set_touch(settings.touch_controls);
        break;
    case OPT_PAD_LIGHT:
        settings.pad_light = !settings.pad_light;
        if (!settings.pad_light)
            plat_pad_light(-1);
        break;
    case OPT_MOTION_AIM:
        settings.motion_aim = !settings.motion_aim;
        break;
    case OPT_RUMBLE:
        settings.rumble = !settings.rumble;
        input_set_rumble(settings.gamepad && settings.rumble);
        input_rumble(60, 60, 250); /* a taste of it, when turned on */
        break;
    case OPT_PAD_SENSITIVITY:
        settings.pad_sensitivity = clamp(settings.pad_sensitivity + dir, 1, MOUSE_SENSITIVITY_MAX);
        break;
    case OPT_AUTO_AIM:
        settings.auto_aim = !settings.auto_aim;
        break;
    case OPT_AUTO_SWITCH:
        settings.auto_switch = !settings.auto_switch;
        break;
    case OPT_BLOOD:
        settings.blood = !settings.blood;
        break;
    case OPT_CROSSHAIR_COLOR:
        settings.crosshair_color =
            (settings.crosshair_color + NUM_CROSSHAIR_COLORS + dir) % NUM_CROSSHAIR_COLORS;
        break;
    case OPT_GAMMA:
        settings.gamma = clamp(settings.gamma + dir, 0, GAMMA_MAX);
        break;
    case OPT_FOV:
        settings.fov = clamp(settings.fov + dir * FOV_STEP, FOV_MIN, FOV_MAX);
        break;
    case OPT_VSYNC:
        settings.vsync = !settings.vsync;
        break;
    case OPT_FLOORS:
        settings.floor_textures = !settings.floor_textures;
        break;
    case OPT_WALLS:
        settings.wall_textures = !settings.wall_textures;
        break;
    case OPT_RENDERER:
        game_show_busy(); /* (the change takes a moment) */
        settings.hardware = plat_set_gpu(!settings.hardware, settings.textures, settings.mipmaps,
                                         settings.effects, settings.antialias);
        video_page_keep();
        break;
    case OPT_GPU_API: {
        /* Auto, then each the machine has; the one on the screen is the one in use. */
        const char *apis[4];
        int n = plat_gpu_apis(apis, 4), at = 0;
        for (int i = 0; i < n; i++)
            if (strcmp(apis[i], settings.gpu_api) == 0 && strcmp(apis[i], plat_gpu_api()) == 0)
                at = i + 1;
        at = (at + n + 1 + dir) % (n + 1);
        snprintf(settings.gpu_api, sizeof settings.gpu_api, "%s", at ? apis[at - 1] : "");
        game_show_busy();
        settings.hardware = plat_set_gpu_api(settings.gpu_api, settings.textures, settings.mipmaps,
                                             settings.effects, settings.antialias);
        plat_gpu_motion_blur(settings.motion_blur);
        video_page_keep();
        break;
    }
    case OPT_TEXTURES:
#if FJ_GPU_SMOOTH_ONLY
        settings.smooth_textures = !settings.smooth_textures;
        plat_gpu_smooth(settings.smooth_textures);
        break;
#endif
        settings.textures = (settings.textures + 3 + dir) % 3;
        plat_set_gpu(true, settings.textures, settings.mipmaps, settings.effects, settings.antialias);
        break;
    case OPT_MIPMAPS:
        settings.mipmaps = !settings.mipmaps;
        plat_set_gpu(true, settings.textures, settings.mipmaps, settings.effects, settings.antialias);
        break;
    case OPT_EFFECTS:
        settings.effects = !settings.effects;
        plat_set_gpu(true, settings.textures, settings.mipmaps, settings.effects, settings.antialias);
        break;
    case OPT_MOTION:
        settings.motion_blur = !settings.motion_blur;
        plat_gpu_motion_blur(settings.motion_blur);
        break;
    case OPT_3D:
        settings.stereo3d = !settings.stereo3d;
        plat_set_stereo(settings.stereo3d);
        break;
    case OPT_ANTIALIAS:
        settings.antialias = !settings.antialias;
        plat_set_gpu(true, settings.textures, settings.mipmaps, settings.effects, settings.antialias);
        break;
    case OPT_FPS_CAP: {
        int i = 0;
        while (i < NUM_FPS_CAPS - 1 && fps_caps[i] != settings.fps_cap)
            i++;
        settings.fps_cap = fps_caps[(i + NUM_FPS_CAPS + dir) % NUM_FPS_CAPS];
        break;
    }
    case OPT_VOICE_VOLUME:
        settings.voice_volume = clamp(settings.voice_volume + dir, 0, SOUND_VOLUME_MAX);
        break;
    case OPT_SUBTITLES:
        settings.subtitles = !settings.subtitles;
        break;
    case OPT_MOUSE:
        settings.mouse = !settings.mouse;
        break;
    case OPT_MOUSE_LOOK:
        settings.mouse_look = !settings.mouse_look;
        break;
    case OPT_SENSITIVITY:
        settings.mouse_sensitivity += dir;
        if (settings.mouse_sensitivity < 1)
            settings.mouse_sensitivity = 1;
        if (settings.mouse_sensitivity > MOUSE_SENSITIVITY_MAX)
            settings.mouse_sensitivity = MOUSE_SENSITIVITY_MAX;
        break;
    case OPT_MOUSE_INVERT:
        settings.mouse_invert = !settings.mouse_invert;
        break;
    case OPT_CROSSHAIR:
        settings.crosshair = (settings.crosshair + NUM_CROSSHAIRS + dir) % NUM_CROSSHAIRS;
        break;
    case OPT_FRANKIE:
        settings.frankie = !settings.frankie;
        break;
    case OPT_RESOLUTION:
        change_resolution(dir);
        sound_start(NULL, SFX_MENU_CHANGE);
        return;
    case OPT_TV_MODE:
        change_tv_mode(dir);
        sound_start(NULL, SFX_MENU_CHANGE);
        return;
    case OPT_HUD_SCALE:
        settings.hud_scale = (settings.hud_scale + UI_SCALE_COUNT + dir) % UI_SCALE_COUNT;
        break;
    case OPT_SOUND:
        if (!sound_device_name())
            return;
        sound_next_device(&settings.sound_on, &settings.sound_device, dir);
        break;
    case OPT_SOUND_VOLUME:
        settings.sound_volume += dir;
        if (settings.sound_volume < 0)
            settings.sound_volume = 0;
        if (settings.sound_volume > SOUND_VOLUME_MAX)
            settings.sound_volume = SOUND_VOLUME_MAX;
        break;
    case OPT_SOUND_CHANNELS:
        settings.sound_channels += dir;
        if (settings.sound_channels < 1)
            settings.sound_channels = 1;
        if (settings.sound_channels > SOUND_CHANNELS_MAX)
            settings.sound_channels = SOUND_CHANNELS_MAX;
        break;
    case OPT_SOUND_RATE:
        settings.sound_rate = next_rate(settings.sound_rate, dir);
        break;
    case OPT_SOUND_STEREO:
        settings.sound_stereo = !settings.sound_stereo;
        /* Stereo may need a lower rate (an SB Pro does 22 kHz at most). */
        if (!sound_rate_ok(settings.sound_rate, settings.sound_stereo))
            settings.sound_rate = next_rate(settings.sound_rate, -1);
        break;
    case OPT_DETAIL:
        settings.detail = (settings.detail + DETAIL_COUNT + dir) % DETAIL_COUNT;
        break;
    case OPT_MARKS:
        settings.marks = (settings.marks + MARKS_COUNT + dir) % MARKS_COUNT;
        break;
    case OPT_RUN:
        settings.always_run = !settings.always_run;
        break;
    case OPT_FPS:
        settings.show_fps = !settings.show_fps;
        break;
    case OPT_MAP_HINTS:
        settings.map_hints = !settings.map_hints;
        break;
    case OPT_FULLSCREEN:
        settings.fullscreen = !settings.fullscreen;
        break;
    case OPT_MUSIC: {
        /* The next device this system offers. */
        int d = settings.music_device;
        do
            d = (d + NUM_MUSIC_DEVICES + dir) % NUM_MUSIC_DEVICES;
        while (!music_device_offered((music_device)d));
        settings.music_device = d;
        break;
    }
    case OPT_MODS:
        open_mods();
        return;
    case OPT_LANGUAGE: {
        /* The next language in DATA.PAK. */
        int n = lang_count(), i = 0;
        while (i < n && strcmp(lang_code_at(i), lang_code()) != 0)
            i++;
        game_set_language(lang_code_at((i + n + dir) % n));
        break;
    }
    case OPT_MUSIC_VOLUME:
        settings.music_volume += dir;
        if (settings.music_volume < 0)
            settings.music_volume = 0;
        if (settings.music_volume > MUSIC_VOLUME_MAX)
            settings.music_volume = MUSIC_VOLUME_MAX;
        break;
    default:
        break;
    }
    game_apply_settings();
    sound_start(NULL, SFX_MENU_CHANGE);
}

/* --- network games ------------------------------------------------------------------ */

static struct {
    bool deathmatch, friendly_fire;
    int players, skill, respawn, delay, time, frags, map, bots, bot_skill;
    bool bot_chatter;
    bool split; /* a split screen is being set up: the players are the people here and the bots */
} host = { false, false, 4, SKILL_NORMAL, RESPAWN_KEY, 1, 2, 2, 1, 0, BOT_NORMAL, true, false };
static const int host_delays[] = { 3, 5, 10, 15, 30 };
static const int host_times[] = { 0, 5, 10, 15, 20, 30 };
static const int host_frags[] = { 0, 10, 20, 30, 50, 100 };
#define COUNT(a) ((int)(sizeof (a) / sizeof (a)[0]))

static char netedit[48];
static textpad_t netpad; /* without a keyboard */
static int browse_sel;
static int kick_slots[MAXPLAYERS], kick_count, kick_sel; /* the guests that can be put out */

static void kick_list(void)
{
    kick_count = 0;
    for (int i = 0; i < MAXPLAYERS; i++)
        if (sv_guest_name(i))
            kick_slots[kick_count++] = i;
    if (kick_sel >= kick_count)
        kick_sel = kick_count ? kick_count - 1 : 0;
}
static unsigned net_error_until; /* a failure to say on the page, until this tic */
static char *net_target; /* what the text entry changes */
static size_t net_target_size;
static text_id net_target_label;

static void multi_page(void)
{
    game_keep_net_player();
    numoptions = 0;
    options[numoptions++] = OPT_NET_NAME;
    options[numoptions++] = OPT_NET_COLOR;
#if FJ_SERIAL_LINK
    options[numoptions++] = OPT_NET_LINK;
#endif
    options[numoptions++] = OPT_NET_HOST; /* (where none can be hosted, it reads "play with bots") */
#if FJ_SPLITSCREEN
    options[numoptions++] = OPT_SPLIT;
#endif
#if FJ_CAN_HOST /* (a browser can only join: no UDP to host or search with) */
    options[numoptions++] = OPT_NET_FIND;
#endif
#if FJ_NETWORK
    options[numoptions++] = OPT_NET_ADDRESS;
    options[numoptions++] = OPT_NET_PASSWORD;
    options[numoptions++] = OPT_NET_JOIN;
#endif
    option = 0;
    for (int i = 0; !FJ_NETWORK && i < numoptions; i++) /* (with none: on the way in to the game) */
        if (options[i] == OPT_NET_HOST)
            option = i;
    state = M_MULTI;
}

/* The rows the hosting page has for what is picked so far. */
static void host_page(void)
{
    int was = state == M_HOST ? (int)options[option] : (int)OPT_NET_MODE;
    numoptions = 0;
    options[numoptions++] = OPT_NET_MODE;
    if (host.split) {
        if (host.bots > (host.deathmatch ? MAXPLAYERS : SPLIT_MAX) - 2)
            host.bots = (host.deathmatch ? MAXPLAYERS : SPLIT_MAX) - 2;
        options[numoptions++] = OPT_SPLIT_VIEWS;
    } else if (FJ_CAN_HOST) {
        options[numoptions++] = OPT_NET_PLAYERS;
    } else { /* (the players are this one and the bots: at least one of those) */
        int most = (host.deathmatch ? MAXPLAYERS : 4) - 1;
        if (host.bots < 1 || host.bots > most)
            host.bots = host.bots < 1 ? 3 : most;
        host.players = host.bots + 1;
    }
    if (!host.deathmatch)
        options[numoptions++] = OPT_NET_SKILL;
    options[numoptions++] = OPT_NET_RESPAWN;
    if (host.respawn == RESPAWN_DELAY)
        options[numoptions++] = OPT_NET_DELAY;
    if (host.deathmatch) {
        options[numoptions++] = OPT_NET_TIME;
        options[numoptions++] = OPT_NET_FRAGS;
        options[numoptions++] = OPT_NET_MAP;
    } else {
        options[numoptions++] = OPT_NET_FF;
    }
    options[numoptions++] = OPT_NET_BOTS;
    if (host.bots) {
        options[numoptions++] = OPT_NET_BOT_SKILL;
        options[numoptions++] = OPT_NET_BOT_CHATTER;
    }
    if (FJ_CAN_HOST && !host.split && upnp_available())
        options[numoptions++] = OPT_NET_UPNP;
    options[numoptions++] = OPT_NET_START;
    option = 0;
    for (int i = 0; i < numoptions; i++)
        if ((int)options[i] == was)
            option = i;
    state = M_HOST;
}

static void start_netedit(char *target, size_t size, text_id label)
{
    net_target = target;
    net_target_size = size;
    net_target_label = label;
    snprintf(netedit, sizeof netedit, "%s", target);
    textpad_start(&netpad);
    state = M_NETEDIT;
    if (!input_pad()->real && plat_osk_available())
        osk_start(netedit, size < sizeof netedit ? size : sizeof netedit);
}

static void update_netedit(void)
{
    size_t len = strlen(netedit);
    size_t most = net_target_size < sizeof netedit ? net_target_size : sizeof netedit;
    if (osk_on) {
        bool given_up;
        bool done = osk_run(netedit, most, &given_up);
        if (!given_up && (net_target == settings.net_name || net_target == settings.net_password)) {
            /* the same letters a real keyboard gives (capitals: a password then matches one typed there) */
            size_t n = 0;
            for (const char *p = netedit; *p; p++) {
                char c = *p >= 'a' && *p <= 'z' ? (char)(*p - 'a' + 'A') : *p;
                if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ' || c == '-' || c == '_')
                    netedit[n++] = c;
            }
            netedit[n] = '\0';
        }
        while (netedit[0] && font_width(FONT_MEDIUM, netedit) >= 270)
            netedit[strlen(netedit) - 1] = '\0';
        if (done) {
            if (netedit[0] || net_target != settings.net_name) {
                snprintf(net_target, net_target_size, "%s", netedit);
                game_apply_settings();
            }
            state = M_MULTI;
        } else if (given_up && !input_pad()->real) {
            state = M_MULTI;
        }
        return;
    }
    if (osk_asked()) {
        osk_start(netedit, most);
        return;
    }
    if (!plat_has_keyboard()) {
        size_t cap = net_target_size < sizeof netedit ? net_target_size : sizeof netedit;
        textpad_result_t r = textpad_update(&netpad, netedit, cap, pressed_keys);
        if (r == TEXTPAD_CANCELLED) {
            state = M_MULTI;
        } else if (r == TEXTPAD_DONE) {
            if (strlen(netedit) > 0 || net_target != settings.net_name) {
                snprintf(net_target, net_target_size, "%s", netedit);
                game_apply_settings();
            }
            state = M_MULTI;
        }
        return;
    }
    if (pressed_keys[KEY_ESCAPE]) {
        state = M_MULTI;
        return;
    }
    if (pressed_keys[KEY_ENTER]) {
        if (len > 0 || net_target != settings.net_name) {
            snprintf(net_target, net_target_size, "%s", netedit);
            game_apply_settings(); /* (saves them) */
        }
        state = M_MULTI;
        return;
    }
    if (hit(KEY_BACKSPACE) && len > 0) {
        netedit[--len] = '\0';
        return;
    }
    bool shift = down_keys[KEY_LSHIFT] || down_keys[KEY_RSHIFT];
    for (int k = 0; k < KEY_COUNT; k++) {
        if (!pressed_keys[k])
            continue;
        char c = key_char(k, shift);
        if (k == 0x27 && shift)
            c = ':';
        if (c && (net_target == settings.net_name || net_target == settings.net_password) && !(c >= 'A' && c <= 'Z') && !(c >= '0' && c <= '9') &&
            c != ' ' && c != '-' && c != '_')
            c = 0; /* names: letters, digits and a few more, so they are safe everywhere */
        if (c && len + 1 < net_target_size && font_width(FONT_MEDIUM, netedit) < 270) {
            netedit[len++] = c;
            netedit[len] = '\0';
        }
    }
}

static void change_net_option(int dir)
{
    bool changed = true;
    switch (options[option]) {
    case OPT_NET_NAME:
        start_netedit(settings.net_name, sizeof settings.net_name, TXT_OPT_NET_NAME);
        changed = false;
        break;
    case OPT_NET_FIND:
        if (browse_start()) {
            browse_sel = 0;
            state = M_BROWSE;
        } else {
            net_error_until = tics + 3 * GAME_TICK_HZ;
        }
        changed = false;
        break;
    case OPT_NET_ADDRESS:
        start_netedit(settings.net_host, sizeof settings.net_host, TXT_OPT_NET_ADDRESS);
        changed = false;
        break;
    case OPT_NET_PASSWORD:
        start_netedit(settings.net_password, sizeof settings.net_password, TXT_OPT_NET_PASSWORD);
        changed = false;
        break;
    case OPT_NET_COLOR:
        settings.net_color = (settings.net_color + NUM_PLAYER_COLORS + dir) % NUM_PLAYER_COLORS;
        game_apply_settings();
        break;
    case OPT_NET_LINK:
#if FJ_SERIAL_LINK
    {
        int c = settings.net_com;
        do /* IPX, then the COM ports that are there */
            c = (c + 5 + dir) % 5;
        while (c && !net_serial_present(c));
        settings.net_com = c;
        game_apply_settings();
    }
#endif
        break;
    case OPT_NET_HOST:
        host.split = false;
        host_page();
        break;
#if FJ_SPLITSCREEN
    case OPT_SPLIT:
        host.split = true;
        host_page();
        break;
    case OPT_SPLIT_VIEWS:
        settings.split_side = !settings.split_side;
        game_apply_settings();
        break;
#endif
    case OPT_NET_JOIN:
        if ((settings.net_host[0] || settings.net_com) && game_net_join(settings.net_host))
            return;
        net_error_until = tics + 3 * GAME_TICK_HZ;
        changed = false;
        break;
    case OPT_NET_MODE:
        host.deathmatch = !host.deathmatch;
        if (host.deathmatch && host.respawn == RESPAWN_LEVEL)
            host.respawn = RESPAWN_KEY;
        if (!host.deathmatch && host.players > 4)
            host.players = 4;
        if (host.bots > host.players - 1 && !settings.net_com)
            host.bots = host.players - 1;
        host_page();
        break;
    case OPT_NET_PLAYERS: {
        int max = host.deathmatch ? MAXPLAYERS : (MAXPLAYERS < 4 ? MAXPLAYERS : 4);
        if (settings.net_com)
            max = 2; /* a cable has two ends */
        host.players = 2 + (host.players - 2 + (max - 1) + dir) % (max - 1);
        if (host.bots > host.players - 1 && !settings.net_com)
            host.bots = host.players - 1;
        break;
    }
    case OPT_NET_SKILL:
        host.skill = (host.skill + NUM_SKILLS + dir) % NUM_SKILLS;
        break;
    case OPT_NET_RESPAWN: {
        int n = host.deathmatch ? 2 : 3;
        host.respawn = (host.respawn + n + dir) % n;
        host_page();
        break;
    }
    case OPT_NET_DELAY:
        host.delay = (host.delay + COUNT(host_delays) + dir) % COUNT(host_delays);
        break;
    case OPT_NET_TIME:
        host.time = (host.time + COUNT(host_times) + dir) % COUNT(host_times);
        break;
    case OPT_NET_FRAGS:
        host.frags = (host.frags + COUNT(host_frags) + dir) % COUNT(host_frags);
        break;
    case OPT_NET_MAP:
        host.map = 1 + (host.map - 1 + dm_map_count() + dir) % dm_map_count();
        break;
    case OPT_NET_FF:
        host.friendly_fire = !host.friendly_fire;
        break;
    case OPT_NET_BOTS: {
        if (host.split) { /* (room for two people at least) */
            const int room = (host.deathmatch ? MAXPLAYERS : SPLIT_MAX) - 1;
            host.bots = (host.bots + room + dir) % room;
            host_page();
            break;
        }
        int most = settings.net_com || !FJ_CAN_HOST ? (host.deathmatch ? MAXPLAYERS : 4) - 1 : host.players - 1; /* (over a cable only two people: bots fill the rest) */
        if (!FJ_CAN_HOST) /* (never none: alone is what New Game is) */
            host.bots = 1 + (host.bots - 1 + most + dir) % most;
        else
            host.bots = (host.bots + most + 1 + dir) % (most + 1);
        host_page();
        break;
    }
    case OPT_NET_BOT_SKILL:
        host.bot_skill = (host.bot_skill + NUM_BOT_SKILLS + dir) % NUM_BOT_SKILLS;
        break;
    case OPT_NET_BOT_CHATTER:
        host.bot_chatter = !host.bot_chatter;
        break;
    case OPT_NET_UPNP:
        settings.net_upnp = !settings.net_upnp;
        game_apply_settings();
        break;
    case OPT_NET_START:
#if FJ_SPLITSCREEN
        if (host.split) {
            split_join_begin();
            state = M_JOIN;
            changed = false;
            break;
        }
        split_asked = 1;
#endif
        bots_configure(host.bots, (bot_skill_t)host.bot_skill);
        bots_set_chatter(host.bot_chatter);
        if (game_net_host(NET_DEFAULT_PORT, host.players, host.skill, host.respawn, host_delays[host.delay], host.deathmatch,
                          host_times[host.time], host_frags[host.frags], host.friendly_fire, host.map)) {
            menu_close();
            return;
        }
        net_error_until = tics + 3 * GAME_TICK_HZ;
        changed = false;
        break;
    default:
        changed = false;
        break;
    }
    if (changed)
        sound_start(NULL, SFX_MENU_CHANGE);
}

static void choose_options(void)
{
    numoptions = 0;
    options[numoptions++] = OPT_VIDEO_SETUP;
    options[numoptions++] = OPT_SOUND_SETUP;
    options[numoptions++] = OPT_CONTROLS_SETUP;
    options[numoptions++] = OPT_GAME_SETUP;
    if (lang_count() > 1)
        options[numoptions++] = OPT_LANGUAGE;
    if (mods_count() > 0)
        options[numoptions++] = OPT_MODS;
    option = 0;
    state = M_OPTIONS;
}

static void choose_item(void)
{
    switch (items[item]) {
    case ITEM_RESUME:
        menu_close();
        break;
    case ITEM_NEW:
        if (game_networked())
            state = M_CONFIRM_NEW; /* (it asks whether to leave) */
        else if (game_in_level())
            state = M_CONFIRM_NEW;
        else
            state = M_SKILL;
        break;
    case ITEM_MULTI:
        multi_page();
        break;
    case ITEM_KICK:
        kick_sel = 0;
        kick_list();
        state = M_KICK;
        break;
    case ITEM_LOAD:
        read_slots();
        state = M_LOAD;
        break;
    case ITEM_SAVE:
        if (game_can_save()) {
            read_slots();
            state = M_SAVE;
        }
        break;
    case ITEM_OPTIONS:
        choose_options();
        break;
    case ITEM_HELP:
        open_page(TXT_MENU_HELP, expand_help());
        break;
    case ITEM_STORY:
        open_page(TXT_MENU_STORY, story);
        break;
    case ITEM_SCORES:
        open_scores();
        break;
    case ITEM_QUIT:
        /* Any of the others, by the clock: never the same twice running. */
        quit_message = (quit_message + 1 + (int)(plat_ticks_ms() % (QUIT_MESSAGES - 1))) % QUIT_MESSAGES;
        state = M_CONFIRM_QUIT;
        break;
    }
}

/* Moves a cursor through n entries, wrapping. */
static void move_cursor(int *cur, int n)
{
    if (hit(KEY_UP))
        *cur = (*cur + n - 1) % n;
    if (hit(KEY_DOWN))
        *cur = (*cur + 1) % n;
}

static void update_state(const bool *pressed, const bool *down);

#if FJ_SPLITSCREEN
static int lost_player; /* whose pad is gone */

void menu_open_pad_lost(int player)
{
    sound_start(NULL, SFX_MENU_OPEN);
    lost_player = player;
    state = M_PADLOST;
    memset(held, 0, sizeof held);
}

static void update_join(void);
static void draw_join(void);
static void draw_pad_lost(void);
#endif

void menu_update(const bool *pressed, const bool *down)
{
    /* Sounds: moving the cursor, going into a screen or choosing, going
       back. (Changing an option sounds in change_option.) */
    menu_state was = state;
    int was_item = item, was_slot = slot, was_option = option, was_skill = skill_sel;
    int was_key = key_sel, was_mod = mod_sel;
    update_state(pressed, down);
    if (state != was)
        sound_start(NULL, pressed[KEY_ESCAPE] ? SFX_MENU_BACK : SFX_MENU_SELECT);
    else if (item != was_item || slot != was_slot || skill_sel != was_skill || key_sel != was_key || mod_sel != was_mod ||
             ((state == M_OPTIONS || state == M_SOUND || state == M_VIDEO || state == M_CONTROLS ||
               state == M_GAME || state == M_PAD || state == M_MULTI || state == M_HOST) &&
              option != was_option)) {
        sound_start(NULL, SFX_MENU_MOVE);
    }
}

static void update_state(const bool *pressed, const bool *down)
{
    pressed_keys = pressed;
    down_keys = down;
    tics++;
    for (int k = 0; k < KEY_COUNT; k++)
        held[k] = down[k] ? held[k] + 1 : 0;

    switch (state) {
    case M_CLOSED:
        break;
    case M_MAIN:
        if (pressed[KEY_ESCAPE]) {
            menu_close();
            break;
        }
        move_cursor(&item, numitems);
        if (accept())
            choose_item();
        break;
    case M_LOAD:
    case M_SAVE:
        if (pressed[KEY_ESCAPE]) {
            state = M_MAIN;
            break;
        }
        move_cursor(&slot, SAVE_SLOTS);
        if (accept()) {
            if (state == M_SAVE && slot_used[slot])
                state = M_CONFIRM_OVER;
            else if (state == M_SAVE)
                start_edit();
            else if (slot_used[slot] && game_in_level()) {
                state = M_CONFIRM_LOAD; /* (the game being played would be lost) */
            } else if (slot_used[slot]) {
                quick_slot = slot;
                game_load(slot);
            }
        }
        break;
    case M_EDIT:
        update_edit();
        break;
    case M_NETEDIT:
        update_netedit();
        break;
    case M_BROWSE:
        browse_poll();
        if (pressed[KEY_ESCAPE]) {
            browse_stop();
            multi_page();
            option = 3;
            break;
        }
        if (browse_count() > 0) {
            move_cursor(&browse_sel, browse_count());
            if (accept() && browse_game(browse_sel)) {
                browse_address(browse_game(browse_sel), settings.net_host, sizeof settings.net_host);
                browse_stop();
                if (game_net_join(settings.net_host))
                    break;
                multi_page();
                net_error_until = tics + 3 * GAME_TICK_HZ;
            }
        }
        break;
    case M_KICK:
        if (pressed[KEY_ESCAPE]) {
            menu_open();
            break;
        }
        kick_list();
        if (kick_count == 0) {
            menu_open(); /* (they all left) */
            break;
        }
        move_cursor(&kick_sel, kick_count);
        if (accept()) {
            sv_kick(kick_slots[kick_sel], true);
            kick_list();
            if (kick_count == 0)
                menu_open();
        }
        break;
#if FJ_SPLITSCREEN
    case M_JOIN:
        update_join();
        break;
    case M_PADLOST:
        if (split_lost() != lost_player)
            menu_close();
        else if (pressed[KEY_ESCAPE])
            menu_open();
        break;
#endif
    case M_MULTI:
    case M_HOST:
        if (pressed[KEY_ESCAPE]) {
            if (state == M_HOST) {
                multi_page();
                for (int i = 0; !FJ_CAN_HOST && i < numoptions; i++) /* (back on the way in) */
                    if (options[i] == OPT_NET_HOST)
                        option = i;
                if (FJ_CAN_HOST)
                    option = 1;
            } else {
                state = M_MAIN;
            }
            break;
        }
        move_cursor(&option, numoptions);
        if (hit(KEY_LEFT))
            change_net_option(-1);
        else if (hit(KEY_RIGHT) || accept())
            change_net_option(1);
        break;
    case M_MODS:
        if (pressed[KEY_ESCAPE]) {
            close_mods();
            break;
        }
        move_cursor(&mod_sel, mods_count());
        if (hit(KEY_LEFT) && mod_sel > 0) {
            mods_move(mod_sel, -1);
            mod_sel--;
            sound_start(NULL, SFX_MENU_CHANGE);
        } else if (hit(KEY_RIGHT) && mod_sel + 1 < mods_count()) {
            mods_move(mod_sel, 1);
            mod_sel++;
            sound_start(NULL, SFX_MENU_CHANGE);
        } else if (accept()) {
            mods_toggle(mod_sel);
            sound_start(NULL, SFX_MENU_CHANGE);
        }
        break;
    case M_OPTIONS:
        if (pressed[KEY_ESCAPE]) {
            state = M_MAIN;
            break;
        }
        move_cursor(&option, numoptions);
        if (hit(KEY_LEFT))
            change_option(-1);
        else if (hit(KEY_RIGHT) || accept())
            change_option(1);
        break;
    case M_SOUND:
    case M_VIDEO:
    case M_CONTROLS:
    case M_GAME:
    case M_PAD:
        if (pressed[KEY_ESCAPE] && state == M_PAD) {
            controls_page();
            option = numoptions - 1; /* the way in */
            break;
        }
        if (pressed[KEY_ESCAPE]) {
            /* Back to the options, on the entry for this page. */
            int from = state == M_VIDEO ? 0 : state == M_SOUND ? 1 : state == M_CONTROLS ? 2 : 3;
            choose_options();
            option = from;
            break;
        }
        move_cursor(&option, numoptions);
        if (hit(KEY_LEFT))
            change_option(-1);
        else if (hit(KEY_RIGHT) || accept())
            change_option(1);
        break;
    case M_KEYS:
        if (key_waiting) {
            int code = input_any_pressed();
            if (pressed[KEY_ESCAPE]) {
                key_waiting = false;
            } else if (code) {
                input_bind((action_t)key_sel, code);
                key_waiting = false;
                game_apply_settings();
                sound_start(NULL, SFX_MENU_CHANGE);
            }
            break;
        }
        if (pressed[KEY_ESCAPE]) {
            controls_page();
            break;
        }
        /* The actions, and after them "back to the defaults". */
        move_cursor(&key_sel, NUM_ACTIONS + 1);
        if (key_sel < key_top)
            key_top = key_sel;
        if (key_sel >= key_top + KEY_ROWS)
            key_top = key_sel - KEY_ROWS + 1;
        if (pressed[KEY_ENTER]) {
            if (key_sel < NUM_ACTIONS) {
                key_waiting = true;
            } else {
                input_default_bindings();
                game_apply_settings();
            }
            sound_start(NULL, SFX_MENU_CHANGE);
        } else if ((pressed[KEY_DELETE] || pressed[KEY_BACKSPACE]) && key_sel < NUM_ACTIONS) {
            input_unbind((action_t)key_sel);
            game_apply_settings();
            sound_start(NULL, SFX_MENU_CHANGE);
        }
        break;
    case M_CONFIRM_RES:
        if (pressed[KEY_ENTER])
            end_confirm(true);
        else if (pressed[KEY_ESCAPE] || --confirm_tics <= 0)
            end_confirm(false);
        break;
    case M_CONFIRM_NEW:
    case M_CONFIRM_QUIT:
        if (pressed[KEY_ESCAPE]) {
            state = M_MAIN;
        } else if (pressed[KEY_ENTER]) {
            if (state == M_CONFIRM_NEW && game_networked())
                game_net_leave();
            else if (state == M_CONFIRM_NEW)
                state = M_SKILL;
            else
                game_quit();
        }
        break;
    case M_CONFIRM_QSAVE:
    case M_CONFIRM_QLOAD:
        if (pressed[KEY_ESCAPE]) {
            menu_close();
        } else if (pressed[KEY_ENTER]) {
            bool save = state == M_CONFIRM_QSAVE;
            menu_close();
            if (save)
                game_save(quick_slot, slot_desc[quick_slot]);
            else
                game_load(quick_slot);
        }
        break;
    case M_CONFIRM_LOAD:
        if (pressed[KEY_ESCAPE]) {
            state = M_LOAD;
        } else if (pressed[KEY_ENTER]) {
            menu_close();
            quick_slot = slot;
            game_load(slot);
        }
        break;
    case M_CONFIRM_OVER:
        if (pressed[KEY_ESCAPE]) {
            state = M_SAVE;
        } else if (pressed[KEY_ENTER]) {
            state = M_SAVE;
            start_edit();
        }
        break;
    case M_SKILL:
        if (pressed[KEY_ESCAPE]) {
            state = M_MAIN;
            break;
        }
        move_cursor(&skill_sel, NUM_SKILLS);
        if (accept())
            game_new_game(skill_sel);
        break;
    case M_LEVELS:
        if (level_wait) { /* the buttons of the code are still down */
            level_wait = down[KEY_ENTER] || down[KEY_UP] || down[KEY_DOWN] || down[KEY_LEFT] ||
                         down[KEY_RIGHT] || down[KEY_ESCAPE];
            break;
        }
        if (pressed[KEY_ESCAPE]) {
            menu_close();
            break;
        }
        if (hit(KEY_UP))
            level_sel = (level_sel + num_levels - 1) % num_levels;
        if (hit(KEY_DOWN))
            level_sel = (level_sel + 1) % num_levels;
        if (hit(KEY_PGUP) || hit(KEY_LEFT))
            level_sel = level_sel - LEVEL_ROWS < 0 ? 0 : level_sel - LEVEL_ROWS;
        if (hit(KEY_PGDN) || hit(KEY_RIGHT))
            level_sel = level_sel + LEVEL_ROWS >= num_levels ? num_levels - 1 : level_sel + LEVEL_ROWS;
        if (level_top > level_sel)
            level_top = level_sel;
        if (level_top < level_sel - LEVEL_ROWS + 1)
            level_top = level_sel - LEVEL_ROWS + 1;
        if (accept()) {
            int to = level_sel + 1;
            menu_close();
            game_cheat_jump(to);
        }
        break;
    case M_SCORES:
        if (pressed[KEY_ESCAPE] || pressed[KEY_ENTER]) {
            close_scores();
            break;
        }
        if (hit(KEY_LEFT) || hit(KEY_RIGHT)) { /* the tables, then the achievements */
            const bool was = score_skill == NUM_SKILLS;
            score_skill = (score_skill + (hit(KEY_LEFT) ? NUM_SKILLS : 1)) % (NUM_SKILLS + 1);
            if (was != (score_skill == NUM_SKILLS))
                score_sel = score_top = 0;
        }
        if (hit(KEY_UP))
            score_sel--;
        if (hit(KEY_DOWN))
            score_sel++;
        if (hit(KEY_PGUP))
            score_sel -= SCORE_ROWS;
        if (hit(KEY_PGDN) || pressed[KEY_SPACE])
            score_sel += SCORE_ROWS;
        if (pressed[KEY_HOME])
            score_sel = 0;
        const int rows = score_skill == NUM_SKILLS ? ACH_COUNT : num_levels;
        if (pressed[KEY_END])
            score_sel = rows - 1;
        score_sel = score_sel < 0 ? 0 : score_sel >= rows ? rows - 1 : score_sel;
        if (score_top > score_sel)
            score_top = score_sel;
        if (score_top < score_sel - SCORE_ROWS + 1)
            score_top = score_sel - SCORE_ROWS + 1;
        break;
    case M_TEXT: {
        int line = font_line_height(FONT_SMALL);
        int page = 10 * line;
        if (pressed[KEY_ESCAPE] || pressed[KEY_ENTER]) {
            state = M_MAIN;
            break;
        }
        if (hit(KEY_UP))
            page_scroll -= line;
        if (hit(KEY_DOWN))
            page_scroll += line;
        if (hit(KEY_PGUP))
            page_scroll -= page;
        if (hit(KEY_PGDN) || pressed[KEY_SPACE])
            page_scroll += page;
        if (pressed[KEY_HOME])
            page_scroll = 0;
        if (pressed[KEY_END])
            page_scroll = page_max;
        if (page_scroll > page_max)
            page_scroll = page_max;
        if (page_scroll < 0)
            page_scroll = 0;
        break;
    }
    }
}

/* --- drawing ---------------------------------------------------------------------- */

static int nearest(const gfx_color *pal, int r, int g, int b)
{
    int best = 0;
    long best_d = -1;
    /* Not 255: with the hardware renderer that index is "nothing drawn here" over the 3D view,
       so a menu colour mapped to it would show the scene through (the skull's light parts). */
    for (int i = 0; i < 255; i++) {
        long dr = pal[i].r - r, dg = pal[i].g - g, db = pal[i].b - b;
        long d = 2 * dr * dr + 4 * dg * dg + 3 * db * db;
        if (best_d < 0 || d < best_d) {
            best_d = d;
            best = i;
        }
    }
    return best;
}

/* Rebuilds the color tables when the palette showing changes (only when
   going between the title and the game). */
static void map_palette(const gfx_color *pal)
{
    if (mapped && memcmp(pal, mapped_palette, sizeof mapped_palette) == 0)
        return;
    memcpy(mapped_palette, pal, sizeof mapped_palette);
    mapped = true;
    padicons_palette(pal);
    for (int i = 0; i < 256; i++)
        dim[i] = (uint8_t)nearest(pal, pal[i].r * 3 / 10, pal[i].g * 3 / 10, pal[i].b * 3 / 10);
    for (int i = 1; i < 256; i++)
        skull_map[i] = (uint8_t)nearest(pal, skull.palette[i].r, skull.palette[i].g,
                                        skull.palette[i].b);
    col_light = (uint8_t)nearest(pal, 200, 200, 200);
    col_bar = (uint8_t)nearest(pal, 40, 70, 96);
    col_dark = (uint8_t)nearest(pal, 60, 60, 60);
}

/* Darkens a box of the screen, so text over it reads well. */
static void dim_box(int x, int y, int w, int h)
{
    gfx_remap_rect(x, y, w, h, dim);
}

static void fill_box(int x, int y, int w, int h, uint8_t color)
{
    gfx_fill_rect(x, y, w, h, color);
}

/* The skull, centred on the row at y (its middle). */
static void draw_skull(int x, int y)
{
    gfx_draw(x, y - skull.height / 2, skull.width, skull.height, skull.pixels, skull.width,
             skull_map, 0);
}

static text_id item_text(item_id id)
{
    static const text_id texts[] = {
        TXT_MENU_RESUME, TXT_MENU_NEW, TXT_MENU_MULTI, TXT_MENU_LOAD, TXT_MENU_SAVE,
        TXT_MENU_OPTIONS, TXT_MENU_HELP, TXT_MENU_STORY, TXT_MENU_SCORES, TXT_MENU_QUIT, TXT_MENU_KICK
    };
    if (id == ITEM_NEW && game_networked())
        return TXT_MENU_EXIT;
    return texts[id];
}

static void draw_heading(int y, text_id text)
{
    int w = font_width(FONT_MEDIUM, T(text));
    dim_box((SCREEN_W - w) / 2 - 8, y - 5, w + 16, font_cap_height(FONT_MEDIUM) + 10);
    font_draw_centered(FONT_MEDIUM, y, T(text), TINT_GOLD);
}

static void draw_main(void)
{
    int width = 0;
    for (int i = 0; i < numitems; i++) {
        int w = font_width(FONT_MEDIUM, T(item_text(items[i])));
        if (w > width)
            width = w;
    }
    int cap = font_cap_height(FONT_MEDIUM);
    /* A long list closes up, to stay under the logo. */
    int step = numitems > 7 ? ITEM_STEP - 2 : ITEM_STEP;
    int height = numitems * step;
    int x = (SCREEN_W - width) / 2 + 12;
    int y = SCREEN_H - height - 12; /* low, under the logo on the title */
    dim_box(x - 36, y - 8, width + 52, height + 12);
    for (int i = 0; i < numitems; i++) {
        int iy = y + i * step;
        bool off = items[i] == ITEM_SAVE && !game_can_save();
        tint_id tint = off ? TINT_GRAY : i == item ? TINT_GOLD : TINT_CHROME;
        font_draw(FONT_MEDIUM, x, iy, T(item_text(items[i])), tint);
        if (i == item)
            draw_skull(x - 30, iy + cap / 2);
    }
    if (game_net_hosting() && upnp_address()[0]) { /* (where friends join from outside: it stays at hand) */
        char at[64];
        snprintf(at, sizeof at, "INTERNET: %s", upnp_address());
        font_draw_centered(FONT_SMALL, SCREEN_H - font_line_height(FONT_SMALL), at, TINT_GOLD); /* (the messages have the top) */
    }
}

static void draw_skill(void)
{
    static const text_id names[NUM_SKILLS] = { TXT_SKILL_EASY, TXT_SKILL_NORMAL, TXT_SKILL_HARD };
    static const text_id infos[NUM_SKILLS] = { TXT_SKILL_EASY_INFO, TXT_SKILL_NORMAL_INFO,
                                               TXT_SKILL_HARD_INFO };
    int width = 0;
    for (int i = 0; i < NUM_SKILLS; i++) {
        int w = font_width(FONT_MEDIUM, T(names[i]));
        if (w > width)
            width = w;
    }
    int cap = font_cap_height(FONT_MEDIUM);
    int x = (SCREEN_W - width) / 2 + 12, y = 52;
    draw_heading(20, TXT_MENU_SKILL);
    dim_box(x - 36, y - 8, width + 52, NUM_SKILLS * ITEM_STEP + 12);
    for (int i = 0; i < NUM_SKILLS; i++) {
        int iy = y + i * ITEM_STEP;
        font_draw(FONT_MEDIUM, x, iy, T(names[i]), i == skill_sel ? TINT_GOLD : TINT_CHROME);
        if (i == skill_sel)
            draw_skull(x - 30, iy + cap / 2);
    }
    /* What the highlighted one does. */
    dim_box(16, 118, SCREEN_W - 32, 62);
    font_draw_wrapped(FONT_SMALL, 24, 124, SCREEN_W - 48, T(infos[skill_sel]), TINT_CHROME);
    padhint_draw_centered(FONT_SMALL, 189, T(TXT_SKILL_HINT), TINT_GRAY);
}

static void draw_netedit(void)
{
    draw_heading(24, TXT_MENU_MULTI);
    dim_box(16, 70, SCREEN_W - 32, 50);
    font_draw_centered(FONT_SMALL, 76, T(net_target_label), TINT_GRAY);
    char line[64];
    if (plat_has_keyboard())
        snprintf(line, sizeof line, "%s%s", netedit, (tics / BLINK) % 2 ? "_" : " ");
    else /* the character that the d-pad has picked, in brackets */
        snprintf(line, sizeof line, "%s[%c]", netedit, textpad_char(&netpad));
    font_draw_centered(FONT_MEDIUM, 94, line, TINT_GOLD);
    if (plat_osk_available() && input_pad()->real)
        draw_osk_hint(130);
}

static void draw_browse(void)
{
    draw_heading(24, TXT_OPT_NET_FIND);
    dim_box(16, 52, SCREEN_W - 32, 130);
    int n = browse_count();
    if (n == 0)
        font_draw_centered(FONT_MEDIUM, 100, T(TXT_NET_SEARCHING), TINT_GRAY);
    int cap = font_cap_height(FONT_MEDIUM);
    for (int i = 0; i < n; i++) {
        const net_game_t *g = browse_game(i);
        int y = 60 + i * 15;
        char info[32];
        snprintf(info, sizeof info, "%d/%d %s", g->players, g->max, T(g->mode ? TXT_OPT_NET_DEATHMATCH : TXT_OPT_NET_COOP));
        font_draw(FONT_MEDIUM, 40, y, g->name[0] ? g->name : "?", i == browse_sel ? TINT_GOLD : TINT_CHROME);
        font_draw(FONT_MEDIUM, SCREEN_W - 24 - font_width(FONT_MEDIUM, info), y, info, TINT_RED);
        if (i == browse_sel)
            draw_skull(12, y + cap / 2);
    }
}

static void draw_kick(void)
{
    draw_heading(24, TXT_MENU_KICK);
    dim_box(16, 52, SCREEN_W - 32, 130);
    int cap = font_cap_height(FONT_MEDIUM);
    for (int i = 0; i < kick_count; i++) {
        int y = 60 + i * 15;
        const char *name = sv_guest_name(kick_slots[i]);
        font_draw(FONT_MEDIUM, 40, y, name && name[0] ? name : "?", i == kick_sel ? TINT_GOLD : TINT_CHROME);
        if (i == kick_sel)
            draw_skull(12, y + cap / 2);
    }
}

static void draw_right(int x, int y, const char *text, tint_id tint);

/* The mods, in their order: the later ones go over the earlier. */
/* Small text centred, broken at spaces to fit `width` (two lines at most); returns where the next goes. */
static int draw_centered_lines(int y, int width, const char *text, tint_id tint)
{
    char line[128];
    for (int n = 0; n < 2 && *text; n++) {
        snprintf(line, sizeof line, "%s", text);
        size_t len = strlen(line);
        while (font_width(FONT_SMALL, line) > width) {
            char *space = strrchr(line, ' ');
            if (space)
                *space = '\0';
            else
                line[strlen(line) - 1] = '\0';
            len = strlen(line);
        }
        font_draw_centered(FONT_SMALL, y, line, tint);
        text += len;
        while (*text == ' ')
            text++;
        y += font_line_height(FONT_SMALL);
    }
    return y;
}

/* On the glass of the arcade monitor: x 48..272. */
static void draw_mods(void)
{
    enum { LEFT = 48, WIDTH = 224, ROW_Y = 42, ROW_H = 12 };
    if (monitor.pixels) {
        gfx_clear((uint8_t)nearest(monitor.palette, 0, 0, 0));
        gfx_blit((SCREEN_W - monitor.width) / 2, (SCREEN_H - monitor.height) / 2, monitor.width,
                 monitor.height, monitor.pixels);
    } else {
        gfx_clear(COL_PANEL);
    }
    font_draw_centered(FONT_MEDIUM, 22, T(TXT_OPT_MODS), TINT_GOLD);
    int top = mod_sel >= MOD_ROWS ? mod_sel - MOD_ROWS + 1 : 0;
    for (int i = top; i < mods_count() && i < top + MOD_ROWS; i++) {
        const mod_t *m = mods_get(i);
        int y = ROW_Y + (i - top) * ROW_H;
        tint_id tint = i == mod_sel ? TINT_GOLD : m->on ? TINT_CHROME : TINT_GRAY;
        if (i == mod_sel)
            fill_box(LEFT, y - 2, WIDTH, ROW_H, col_bar);
        char name[sizeof m->name];
        snprintf(name, sizeof name, "%s", m->name);
        while (name[0] && font_width(FONT_SMALL, name) > WIDTH - 40) /* (room for on/off) */
            name[strlen(name) - 1] = '\0';
        font_draw(FONT_SMALL, LEFT + 4, y, name, tint);
        draw_right(LEFT + WIDTH - 4, y, T(m->on ? TXT_OPT_ON : TXT_OPT_OFF), m->on ? TINT_RED : TINT_GRAY);
    }
    const mod_t *m = mods_get(mod_sel);
    draw_centered_lines(116, WIDTH, m->description, TINT_CHROME);
    draw_centered_lines(137, WIDTH, m->author, TINT_GRAY);
    /* One note at a time (the title screen says the memory one too). */
    if (mods_changed() || mods_short_of_memory())
        draw_centered_lines(149, WIDTH, T(mods_changed() ? TXT_MODS_RESTART : TXT_MODS_MEMORY), TINT_RED);
    padhint_draw_centered(FONT_SMALL, 170, T(TXT_MODS_HINT), TINT_GRAY);
}

static void draw_osk_hint(int y)
{
    const char *hint = T(TXT_MENU_OSK_HINT);
    int w = padhint_width(FONT_SMALL, hint);
    dim_box((SCREEN_W - w) / 2 - 6, y, w + 12, font_cap_height(FONT_SMALL) + 8);
    padhint_draw_centered(FONT_SMALL, y + 4, hint, TINT_CHROME);
}

/* The name as the system's keyboard has it, high up: the keyboard covers the bottom of the screen. */
static void draw_osk_text(void)
{
    char line[64];
    snprintf(line, sizeof line, "%s_", state == M_EDIT ? edit : netedit);
    dim_box(16, 8, SCREEN_W - 32, 30);
    fill_box(16, 8, SCREEN_W - 32, 1, col_light);
    font_draw_centered(FONT_MEDIUM, 16, line, TINT_GOLD);
}

static void draw_slots(void)
{
    char buf[32];
    int cap = font_cap_height(FONT_SMALL);
    draw_heading(24, state == M_LOAD ? TXT_MENU_LOAD : TXT_MENU_SAVE);
    for (int i = 0; i < SAVE_SLOTS; i++) {
        int y = 54 + i * SLOT_STEP;
        int bx = 60, bw = 220, bh = cap + 8;
        dim_box(bx, y - 4, bw, bh);
        fill_box(bx, y - 4, bw, 1, col_dark);
        fill_box(bx, y - 4 + bh - 1, bw, 1, col_dark);
        bool editing = state == M_EDIT && i == slot;
        if (editing) {
            int end = font_draw(FONT_SMALL, bx + 6, y, edit, TINT_GOLD);
            if (pad_typing()) { /* the character the d-pad has picked, in brackets */
                char pick[4];
                snprintf(pick, sizeof pick, "[%c]", textpad_char(&savepad));
                font_draw(FONT_SMALL, end + 1, y, pick, TINT_CHROME);
            } else if ((tics / BLINK) % 2 == 0) {
                font_draw(FONT_SMALL, end + 1, y, "_", TINT_GOLD);
            }
        } else if (slot_used[i]) {
            font_draw(FONT_SMALL, bx + 6, y, slot_desc[i], i == slot ? TINT_GOLD : TINT_CHROME);
        } else {
            font_draw(FONT_SMALL, bx + 6, y, T(TXT_MENU_EMPTY), TINT_GRAY);
        }
        if (slot_used[i] && !editing) {
            snprintf(buf, sizeof buf, T(TXT_MENU_SLOT_LEVEL), slot_level[i]);
            font_draw(FONT_SMALL, bx + bw - 6 - font_width(FONT_SMALL, buf), y, buf, TINT_GRAY);
        }
        if (i == slot)
            draw_skull(bx - 28, y + cap / 2);
    }
    if (state == M_EDIT) {
        const char *hint = T(pad_typing() ? TXT_MENU_SAVE_HINT_PAD : TXT_MENU_SAVE_HINT);
        int w = padhint_width(FONT_SMALL, hint);
        if (pad_typing()) { /* how the letters are picked, over it */
            const char *how = T(TXT_MENU_TYPE_PAD);
            int hw = font_width(FONT_SMALL, how);
            dim_box((SCREEN_W - hw) / 2 - 6, 164, hw + 12, cap + 6);
            font_draw_centered(FONT_SMALL, 167, how, TINT_GRAY);
        }
        if (plat_osk_available() && input_pad()->real)
            draw_osk_hint(150);
        dim_box((SCREEN_W - w) / 2 - 6, 176, w + 12, cap + 8);
        padhint_draw_centered(FONT_SMALL, 180, hint, TINT_CHROME);
    }
}

static const char *device_name(music_device d)
{
    switch (d) {
    case MUS_AUTO:      return T(TXT_OPT_MUSIC_AUTO);
    case MUS_MIDI:      return T(TXT_OPT_MUSIC_MIDI);
    case MUS_SOUNDFONT: return "SOUNDFONT";
    case MUS_AWE32:     return "AWE32";
    case MUS_OPL3:      return "OPL3";
    case MUS_OPL2:      return "OPL2";
    case MUS_MPU401:    return "MPU-401";
    case MUS_OPL2LPT:   return "OPL2LPT";
    case MUS_OPL3LPT:   return "OPL3LPT";
    case MUS_GUS:       return "GUS";
    case MUS_MT32:      return "MT-32";
#ifdef FJ_WAVE_NAME
    case MUS_WAVE:      return FJ_WAVE_NAME;
#endif
    default:            return T(TXT_OPT_OFF);
    }
}

static const char *option_value(option_id id)
{
    static char buf[40];
    static const text_id details[DETAIL_COUNT] = {
        TXT_OPT_DETAIL_HIGH, TXT_OPT_DETAIL_LOW, TXT_OPT_DETAIL_POTATO
    };
    bool on = false;
    switch (id) {
    case OPT_DETAIL:
        return T(details[settings.detail]);
    case OPT_MARKS: {
        static const text_id names[MARKS_COUNT] = {
            TXT_OPT_OFF, TXT_OPT_MARKS_LOW, TXT_OPT_MARKS_NORMAL, TXT_OPT_MARKS_HIGH
        };
        return T(names[settings.marks]);
    }
    case OPT_RUN:
        on = settings.always_run;
        break;
    case OPT_FPS:
        on = settings.show_fps;
        break;
    case OPT_MAP_HINTS:
        on = settings.map_hints;
        break;
    case OPT_FULLSCREEN:
        on = settings.fullscreen;
        break;
    case OPT_VIDEO_SETUP:
    case OPT_CONTROLS_SETUP:
    case OPT_GAME_SETUP:
    case OPT_KEYS:
    case OPT_PAD_SETUP:
    case OPT_MODS:
        return "";
    case OPT_PAD_LOOK:
        snprintf(buf, sizeof buf, "%d", settings.pad_look);
        return buf;
    case OPT_PAD_INVERT:
        on = settings.pad_invert;
        break;
    case OPT_PAD_STICKS:
        return T(settings.pad_swap ? TXT_OPT_STICKS_SWAPPED : TXT_OPT_STICKS_NORMAL);
    case OPT_PAD_DEADZONE:
        snprintf(buf, sizeof buf, "%d%%", settings.pad_deadzone * 5);
        return buf;
    case OPT_GAMEPAD:
        on = settings.gamepad;
        break;
    case OPT_KBD_MOUSE:
        on = settings.kbd_mouse;
        break;
    case OPT_TOUCH:
        on = settings.touch_controls;
        break;
    case OPT_PAD_LIGHT:
        on = settings.pad_light;
        break;
    case OPT_MOTION_AIM:
        on = settings.motion_aim;
        break;
    case OPT_RUMBLE:
        on = settings.rumble;
        break;
    case OPT_PAD_SENSITIVITY:
        snprintf(buf, sizeof buf, "%d", settings.pad_sensitivity);
        return buf;
    case OPT_AUTO_AIM:
        on = settings.auto_aim;
        break;
    case OPT_AUTO_SWITCH:
        on = settings.auto_switch;
        break;
    case OPT_BLOOD:
        on = settings.blood;
        break;
    case OPT_CROSSHAIR_COLOR: {
        static const text_id names[NUM_CROSSHAIR_COLORS] = {
            TXT_COLOR_WHITE, TXT_COLOR_GREEN, TXT_COLOR_RED, TXT_COLOR_YELLOW, TXT_COLOR_CYAN
        };
        return T(names[settings.crosshair_color]);
    }
    case OPT_GAMMA:
        if (!settings.gamma)
            return T(TXT_OPT_OFF);
        snprintf(buf, sizeof buf, "%d", settings.gamma);
        return buf;
    case OPT_FOV:
        snprintf(buf, sizeof buf, "%d", settings.fov);
        return buf;
    case OPT_VSYNC:
        on = settings.vsync;
        break;
    case OPT_FLOORS:
        on = settings.floor_textures;
        break;
    case OPT_WALLS:
        on = settings.wall_textures;
        break;
    case OPT_RENDERER:
        return T(settings.hardware ? TXT_OPT_RENDERER_HW : TXT_OPT_RENDERER_SW);
    case OPT_GPU_API: {
        const char *now = plat_gpu_api();
        if (!settings.gpu_api[0] || strcmp(settings.gpu_api, now) != 0)
            return T(TXT_OPT_GPU_API_AUTO);
        static const struct { const char *id, *name; } names[] = {
            { "vulkan", "VULKAN" }, { "direct3d12", "DIRECT3D 12" }, { "metal", "METAL" }
        };
        for (int i = 0; i < 3; i++)
            if (strcmp(now, names[i].id) == 0)
                return names[i].name;
        return now;
    }
    case OPT_TEXTURES:
        if (FJ_GPU_SMOOTH_ONLY)
            return T(settings.smooth_textures ? TXT_OPT_TEXTURES_SMOOTH : TXT_OPT_TEXTURES_CRISP);
        return T(settings.textures == 2   ? TXT_OPT_TEXTURES_SMOOTH
                 : settings.textures == 1 ? TXT_OPT_TEXTURES_BALANCED
                                          : TXT_OPT_TEXTURES_CRISP);
    case OPT_MIPMAPS:
        on = settings.mipmaps;
        break;
    case OPT_EFFECTS:
        on = settings.effects;
        break;
    case OPT_ANTIALIAS:
        on = settings.antialias;
        break;
    case OPT_MOTION:
        on = settings.motion_blur;
        break;
    case OPT_3D:
        on = settings.stereo3d;
        break;
    case OPT_FPS_CAP:
        if (!settings.fps_cap)
            return T(TXT_OPT_OFF);
        snprintf(buf, sizeof buf, "%d", settings.fps_cap);
        return buf;
    case OPT_VOICE_VOLUME:
        snprintf(buf, sizeof buf, "%d", settings.voice_volume);
        return buf;
    case OPT_SUBTITLES:
        on = settings.subtitles;
        break;
    case OPT_MOUSE:
        on = settings.mouse;
        break;
    case OPT_MOUSE_LOOK:
        on = settings.mouse_look;
        break;
    case OPT_SENSITIVITY:
        snprintf(buf, sizeof buf, "%d", settings.mouse_sensitivity);
        return buf;
    case OPT_MOUSE_INVERT:
        on = settings.mouse_invert;
        break;
    case OPT_CROSSHAIR: {
        static const text_id names[NUM_CROSSHAIRS] = {
            TXT_OPT_OFF, TXT_CROSSHAIR_CROSS, TXT_CROSSHAIR_DOT, TXT_CROSSHAIR_RING,
            TXT_CROSSHAIR_X
        };
        return T(names[settings.crosshair]);
    }
    case OPT_RESOLUTION: {
        if (settings.resolution == RES_ADAPTIVE)
            return T(TXT_OPT_RES_ADAPTIVE);
        int w, h;
        plat_res_size(settings.resolution, &w, &h);
        snprintf(buf, sizeof buf, "%dX%d", w, h);
        return buf;
    }
    case OPT_TV_MODE:
        return settings.tv_mode == 1 ? "50 HZ" : settings.tv_mode == 2 ? "60 HZ" : T(TXT_OPT_GPU_API_AUTO);
    case OPT_HUD_SCALE: {
        static const text_id scales[UI_SCALE_COUNT] = {
            TXT_OPT_SCALE_NONE, TXT_OPT_SCALE_INTEGER, TXT_OPT_SCALE_EXACT
        };
        return T(scales[settings.hud_scale]);
    }
    case OPT_MUSIC:
        if (settings.music_device == MUS_AUTO) {
            /* Auto: say what it found. */
            snprintf(buf, sizeof buf, "%s (%s)", device_name(MUS_AUTO),
                     device_name(music_device_playing()));
            return buf;
        }
        if (settings.music_device != MUS_NONE && music_device_playing() == MUS_NONE) {
            snprintf(buf, sizeof buf, "%s (%s)", device_name((music_device)settings.music_device),
                     T(TXT_OPT_OFF));
            return buf;
        }
        return device_name((music_device)settings.music_device);
    case OPT_MUSIC_VOLUME:
        snprintf(buf, sizeof buf, "%d", settings.music_volume);
        return buf;
    case OPT_SOUND_SETUP:
        return "";
    case OPT_SOUND: {
        const char *name = sound_device_name();
        if (!name)
            return T(TXT_OPT_SOUND_NONE);
        if (!settings.sound_on)
            return T(TXT_OPT_OFF);
        if (!sound_active()) {
            snprintf(buf, sizeof buf, "%s (%s)", name[0] ? name : T(TXT_OPT_ON), T(TXT_OPT_OFF));
            return buf;
        }
        return name[0] ? name : T(TXT_OPT_ON); /* the card's name on DOS */
    }
    case OPT_SOUND_VOLUME:
        snprintf(buf, sizeof buf, "%d", settings.sound_volume);
        return buf;
    case OPT_SOUND_CHANNELS:
        snprintf(buf, sizeof buf, "%d", settings.sound_channels);
        return buf;
    case OPT_SOUND_RATE:
        snprintf(buf, sizeof buf, "%d HZ", settings.sound_rate);
        return buf;
    case OPT_SOUND_STEREO:
        on = settings.sound_stereo;
        break;
    case OPT_FRANKIE:
        on = settings.frankie;
        break;
    case OPT_LANGUAGE:
        return T(TXT_LANGUAGE_NAME);
    case OPT_NET_NAME:
        return settings.net_name;
    case OPT_NET_COLOR:
        snprintf(buf, sizeof buf, "%d", settings.net_color + 1);
        return buf;
    case OPT_NET_LINK:
        if (!settings.net_com)
            return "IPX";
        snprintf(buf, sizeof buf, "COM%d", settings.net_com);
        return buf;
    case OPT_NET_ADDRESS:
        return settings.net_host[0] ? settings.net_host : "-";
    case OPT_NET_PASSWORD: { /* (stars: someone may be looking over a shoulder) */
        size_t n = strlen(settings.net_password);
        memset(buf, '*', n);
        buf[n] = 0;
        return n ? buf : "-";
    }
    case OPT_NET_JOIN:
    case OPT_NET_HOST:
    case OPT_NET_START:
    case OPT_NET_FIND:
        return "";
    case OPT_NET_MODE:
        return T(host.deathmatch ? TXT_OPT_NET_DEATHMATCH : TXT_OPT_NET_COOP);
    case OPT_NET_PLAYERS:
        snprintf(buf, sizeof buf, "%d", host.players);
        return buf;
    case OPT_NET_SKILL: {
        static const text_id names[NUM_SKILLS] = { TXT_SKILL_EASY, TXT_SKILL_NORMAL, TXT_SKILL_HARD };
        return T(names[host.skill]);
    }
    case OPT_NET_RESPAWN: {
        static const text_id names[] = { TXT_OPT_NET_RESPAWN_KEY, TXT_OPT_NET_RESPAWN_DELAY, TXT_OPT_NET_RESPAWN_LEVEL };
        return T(names[host.respawn]);
    }
    case OPT_NET_DELAY:
        snprintf(buf, sizeof buf, "%d S", host_delays[host.delay]);
        return buf;
    case OPT_NET_TIME:
        if (!host_times[host.time])
            return T(TXT_OPT_OFF);
        snprintf(buf, sizeof buf, "%d MIN", host_times[host.time]);
        return buf;
    case OPT_NET_FRAGS:
        if (!host_frags[host.frags])
            return T(TXT_OPT_OFF);
        snprintf(buf, sizeof buf, "%d", host_frags[host.frags]);
        return buf;
    case OPT_NET_BOTS:
        snprintf(buf, sizeof buf, "%d", host.bots);
        return buf;
    case OPT_NET_BOT_SKILL: {
        static const text_id names[] = { TXT_OPT_NET_BOT_EASY, TXT_OPT_NET_BOT_NORMAL, TXT_OPT_NET_BOT_HARD };
        return T(names[host.bot_skill]);
    }
    case OPT_NET_MAP:
        snprintf(buf, sizeof buf, "%s", dm_map_name(host.map));
        return buf;
    case OPT_NET_FF:
        on = host.friendly_fire;
        break;
    case OPT_NET_BOT_CHATTER:
        on = host.bot_chatter;
        break;
    case OPT_NET_UPNP:
        on = settings.net_upnp;
        break;
#if FJ_SPLITSCREEN
    case OPT_SPLIT_VIEWS:
        return T(settings.split_side ? TXT_SPLIT_SIDE : TXT_SPLIT_STACKED);
    case OPT_SPLIT:
        return "";
#endif
    default:
        break;
    }
    return T(on ? TXT_OPT_ON : TXT_OPT_OFF);
}

static void draw_options(void)
{
    static const text_id labels[NUM_OPTIONS] = {
        TXT_OPT_DETAIL, TXT_OPT_RUN, TXT_OPT_FPS, TXT_OPT_FULLSCREEN, TXT_OPT_SOUND_SETUP,
        TXT_OPT_MUSIC, TXT_OPT_MUSIC_VOLUME, TXT_OPT_SOUND, TXT_OPT_SOUND_VOLUME,
        TXT_OPT_SOUND_CHANNELS, TXT_OPT_SOUND_RATE, TXT_OPT_SOUND_STEREO, TXT_OPT_VIDEO_SETUP,
        TXT_OPT_RESOLUTION, TXT_OPT_TV_MODE, TXT_OPT_HUD_SCALE, TXT_OPT_LANGUAGE, TXT_OPT_MODS, TXT_OPT_CONTROLS_SETUP,
        TXT_OPT_MOUSE, TXT_OPT_MOUSE_LOOK, TXT_OPT_SENSITIVITY, TXT_OPT_MOUSE_INVERT,
        TXT_OPT_CROSSHAIR, TXT_OPT_FRANKIE, TXT_OPT_GAME_SETUP, TXT_OPT_KEYS, TXT_OPT_GAMEPAD,
        TXT_OPT_PAD_SENSITIVITY, TXT_OPT_AUTO_AIM, TXT_OPT_AUTO_SWITCH, TXT_OPT_CROSSHAIR_COLOR,
        TXT_OPT_BLOOD, TXT_OPT_MAP_HINTS, TXT_OPT_GAMMA, TXT_OPT_FOV, TXT_OPT_VSYNC, TXT_OPT_FPS_CAP,
        TXT_OPT_VOICE_VOLUME, TXT_OPT_SUBTITLES, TXT_OPT_MARKS, TXT_OPT_RUMBLE, TXT_OPT_MOTION_AIM, TXT_OPT_KBD_MOUSE, TXT_OPT_TOUCH, TXT_OPT_PAD_LIGHT,
        TXT_OPT_PAD_SETUP, TXT_OPT_PAD_LOOK, TXT_OPT_PAD_INVERT, TXT_OPT_PAD_STICKS,
        TXT_OPT_PAD_DEADZONE, TXT_OPT_FLOORS, TXT_OPT_WALLS, TXT_OPT_RENDERER, TXT_OPT_GPU_API, TXT_OPT_TEXTURES, TXT_OPT_MIPMAPS,
        TXT_OPT_EFFECTS, TXT_OPT_ANTIALIAS, TXT_OPT_MOTION, TXT_OPT_3D,
        TXT_OPT_NET_NAME, TXT_OPT_NET_COLOR, TXT_OPT_NET_LINK, TXT_OPT_NET_FIND, TXT_OPT_NET_ADDRESS, TXT_OPT_NET_PASSWORD, TXT_OPT_NET_JOIN, TXT_OPT_NET_HOST, TXT_OPT_NET_MODE,
        TXT_OPT_NET_PLAYERS, TXT_MENU_SKILL, TXT_OPT_NET_RESPAWN, TXT_OPT_NET_DELAY, TXT_OPT_NET_TIME,
        TXT_OPT_NET_FRAGS, TXT_OPT_NET_MAP, TXT_OPT_NET_FF, TXT_OPT_NET_BOTS, TXT_OPT_NET_BOT_SKILL, TXT_OPT_NET_BOT_CHATTER, TXT_OPT_NET_UPNP, TXT_OPT_NET_START, TXT_OPT_SPLIT, TXT_OPT_SPLIT_VIEWS
    };
    int cap = font_cap_height(FONT_MEDIUM);
    int x = 38, right = SCREEN_W - 10;
    /* The longer pages have their rows closer together, so they fit above
       the status bar, and the longest scroll. */
    int rows = numoptions > OPTION_ROWS ? OPTION_ROWS : numoptions;
    int top = option >= rows ? option - rows + 1 : 0;
    int step = rows > 7 ? 15 : rows > 5 ? 16 : ITEM_STEP;
    int y = rows > 7 ? 47 : rows > 5 ? 52 : 64;
    draw_heading(24, state == M_SOUND ? TXT_MENU_SOUND
                     : state == M_VIDEO ? TXT_MENU_VIDEO
                     : state == M_CONTROLS ? TXT_MENU_CONTROLS
                     : state == M_PAD ? TXT_MENU_GAMEPAD
                     : state == M_GAME ? TXT_MENU_GAME
                     : state == M_MULTI ? TXT_MENU_MULTI
                     : state == M_HOST ? (host.split ? TXT_OPT_SPLIT : FJ_CAN_HOST ? TXT_OPT_NET_HOST : TXT_OPT_NET_SOLO)
                     : TXT_MENU_OPTIONS);
    dim_box(x - 36, y - 8, right - x + 44, rows * step + 12);
    if (numoptions > rows) {
        int track = rows * step;
        fill_box(right + 3, y - 2, 3, track, col_dark);
        fill_box(right + 3, y - 2 + track * top / numoptions, 3, track * rows / numoptions,
                 col_light);
    }
    if ((state == M_MULTI || state == M_HOST) && (int)(net_error_until - tics) > 0)
        font_draw_centered(FONT_SMALL, SCREEN_H - 26, T(TXT_NET_FAILED), TINT_RED);
    for (int row = 0; row < rows; row++) {
        int i = top + row;
        int iy = y + row * step;
        const char *value = option_value(options[i]);
        font_draw(FONT_MEDIUM, x, iy, T(!FJ_CAN_HOST && options[i] == OPT_NET_HOST ? TXT_OPT_NET_SOLO : labels[options[i]]), i == option ? TINT_GOLD : TINT_CHROME);
        font_draw(FONT_MEDIUM, right - font_width(FONT_MEDIUM, value), iy, value, TINT_RED);
        if (options[i] == OPT_NET_COLOR) { /* a swatch of the uniform */
            /* The colour tables are the game palette's (the uniform's reds turn): find the red there, turn it,
               and show what comes out in whatever palette the menu is drawn in (the title's is another). */
            int sw = nearest(gfx_base_palette, 211, 31, 31);
            const gfx_color *c = &gfx_base_palette[r_player_color(settings.net_color, sw) & 255];
            fill_box(right - font_width(FONT_MEDIUM, value) - 16, iy + cap / 2 - 4, 12, 8,
                     (uint8_t)nearest(mapped_palette, c->r, c->g, c->b));
        }
        if (options[i] == OPT_PAD_STICKS) /* the one that moves */
            padicon_stick(right - font_width(FONT_MEDIUM, value) - PADICON_H - 4,
                          iy + cap / 2 - PADICON_H / 2, settings.pad_swap);
        if (i == option)
            draw_skull(x - 30, iy + cap / 2);
    }
}

#define QUESTION_LINES 4
#define LINE_BYTES     96

/* Breaks text at spaces into lines no wider than `width`; how many. */
static int wrap(const char *text, int width, char lines[][LINE_BYTES])
{
    int n = 0;
    while (*text && n < QUESTION_LINES) {
        size_t fit = 0, end = 0;
        while (text[end]) {
            /* One word more. */
            while (text[end] == ' ')
                end++;
            while (text[end] && text[end] != ' ')
                end++;
            if (end >= LINE_BYTES)
                break;
            memcpy(lines[n], text, end);
            lines[n][end] = '\0';
            if (fit && font_width(FONT_SMALL, lines[n]) > width)
                break;
            fit = end;
        }
        if (!fit) /* one endless word */
            fit = strlen(text) < LINE_BYTES ? strlen(text) : LINE_BYTES - 1;
        memcpy(lines[n], text, fit);
        lines[n++][fit] = '\0';
        text += fit;
        while (*text == ' ')
            text++;
    }
    return n;
}

static const char *quit_text(void)
{
    char key[24];
    snprintf(key, sizeof key, "quit.%02d", quit_message + 1);
    const char *text = lang_get(key);
    return text ? text : T(TXT_MENU_CONFIRM_QUIT);
}

static void draw_confirm(void)
{
    const char *question = state == M_CONFIRM_NEW ? T(game_networked() ? TXT_MENU_CONFIRM_EXIT : TXT_MENU_CONFIRM_NEW)
                         : state == M_CONFIRM_QSAVE ? T(TXT_MENU_CONFIRM_QSAVE)
                         : state == M_CONFIRM_QLOAD ? T(TXT_MENU_CONFIRM_QLOAD)
                         : state == M_CONFIRM_LOAD ? T(TXT_MENU_CONFIRM_LOAD)
                         : state == M_CONFIRM_OVER ? T(TXT_MENU_CONFIRM_OVER)
                         : quit_text();
    /* A quick save or load names the game it is about. */
    const char *name = state == M_CONFIRM_QSAVE || state == M_CONFIRM_QLOAD ? slot_desc[quick_slot]
                       : state == M_CONFIRM_LOAD || state == M_CONFIRM_OVER ? slot_desc[slot] : NULL;
    const char *answer = T(TXT_MENU_YES_NO);
    char lines[QUESTION_LINES][LINE_BYTES];
    int n = wrap(question, SCREEN_W - 40, lines);
    int w = padhint_width(FONT_SMALL, answer);
    for (int i = 0; i < n; i++)
        if (font_width(FONT_SMALL, lines[i]) > w)
            w = font_width(FONT_SMALL, lines[i]);
    if (name && font_width(FONT_SMALL, name) > w)
        w = font_width(FONT_SMALL, name);
    int extra = name ? 16 : 0;
    int step = font_line_height(FONT_SMALL) + 2;
    int more = (n - 1) * step; /* the question's lines after the first */
    int y = 90 - more / 2;
    dim_box((SCREEN_W - w) / 2 - 12, y - 10, w + 24, 40 + extra + more);
    for (int i = 0; i < n; i++)
        font_draw_centered(FONT_SMALL, y + i * step, lines[i], TINT_CHROME);
    if (name)
        font_draw_centered(FONT_SMALL, y + more + 16, name, TINT_RED);
    padhint_draw_centered(FONT_SMALL, y + more + 16 + extra, answer, TINT_GOLD);
}

#if FJ_SPLITSCREEN
/* Everyone is in: the game starts. */
static void start_split(void)
{
    const int people = split_join_count();
    const int most = host.deathmatch ? MAXPLAYERS : SPLIT_MAX;
    const int bots = host.bots > most - people ? most - people : host.bots;
    split_join_done();
    bots_configure(bots, (bot_skill_t)host.bot_skill);
    bots_set_chatter(host.bot_chatter);
    if (game_net_host(NET_DEFAULT_PORT, people + bots, host.skill, host.respawn, host_delays[host.delay], host.deathmatch,
                      host_times[host.time], host_frags[host.frags], host.friendly_fire, host.map)) {
        menu_close();
        return;
    }
    split_asked = 1;
    net_error_until = tics + 3 * GAME_TICK_HZ;
    state = M_HOST;
}

/* The join screen reads the keyboard itself, not through the keys a pad is turned into: here each
   pad is somebody. */
static void update_join(void)
{
    const bool key = input_pressed(KEY_ENTER) || input_pressed(KEY_SPACE);
    const bool keyboard_in = split_join_count() && !split_join_pad(0);
    const split_join_t r = split_join_update(key);
    if (input_pressed(KEY_ESCAPE) || r == SPLIT_JOIN_BACK) {
        state = M_HOST;
        return;
    }
    if (split_join_count() >= 2 && (r == SPLIT_JOIN_BEGIN || (key && keyboard_in)))
        start_split();
}

static void draw_join(void)
{
    draw_heading(24, TXT_SPLIT_TITLE);
    dim_box(12, 48, SCREEN_W - 24, FJ_SPLIT_PLAYERS * 22 + 12);
    for (int i = 0; i < FJ_SPLIT_PLAYERS; i++) {
        const int y = 56 + i * 22;
        char who[48], what[48];
        snprintf(who, sizeof who, T(TXT_SPLIT_PLAYER), i + 1);
        const bool in = i < split_join_count();
        const int pad = in ? split_join_pad(i) : 0;
        if (!in)
            snprintf(what, sizeof what, "%s", T(TXT_SPLIT_FREE));
        else if (pad)
            snprintf(what, sizeof what, T(TXT_SPLIT_PAD), pad);
        else
            snprintf(what, sizeof what, "%s", T(TXT_SPLIT_KEYBOARD));
        font_draw(FONT_MEDIUM, 22, y, who, in ? TINT_GOLD : TINT_CHROME);
        font_draw(FONT_SMALL, SCREEN_W - 22 - font_width(FONT_SMALL, what), y + 4, what, in ? TINT_RED : TINT_CHROME);
    }
    char lines[QUESTION_LINES][LINE_BYTES];
    const int n = wrap(T(TXT_SPLIT_HELP), SCREEN_W - 30, lines);
    for (int i = 0; i < n; i++)
        font_draw_centered(FONT_SMALL, 154 + i * (font_line_height(FONT_SMALL) + 2), lines[i], TINT_CHROME);
    if ((int)(net_error_until - tics) > 0)
        font_draw_centered(FONT_SMALL, SCREEN_H - 12, T(TXT_NET_FAILED), TINT_RED);
}

static void draw_pad_lost(void)
{
    char text[96];
    snprintf(text, sizeof text, T(TXT_SPLIT_LOST), lost_player + 1);
    char lines[QUESTION_LINES][LINE_BYTES];
    const int n = wrap(text, SCREEN_W - 40, lines), step = font_line_height(FONT_SMALL) + 2;
    dim_box(8, 80, SCREEN_W - 16, n * step + 16);
    for (int i = 0; i < n; i++)
        font_draw_centered(FONT_SMALL, 90 + i * step, lines[i], TINT_GOLD);
}
#endif

static void draw_confirm_res(void)
{
    char keys[64];
    const char *question = T(TXT_MENU_CONFIRM_RES);
    snprintf(keys, sizeof keys, T(TXT_MENU_CONFIRM_RES_KEYS), (confirm_tics + 34) / 35);
    int w = font_width(FONT_SMALL, question);
    if (padhint_width(FONT_SMALL, keys) > w)
        w = padhint_width(FONT_SMALL, keys);
    int y = 90, n = 0;
    const int step = font_line_height(FONT_SMALL) + 2;
#if FJ_LOW_MEMORY
    /* The bigger ones take some 1 MB more: on 8 MB the last levels don't fit, and the disk is used as memory. */
    char note[QUESTION_LINES][LINE_BYTES];
    if (!confirm_tv && plat_memory_is_short() && settings.resolution != RES_320X200 && settings.resolution != RES_320X240)
        n = wrap(T(TXT_MENU_RES_MEMORY), SCREEN_W - 40, note);
    for (int i = 0; i < n; i++)
        if (font_width(FONT_SMALL, note[i]) > w)
            w = font_width(FONT_SMALL, note[i]);
#endif
    const int more = n ? n * step + 6 : 0;
    y -= more / 2;
    dim_box((SCREEN_W - w) / 2 - 12, y - 10, w + 24, 40 + more);
    font_draw_centered(FONT_SMALL, y, question, TINT_CHROME);
#if FJ_LOW_MEMORY
    for (int i = 0; i < n; i++)
        font_draw_centered(FONT_SMALL, y + 16 + i * step, note[i], TINT_RED);
#endif
    padhint_draw_centered(FONT_SMALL, y + 16 + more, keys, TINT_GOLD);
}

static void draw_page(void)
{
    const int top = 30, bottom = 180, x = 16, width = SCREEN_W - 40;
    int line = font_line_height(FONT_SMALL);
    gfx_clear(COL_PANEL);
    font_draw_centered(FONT_MEDIUM, 8, T(page_title), TINT_GOLD);
    int lines = font_draw_wrapped_clipped(FONT_SMALL, x, top + 2 - page_scroll, width,
                                          page_text, TINT_CHROME, top, bottom);
    page_max = lines * line - (bottom - top) + 4;
    if (page_max < 0)
        page_max = 0;
    /* Scroll bar. */
    if (page_max > 0) {
        int track = bottom - top;
        int thumb = track * (bottom - top) / (lines * line + 4);
        if (thumb < 8)
            thumb = 8;
        int ty = top + (track - thumb) * page_scroll / page_max;
        fill_box(SCREEN_W - 14, top, 4, track, col_dark);
        fill_box(SCREEN_W - 14, ty, 4, thumb, col_light);
    }
    padhint_draw_centered(FONT_SMALL, 189, T(TXT_MENU_TEXT_HINT), TINT_GRAY);
}

/* Text ending at x. */
static void draw_right(int x, int y, const char *text, tint_id tint)
{
    font_draw(FONT_SMALL, x - font_width(FONT_SMALL, text), y, text, tint);
}

static void scroll_bar(int y, int row_h, int rows)
{
    int track = SCORE_ROWS * row_h;
    int thumb = track * SCORE_ROWS / rows;
    fill_box(273, y - 2, 3, track, col_dark);
    fill_box(273, y - 2 + (track - thumb) * score_top / (rows - SCORE_ROWS), 3, thumb, col_light);
}

/* A little trophy, 9 by 9: the bowl, its handles, the stem and the foot. */
static void draw_cup(int x, int y, uint8_t color)
{
    fill_box(x + 2, y, 5, 4, color);
    fill_box(x + 3, y + 4, 3, 1, color);
    fill_box(x, y + 1, 2, 1, color);
    fill_box(x, y + 1, 1, 2, color);
    fill_box(x + 1, y + 3, 1, 1, color);
    fill_box(x + 7, y + 1, 2, 1, color);
    fill_box(x + 8, y + 1, 1, 2, color);
    fill_box(x + 7, y + 3, 1, 1, color);
    fill_box(x + 4, y + 5, 1, 2, color);
    fill_box(x + 2, y + 7, 5, 2, color);
}

/* The achievements' page of the high scores: how many, the list (gold: unlocked) and what the picked one asks. */
static void draw_achievements(int head_y, int row_y, int row_h)
{
    char buf[64];
    int have = 0;
    for (int i = 0; i < ACH_COUNT; i++)
        have += ach_unlocked((ach_t)i);
    int n = snprintf(buf, sizeof buf, "%s  ", T(TXT_ACH_TAB));
    if (n > 0 && n < (int)sizeof buf)
        snprintf(buf + n, sizeof buf - (size_t)n, T(TXT_ACH_COUNT), have, (int)ACH_COUNT);
    font_draw_centered(FONT_SMALL, head_y, buf, TINT_RED);
    for (int i = 0; i < SCORE_ROWS; i++) {
        int n = score_top + i, y = row_y + i * row_h;
        if (n == score_sel)
            fill_box(48, y - 2, 224, row_h, col_bar);
        font_draw_centered(FONT_SMALL, y, T((text_id)(TXT_ACH_LEVEL1_NAME + 2 * n)),
                           ach_unlocked((ach_t)n) ? TINT_GOLD : n == score_sel ? TINT_CHROME : TINT_GRAY);
    }
    scroll_bar(row_y, row_h, ACH_COUNT);
    font_draw_centered(FONT_SMALL, 156, T((text_id)(TXT_ACH_LEVEL1_DESC + 2 * score_sel)), TINT_CHROME);
    padhint_draw_centered(FONT_SMALL, 167, T(TXT_SCORES_HINT), TINT_GRAY);
}

/* The high scores, on the glass of the arcade monitor: a row for each
   level, SCORE_ROWS at a time. */
static void draw_scores(void)
{
    /* Where the columns end. */
    enum { C_LEVEL = 68, C_SCORE = 120, C_KILLS = 156, C_TREASURE = 193, C_SECRETS = 229,
           C_TIME = 270, TAB_Y = 40, TAB_SPAN = 208, CUP_W = 9, HEAD_Y = 52, ROW_Y = 64, ROW_H = 10 };
    static const text_id skills[NUM_SKILLS] = { TXT_SKILL_EASY, TXT_SKILL_NORMAL,
                                                TXT_SKILL_HARD };
    static const text_id heads[] = { TXT_SCORES_LEVEL, TXT_SCORES_SCORE, TXT_SCORES_KILLS,
                                     TXT_SCORES_TREASURE, TXT_SCORES_SECRETS, TXT_SCORES_TIME };
    static const int columns[] = { C_LEVEL, C_SCORE, C_KILLS, C_TREASURE, C_SECRETS, C_TIME };

    gfx_clear((uint8_t)nearest(monitor.palette, 0, 0, 0));
    gfx_blit((SCREEN_W - monitor.width) / 2, (SCREEN_H - monitor.height) / 2, monitor.width,
             monitor.height, monitor.pixels);
    font_draw_centered(FONT_MEDIUM, 22, T(TXT_MENU_SCORES), TINT_GOLD);
    /* The three tables and, as a cup (four names do not fit in every language), the achievements: the one
       showing picked out; Left/Right change it. */
    int widths = CUP_W;
    for (int t = 0; t < NUM_SKILLS; t++)
        widths += font_width(FONT_SMALL, T(skills[t]));
    const int gap = (TAB_SPAN - widths) / NUM_SKILLS;
    for (int t = 0, x = (SCREEN_W - TAB_SPAN) / 2; t <= NUM_SKILLS; t++) {
        int w = t < NUM_SKILLS ? font_width(FONT_SMALL, T(skills[t])) : CUP_W;
        if (t == score_skill)
            fill_box(x - 3, TAB_Y - 2, w + 6, ROW_H, col_bar);
        if (t < NUM_SKILLS)
            font_draw(FONT_SMALL, x, TAB_Y, T(skills[t]), t == score_skill ? TINT_GOLD : TINT_GRAY);
        else
            draw_cup(x, TAB_Y - 1,
                     t == score_skill ? (uint8_t)nearest(monitor.palette, 232, 196, 48) : col_light);
        x += w + gap;
    }
    font_draw(FONT_SMALL, 45, TAB_Y, "<", TINT_RED);
    draw_right(275, TAB_Y, ">", TINT_RED);
    if (score_skill == NUM_SKILLS) {
        draw_achievements(HEAD_Y, ROW_Y, ROW_H);
        return;
    }
    for (int c = 0; c < 6; c++)
        draw_right(columns[c], HEAD_Y, T(heads[c]), TINT_RED);

    for (int i = 0; i < SCORE_ROWS; i++) {
        int n = score_top + i + 1, y = ROW_Y + i * ROW_H;
        if (n > num_levels)
            break;
        const record_t *r = scores_get(score_skill, n);
        bool sel = n - 1 == score_sel;
        tint_id tint = sel ? TINT_GOLD : r->done ? TINT_CHROME : TINT_GRAY;
        char buf[24];
        if (sel)
            fill_box(48, y - 2, 224, ROW_H, col_bar);
        snprintf(buf, sizeof buf, "%02d", n);
        draw_right(C_LEVEL, y, buf, tint);
        if (!r->done) {
            for (int c = 1; c < 6; c++)
                draw_right(columns[c], y, "-", tint);
            continue;
        }
        snprintf(buf, sizeof buf, "%ld", r->score);
        draw_right(C_SCORE, y, buf, tint);
        const int percent[] = { r->kills, r->treasure, r->secrets };
        for (int c = 0; c < 3; c++) {
            snprintf(buf, sizeof buf, "%d%%", percent[c]);
            draw_right(columns[2 + c], y, buf, tint);
        }
        snprintf(buf, sizeof buf, "%d:%02d", r->seconds / 60, r->seconds % 60);
        draw_right(C_TIME, y, buf, tint);
    }
    /* Scroll bar: which of the levels these are. */
    if (num_levels > SCORE_ROWS) {
        int track = SCORE_ROWS * ROW_H;
        int thumb = track * SCORE_ROWS / num_levels;
        fill_box(273, ROW_Y - 2, 3, track, col_dark);
        fill_box(273, ROW_Y - 2 + (track - thumb) * score_top / (num_levels - SCORE_ROWS), 3, thumb,
                 col_light);
    }
    /* The picked level's name, once it has been finished. */
    font_draw_centered(FONT_SMALL, 156,
                       scores_get(score_skill, score_sel + 1)->done
                           ? game_level_title(score_sel + 1) : "???",
                       TINT_GOLD);
    padhint_draw_centered(FONT_SMALL, 167, T(TXT_SCORES_HINT), TINT_GRAY);
}

/* Every action and what it is bound to. */
static void draw_keys(void)
{
    static const text_id names[NUM_ACTIONS] = {
        TXT_ACT_FORWARD, TXT_ACT_BACK, TXT_ACT_STRAFE_LEFT, TXT_ACT_STRAFE_RIGHT,
        TXT_ACT_TURN_LEFT, TXT_ACT_TURN_RIGHT, TXT_ACT_STRAFE, TXT_ACT_RUN, TXT_ACT_FIRE,
        TXT_ACT_USE, TXT_ACT_NEXT_WEAPON, TXT_ACT_PREV_WEAPON, TXT_ACT_WEAPON1, TXT_ACT_WEAPON2,
        TXT_ACT_WEAPON3, TXT_ACT_WEAPON4, TXT_ACT_WEAPON5, TXT_ACT_WEAPON6, TXT_ACT_LOOK_UP,
        TXT_ACT_LOOK_DOWN, TXT_ACT_LOOK_AHEAD, TXT_ACT_MAP, TXT_ACT_SCORES
    };
    const int y0 = 30, step = 12;
    gfx_clear(COL_PANEL);
    font_draw_centered(FONT_MEDIUM, 8, T(TXT_MENU_KEYS), TINT_GOLD);
    for (int row = 0; row < KEY_ROWS; row++) {
        int a = key_top + row, y = y0 + row * step;
        bool sel = a == key_sel;
        if (sel)
            fill_box(6, y - 2, SCREEN_W - 20, step, col_dark);
        if (a == NUM_ACTIONS) {
            font_draw(FONT_SMALL, 10, y, T(TXT_KEYS_RESET), sel ? TINT_GOLD : TINT_RED);
            continue;
        }
        font_draw(FONT_SMALL, 10, y, T(names[a]), sel ? TINT_GOLD : TINT_CHROME);
        if (sel && key_waiting) {
            if (tics / BLINK % 2 == 0)
                font_draw(FONT_SMALL, 136, y, "???", TINT_GOLD);
            continue;
        }
        char keys[96] = "";
        int style = plat_pad_style(), button = 0;
        for (int s = 0; s < BIND_SLOTS; s++) {
            int code = input_binding((action_t)a, s);
            if (style && code >= IN_PAD && code < IN_COUNT) {
                button = code; /* shown as a picture, after the keys */
                continue;
            }
            if (!code)
                continue;
            size_t n = strlen(keys);
            snprintf(keys + n, sizeof keys - n, "%s%s", n ? ", " : "", input_name(code));
        }
        int x = 136;
        if (keys[0] || !button) {
            const char *text = keys[0] ? keys : "-";
            font_draw(FONT_SMALL, x, y, text, sel ? TINT_GOLD : TINT_GRAY);
            x += font_width(FONT_SMALL, text) + 6;
        }
        if (button)
            padicon_button(x, y + font_cap_height(FONT_SMALL) / 2 - PADICON_H / 2, style,
                           button - IN_PAD);
    }
    /* Scroll bar. */
    int track = KEY_ROWS * step, all = NUM_ACTIONS + 1;
    fill_box(SCREEN_W - 10, y0 - 2, 4, track, col_dark);
    fill_box(SCREEN_W - 10, y0 - 2 + track * key_top / all, 4, track * KEY_ROWS / all, col_light);
    padhint_draw_centered(FONT_SMALL, 183, T(key_waiting ? TXT_KEYS_PRESS : TXT_KEYS_HINT),
                          key_waiting ? TINT_GOLD : TINT_GRAY);
}

/* The level cheat: the levels in a list, the picked one highlighted. */
static void draw_levels(void)
{
    enum { ROW_Y = 44, ROW_H = 12, BOX_X = 50, BOX_W = 220 };
    draw_heading(18, TXT_CHEAT_MAP_TITLE);
    dim_box(BOX_X - 6, ROW_Y - 6, BOX_W + 12, LEVEL_ROWS * ROW_H + 8);
    for (int i = 0; i < LEVEL_ROWS; i++) {
        int n = level_top + i + 1, y = ROW_Y + i * ROW_H;
        if (n > num_levels)
            break;
        bool sel = n - 1 == level_sel;
        char buf[8];
        if (sel)
            fill_box(BOX_X, y - 2, BOX_W, ROW_H, col_bar);
        snprintf(buf, sizeof buf, "%02u", (unsigned char)n);
        font_draw(FONT_SMALL, BOX_X + 6, y, buf, sel ? TINT_GOLD : TINT_GRAY);
        font_draw(FONT_SMALL, BOX_X + 30, y, game_level_title(n), sel ? TINT_GOLD : TINT_CHROME);
    }
    if (num_levels > LEVEL_ROWS) {
        int track = LEVEL_ROWS * ROW_H;
        int thumb = track * LEVEL_ROWS / num_levels;
        fill_box(BOX_X + BOX_W + 8, ROW_Y - 2, 3, track, col_dark);
        fill_box(BOX_X + BOX_W + 8, ROW_Y - 2 + (track - thumb) * level_top / (num_levels - LEVEL_ROWS), 3,
                 thumb, col_light);
    }
    padhint_draw_centered(FONT_SMALL, 183, T(TXT_CHEAT_MAP_HINT), TINT_GRAY);
}

void menu_draw(const gfx_color *palette)
{
    if (state == M_CLOSED)
        return;
    map_palette(palette);
    switch (state) {
    case M_MAIN:
        draw_main();
        break;
    case M_LOAD:
    case M_SAVE:
    case M_EDIT:
        draw_slots();
        break;
    case M_OPTIONS:
    case M_SOUND:
    case M_VIDEO:
    case M_CONTROLS:
    case M_GAME:
    case M_PAD:
#if FJ_SPLITSCREEN
    case M_JOIN:
        draw_join();
        break;
    case M_PADLOST:
        draw_pad_lost();
        break;
#endif
    case M_MULTI:
    case M_HOST:
        draw_options();
        break;
    case M_NETEDIT:
        draw_netedit();
        break;
    case M_BROWSE:
        draw_browse();
        break;
    case M_KICK:
        draw_kick();
        break;
    case M_MODS:
        draw_mods();
        break;
    case M_KEYS:
        draw_keys();
        break;
    case M_CONFIRM_RES:
        draw_confirm_res();
        break;
    case M_CONFIRM_NEW:
    case M_CONFIRM_QUIT:
    case M_CONFIRM_QSAVE:
    case M_CONFIRM_QLOAD:
    case M_CONFIRM_LOAD:
    case M_CONFIRM_OVER:
        draw_confirm();
        break;
    case M_SKILL:
        draw_skill();
        break;
    case M_TEXT:
        draw_page();
        break;
    case M_SCORES:
        draw_scores();
        break;
    case M_LEVELS:
        draw_levels();
        break;
    case M_CLOSED:
        break;
    }
    if (osk_on)
        draw_osk_text();
}

#if FJ_SPLITSCREEN
/* For the tests: the split screen's settings page, or its join screen, reached as a player does. */
void menu_test_split(bool join)
{
    menu_open();
    multi_page();
    for (int i = 0; i < numoptions; i++)
        if (options[i] == OPT_SPLIT)
            option = i;
    change_net_option(1);
    if (!join)
        return;
    for (int i = 0; i < numoptions; i++)
        if (options[i] == OPT_NET_START)
            option = i;
    change_net_option(1);
}
#endif

void menu_test_page(int which)
{
    menu_open();
    multi_page();
    for (int i = 0; i < numoptions; i++)
        if (options[i] == OPT_NET_PASSWORD)
            option = i;
    if (which == 1) {
        start_netedit(settings.net_password, sizeof settings.net_password, TXT_OPT_NET_PASSWORD);
    } else if (which == 2) {
        kick_sel = 0;
        kick_list();
        state = M_KICK;
    }
}
