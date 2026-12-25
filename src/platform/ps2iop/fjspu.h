#ifndef FJ_SPU_H
#define FJ_SPU_H

/*
 * What the program on the PlayStation 2's main processor (wave_ps2.c) asks of the module on the I/O
 * processor (fjspu.c), which has the sound chip.
 */

#define FJSPU_SERVER 0x464A5350 /* "FJSP" */

enum {
    FJSPU_BATCH = 1, /* an array of fjspu_write */
    FJSPU_UPLOAD,    /* from, to, bytes: I/O processor's memory to sound memory, and wait for it */
    FJSPU_READ,      /* what, entry: one register back (FJSPU_PARAM or FJSPU_ADDR) */
};

enum { FJSPU_PARAM, FJSPU_SWITCH, FJSPU_ADDR };

typedef struct {
    unsigned short what, entry;
    unsigned int value;
} fjspu_write;

#define FJSPU_WRITES 32 /* at most in a batch */

#endif
