/*
 * USB keyboards and mice on the consoles (the menu's Keyboard and Mouse, off until asked for): what
 * their libraries share. The keys are held by the game's codes; each platform file fills them from the
 * USB key numbers its library gives. Included by that file only.
 */

#ifndef FJ_USBKBD_H
#define FJ_USBKBD_H

#include <string.h>

#include "platform.h"

static bool kbd_on;               /* asked for */
static bool kbd_keys[KEY_COUNT];  /* held */
static int mouse_x, mouse_y, mouse_z; /* moved since plat_mouse */
static unsigned mouse_buttons;    /* MOUSE_*: held */
static unsigned mouse_clicked;    /* pressed since plat_mouse */

/* The game's code (a PC keyboard's scancode) of a USB key number; 0 if it has none. */
static inline int usb_key(int usage)
{
    static const uint8_t codes[] = {
        0, 0, 0, 0,
        /* a..z */
        0x1E, 0x30, 0x2E, 0x20, 0x12, 0x21, 0x22, 0x23, 0x17, 0x24, 0x25, 0x26, 0x32,
        0x31, 0x18, 0x19, 0x10, 0x13, 0x1F, 0x14, 0x16, 0x2F, 0x11, 0x2D, 0x15, 0x2C,
        /* 1..9, 0 */
        0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B,
        /* enter, escape, backspace, tab, space, - = [ ] \ (non-US #) ; ' ` , . /, caps lock */
        0x1C, 0x01, 0x0E, 0x0F, 0x39, 0x0C, 0x0D, 0x1A, 0x1B, 0x2B, 0x2B, 0x27, 0x28, 0x29, 0x33, 0x34, 0x35, 0x3A,
        /* F1..F12 */
        0x3B, 0x3C, 0x3D, 0x3E, 0x3F, 0x40, 0x41, 0x42, 0x43, 0x44, 0x57, 0x58,
        /* print screen, scroll lock, pause, insert, home, page up, delete, end, page down */
        0x54, 0, 0, 0x52, 0x47, 0x49, 0x53, 0x4F, 0x51,
        /* right, left, down, up, num lock, keypad / * - + enter */
        0x4D, 0x4B, 0x50, 0x48, 0, 0x35, 0x37, 0x4A, 0x4E, 0x1C,
    };
    const int code = usage > 0 && usage < (int)sizeof codes ? codes[usage] : 0;
    return code < KEY_COUNT ? code : 0;
}

static inline void usb_key_set(int usage, bool down)
{
    const int k = usb_key(usage);
    if (k)
        kbd_keys[k] = down;
}

/* The modifiers, as the USB report's bits: control, shift, alt, the system key; left, then right. */
static inline void usb_modifiers(unsigned bits)
{
    kbd_keys[KEY_CTRL] = (bits & 0x11) != 0;
    kbd_keys[KEY_LSHIFT] = (bits & 0x02) != 0;
    kbd_keys[KEY_RSHIFT] = (bits & 0x20) != 0;
    kbd_keys[KEY_ALT] = (bits & 0x44) != 0;
}

static inline void usb_mouse_button(unsigned which, bool down)
{
    if (down && !(mouse_buttons & which))
        mouse_clicked |= which;
    mouse_buttons = down ? mouse_buttons | which : mouse_buttons & ~which;
}

static inline void usb_forget(void)
{
    memset(kbd_keys, 0, sizeof kbd_keys);
    mouse_x = mouse_y = mouse_z = 0;
    mouse_buttons = mouse_clicked = 0;
}

static inline bool usb_key_down(int key) { return kbd_on && key > 0 && key < KEY_COUNT && kbd_keys[key]; }

static inline void usb_mouse(plat_mouse_t *m)
{
    memset(m, 0, sizeof *m);
    if (!kbd_on)
        return;
    m->dx = mouse_x;
    m->dy = mouse_y;
    m->wheel = mouse_z;
    m->buttons = mouse_buttons | mouse_clicked;
    mouse_x = mouse_y = mouse_z = 0;
    mouse_clicked = 0;
}

#endif
