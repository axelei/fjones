#include "padicons.h"

#include <string.h>

#include "input.h"
#include "platform.h"

enum { C_DARK, C_LIGHT, C_GRAY, C_GREEN, C_RED, C_BLUE, C_YELLOW, C_PINK, NUM_COLORS };

static uint8_t colors[NUM_COLORS];

void padicons_palette(const gfx_color *pal)
{
    static const uint8_t rgb[NUM_COLORS][3] = {
        { 24, 24, 24 },    { 232, 232, 232 }, { 128, 128, 128 }, { 96, 208, 80 },
        { 232, 72, 64 },   { 96, 152, 248 },  { 240, 200, 48 },  { 232, 128, 200 },
    };
    for (int c = 0; c < NUM_COLORS; c++) {
        int best = 1, best_d = 1 << 30;
        for (int i = 1; i < 256; i++) { /* 0 is see-through */
            int r = pal[i].r - rgb[c][0], g = pal[i].g - rgb[c][1], b = pal[i].b - rgb[c][2];
            int d = r * r * 3 + g * g * 4 + b * b * 2;
            if (d < best_d) {
                best_d = d;
                best = i;
            }
        }
        colors[c] = (uint8_t)best;
    }
}

#define MAX_W 17

static uint8_t icon[PADICON_H][MAX_W];

static void dot(int x, int y, int color)
{
    if (x >= 0 && x < MAX_W && y >= 0 && y < PADICON_H)
        icon[y][x] = colors[color];
}

/* A bitmap given as rows of '#' and spaces. */
static void shape(int x, int y, const char *const *rows, int n, int color)
{
    for (int j = 0; j < n; j++)
        for (int i = 0; rows[j][i]; i++)
            if (rows[j][i] == '#')
                dot(x + i, y + j, color);
}

static void disc(int color)
{
    for (int y = 0; y < PADICON_H; y++)
        for (int x = 0; x < PADICON_H; x++)
            if ((x - 5) * (x - 5) + (y - 5) * (y - 5) <= 30)
                dot(x, y, color);
}

/* A dark button, with a rim so that it shows on a dark screen. */
static void dark_disc(void)
{
    disc(C_GRAY);
    for (int y = 1; y < PADICON_H - 1; y++)
        for (int x = 1; x < PADICON_H - 1; x++)
            if ((x - 5) * (x - 5) + (y - 5) * (y - 5) <= 18)
                dot(x, y, C_DARK);
}

/* A box with its corners off. */
static void pill(int w, int color)
{
    for (int y = 1; y < PADICON_H - 1; y++)
        for (int x = 0; x < w; x++)
            if ((x > 0 && x < w - 1) || (y > 1 && y < PADICON_H - 2))
                dot(x, y, color);
}

/* The few 3x5 letters the labels need, a row in each three bits. */
static void letter(int x, int y, char c, int color)
{
    static const char which[] = "BLRSTZ123";
    static const uint16_t bits[] = {
        065656, /* B */
        044447, /* L */
        065655, /* R */
        034216, /* S */
        072222, /* T */
        071247, /* Z */
        026227, /* 1 */
        061247, /* 2 */
        061216, /* 3 */
    };
    const char *at = strchr(which, c);
    if (!at)
        return;
    for (int j = 0; j < 5; j++)
        for (int i = 0; i < 3; i++)
            if (bits[at - which] >> ((4 - j) * 3 + 2 - i) & 1)
                dot(x + i, y + j, color);
}

static int put(int x, int y, int w)
{
    gfx_draw(x, y, w, PADICON_H, &icon[0][0], MAX_W, NULL, 0);
    return w;
}

/* The four buttons under the right thumb: A, B, X, Y as PAD_* has them,
   by where they are (bottom, right, left, top). */
static int face(int x, int y, int style, int button)
{
    static const char *const a[] = { " ### ", "#   #", "#####", "#   #", "#   #" };
    static const char *const b[] = { "#### ", "#   #", "#### ", "#   #", "#### " };
    static const char *const xx[] = { "#   #", " # # ", "  #  ", " # # ", "#   #" };
    static const char *const yy[] = { "#   #", " # # ", "  #  ", "  #  ", "  #  " };
    static const char *const cross[] = { "#   #", " # # ", "  #  ", " # # ", "#   #" };
    static const char *const circle[] = { " ### ", "#   #", "#   #", "#   #", " ### " };
    static const char *const square[] = { "#####", "#   #", "#   #", "#   #", "#####" };
    static const char *const triangle[] = { "  #  ", " # # ", " # # ", "#   #", "#####" };
    static const char *const *const xbox[] = { a, b, xx, yy };
    static const char *const *const sony[] = { cross, circle, square, triangle };
    /* Nintendo has the same letters the other way round. */
    static const char *const *const nintendo[] = { b, a, yy, xx };
    static const int xbox_color[] = { C_GREEN, C_RED, C_BLUE, C_YELLOW };
    static const int sony_color[] = { C_BLUE, C_RED, C_PINK, C_GREEN };
    if (style == PAD_STYLE_PLAYSTATION) {
        dark_disc();
        shape(3, 3, sony[button], 5, sony_color[button]);
    } else if (style == PAD_STYLE_NINTENDO) {
        disc(C_LIGHT);
        shape(3, 3, nintendo[button], 5, C_DARK);
    } else {
        dark_disc();
        shape(3, 3, xbox[button], 5, xbox_color[button]);
    }
    return put(x, y, PADICON_H);
}

static int labelled(int x, int y, const char *text);

/* A GameCube pad's buttons by what is written on them. Its X is the game's LB and its Y the game's BACK,
   besides being X and Y where the game asks for those (plat_ogc.c's map); Z is RB, L and R the triggers. */
static int gamecube(int x, int y, int button)
{
    static const char *const a[] = { " ### ", "#   #", "#####", "#   #", "#   #" };
    static const char *const b[] = { "#### ", "#   #", "#### ", "#   #", "#### " };
    static const char *const xx[] = { "#   #", " # # ", "  #  ", " # # ", "#   #" };
    static const char *const yy[] = { "#   #", " # # ", "  #  ", "  #  ", "  #  " };
    if (button == PAD_START) { /* START/PAUSE: a triangle and two bars */
        static const char *const go[] = { "#   # #", "##  # #", "### # #", "##  # #", "#   # #" };
        pill(13, C_LIGHT);
        shape(3, 3, go, 5, C_DARK);
        return put(x, y, 13);
    }
    if (button == PAD_RB)
        return labelled(x, y, "Z");
    if (button == PAD_LT)
        return labelled(x, y, "L");
    if (button == PAD_RT)
        return labelled(x, y, "R");
    if (button == PAD_A) {
        disc(C_GREEN);
        shape(3, 3, a, 5, C_DARK);
    } else if (button == PAD_B) {
        disc(C_RED);
        shape(3, 3, b, 5, C_LIGHT);
    } else {
        disc(C_LIGHT);
        shape(3, 3, button == PAD_X || button == PAD_LB ? xx : yy, 5, C_DARK);
    }
    return put(x, y, PADICON_H);
}

/* A Dreamcast pad's: the Xbox letters in the same places, each button in its own colour. */
static int dreamcast_face(int x, int y, int button)
{
    static const char *const a[] = { " ### ", "#   #", "#####", "#   #", "#   #" };
    static const char *const b[] = { "#### ", "#   #", "#### ", "#   #", "#### " };
    static const char *const xx[] = { "#   #", " # # ", "  #  ", " # # ", "#   #" };
    static const char *const yy[] = { "#   #", " # # ", "  #  ", "  #  ", "  #  " };
    static const char *const *const letters[] = { a, b, xx, yy };
    static const int color[] = { C_RED, C_BLUE, C_YELLOW, C_GREEN };
    disc(color[button]);
    shape(3, 3, letters[button], 5, C_DARK);
    return put(x, y, PADICON_H);
}

/* Whether a GameCube pad's button is drawn by gamecube(); the rest are as a Nintendo pad's. */
static bool gamecube_own(int button)
{
    return (button >= PAD_A && button <= PAD_Y) || button == PAD_BACK || button == PAD_LB || button == PAD_RB ||
           button == PAD_LT || button == PAD_RT || button == PAD_START;
}

static int width(int style, int button)
{
    if (style == PAD_STYLE_GAMECUBE && gamecube_own(button))
        return button == PAD_START ? 13 : button == PAD_RB || button == PAD_LT || button == PAD_RT ? 9 : PADICON_H;
    if (button == PAD_START || button == PAD_BACK)
        return 13;
    if (button == PAD_LB || button == PAD_RB)
        return (int)strlen(padicon_name(style, button)) * 4 + 5;
    return PADICON_H;
}

static int labelled(int x, int y, const char *text)
{
    int n = (int)strlen(text), w = n * 4 + 5;
    pill(w, C_LIGHT);
    for (int i = 0; i < n; i++)
        letter(3 + i * 4, 3, text[i], C_DARK);
    return put(x, y, w);
}

static int dpad(int x, int y, int button)
{
    for (int j = 0; j < PADICON_H; j++)
        for (int i = 0; i < PADICON_H; i++) {
            bool across = j >= 4 && j <= 6, down = i >= 4 && i <= 6;
            if (!across && !down)
                continue;
            bool pressed = (button == PAD_UP && down && j < 4) ||
                           (button == PAD_DOWN && down && j > 6) ||
                           (button == PAD_LEFT && across && i < 4) ||
                           (button == PAD_RIGHT && across && i > 6);
            dot(i, j, pressed ? C_YELLOW : C_GRAY);
        }
    return put(x, y, PADICON_H);
}

int padicon_button(int x, int y, int style, int button)
{
    /* Shoulders, triggers and stick clicks: Xbox, PlayStation, Nintendo. */
    #if FJ_SHOULDERS_UNNUMBERED
    /* Those pads have L and R, with no 1 after them. */
    static const char *const lb[] = { "LB", "L", "L" }, *const rb[] = { "RB", "R", "R" };
#else
    static const char *const lb[] = { "LB", "L1", "L" }, *const rb[] = { "RB", "R1", "R" };
#endif
    static const char *const lt[] = { "LT", "L2", "ZL" }, *const rt[] = { "RT", "R2", "ZR" };
    static const char *const ls[] = { "LS", "L3", "LS" }, *const rs[] = { "RS", "R3", "RS" };
    /* View, Share and Minus; Menu, Options and Plus. */
    static const char *const view[] = { "####   ", "#  #   ", "# #####", "###   #", "  #   #",
                                        "  #####" };
#if FJ_PAD_BACK_IS_TOUCHPAD
    static const char *const touchpad[] = { "#######", "#     #", "#     #", "#  #  #", "#######" };
#else
    static const char *const share[] = { "#  #  #", " # # # ", "       ", "  ###  ", "  ###  " };
#endif
    static const char *const minus[] = { "#####", "#####" };
    static const char *const menu[] = { "#######", "       ", "#######", "       ", "#######" };
    static const char *const plus[] = { "  #  ", "  #  ", "#####", "  #  ", "  #  " };
    memset(icon, 0, sizeof icon);
    if (style == PAD_STYLE_GAMECUBE) {
        if (gamecube_own(button))
            return gamecube(x, y, button);
        style = PAD_STYLE_NINTENDO;
    }
    if (style == PAD_STYLE_DREAMCAST) {
        if (button >= PAD_A && button <= PAD_Y)
            return dreamcast_face(x, y, button - PAD_A);
        style = PAD_STYLE_XBOX; /* (the rest as there, or as padicon_name() has it) */
    }
    int s = style - PAD_STYLE_XBOX;
    switch (button) {
    case PAD_A:
    case PAD_B:
    case PAD_X:
    case PAD_Y:
        return face(x, y, style, button - PAD_A);
    case PAD_LB:
        return labelled(x, y, lb[s]);
    case PAD_RB:
        return labelled(x, y, rb[s]);
    case PAD_LT:
        return labelled(x, y, lt[s]);
    case PAD_RT:
        return labelled(x, y, rt[s]);
    case PAD_LSTICK:
        return labelled(x, y, ls[s]);
    case PAD_RSTICK:
        return labelled(x, y, rs[s]);
    case PAD_UP:
    case PAD_DOWN:
    case PAD_LEFT:
    case PAD_RIGHT:
        return dpad(x, y, button);
    case PAD_BACK:
        pill(13, C_LIGHT);
        if (style == PAD_STYLE_PLAYSTATION)
#if FJ_PAD_BACK_IS_TOUCHPAD
            shape(3, 3, touchpad, 5, C_DARK);
#else
            shape(3, 3, share, 5, C_DARK);
#endif
        else if (style == PAD_STYLE_NINTENDO)
            shape(4, 4, minus, 2, C_DARK);
        else
            shape(3, 2, view, 6, C_DARK);
        return put(x, y, 13);
    default: /* PAD_START */
        pill(13, C_LIGHT);
        if (style == PAD_STYLE_NINTENDO)
            shape(4, 3, plus, 5, C_DARK);
        else
            shape(3, 3, menu, 5, C_DARK);
        return put(x, y, 13);
    }
}

int padicon_stick(int x, int y, bool right)
{
    memset(icon, 0, sizeof icon);
    disc(C_GRAY);
    for (int j = 2; j < 9; j++)
        for (int i = 2; i < 9; i++)
            if ((i - 5) * (i - 5) + (j - 5) * (j - 5) <= 12)
                dot(i, j, C_DARK);
    letter(4, 3, right ? 'R' : 'L', C_LIGHT);
    return put(x, y, PADICON_H);
}

const char *padicon_name(int style, int button)
{
    /* Xbox, PlayStation, Nintendo; in the order of PAD_*. */
#if FJ_SHOULDERS_UNNUMBERED
#define L1 "L"
#define R1 "R"
#define PS_BACK "SELECT"
#define PS_START "START"
#else
#define L1 "L1"
#define R1 "R1"
#if FJ_PAD_BACK_IS_TOUCHPAD
#define PS_BACK "TOUCH PAD"
#else
#define PS_BACK "SHARE"
#endif
#define PS_START "OPTIONS"
#endif
#if FJ_PAD_SELECT_START
#undef PS_BACK
#undef PS_START
#define PS_BACK "SELECT"
#define PS_START "START"
#endif
#define NX_BACK  FJ_NINTENDO_BACK
#define NX_START FJ_NINTENDO_START
    static const char *const names[5][PAD_BUTTONS] = {
        { "A", "B", "X", "Y", "BACK", "START", "LS", "RS", "LB", "RB",
          "D-PAD UP", "D-PAD DOWN", "D-PAD LEFT", "D-PAD RIGHT", "LT", "RT" },
        { "CROSS", "CIRCLE", "SQUARE", "TRIANGLE", PS_BACK, PS_START, "L3", "R3", L1, R1,
          "D-PAD UP", "D-PAD DOWN", "D-PAD LEFT", "D-PAD RIGHT", "L2", "R2" },
        { "B", "A", "Y", "X", NX_BACK, NX_START, "LS", "RS", "L", "R",
          "D-PAD UP", "D-PAD DOWN", "D-PAD LEFT", "D-PAD RIGHT", "ZL", "ZR" },
        { "A", "B", "X", "Y", "Y", "START", "LS", "RS", "X", "Z",
          "D-PAD UP", "D-PAD DOWN", "D-PAD LEFT", "D-PAD RIGHT", "L", "R" },
        { "A", "B", "X", "Y", "BACK", "START", "LS", "RS", "L", "R",
          "D-PAD UP", "D-PAD DOWN", "D-PAD LEFT", "D-PAD RIGHT", "L", "R" },
    };
    if (style < PAD_STYLE_XBOX || style > PAD_STYLE_DREAMCAST || button < 0 || button >= PAD_BUTTONS)
        return "?";
    return names[style - PAD_STYLE_XBOX][button];
}

/* --- Hints ---------------------------------------------------------------- */

/* Walks a hint, drawing it (or only measuring it): returns its width. */
static int hint_walk(font_id font, int x, int y, const char *text, tint_id tint, bool draw)
{
    int style = input_pad_style(), start = x;
    int top = y + font_cap_height(font) / 2 - PADICON_H / 2;
    char piece[128];
    while (*text) {
        const char *open = *text == '{' ? text : strchr(text, '{');
        const char *close = open ? strchr(open, '}') : NULL;
        if (open != text || !close) {
            /* Plain words up to the next {, or to the end. */
            size_t n = open && open != text ? (size_t)(open - text) : strlen(text);
            if (open == text) /* a { with no } */
                n = strlen(text);
            if (n >= sizeof piece)
                n = sizeof piece - 1;
            memcpy(piece, text, n);
            piece[n] = 0;
            if (draw)
                font_draw(font, x, y, piece, tint);
            x += font_width(font, piece);
            text += n;
            continue;
        }
        char name[16] = "";
        const char *words = "";
        const char *bar = memchr(open + 1, '|', (size_t)(close - open - 1));
        size_t nl = (size_t)((bar ? bar : close) - open - 1);
        if (nl >= sizeof name)
            nl = sizeof name - 1;
        memcpy(name, open + 1, nl);
        name[nl] = 0;
        if (bar) {
            size_t wl = (size_t)(close - bar - 1);
            if (wl >= sizeof piece)
                wl = sizeof piece - 1;
            memcpy(piece, bar + 1, wl);
            piece[wl] = 0;
            words = piece;
        }
        int button = !strcmp(name, "ok") ? PAD_A : !strcmp(name, "back") ? PAD_B
                   : !strcmp(name, "clear") ? PAD_X : !strcmp(name, "alt") ? PAD_Y : !strcmp(name, "start") ? PAD_START
                   : !strcmp(name, "view") ? PAD_BACK : !strcmp(name, "lb") ? PAD_LB
                   : !strcmp(name, "rb") ? PAD_RB : -1;
        bool stick = !strcmp(name, "move");
        if (style && (button >= 0 || stick)) {
            if (draw)
                x += stick ? padicon_stick(x, top, false) : padicon_button(x, top, style, button);
            else
                x += stick ? PADICON_H : width(style, button);
        } else {
            if (draw)
                font_draw(font, x, y, words, tint);
            x += font_width(font, words);
        }
        text = close + 1;
    }
    return x - start;
}

int padhint_width(font_id font, const char *text)
{
    return hint_walk(font, 0, 0, text, TINT_GRAY, false);
}

int padhint_draw(font_id font, int x, int y, const char *text, tint_id tint)
{
    return hint_walk(font, x, y, text, tint, true);
}

int padhint_draw_centered(font_id font, int y, const char *text, tint_id tint)
{
    return padhint_draw(font, (SCREEN_W - padhint_width(font, text)) / 2, y, text, tint);
}
