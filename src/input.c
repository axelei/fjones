/*
 * Input and key bindings (see input.h).
 */

#include "input.h"
#include "platform/caps.h"

#include <stdlib.h>
#include <string.h>

/* Whether the last thing the player did was with a gamepad: a handheld's own
   pad from the start. */
static bool pad_last = FJ_PAD_FIRST;
static bool down[IN_COUNT], pressed[IN_COUNT];
static plat_mouse_t mouse;
static plat_pad_t pad;
static int wheel; /* notches not yet handed out, up positive */
static bool rumble_on;
static int rumbling;          /* how hard the shake going on is, */
static uint32_t rumble_until; /* and when it ends */

static unsigned char binds[NUM_ACTIONS][BIND_SLOTS];

/* Names the settings file knows the actions by. */
static const char *const action_ids[NUM_ACTIONS] = {
    "forward", "back", "strafe_left", "strafe_right", "turn_left", "turn_right", "strafe", "run",
    "fire", "use", "next_weapon", "prev_weapon", "weapon1", "weapon2", "weapon3", "weapon4",
    "weapon5", "weapon6", "look_up", "look_down", "look_ahead", "map",
};

static int touch_dx, touch_dy, tapped = -1;

void input_touch(int *dx, int *dy)
{
    *dx = touch_dx;
    *dy = touch_dy;
    touch_dx = touch_dy = 0;
}

void input_update(bool use_pad)
{
    bool now[IN_COUNT] = { false };
    for (int k = 1; k < KEY_COUNT; k++)
        now[k] = plat_key_down(k);

    plat_mouse(&mouse);
    now[IN_MOUSE_LEFT] = (mouse.buttons & MOUSE_LEFT) != 0;
    now[IN_MOUSE_RIGHT] = (mouse.buttons & MOUSE_RIGHT) != 0;
    now[IN_MOUSE_MIDDLE] = (mouse.buttons & MOUSE_MIDDLE) != 0;
    /* A notch of the wheel is a press and a release: one a tic, with a tic
       between two the same way. */
    wheel += mouse.wheel;
    if (wheel > 4)
        wheel = 4;
    if (wheel < -4)
        wheel = -4;
    if (wheel > 0 && !down[IN_WHEEL_UP]) {
        now[IN_WHEEL_UP] = true;
        wheel--;
    } else if (wheel < 0 && !down[IN_WHEEL_DOWN]) {
        now[IN_WHEEL_DOWN] = true;
        wheel++;
    }

    const int what = plat_touch_read(&touch_dx, &touch_dy);
    tapped = what == PLAT_TAP_MAP ? ACT_MAP : what ? (int)ACT_WEAPON1 + what - 1 : -1;

    memset(&pad, 0, sizeof pad);
    if (use_pad)
        plat_pad(&pad);
    for (int b = 0; b < PAD_BUTTONS; b++)
        now[IN_PAD + b] = (pad.buttons >> b & 1) != 0;

    /* Which the player is using, for the hints: whichever moved last. */
    bool by_pad = pad.real && (pad.buttons || abs(pad.lx) > PAD_AXIS_MAX / 4 ||
                               abs(pad.ly) > PAD_AXIS_MAX / 4 || abs(pad.rx) > PAD_AXIS_MAX / 4 ||
                               abs(pad.ry) > PAD_AXIS_MAX / 4);
    bool by_keys = mouse.dx || mouse.dy || mouse.buttons;
    for (int k = 1; k < KEY_COUNT && !by_keys; k++)
        by_keys = now[k] && !down[k];
    if (by_pad)
        pad_last = true;
    else if (by_keys)
        pad_last = false;

    for (int i = 0; i < IN_COUNT; i++) {
        pressed[i] = now[i] && !down[i];
        down[i] = now[i];
    }
}

static int hint_style;

void input_hint_style(int style)
{
    hint_style = style;
}

int input_pad_style(void)
{
    if (hint_style)
        return hint_style;
    return pad_last || !plat_has_keyboard() ? plat_pad_style() : PAD_STYLE_NONE; /* (no keyboard: never key names) */
}

const plat_mouse_t *input_mouse(void)
{
    return &mouse;
}

const plat_pad_t *input_pad(void)
{
    return &pad;
}

void input_set_rumble(bool on)
{
    if (rumble_on && !on)
        plat_rumble(0, 0, 0);
    rumble_on = on;
    rumbling = 0;
}

void input_rumble(int heavy, int light, int ms)
{
    uint32_t now = plat_ticks_ms();
    if (!rumble_on || (heavy + light < rumbling && (int32_t)(rumble_until - now) > 0))
        return;
    rumbling = heavy + light;
    rumble_until = now + (uint32_t)ms;
    plat_rumble((unsigned)heavy * 65535 / 100, (unsigned)light * 65535 / 100, (unsigned)ms);
}

bool input_down(int code)
{
    return code > 0 && code < IN_COUNT && down[code];
}

bool input_pressed(int code)
{
    return code > 0 && code < IN_COUNT && pressed[code];
}

bool action_down(action_t a)
{
    for (int s = 0; s < BIND_SLOTS; s++)
        if (input_down(binds[a][s]))
            return true;
    return false;
}

#if FJ_SPLITSCREEN
bool input_buttons_do(uint32_t buttons, action_t a)
{
    for (int s = 0; s < BIND_SLOTS; s++) {
        const int b = binds[a][s] - IN_PAD;
        if (b >= 0 && b < PAD_BUTTONS && (buttons >> b & 1))
            return true;
    }
    return false;
}
#endif

bool action_pressed(action_t a)
{
    if ((int)a == tapped)
        return true;
    for (int s = 0; s < BIND_SLOTS; s++)
        if (input_pressed(binds[a][s]))
            return true;
    return false;
}

/* Keys the game keeps for itself: the menu, quick save and load, detail,
   full screen, the frame counter and the screenshot. So does the pad's Start. */
static bool reserved(int code)
{
    return code == KEY_ESCAPE || code == KEY_F1 + 4 || code == KEY_F1 + 5 || code == KEY_F1 + 8 ||
           code == KEY_F11 || code == KEY_F12 || code == KEY_PRTSC || code == IN_PAD + PAD_START;
}

int input_any_pressed(void)
{
    for (int i = 1; i < IN_COUNT; i++)
        if (pressed[i] && !reserved(i))
            return i;
    return 0;
}

void input_default_bindings(void)
{
    static const unsigned char keys[NUM_ACTIONS][BIND_KEYS] = {
        [ACT_FORWARD] = { KEY_UP, KEY_W },
        [ACT_BACK] = { KEY_DOWN, KEY_S },
        [ACT_STRAFE_LEFT] = { KEY_A, KEY_COMMA },
        [ACT_STRAFE_RIGHT] = { KEY_D, KEY_PERIOD },
        [ACT_TURN_LEFT] = { KEY_LEFT },
        [ACT_TURN_RIGHT] = { KEY_RIGHT },
        [ACT_STRAFE] = { KEY_ALT },
        [ACT_RUN] = { KEY_LSHIFT, KEY_RSHIFT },
        [ACT_FIRE] = { KEY_CTRL, IN_MOUSE_LEFT },
        [ACT_USE] = { KEY_SPACE, KEY_E, IN_MOUSE_RIGHT },
        [ACT_NEXT_WEAPON] = { IN_WHEEL_DOWN },
        [ACT_PREV_WEAPON] = { IN_WHEEL_UP },
        [ACT_WEAPON1] = { KEY_1 },
        [ACT_WEAPON2] = { KEY_1 + 1 },
        [ACT_WEAPON3] = { KEY_1 + 2 },
        [ACT_WEAPON4] = { KEY_1 + 3 },
        [ACT_WEAPON5] = { KEY_1 + 4 },
        [ACT_WEAPON6] = { KEY_1 + 5 },
        [ACT_LOOK_UP] = { KEY_PGUP },
        [ACT_LOOK_DOWN] = { KEY_PGDN },
        [ACT_LOOK_AHEAD] = { KEY_END, IN_MOUSE_MIDDLE },
        [ACT_MAP] = { KEY_TAB },
        [ACT_SCORES] = { KEY_CAPSLOCK },
    };
    memset(binds, 0, sizeof binds);
    for (int a = 0; a < NUM_ACTIONS; a++)
        memcpy(binds[a], keys[a], BIND_KEYS);
#if FJ_BROWSER
    /* In a browser Ctrl+W closes the tab (and W is forward), and Alt opens
       the browser's menu: F and C do the same without the risk (the cover
       page, web/shell.html, says so). */
    binds[ACT_FIRE][2] = KEY_F;
    binds[ACT_STRAFE][1] = KEY_C;
    binds[ACT_MAP][1] = KEY_M; /* Tab moves the browser's focus */
#endif
#if FJ_PAD_JOYSTICK
    /* A PC joystick has two to four buttons. */
    binds[ACT_FIRE][BIND_PAD] = IN_PAD + PAD_A;
    binds[ACT_USE][BIND_PAD] = IN_PAD + PAD_B;
    binds[ACT_PREV_WEAPON][BIND_PAD] = IN_PAD + PAD_X;
    binds[ACT_NEXT_WEAPON][BIND_PAD] = IN_PAD + PAD_Y;
#elif FJ_PAD_HANDHELD
    if (plat_pad_one_stick()) {
        /* As Doom on the SNES: the stick or the d-pad walks and turns, L and R
           strafe, the face buttons do the rest, each by where it is. In a
           network game the scores and the chat are on the map. */
        int bottom = FJ_PAD_A_ON_RIGHT ? PAD_B : PAD_A, right = FJ_PAD_A_ON_RIGHT ? PAD_A : PAD_B;
        int left = FJ_PAD_A_ON_RIGHT ? PAD_Y : PAD_X, top = FJ_PAD_A_ON_RIGHT ? PAD_X : PAD_Y;
        binds[ACT_FORWARD][BIND_PAD] = IN_PAD + PAD_UP;
        binds[ACT_BACK][BIND_PAD] = IN_PAD + PAD_DOWN;
        binds[ACT_TURN_LEFT][BIND_PAD] = IN_PAD + PAD_LEFT;
        binds[ACT_TURN_RIGHT][BIND_PAD] = IN_PAD + PAD_RIGHT;
        binds[ACT_STRAFE_LEFT][BIND_PAD] = IN_PAD + PAD_LB;
        binds[ACT_STRAFE_RIGHT][BIND_PAD] = IN_PAD + PAD_RB;
        binds[ACT_FIRE][BIND_PAD] = (unsigned char)(IN_PAD + bottom);
        binds[ACT_USE][BIND_PAD] = (unsigned char)(IN_PAD + right);
        binds[ACT_RUN][BIND_PAD] = (unsigned char)(IN_PAD + left);
        binds[ACT_NEXT_WEAPON][BIND_PAD] = (unsigned char)(IN_PAD + top);
        binds[ACT_MAP][BIND_PAD] = IN_PAD + PAD_BACK;
#if FJ_PAD_NO_BACK
        /* The stick alone walks and turns: the d-pad has the map and the weapons. */
        binds[ACT_FORWARD][BIND_PAD] = binds[ACT_BACK][BIND_PAD] = 0;
        binds[ACT_TURN_LEFT][BIND_PAD] = binds[ACT_TURN_RIGHT][BIND_PAD] = 0;
        binds[ACT_MAP][BIND_PAD] = IN_PAD + PAD_UP;
        binds[ACT_LOOK_AHEAD][BIND_PAD] = IN_PAD + PAD_DOWN;
        binds[ACT_PREV_WEAPON][BIND_PAD] = IN_PAD + PAD_LEFT;
        binds[ACT_NEXT_WEAPON][BIND_PAD] = IN_PAD + PAD_RIGHT;
#endif
    } else if (FJ_PAD_ONE_STICK) {
        /* The New 3DS: two sticks and ZL, ZR, so as on any pad; it has no stick
           to click, and the d-pad is free. */
        binds[ACT_FIRE][BIND_PAD] = IN_PAD + PAD_RT;
        binds[ACT_USE][BIND_PAD] = IN_PAD + PAD_A;
        binds[ACT_RUN][BIND_PAD] = IN_PAD + PAD_LT;
        binds[ACT_PREV_WEAPON][BIND_PAD] = IN_PAD + PAD_LB;
        binds[ACT_NEXT_WEAPON][BIND_PAD] = IN_PAD + PAD_RB;
        binds[ACT_LOOK_AHEAD][BIND_PAD] = IN_PAD + PAD_B;
        binds[ACT_MAP][BIND_PAD] = IN_PAD + PAD_BACK;
        binds[ACT_STRAFE_LEFT][BIND_PAD] = IN_PAD + PAD_LEFT;
        binds[ACT_STRAFE_RIGHT][BIND_PAD] = IN_PAD + PAD_RIGHT;
        binds[ACT_SCORES][BIND_PAD] = IN_PAD + PAD_UP;
    } else {
        /* A handheld with two sticks and no triggers: fire with R, run with L, and
           the face buttons for the rest. The d-pad strafes. */
        binds[ACT_FIRE][BIND_PAD] = IN_PAD + PAD_RB;
        binds[ACT_RUN][BIND_PAD] = IN_PAD + PAD_LB;
        binds[ACT_USE][BIND_PAD] = IN_PAD + PAD_A;
        binds[ACT_NEXT_WEAPON][BIND_PAD] = IN_PAD + PAD_X;
        binds[ACT_PREV_WEAPON][BIND_PAD] = IN_PAD + PAD_Y;
        binds[ACT_LOOK_AHEAD][BIND_PAD] = IN_PAD + PAD_B;
        binds[ACT_MAP][BIND_PAD] = IN_PAD + PAD_BACK;
        binds[ACT_STRAFE_LEFT][BIND_PAD] = IN_PAD + PAD_LEFT;
        binds[ACT_STRAFE_RIGHT][BIND_PAD] = IN_PAD + PAD_RIGHT;
        binds[ACT_SCORES][BIND_PAD] = IN_PAD + PAD_UP; /* (held, in a network game; chat is on the d-pad's down) */
    }
#else
    binds[ACT_FIRE][BIND_PAD] = IN_PAD + PAD_RT;
    binds[ACT_USE][BIND_PAD] = IN_PAD + PAD_A;
    binds[ACT_RUN][BIND_PAD] = IN_PAD + PAD_LT;
    binds[ACT_PREV_WEAPON][BIND_PAD] = IN_PAD + PAD_LB;
    binds[ACT_NEXT_WEAPON][BIND_PAD] = IN_PAD + PAD_RB;
    binds[ACT_LOOK_AHEAD][BIND_PAD] = IN_PAD + PAD_RSTICK;
    binds[ACT_MAP][BIND_PAD] = IN_PAD + PAD_BACK;
    binds[ACT_SCORES][BIND_PAD] = IN_PAD + PAD_LSTICK;
#endif
}

void input_bind(action_t a, int code)
{
    if (code <= 0 || code >= IN_COUNT || reserved(code))
        return;
    for (int i = 0; i < NUM_ACTIONS; i++)
        for (int s = 0; s < BIND_SLOTS; s++)
            if (binds[i][s] == code)
                binds[i][s] = 0;
    if (code >= IN_PAD) {
        binds[a][BIND_PAD] = (unsigned char)code;
        return;
    }
    /* The newest goes first; with all taken, the oldest is dropped. */
    unsigned char keep[BIND_KEYS] = { (unsigned char)code };
    int n = 1;
    for (int s = 0; s < BIND_KEYS && n < BIND_KEYS; s++)
        if (binds[a][s])
            keep[n++] = binds[a][s];
    memcpy(binds[a], keep, BIND_KEYS);
}

void input_unbind(action_t a)
{
    memset(binds[a], 0, BIND_SLOTS);
}

int input_binding(action_t a, int slot)
{
    return binds[a][slot];
}

const char *input_name(int code)
{
    static const char *const keys[] = {
        "", "ESC", "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "-", "=", "BKSP", "TAB",
        "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "[", "]", "ENTER", "CTRL", "A", "S",
        "D", "F", "G", "H", "J", "K", "L", ";", "'", "`", "SHIFT", "\\", "Z", "X", "C", "V",
        "B", "N", "M", ",", ".", "/", "R.SHIFT", "KP *", "ALT", "SPACE", "CAPS", "F1", "F2",
        "F3", "F4", "F5", "F6", "F7", "F8", "F9", "F10", "NUMLOCK", "SCRLOCK", "HOME", "UP",
        "PGUP", "KP -", "LEFT", "KP 5", "RIGHT", "KP +", "END", "DOWN", "PGDN", "INS", "DEL",
        "", "", "<", "F11", "F12",
    };
    static const char *const others[] = { "MOUSE 1", "MOUSE 2", "MOUSE 3", "WHEEL UP",
                                          "WHEEL DOWN" };
    static const char *const buttons[PAD_BUTTONS] = {
        "PAD A", "PAD B", "PAD X", "PAD Y", "BACK", "START", "L3", "R3", "LB", "RB",
        "D-UP", "D-DOWN", "D-LEFT", "D-RIGHT", "LT", "RT",
    };
    if (code > 0 && code < (int)(sizeof keys / sizeof keys[0]) && keys[code][0])
        return keys[code];
    if (code >= IN_MOUSE_LEFT && code <= IN_WHEEL_DOWN)
        return others[code - IN_MOUSE_LEFT];
    if (code >= IN_PAD && code < IN_COUNT)
        return buttons[code - IN_PAD];
    return "?";
}

bool input_load_line(const char *line)
{
    char id[24];
    int c[BIND_SLOTS];
    if (sscanf(line, "bind.%23[a-z0-9_] = %d %d %d %d", id, &c[0], &c[1], &c[2], &c[3]) != 5)
        return false;
    for (int a = 0; a < NUM_ACTIONS; a++)
        if (strcmp(id, action_ids[a]) == 0) {
            for (int s = 0; s < BIND_SLOTS; s++)
                binds[a][s] = (unsigned char)(c[s] > 0 && c[s] < IN_COUNT && !reserved(c[s])
                                                  ? c[s] : 0);
            return true;
        }
    return true;
}

void input_save(FILE *f)
{
    for (int a = 0; a < NUM_ACTIONS; a++)
        fprintf(f, "bind.%s = %d %d %d %d\n", action_ids[a], binds[a][0], binds[a][1],
                binds[a][2], binds[a][3]);
}
