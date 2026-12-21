#include "textpad.h"

#include <string.h>

#include "platform.h"

/* (what a name, an address and a chat line need; a space comes first, so a new word is easy) */
static const char set[] = " ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789.:-_?!,'";

void textpad_start(textpad_t *tp)
{
    tp->pick = 1; /* A */
}

char textpad_char(const textpad_t *tp)
{
    return set[tp->pick];
}

textpad_result_t textpad_update(textpad_t *tp, char *buf, size_t size, const bool *pressed)
{
    int n = (int)sizeof set - 1;
    size_t len = strlen(buf);
    if (pressed[KEY_ESCAPE])
        return TEXTPAD_CANCELLED;
    if (pressed[KEY_ENTER])
        return TEXTPAD_DONE;
    if (pressed[KEY_UP])
        tp->pick = (tp->pick + n - 1) % n;
    if (pressed[KEY_DOWN])
        tp->pick = (tp->pick + 1) % n;
    if (pressed[KEY_RIGHT] && len + 1 < size) {
        buf[len++] = set[tp->pick];
        buf[len] = '\0';
    }
    if (pressed[KEY_LEFT] && len > 0) {
        /* (a whole UTF-8 character: a name offered may have accents) */
        do
            len--;
        while (len > 0 && ((unsigned char)buf[len] & 0xC0) == 0x80);
        buf[len] = '\0';
    }
    return TEXTPAD_EDITING;
}
