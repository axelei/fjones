#ifndef FJ_SOUND_H
#define FJ_SOUND_H

/*
 * Sound effects: up to SOUND_CHANNELS_MAX sounds mixed in software, at
 * the chosen rate, in stereo or mono, into what the platform plays (the
 * Sound Blaster on DOS, SDL elsewhere). Sounds from things in the level
 * are quieter with distance and panned by where they are; sounds the
 * player makes, and the menu's, play centred.
 *
 * The sounds are sounds/<name>.snd in DATA.PAK, packed from
 * data/sounds/<name>.wav.
 */

#include <stdbool.h>
#include <stdint.h>

#include "fixed.h"

typedef enum {
    SFX_NONE,
    SFX_PISTOL, SFX_SMG, SFX_SHOTGUN, SFX_PLASMA, SFX_PLASMA_HIT, SFX_SHOTGUN_PUMP, SFX_KNIFE_SWING, SFX_KNIFE_HIT, SFX_KNIFE_WALL,
    SFX_COP_SHOT,
    SFX_PLAYER_PAIN, SFX_PLAYER_DEATH, SFX_OOF,
    SFX_ITEM_PICKUP, SFX_WEAPON_PICKUP, SFX_KEY_PICKUP, SFX_TREASURE_PICKUP,
    SFX_LOCKED, SFX_DOOR_OPEN, SFX_DOOR_CLOSE, SFX_LIFT_START, SFX_LIFT_STOP,
    SFX_BARREL_EXPLODE, SFX_EXIT_SWITCH, SFX_SWITCH, SFX_BUTTON, SFX_FLOOR_MOVE, SFX_FLOOR_STOP,
    SFX_ZOMBIE_SIGHT, SFX_ZOMBIE_ACTIVE, SFX_ZOMBIE_ATTACK, SFX_ZOMBIE_PAIN, SFX_ZOMBIE_DEATH,
    SFX_COP_SIGHT, SFX_COP_ACTIVE, SFX_COP_PAIN, SFX_COP_DEATH,
    SFX_DOG_SIGHT, SFX_DOG_ACTIVE, SFX_DOG_ATTACK, SFX_DOG_PAIN, SFX_DOG_DEATH,
    SFX_GAZER_SIGHT, SFX_GAZER_ACTIVE, SFX_GAZER_ATTACK, SFX_GAZER_PAIN, SFX_GAZER_DEATH,
    SFX_CYB_SIGHT, SFX_CYB_ACTIVE, SFX_CYB_PAIN, SFX_CYB_DEATH,
    SFX_BEAST_SIGHT, SFX_BEAST_ACTIVE, SFX_BEAST_CLAW, SFX_BEAST_SPIT, SFX_BEAST_PAIN,
    SFX_BEAST_DEATH, SFX_ACID_HIT,
    SFX_DEMON_SIGHT, SFX_DEMON_ACTIVE, SFX_DEMON_ATTACK, SFX_DEMON_PAIN, SFX_DEMON_DEATH,
    SFX_GOBLIN_SIGHT, SFX_GOBLIN_ACTIVE, SFX_GOBLIN_THROW, SFX_GOBLIN_PAIN, SFX_GOBLIN_DEATH,
    SFX_BALL_HIT, SFX_SECRET, SFX_WALL_BREAK, SFX_TELEPORT,
    SFX_BREAK_GLASS, SFX_BREAK_WOOD, SFX_BREAK_METAL,
    SFX_VOICE, /* whatever Frankie is saying (sound_say) */
    SFX_GLAUNCHER, SFX_GLAUNCHER_LOAD, SFX_GRENADE_BOUNCE, SFX_GRENADE_EXPLODE,
    SFX_CHICKEN, SFX_RAT, SFX_THUNDER,
    SFX_MENU_MOVE, SFX_MENU_CHANGE, SFX_MENU_SELECT, SFX_MENU_BACK, SFX_MENU_OPEN,
    NUM_SFX
} sfx_id;

#define SOUND_VOLUME_MAX   15
#define SOUND_CHANNELS_MAX 32

/* Mixing rates offered, lowest first. */
/* Milliseconds to mix a second of sound (for -bench; see sound.c). */
uint32_t sound_bench_mix(int rate, bool stereo, bool bits16, int nch);
#define SOUND_NUM_RATES 3
extern const int sound_rates[SOUND_NUM_RATES];

/* Loads the sounds and opens the output with these settings (or not, if
   `on` is false or there is no device). */
void sound_init(bool on, int rate, bool stereo, int channels, int volume);
void sound_shutdown(void);

/* Where memory is short, a level keeps only the voices of its monsters: forget
   them all, name one sound of each that is needed, then load. */
void sound_forget_monsters(void);
void sound_want_monster(int id);
void sound_load_monsters(void);
/* Changes the settings; reopens the output if needed. */
void sound_configure(bool on, int rate, bool stereo, int channels, int volume);
/* Spoken lines have a volume of their own, 0..SOUND_VOLUME_MAX. */
void sound_set_voice_volume(int volume);

/* The device in use ("SB PRO", ...; "" if it has no name), or NULL if none
   was found. */
const char *sound_device_name(void);
/* Which device sound_configure() is to use: its platform number, or 0 for
   the best one. */
void sound_set_device(int id);
/* Steps the options through off and each device found (dir: -1 or 1). */
void sound_next_device(bool *on, int *id, int dir);
/* The device mixes the sounds itself: no mixing rate to choose. */
bool sound_device_mixes(void);
/* The device plays tunes, not the sounds: one at a time, and no speech. */
bool sound_device_tones(void);
/* Output is open and playing. */
bool sound_active(void);
/* What the device can do. */
bool sound_can_stereo(void);
bool sound_rate_ok(int rate, bool stereo);

/* A sound from a thing (NULL, or the player: played centred). A thing
   plays one sound at a time: a new one replaces its last. */
struct mobj_s;
void sound_start(const struct mobj_s *origin, sfx_id id);
/* A sound from a fixed point, e.g. a door; `key` (the sector) plays one at
   a time like a thing. */
void sound_start_at(const void *key, fixed_t x, fixed_t y, sfx_id id);
/* A thing is going away: its sounds play on from where it was. */
void sound_forget_origin(const struct mobj_s *origin);
/* The level is going away: stops its sounds (the menu's play on). */
void sound_stop_level(void);
/* Once per tic in a level: follows moving things and the listener. */
void sound_update(void);
/* Says a spoken line, sounds/vo_<line>.snd (the current language's, if it
   has one), cutting off any other. It is read from disk now. */
void sound_say(const char *line);
/* True with a chance of n/256, from a generator of its own, so that sounds
   can be random without changing the game. */
bool sound_chance(int n);

/* --- for the platform ---------------------------------------------------------- */

typedef struct {
    int rate;     /* samples per second, as actually played */
    bool stereo;  /* left, right interleaved */
    bool bits16;  /* signed 16-bit, else unsigned 8-bit */
} sound_format_t;

/* Mixes the next `frames` frames into `buf` (called from the platform's
   audio callback or interrupt, with the sound lock held). Integer only. */
void sound_mix(void *buf, int frames, const sound_format_t *fmt);

#endif
