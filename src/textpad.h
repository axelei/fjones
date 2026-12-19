#ifndef FJ_TEXTPAD_H
#define FJ_TEXTPAD_H

/*
 * Typing without a keyboard (handhelds, a phone): the d-pad picks a character and adds it. Up and down
 * go through the letters, digits and a few marks, right adds the one showing, left takes the last away,
 * Enter (the pad's A) is done, Escape (B) gives up. The keys are the ones the game makes of the pad.
 */

#include <stdbool.h>
#include <stddef.h>

typedef struct {
    int pick; /* the character showing, an index into the set */
} textpad_t;

typedef enum { TEXTPAD_EDITING, TEXTPAD_DONE, TEXTPAD_CANCELLED } textpad_result_t;

void textpad_start(textpad_t *tp);
/* `pressed`: the keys that went down this tic. */
textpad_result_t textpad_update(textpad_t *tp, char *buf, size_t size, const bool *pressed);
/* The character that is showing, to be drawn after the text. */
char textpad_char(const textpad_t *tp);

#endif
