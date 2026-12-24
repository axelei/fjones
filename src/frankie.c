/*
 * Frankie's remarks (see frankie.h).
 *
 * Nothing here touches the game: chance comes from the sound's own dice,
 * so a level plays the same with him talking or not.
 */

#include "frankie.h"

#include <stdio.h>
#include <string.h>

#include "lang.h"
#include "menu.h"
#include "net_events.h"
#include "platform.h"
#include "play.h"
#include "sound.h"

#define SPREE_KILLS 3
#define SPREE_TICS  (2 * 35) /* the longest gap between the kills of a spree */

/* The order of voice_t is also how much a line matters: while one waits to
   be said, only one at least as far down the list takes its place. */
static const struct {
    const char *name; /* of the sound, followed by 1, 2... if there are several */
    int lines;        /* how many to choose from */
    int chance;       /* of saying anything, out of 256 */
    int quiet;        /* seconds that must have passed since his last line */
    int delay;        /* tics between what happens and the line */
} voices[NUM_VOICES] = {
    [VOICE_START]     = { "start",     10, 256, 0, 35 },
    [VOICE_SMASH]     = { "smash",     3, 80,  20, 18 },
    [VOICE_SPREE]     = { "spree",     3, 192, 20, 18 },
    [VOICE_HURT]      = { "hurt",      2, 256, 15, 25 },
    [VOICE_SECRET]    = { "secret",    3, 256, 4,  30 },
    [VOICE_SHOTGUN]   = { "shotgun",   1, 256, 2,  18 },
    [VOICE_SMG]       = { "smg",       1, 256, 2,  18 },
    [VOICE_LAUNCHER]  = { "launcher",  1, 256, 2,  18 },
    [VOICE_PLASMA]    = { "plasma",    1, 256, 2,  18 },
    [VOICE_BERSERK]   = { "berserk",   1, 256, 2,  18 },
    [VOICE_LIFEFORCE] = { "lifeforce", 1, 256, 2,  18 },
    [VOICE_BOSS]      = { "boss",      1, 256, 0,  50 },
    [VOICE_BOSSDEAD]  = { "bossdead",  1, 256, 0,  35 },
    [VOICE_DONE]      = { "done",      10, 256, 0, 0 },
};

static int pending = -1;       /* the line waiting to be said */
static int delay;              /* tics left until then */
static unsigned silence;       /* tics since his last line */
static int kills, kill_tics;   /* the spree so far */
static unsigned said[NUM_VOICES]; /* times, to go through the lines in turn */
static char subtitle[160];        /* the line being said, if they are wanted */
static uint32_t subtitle_until;   /* plat_ticks_ms when it goes */

/* Says the next of the lines for `what`. */
static void speak(int what)
{
    /* Each run of the game starts somewhere else in the lists. */
    static bool shuffled;
    if (!shuffled) {
        shuffled = true;
        unsigned seed = plat_ticks_ms() / 16;
        for (int i = 0; i < NUM_VOICES; i++)
            said[i] = seed + (unsigned)i;
    }
    char line[24];
    if (voices[what].lines > 1)
        snprintf(line, sizeof line, "%s%u", voices[what].name,
                 said[what] % (unsigned)voices[what].lines + 1);
    else
        snprintf(line, sizeof line, "%s", voices[what].name);
    said[what]++;
    sound_say(line);
    subtitle[0] = '\0';
    char key[32];
    snprintf(key, sizeof key, "voice.%s", line);
    const char *text = lang_get(key);
    if (settings.subtitles && text) {
        snprintf(subtitle, sizeof subtitle, "%s", text);
        /* Long enough to read: a longer line stays longer. */
        subtitle_until = plat_ticks_ms() + 1500 + 55 * (uint32_t)strlen(subtitle);
    }
    silence = 0;
}

void frankie_say(voice_t what)
{
    if (!settings.frankie || CONPLAYER->dead || (pending >= 0 && pending > (int)what))
        return;
    if (silence < (unsigned)voices[what].quiet * 35)
        return;
    if (voices[what].chance < 256 && !sound_chance(voices[what].chance))
        return;
    pending = what;
    delay = voices[what].delay;
}

/* A bot has no one to hear it. */
static void tell(const player_t *pl, int what)
{
    if (net_ev_recording && !pl->bot)
        net_ev_voice((int)(pl - players), what);
}

void frankie_player_say(const player_t *pl, voice_t what)
{
    if (pl == CONPLAYER)
        frankie_say(what);
    else
        tell(pl, (int)what);
}

void frankie_player_kill(const player_t *pl)
{
    if (pl == CONPLAYER)
        frankie_kill();
    else
        tell(pl, NUM_VOICES);
}

void frankie_told(int what)
{
    if (what == NUM_VOICES)
        frankie_kill();
    else if (what >= 0 && what < NUM_VOICES)
        frankie_say((voice_t)what);
}

const char *frankie_subtitle(void)
{
    if (!subtitle[0] || (int32_t)(subtitle_until - plat_ticks_ms()) <= 0)
        return NULL;
    return subtitle;
}

void frankie_level_done(void)
{
    pending = -1;
    if (settings.frankie)
        speak(VOICE_DONE);
}

void frankie_kill(void)
{
    kills++;
    kill_tics = SPREE_TICS;
    if (kills == SPREE_KILLS)
        frankie_say(VOICE_SPREE);
}

void frankie_tick(void)
{
    silence++;
    if (kill_tics > 0 && --kill_tics == 0)
        kills = 0;
    if (leveltime == 1)
        frankie_say(VOICE_START);
    if (pending < 0 || --delay > 0)
        return;
    if (!CONPLAYER->dead && settings.frankie)
        speak(pending);
    pending = -1;
}

static bool boss_noticed;

void frankie_boss_in_view(void)
{
    if (!boss_noticed) {
        boss_noticed = true;
        frankie_say(VOICE_BOSS);
    }
}

void frankie_reset(void)
{
    boss_noticed = false;
    pending = -1;
    subtitle[0] = '\0';
    kills = kill_tics = 0;
    silence = 60 * 35;
}
