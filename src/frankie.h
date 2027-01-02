#ifndef FJ_FRANKIE_H
#define FJ_FRANKIE_H

/*
 * Frankie's remarks: a spoken line now and then, when something happens.
 * What he says is in art/voice/<language>.txt; each line is a sound,
 * sounds/vo_<name>.snd, read from disk when he says it.
 */

typedef enum {
    VOICE_START,    /* a level begins */
    VOICE_SMASH,    /* scenery smashed */
    VOICE_SPREE,    /* three kills in a row */
    VOICE_HURT,     /* badly hurt */
    VOICE_SECRET,
    VOICE_SHOTGUN,  /* a weapon picked up for the first time */
    VOICE_SMG,
    VOICE_LAUNCHER,
    VOICE_PLASMA,
    VOICE_BERSERK,  /* power-ups */
    VOICE_LIFEFORCE,
    VOICE_BOSS,     /* he first sets eyes on the boss (frankie_boss_in_view) */
    VOICE_BOSSDEAD,
    VOICE_DONE,     /* a level finished (frankie_level_done) */
    NUM_VOICES
} voice_t;

/* Something worth a remark happened. He may let it pass: he doesn't talk
   all the time. */
void frankie_say(voice_t what);
/* Something has happened to `pl` that he remarks on: said here if it is this machine's player, sent to the
   guest whose player it is otherwise (each player is Frankie on their own screen). */
struct player_s;
void frankie_player_say(const struct player_s *pl, voice_t what);
/* `pl` killed something (three in a row is a spree). */
void frankie_player_kill(const struct player_s *pl);
/* A guest is told of one by the host: a voice_t, or NUM_VOICES for a kill. */
void frankie_told(int what);
/* The boss is on screen: he remarks on it the first time in a level. */
void frankie_boss_in_view(const struct player_s *pl);
/* The level is over: says something right away (the game's tics, which
   say the other lines, have stopped). */
void frankie_level_done(void);
/* What he is saying, to be written on screen, or NULL. */
const char *frankie_subtitle(void);
/* The player killed something. */
void frankie_kill(void);
/* Once per tic in a level. */
void frankie_tick(void);
/* A level is starting (or a saved game was loaded). */
void frankie_reset(void);

#endif
