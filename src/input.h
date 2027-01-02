#ifndef FJ_INPUT_H
#define FJ_INPUT_H

/*
 * What the player does, whichever way it is done: keys, mouse buttons, the
 * wheel and gamepad buttons all have an input code, and each action of the
 * game is bound to some of them. The options can change the bindings.
 */

#include <stdbool.h>
#include <stdio.h>

#include "platform.h"

/* Input codes: 0 is none, 1..127 are keys (KEY_*, platform.h), then: */
enum {
    IN_MOUSE_LEFT = KEY_COUNT,
    IN_MOUSE_RIGHT,
    IN_MOUSE_MIDDLE,
    IN_WHEEL_UP,
    IN_WHEEL_DOWN,
    IN_PAD,                         /* IN_PAD + PAD_* */
    IN_COUNT = IN_PAD + PAD_BUTTONS
};

typedef enum {
    ACT_FORWARD, ACT_BACK, ACT_STRAFE_LEFT, ACT_STRAFE_RIGHT, ACT_TURN_LEFT, ACT_TURN_RIGHT,
    ACT_STRAFE, /* held: turning strafes instead */
    ACT_RUN, ACT_FIRE, ACT_USE, ACT_NEXT_WEAPON, ACT_PREV_WEAPON,
    ACT_WEAPON1, ACT_WEAPON2, ACT_WEAPON3, ACT_WEAPON4, ACT_WEAPON5, ACT_WEAPON6,
    ACT_LOOK_UP, ACT_LOOK_DOWN, ACT_LOOK_AHEAD, ACT_MAP,
    ACT_SCORES, /* held, in a network game: who has how many frags */
    NUM_ACTIONS
} action_t;

/* Of an action's bindings, the first BIND_PAD are keys and mouse buttons,
   the last a gamepad button. 0: free. */
#define BIND_KEYS  3
#define BIND_PAD   BIND_KEYS
#define BIND_SLOTS (BIND_KEYS + 1)

/* The style (PAD_STYLE_*) of the pad the player is using now, for the hints that
   show buttons as pictures: PAD_STYLE_NONE while the keyboard or mouse is. */
int input_pad_style(void);
/* While set, hints are for a pad of this PAD_STYLE_* (another player's view of a split screen); 0 ends it. */
void input_hint_style(int style);

/* Reads the keyboard, mouse and (if `pad`) gamepad. Once a tic. */
void input_update(bool pad);
/* This tic's mouse movement and gamepad. */
const plat_mouse_t *input_mouse(void);
const plat_pad_t *input_pad(void);
/* Whether the gamepad may shake. */
void input_set_rumble(bool on);
/* Shakes the gamepad: strength of the heavy and light motors, in percent,
   for `ms` milliseconds. A weaker one doesn't cut a stronger one short. */
void input_rumble(int heavy, int light, int ms);
/* The touch controls' drag this tic (FJ_TOUCH_OPTION), in mouse counts; its taps press the actions. */
void input_touch(int *dx, int *dy);

/* Held, and gone down this tic. */
bool input_down(int code);
bool input_pressed(int code);
bool action_down(action_t a);
#if FJ_SPLITSCREEN
/* True if any of those pad buttons (1 << PAD_*) is bound to the action. */
bool input_buttons_do(uint32_t buttons, action_t a);
#endif
bool action_pressed(action_t a);
/* The first code pressed this tic that can be bound, or 0. */
int input_any_pressed(void);

void input_default_bindings(void);
/* Binds a code to an action, taking it from any other. */
void input_bind(action_t a, int code);
void input_unbind(action_t a);
int input_binding(action_t a, int slot);
/* "W", "MOUSE 1", "PAD A"... */
const char *input_name(int code);

/* The bindings in the settings file: a line each, "bind.N = a b c d".
   input_load_line returns true if the line was one. */
bool input_load_line(const char *line);
void input_save(FILE *f);

#endif
