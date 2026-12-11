/*
 * Sound effects: the channels and the software mixer (see sound.h).
 *
 * The game thread starts, moves and stops channels under the platform's
 * sound lock; the platform calls sound_mix() from its audio callback (SDL)
 * or the Sound Blaster's interrupt (DOS), so the mixer uses only integer
 * arithmetic and memory that is already there.
 */

#include "sound.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pak.h"
#include "platform.h"
#include "play.h"

#define CLIP_DIST  1200 /* map units: farther away, not heard */
#define CLOSE_DIST 160  /* nearer, full volume */
#define POS_BITS   10   /* sample position: 22.10 fixed point */
#define MIX_BLOCK  512  /* frames mixed at a time */

const int sound_rates[SOUND_NUM_RATES] = { 11025, 22050, 44100 };

typedef struct {
    const char *name;
    int priority; /* higher ones take channels from lower ones */
    int volume;   /* 0..128 */
} sfx_def_t;

static const sfx_def_t defs[NUM_SFX] = {
    [SFX_PISTOL]         = { "pistol",         64,  110 },
    [SFX_SMG]            = { "smg",            64,  105 },
    [SFX_SHOTGUN]        = { "shotgun",        64,  120 },
    [SFX_PLASMA]         = { "plasma",         64,  110 },
    [SFX_PLASMA_HIT]     = { "plasma_hit",     64,  115 },
    [SFX_SHOTGUN_PUMP]   = { "shotgun_pump",   64,  90 },
    [SFX_KNIFE_SWING]    = { "knife_swing",    64,  90 },
    [SFX_KNIFE_HIT]      = { "knife_hit",      64,  110 },
    [SFX_KNIFE_WALL]     = { "knife_wall",     64,  90 },
    [SFX_COP_SHOT]       = { "cop_shot",       64,  110 },
    [SFX_PLAYER_PAIN]    = { "player_pain",    96,  110 },
    [SFX_PLAYER_DEATH]   = { "player_death",   128, 120 },
    [SFX_OOF]            = { "oof",            96,  90 },
    [SFX_ITEM_PICKUP]    = { "item_pickup",    78,  90 },
    [SFX_WEAPON_PICKUP]  = { "weapon_pickup",  78,  100 },
    [SFX_TREASURE_PICKUP] = { "treasure_pickup", 64, 110 },
    [SFX_KEY_PICKUP]     = { "key_pickup",     78,  100 },
    [SFX_LOCKED]         = { "locked",         78,  90 },
    [SFX_DOOR_OPEN]      = { "door_open",      100, 100 },
    [SFX_DOOR_CLOSE]     = { "door_close",     100, 100 },
    [SFX_LIFT_START]     = { "lift_start",     100, 100 },
    [SFX_LIFT_STOP]      = { "lift_stop",      100, 100 },
    [SFX_BARREL_EXPLODE] = { "barrel_explode", 70,  128 },
    [SFX_EXIT_SWITCH]    = { "exit_switch",    78,  100 },
    [SFX_SWITCH]         = { "switch",         78,  100 },
    [SFX_BUTTON]         = { "button",         78,  100 },
    [SFX_FLOOR_MOVE]     = { "floor_move",     100, 100 },
    [SFX_FLOOR_STOP]     = { "floor_stop",     100, 100 },
    [SFX_ZOMBIE_SIGHT]   = { "zombie_sight",   98,  115 },
    [SFX_ZOMBIE_ACTIVE]  = { "zombie_active",  120, 95 },
    [SFX_ZOMBIE_ATTACK]  = { "zombie_attack",  70,  105 },
    [SFX_ZOMBIE_PAIN]    = { "zombie_pain",    96,  105 },
    [SFX_ZOMBIE_DEATH]   = { "zombie_death",   70,  115 },
    [SFX_COP_SIGHT]      = { "cop_sight",      98,  115 },
    [SFX_COP_ACTIVE]     = { "cop_active",     120, 85 },
    [SFX_COP_PAIN]       = { "cop_pain",       96,  105 },
    [SFX_COP_DEATH]      = { "cop_death",      70,  115 },
    [SFX_DOG_SIGHT]      = { "dog_sight",      98,  115 },
    [SFX_DOG_ACTIVE]     = { "dog_active",     120, 95 },
    [SFX_DOG_ATTACK]     = { "dog_attack",     70,  105 },
    [SFX_DOG_PAIN]       = { "dog_pain",       96,  105 },
    [SFX_DOG_DEATH]      = { "dog_death",      70,  115 },
    [SFX_GAZER_SIGHT]    = { "gazer_sight",    98,  115 },
    [SFX_GAZER_ACTIVE]   = { "gazer_active",   120, 90 },
    [SFX_GAZER_ATTACK]   = { "gazer_attack",   70,  110 },
    [SFX_GAZER_PAIN]     = { "gazer_pain",     96,  105 },
    [SFX_GAZER_DEATH]    = { "gazer_death",    70,  115 },
    [SFX_CYB_SIGHT]      = { "cyborg_sight",   98,  115 },
    [SFX_CYB_ACTIVE]     = { "cyborg_active",  120, 85 },
    [SFX_CYB_PAIN]       = { "cyborg_pain",    96,  105 },
    [SFX_CYB_DEATH]      = { "cyborg_death",   70,  115 },
    [SFX_BEAST_SIGHT]    = { "beast_sight",    98,  120 },
    [SFX_BEAST_ACTIVE]   = { "beast_active",   120, 90 },
    [SFX_BEAST_CLAW]     = { "beast_claw",     70,  110 },
    [SFX_BEAST_SPIT]     = { "beast_spit",     70,  105 },
    [SFX_BEAST_PAIN]     = { "beast_pain",     96,  110 },
    [SFX_BEAST_DEATH]    = { "beast_death",    70,  120 },
    [SFX_ACID_HIT]       = { "acid_hit",       70,  105 },
    [SFX_DEMON_SIGHT]    = { "demon_sight",    98,  127 },
    [SFX_DEMON_ACTIVE]   = { "demon_active",   120, 100 },
    [SFX_DEMON_ATTACK]   = { "demon_attack",   70,  115 },
    [SFX_DEMON_PAIN]     = { "demon_pain",     96,  115 },
    [SFX_DEMON_DEATH]    = { "demon_death",    70,  127 },
    [SFX_GOBLIN_SIGHT]   = { "goblin_sight",   98,  105 },
    [SFX_GOBLIN_ACTIVE]  = { "goblin_active",  120, 85 },
    [SFX_GOBLIN_THROW]   = { "goblin_throw",   70,  100 },
    [SFX_GOBLIN_PAIN]    = { "goblin_pain",    96,  100 },
    [SFX_GOBLIN_DEATH]   = { "goblin_death",   70,  110 },
    [SFX_BALL_HIT]       = { "ball_hit",       70,  110 },
    [SFX_SECRET]         = { "secret",         110, 110 },
    [SFX_WALL_BREAK]     = { "wall_break",     100, 120 },
    [SFX_TELEPORT]       = { "teleport",       100, 110 },
    [SFX_BREAK_GLASS]    = { "break_glass",    72,  115 },
    [SFX_BREAK_WOOD]     = { "break_wood",     72,  115 },
    [SFX_BREAK_METAL]    = { "break_metal",    72,  115 },
    [SFX_VOICE]          = { "",               125, 128 }, /* no sample of its own */
    [SFX_GLAUNCHER]      = { "glauncher",      64,  115 },
    [SFX_GLAUNCHER_LOAD] = { "glauncher_load", 64,  90 },
    [SFX_GRENADE_BOUNCE] = { "grenade_bounce", 60,  95 },
    [SFX_GRENADE_EXPLODE] = { "grenade_explode", 70, 128 },
    [SFX_STEP_STONE]     = { "step_stone",     127, 45 },
    [SFX_STEP_GRASS]     = { "step_grass",     127, 55 },
    [SFX_STEP_METAL]     = { "step_metal",     127, 40 },
    [SFX_STEP_WATER]     = { "step_water",     127, 60 },
    [SFX_CHICKEN]        = { "chicken",        100, 100 },
    [SFX_RAT]            = { "rat",            100, 85 },
    [SFX_THUNDER]        = { "thunder",        90,  120 },
    [SFX_MENU_MOVE]      = { "menu_move",      0,   80 },
    [SFX_MENU_CHANGE]    = { "menu_change",    0,   80 },
    [SFX_MENU_SELECT]    = { "menu_select",    0,   90 },
    [SFX_MENU_BACK]      = { "menu_back",      0,   80 },
    [SFX_MENU_OPEN]      = { "menu_open",      0,   90 },
};

typedef struct {
    uint8_t *data; /* the whole .snd entry; samples from data + 8 */
    uint32_t length;
    int rate;
} sample_t;

typedef struct {
    const sample_t *s;    /* NULL: free */
    sfx_id id;
    uint32_t pos, step;   /* 22.10 */
    int vol_l, vol_r;     /* 0..256 */
    /* Game side */
    const void *key;      /* thing or sector it comes from, or NULL */
    const mobj_t *origin; /* thing to follow, while it exists */
    bool positional;
    bool level;           /* stopped with the level (not the menu's) */
    fixed_t x, y;
    unsigned started;
    int priority;
} channel_t;

static sample_t samples[NUM_SFX];
static channel_t channels[SOUND_CHANNELS_MAX];
static int num_channels = 4;
static int master = 12;        /* 0..SOUND_VOLUME_MAX */
static int voice_master = 12;
static bool want_stereo = true;
static bool open_now;
static int open_rate;
static bool open_stereo;
static bool detected, have_device;
static plat_sound_caps_t caps;
static unsigned start_count;
static uint32_t rng_state = 0x1234567u;
/* The spoken lines are too much to keep in memory: the one being said is
   read into this, which holds the longest. */
static uint8_t *voice_buf;
static uint32_t voice_size;

/* --- the mixer (audio thread or interrupt) ------------------------------------------ */

static int32_t acc[MIX_BLOCK * 2];

void sound_mix(void *buf, int frames, const sound_format_t *fmt)
{
    uint8_t *out8 = buf;
    int16_t *out16 = buf;
    int nch = fmt->stereo ? 2 : 1;
    while (frames > 0) {
        int n = frames < MIX_BLOCK ? frames : MIX_BLOCK;
        memset(acc, 0, (size_t)n * nch * sizeof acc[0]);
        for (int c = 0; c < num_channels; c++) {
            channel_t *ch = &channels[c];
            const sample_t *s = ch->s;
            if (!s)
                continue;
            if (!ch->step) /* rates never change while open */
                ch->step = ((uint32_t)s->rate << POS_BITS) / (uint32_t)fmt->rate;
            const uint8_t *data = s->data + 8;
            uint32_t pos = ch->pos, step = ch->step;
            uint32_t end = s->length << POS_BITS;
            int32_t *a = acc;
            int i = 0;
            if (fmt->stereo) {
                int vl = ch->vol_l, vr = ch->vol_r;
                for (; i < n && pos < end; i++, pos += step) {
                    int v = (int)data[pos >> POS_BITS] - 128;
                    a[0] += v * vl;
                    a[1] += v * vr;
                    a += 2;
                }
            } else {
                int vm = (ch->vol_l + ch->vol_r) >> 1;
                for (; i < n && pos < end; i++, pos += step)
                    *a++ += ((int)data[pos >> POS_BITS] - 128) * vm;
            }
            ch->pos = pos;
            if (pos >= end)
                ch->s = NULL;
        }
        int total = n * nch;
        if (fmt->bits16) {
            for (int i = 0; i < total; i++) {
                int32_t v = acc[i];
                *out16++ = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
            }
        } else {
            for (int i = 0; i < total; i++) {
                int32_t v = acc[i] >> 8;
                *out8++ = (uint8_t)((v > 127 ? 127 : v < -128 ? -128 : v) + 128);
            }
        }
        frames -= n;
    }
}

/* --- devices ----------------------------------------------------------------------- */

static void close_output(void)
{
    if (open_now) {
        plat_sound_close();
        open_now = false;
    }
    for (int i = 0; i < SOUND_CHANNELS_MAX; i++)
        channels[i].s = NULL;
}

const char *sound_device_name(void)
{
    return have_device ? caps.name : NULL;
}

bool sound_active(void)
{
    return open_now;
}

bool sound_can_stereo(void)
{
    return have_device && caps.max_rate_stereo > 0;
}

bool sound_rate_ok(int rate, bool stereo)
{
    if (!have_device)
        return false;
    int max = stereo ? caps.max_rate_stereo : caps.max_rate_mono;
    /* A little slack: 22050 on a card that does 22222, ... */
    return rate <= max + max / 50;
}

#ifdef __DJGPP__
/* On a 486 the sounds are the largest thing in memory (2.6 MB at their
   18.8 kHz): they are kept at 11 kHz, the rate the card is run at there, made
   by linear interpolation. Each is read into one scratch buffer and the small
   copy allocated right after the last one, so memory does not fragment. */
#define SMALL_RATE 11025

static void load_samples(void)
{
    uint32_t biggest = 0;
    int index[NUM_SFX];
    for (int i = 1; i < NUM_SFX; i++) {
        char name[48];
        snprintf(name, sizeof name, "sounds/%s.snd", defs[i].name);
        index[i] = pak_find(name);
        if (index[i] >= 0 && pak_entry_size(index[i]) > biggest)
            biggest = pak_entry_size(index[i]);
    }
    uint8_t *tmp = malloc(biggest ? biggest : 1);
    if (!tmp)
        return;
    for (int i = 1; i < NUM_SFX; i++) {
        if (index[i] < 0)
            continue;
        uint32_t size = pak_entry_size(index[i]);
        if (size < 8 || !pak_read(index[i], tmp))
            continue;
        uint32_t len = (uint32_t)(tmp[4] | tmp[5] << 8 | tmp[6] << 16 | (uint32_t)tmp[7] << 24);
        uint32_t rate = (uint32_t)(tmp[0] | tmp[1] << 8);
        if (len > size - 8)
            len = size - 8;
        uint32_t n = rate > SMALL_RATE && len > 1 ? (uint32_t)((uint64_t)len * SMALL_RATE / rate) : len;
        uint8_t *d = malloc(8 + (size_t)n);
        if (!d)
            continue;
        memcpy(d, tmp, 8);
        if (n == len) {
            memcpy(d + 8, tmp + 8, len);
        } else {
            d[0] = (uint8_t)(SMALL_RATE & 255);
            d[1] = (uint8_t)(SMALL_RATE >> 8);
            d[4] = (uint8_t)n;
            d[5] = (uint8_t)(n >> 8);
            d[6] = (uint8_t)(n >> 16);
            d[7] = (uint8_t)(n >> 24);
            for (uint32_t k = 0; k < n; k++) {
                uint32_t pos = (uint32_t)(((uint64_t)k * rate << 8) / SMALL_RATE); /* 24.8 */
                uint32_t j = pos >> 8, f = pos & 255;
                int a = tmp[8 + j], b = j + 1 < len ? tmp[8 + j + 1] : a;
                d[8 + k] = (uint8_t)((a * (256 - (int)f) + b * (int)f) >> 8);
            }
        }
        samples[i] = (sample_t){ d, n, (int)(n == len ? rate : SMALL_RATE) };
        plat_sound_lock_memory(d, 8 + n);
    }
    free(tmp);
}
#else
static void load_samples(void)
{
    for (int i = 1; i < NUM_SFX; i++) {
        char name[48];
        uint32_t size;
        snprintf(name, sizeof name, "sounds/%s.snd", defs[i].name);
        uint8_t *d = pak_load(name, &size);
        if (!d || size < 8) {
            free(d);
            continue;
        }
        uint32_t len = (uint32_t)(d[4] | d[5] << 8 | d[6] << 16 | (uint32_t)d[7] << 24);
        if (len > size - 8)
            len = size - 8;
        samples[i] = (sample_t){ d, len, d[0] | d[1] << 8 };
        plat_sound_lock_memory(d, size);
    }
}
#endif

void sound_set_voice_volume(int volume)
{
    voice_master = volume < 0 ? 0 : volume > SOUND_VOLUME_MAX ? SOUND_VOLUME_MAX : volume;
}

void sound_configure(bool on, int rate, bool stereo, int channels_wanted, int volume)
{
    master = volume < 0 ? 0 : volume > SOUND_VOLUME_MAX ? SOUND_VOLUME_MAX : volume;
    int nc = channels_wanted < 1 ? 1 : channels_wanted > SOUND_CHANNELS_MAX ? SOUND_CHANNELS_MAX
                                                                          : channels_wanted;
    if (!detected) {
        detected = true;
        have_device = plat_sound_detect(&caps);
    }
    if (!have_device)
        on = false;
    if (on) {
        if (stereo && !sound_can_stereo())
            stereo = false;
        /* The highest offered rate the card can do, up to the one asked. */
        int r = sound_rates[0];
        for (int i = 0; i < SOUND_NUM_RATES; i++)
            if (sound_rates[i] <= rate && sound_rate_ok(sound_rates[i], stereo))
                r = sound_rates[i];
        rate = r;
    }
    want_stereo = stereo;
    if (open_now && (!on || rate != open_rate || stereo != open_stereo))
        close_output();
    if (open_now) {
        plat_sound_lock();
        for (int i = nc; i < SOUND_CHANNELS_MAX; i++)
            channels[i].s = NULL;
        num_channels = nc;
        plat_sound_unlock();
    } else {
        num_channels = nc;
    }
    if (on && !open_now) {
        open_now = plat_sound_open(rate, stereo);
        open_rate = rate;
        open_stereo = stereo;
    }
}

static void init_voice(void)
{
    for (int i = 0; i < pak_count(); i++)
        if (strstr(pak_name(i), "sounds/vo_") && pak_entry_size(i) > voice_size)
            voice_size = pak_entry_size(i);
    voice_buf = voice_size ? malloc(voice_size) : NULL;
    if (voice_buf)
        plat_sound_lock_memory(voice_buf, voice_size);
}

void sound_init(bool on, int rate, bool stereo, int channels_wanted, int volume)
{
    plat_sound_lock_memory(channels, sizeof channels);
    plat_sound_lock_memory(acc, sizeof acc);
    plat_sound_lock_memory(samples, sizeof samples);
    load_samples();
    init_voice();
    sound_configure(on, rate, stereo, channels_wanted, volume);
}

void sound_shutdown(void)
{
    close_output();
    samples[SFX_VOICE].data = NULL; /* it is voice_buf */
    free(voice_buf);
    voice_buf = NULL;
    voice_size = 0;
    for (int i = 0; i < NUM_SFX; i++) {
        free(samples[i].data);
        samples[i].data = NULL;
    }
}

/* --- placing sounds --------------------------------------------------------------- */

bool sound_chance(int n)
{
    rng_state = rng_state * 1103515245u + 12345u;
    return (int)((rng_state >> 16) & 255) < n;
}

/* Left and right volumes (0..256) of a sound at x, y; false if too far. */
static bool spatialize(int base, fixed_t x, fixed_t y, int *vl, int *vr)
{
    const mobj_t *l = player.mo;
    if (!l) {
        *vl = *vr = base;
        return true;
    }
    fixed_t dx = x - l->x, dy = y - l->y;
    int dist = approx_distance(dx, dy) >> FRACBITS;
    if (dist >= CLIP_DIST)
        return false;
    int v = dist <= CLOSE_DIST ? base : base * (CLIP_DIST - dist) / (CLIP_DIST - CLOSE_DIST);
    if (!open_stereo || dist < 16) {
        *vl = *vr = v;
        return true;
    }
    /* sin of the angle from straight ahead: +1 = to the left. */
    angle_t an = vector_to_angle(dx, dy) - l->angle;
    int s = finesine[an >> ANGLETOFINESHIFT] >> 8; /* -256..256 */
    *vl = v * (160 * 256 + 96 * s) / (256 * 256);
    *vr = v * (160 * 256 - 96 * s) / (256 * 256);
    return true;
}

static int base_volume(sfx_id id)
{
    return defs[id].volume * 2 * (id == SFX_VOICE ? voice_master : master) / SOUND_VOLUME_MAX;
}

static void start(const void *key, const mobj_t *origin, bool positional, fixed_t x, fixed_t y,
                  sfx_id id)
{
    if (!open_now || id <= SFX_NONE || id >= NUM_SFX || !samples[id].data || master == 0)
        return;
    int vl, vr, base = base_volume(id);
    if (positional) {
        if (!spatialize(base, x, y, &vl, &vr))
            return;
    } else {
        vl = vr = base;
    }
    int prio = defs[id].priority;

    plat_sound_lock();
    /* The same source: replace its sound. Else a free channel, else the
       least important (the oldest of those) if not more important. */
    int pick = -1;
    if (key)
        for (int i = 0; i < num_channels; i++)
            if (channels[i].s && channels[i].key == key) {
                pick = i;
                break;
            }
    if (pick < 0)
        for (int i = 0; i < num_channels; i++)
            if (!channels[i].s) {
                pick = i;
                break;
            }
    if (pick < 0) {
        for (int i = 0; i < num_channels; i++) {
            const channel_t *c = &channels[i];
            if (c->priority > prio)
                continue;
            if (pick < 0 || c->priority < channels[pick].priority ||
                (c->priority == channels[pick].priority && c->started < channels[pick].started))
                pick = i;
        }
    }
    if (pick >= 0) {
        channel_t *c = &channels[pick];
        c->id = id;
        c->pos = 0;
        c->step = 0;
        c->vol_l = vl;
        c->vol_r = vr;
        c->key = key;
        c->origin = origin;
        c->positional = positional;
        c->level = key != NULL || positional;
        c->x = x;
        c->y = y;
        c->started = ++start_count;
        c->priority = prio;
        c->s = &samples[id]; /* last: now the mixer plays it */
    }
    plat_sound_unlock();
}

void sound_start(const mobj_t *origin, sfx_id id)
{
    if (!origin) {
        start(NULL, NULL, false, 0, 0, id);
        return;
    }
    bool own = origin == player.mo;
    start(origin, own ? NULL : origin, !own, origin->x, origin->y, id);
}

void sound_start_at(const void *key, fixed_t x, fixed_t y, sfx_id id)
{
    start(key, NULL, true, x, y, id);
}

void sound_say(const char *line)
{
    if (!open_now || !voice_buf || voice_master == 0)
        return;
    char name[48];
    snprintf(name, sizeof name, "sounds/vo_%s.snd", line);
    int index = pak_find(name);
    if (index < 0 || pak_entry_size(index) < 8 || pak_entry_size(index) > voice_size)
        return;
    /* The mixer must not be playing the buffer while it is filled. */
    plat_sound_lock();
    for (int i = 0; i < SOUND_CHANNELS_MAX; i++)
        if (channels[i].s == &samples[SFX_VOICE])
            channels[i].s = NULL;
    plat_sound_unlock();
    if (!pak_read(index, voice_buf))
        return;
    uint32_t len = (uint32_t)(voice_buf[4] | voice_buf[5] << 8 | voice_buf[6] << 16 |
                              (uint32_t)voice_buf[7] << 24);
    if (len > pak_entry_size(index) - 8)
        len = pak_entry_size(index) - 8;
    samples[SFX_VOICE] = (sample_t){ voice_buf, len, voice_buf[0] | voice_buf[1] << 8 };
    start(&samples[SFX_VOICE], NULL, false, 0, 0, SFX_VOICE);
}

void sound_forget_origin(const mobj_t *origin)
{
    if (!open_now)
        return;
    plat_sound_lock();
    for (int i = 0; i < SOUND_CHANNELS_MAX; i++)
        if (channels[i].key == origin) {
            channels[i].origin = NULL;
            channels[i].key = NULL;
        }
    plat_sound_unlock();
}

void sound_stop_level(void)
{
    if (!open_now)
        return;
    plat_sound_lock();
    for (int i = 0; i < SOUND_CHANNELS_MAX; i++)
        if (channels[i].level)
            channels[i].s = NULL;
    plat_sound_unlock();
}

void sound_update(void)
{
    if (!open_now)
        return;
    for (int i = 0; i < num_channels; i++) {
        channel_t *c = &channels[i];
        if (!c->s || !c->positional)
            continue;
        if (c->origin) {
            c->x = c->origin->x;
            c->y = c->origin->y;
        }
        int vl, vr;
        if (!spatialize(base_volume(c->id), c->x, c->y, &vl, &vr))
            vl = vr = 0;
        plat_sound_lock();
        if (c->s) {
            c->vol_l = vl;
            c->vol_r = vr;
        }
        plat_sound_unlock();
    }
}
