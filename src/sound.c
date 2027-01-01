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
#include "net_events.h"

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
    [SFX_PLASMA_HIT]     = { "plashit",     64,  115 },
    [SFX_SHOTGUN_PUMP]   = { "sgpump",   64,  90 },
    [SFX_KNIFE_SWING]    = { "knfswing",    64,  90 },
    [SFX_KNIFE_HIT]      = { "knfhit",      64,  110 },
    [SFX_KNIFE_WALL]     = { "knfwall",     64,  90 },
    [SFX_COP_SHOT]       = { "copshot",       64,  110 },
    [SFX_PLAYER_PAIN]    = { "plpain",    96,  110 },
    [SFX_PLAYER_DEATH]   = { "pldeath",   128, 120 },
    [SFX_OOF]            = { "oof",            96,  90 },
    [SFX_ITEM_PICKUP]    = { "getitem",    78,  90 },
    [SFX_WEAPON_PICKUP]  = { "getweapn",  78,  100 },
    [SFX_TREASURE_PICKUP] = { "gettreas", 64, 110 },
    [SFX_KEY_PICKUP]     = { "getkey",     78,  100 },
    [SFX_LOCKED]         = { "locked",         78,  90 },
    [SFX_DOOR_OPEN]      = { "dooropen",      100, 100 },
    [SFX_DOOR_CLOSE]     = { "doorclos",     100, 100 },
    [SFX_LIFT_START]     = { "liftstrt",     100, 100 },
    [SFX_LIFT_STOP]      = { "liftstop",      100, 100 },
    [SFX_BARREL_EXPLODE] = { "barlexpl", 70,  128 },
    [SFX_EXIT_SWITCH]    = { "exitsw",    78,  100 },
    [SFX_SWITCH]         = { "switch",         78,  100 },
    [SFX_BUTTON]         = { "button",         78,  100 },
    [SFX_FLOOR_MOVE]     = { "flrmove",     100, 100 },
    [SFX_FLOOR_STOP]     = { "flrstop",     100, 100 },
    [SFX_ZOMBIE_SIGHT]   = { "zomsight",   98,  115 },
    [SFX_ZOMBIE_ACTIVE]  = { "zomact",  120, 95 },
    [SFX_ZOMBIE_ATTACK]  = { "zomatk",  70,  105 },
    [SFX_ZOMBIE_PAIN]    = { "zompain",    96,  105 },
    [SFX_ZOMBIE_DEATH]   = { "zomdeath",   70,  115 },
    [SFX_COP_SIGHT]      = { "copsight",      98,  115 },
    [SFX_COP_ACTIVE]     = { "copact",     120, 85 },
    [SFX_COP_PAIN]       = { "coppain",       96,  105 },
    [SFX_COP_DEATH]      = { "copdeath",      70,  115 },
    [SFX_DOG_SIGHT]      = { "dogsight",      98,  115 },
    [SFX_DOG_ACTIVE]     = { "dogact",     120, 95 },
    [SFX_DOG_ATTACK]     = { "dogatk",     70,  105 },
    [SFX_DOG_PAIN]       = { "dogpain",       96,  105 },
    [SFX_DOG_DEATH]      = { "dogdeath",      70,  115 },
    [SFX_GAZER_SIGHT]    = { "gazsight",    98,  115 },
    [SFX_GAZER_ACTIVE]   = { "gazact",   120, 90 },
    [SFX_GAZER_ATTACK]   = { "gazatk",   70,  110 },
    [SFX_GAZER_PAIN]     = { "gazpain",     96,  105 },
    [SFX_GAZER_DEATH]    = { "gazdeath",    70,  115 },
    [SFX_CYB_SIGHT]      = { "cybsight",   98,  115 },
    [SFX_CYB_ACTIVE]     = { "cybact",  120, 85 },
    [SFX_CYB_PAIN]       = { "cybpain",    96,  105 },
    [SFX_CYB_DEATH]      = { "cybdeath",   70,  115 },
    [SFX_BEAST_SIGHT]    = { "bstsight",    98,  120 },
    [SFX_BEAST_ACTIVE]   = { "bstact",   120, 90 },
    [SFX_BEAST_CLAW]     = { "bstclaw",     70,  110 },
    [SFX_BEAST_SPIT]     = { "bstspit",     70,  105 },
    [SFX_BEAST_PAIN]     = { "bstpain",     96,  110 },
    [SFX_BEAST_DEATH]    = { "bstdeath",    70,  120 },
    [SFX_ACID_HIT]       = { "acidhit",       70,  105 },
    [SFX_DEMON_SIGHT]    = { "dmnsight",    98,  127 },
    [SFX_DEMON_ACTIVE]   = { "dmnact",   120, 100 },
    [SFX_DEMON_ATTACK]   = { "dmnatk",   70,  115 },
    [SFX_DEMON_PAIN]     = { "dmnpain",     96,  115 },
    [SFX_DEMON_DEATH]    = { "dmndeath",    70,  127 },
    [SFX_GOBLIN_SIGHT]   = { "gobsight",   98,  105 },
    [SFX_GOBLIN_ACTIVE]  = { "gobact",  120, 85 },
    [SFX_GOBLIN_THROW]   = { "gobthrow",   70,  100 },
    [SFX_GOBLIN_PAIN]    = { "gobpain",    96,  100 },
    [SFX_GOBLIN_DEATH]   = { "gobdeath",   70,  110 },
    [SFX_BALL_HIT]       = { "ballhit",       70,  110 },
    [SFX_SECRET]         = { "secret",         110, 110 },
    [SFX_WALL_BREAK]     = { "brkwall",     100, 120 },
    [SFX_TELEPORT]       = { "teleport",       100, 110 },
    [SFX_BREAK_GLASS]    = { "brkglass",    72,  115 },
    [SFX_BREAK_WOOD]     = { "brkwood",     72,  115 },
    [SFX_BREAK_METAL]    = { "brkmetal",    72,  115 },
    [SFX_VOICE]          = { "",               125, 128 }, /* no sample of its own */
    [SFX_GLAUNCHER]      = { "glfire",      64,  115 },
    [SFX_GLAUNCHER_LOAD] = { "glload", 64,  90 },
    [SFX_GRENADE_BOUNCE] = { "grenbnc", 60,  95 },
    [SFX_GRENADE_EXPLODE] = { "grenexpl", 70, 128 },
    [SFX_CHICKEN]        = { "chicken",        100, 50 },
    [SFX_RAT]            = { "rat",            100, 42 },
    [SFX_THUNDER]        = { "thunder",        90,  120 },
    [SFX_MENU_MOVE]      = { "menumove",      0,   80 },
    [SFX_MENU_CHANGE]    = { "menuchg",    0,   80 },
    [SFX_MENU_SELECT]    = { "menusel",    0,   90 },
    [SFX_MENU_BACK]      = { "menuback",      0,   80 },
    [SFX_MENU_OPEN]      = { "menuopen",      0,   90 },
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
#define SOUND_DEVICES_MAX 4 /* as many as DOS has drivers */
static bool detected;
static plat_sound_caps_t devices[SOUND_DEVICES_MAX];
static int num_devices;
static int current;    /* of devices: the one in use */
static int wanted_id;  /* 0: the best */
static int open_id;
static int voices;     /* 0: mixed here; else the device mixes, on this many */
static bool on_device[NUM_SFX]; /* the device keeps it: not in RAM */
static bool sounds_wanted;      /* sound_init has run */
static unsigned start_count;
static uint32_t rng_state = 0x1234567u;
/* The spoken lines are too much to keep in memory: the one being said is
   read into this, which holds the longest. */
static uint8_t *voice_buf;
static uint32_t voice_size;

/* --- the mixer (audio thread or interrupt) ------------------------------------------ */

static int32_t acc[MIX_BLOCK * 2];

/* Each sample value at a channel's volume, looked up rather than multiplied (a multiplication is slow on a 486):
   a table for each side, made again only when that volume changes. All zeros is the table of volume 0. */
static int16_t gain[SOUND_CHANNELS_MAX][2][256];
static int gain_vol[SOUND_CHANNELS_MAX][2];

static const int16_t *gain_table(int c, int side, int vol) /* vol 0..256: the values fit 16 bits */
{
    vol = vol < 0 ? 0 : vol > 256 ? 256 : vol;
    int16_t *t = gain[c][side];
    if (gain_vol[c][side] != vol) {
        gain_vol[c][side] = vol;
        for (int i = 0, v = -128 * vol; i < 256; i++, v += vol)
            t[i] = (int16_t)v;
    }
    return t;
}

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
            /* how many of the block are left of this sound: the loops need not look for its end */
            int count = 0;
            if (pos < end) {
                uint32_t left = step ? (end - pos - 1) / step + 1 : (uint32_t)n;
                count = left < (uint32_t)n ? (int)left : n;
            }
            if (fmt->stereo) {
                const int16_t *l = gain_table(c, 0, ch->vol_l), *r = gain_table(c, 1, ch->vol_r);
                for (; count > 0; count--, pos += step, a += 2) {
                    unsigned v = data[pos >> POS_BITS];
                    a[0] += l[v];
                    a[1] += r[v];
                }
            } else {
                const int16_t *m = gain_table(c, 0, (ch->vol_l + ch->vol_r) >> 1);
                for (; count > 0; count--, pos += step)
                    *a++ += m[data[pos >> POS_BITS]];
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

/* The cost of the mixer, for -bench: milliseconds spent mixing one second of
   sound at this format with `nch` sounds playing all the time (noise made for
   it: the tests run with sound off, and nothing loaded). */
uint32_t sound_bench_mix(int rate, bool stereo, bool bits16, int nch)
{
    enum { NOISE = 22050 };
    static sample_t noise;
    uint8_t *data = malloc(8 + NOISE);
    if (!data)
        return 0;
    for (uint32_t i = 0, r = 1; i < NOISE; i++, r = r * 1664525u + 1013904223u)
        data[8 + i] = (uint8_t)(r >> 24);
    noise = (sample_t){ data, NOISE, 11025 };
    channel_t saved[SOUND_CHANNELS_MAX];
    memcpy(saved, channels, sizeof saved);
    const int saved_n = num_channels;
    num_channels = nch < SOUND_CHANNELS_MAX ? nch : SOUND_CHANNELS_MAX;
    static uint8_t out[MIX_BLOCK * 2 * 2];
    const sound_format_t fmt = { rate, stereo, bits16 };
    int left = rate;
    const uint32_t t0 = plat_ticks_ms();
    while (left > 0) {
        const int n = left < MIX_BLOCK ? left : MIX_BLOCK;
        for (int c = 0; c < num_channels; c++) {
            channels[c] = (channel_t){ 0 };
            channels[c].s = &noise;
            channels[c].vol_l = 120;
            channels[c].vol_r = 90;
        }
        sound_mix(out, n, &fmt);
        left -= n;
    }
    const uint32_t spent = plat_ticks_ms() - t0;
    memcpy(channels, saved, sizeof channels);
    num_channels = saved_n;
    free(data);
    return spent;
}

/* --- devices ----------------------------------------------------------------------- */

static void load_samples(void);

#define TUNES "sounds/pcspkr.txt"

/* A device that only plays tones keeps, instead of the sounds, the tunes of
   those that have one (lines "name: steps"); the samples aren't needed. */
static void load_tunes(void)
{
    for (int i = 1; i < NUM_SFX; i++) {
        if (i != SFX_VOICE)
            free(samples[i].data);
        samples[i] = (sample_t){ 0 };
        on_device[i] = false;
    }
    if (pak_find(TUNES) < 0)
        return;
    uint32_t size;
    uint8_t *text = pak_load(TUNES, &size);
    if (!text)
        return;
    for (uint32_t at = 0, next; at < size; at = next) {
        uint32_t end = at;
        while (end < size && text[end] != '\n')
            end++;
        next = end + 1;
        const uint8_t *colon = memchr(text + at, ':', end - at);
        if (!colon || text[at] == '#')
            continue;
        size_t len = (size_t)(colon - (text + at));
        for (int i = 1; i < NUM_SFX; i++)
            if (defs[i].name[0] && strlen(defs[i].name) == len && !memcmp(defs[i].name, text + at, len))
                on_device[i] = plat_sound_keep(i, colon + 1, (uint32_t)(text + end - colon - 1), 0);
    }
    free(text);
}

static void close_output(void)
{
    if (open_now) {
        plat_sound_close();
        open_now = false;
    }
    voices = 0;
    memset(on_device, 0, sizeof on_device);
    for (int i = 0; i < SOUND_CHANNELS_MAX; i++)
        channels[i].s = NULL;
}

/* Ends what a channel plays. */
static void silence(int c)
{
    channels[c].s = NULL;
    if (voices && open_now)
        plat_sound_stop(c);
}

/* Frees the channels whose sound the device has finished. */
static void reap(void)
{
    if (!voices || !open_now)
        return;
    for (int i = 0; i < num_channels; i++)
        if (channels[i].s && !plat_sound_playing(i))
            channels[i].s = NULL;
}

/* Where the device numbered id is in the list; the best if it isn't there. */
static int device_index(int id)
{
    for (int i = 0; i < num_devices; i++)
        if (devices[i].id == id)
            return i;
    return 0;
}

bool sound_device_mixes(void)
{
    return num_devices && devices[current].voices > 0;
}

bool sound_device_tones(void)
{
    return num_devices && devices[current].tones;
}

const char *sound_device_name(void)
{
    return num_devices ? devices[current].name : NULL;
}

void sound_set_device(int id)
{
    wanted_id = id;
}

void sound_next_device(bool *on, int *id, int dir)
{
    if (!num_devices)
        return;
    int i = *on ? device_index(*id) + 1 : 0; /* 0: off */
    i = (i + (dir < 0 ? -1 : 1) + num_devices + 1) % (num_devices + 1);
    *on = i > 0;
    if (i > 0)
        *id = devices[i - 1].id;
}

bool sound_active(void)
{
    return open_now;
}

bool sound_can_stereo(void)
{
    return num_devices && devices[current].max_rate_stereo > 0;
}

bool sound_rate_ok(int rate, bool stereo)
{
    if (!num_devices)
        return false;
    int max = stereo ? devices[current].max_rate_stereo : devices[current].max_rate_mono;
    /* A little slack: 22050 on a card that does 22222, ... */
    return rate <= max + max / 50;
}

#if FJ_LOW_MEMORY
/* On a 486 the sounds are the largest thing in memory (2.6 MB at their
   18.8 kHz): they are kept at 11 kHz, the rate the card is run at there, made
   by linear interpolation. Each is read into one scratch buffer and the small
   copy allocated right after the last one, so memory does not fragment. */
#define SMALL_RATE 11025

/* The monsters whose voices the level needs, a bit each (all, until a level says). */
static unsigned wanted_monsters = ~0u, loaded_monsters = ~0u;

/* Which monster's voice a sound is, or -1: everyone else's are always kept. */
static int monster_of(int id)
{
    static const int voices_of[][2] = {
        { SFX_ZOMBIE_SIGHT, SFX_ZOMBIE_DEATH }, { SFX_COP_SIGHT, SFX_COP_DEATH },
        { SFX_DOG_SIGHT, SFX_DOG_DEATH },       { SFX_GAZER_SIGHT, SFX_GAZER_DEATH },
        { SFX_CYB_SIGHT, SFX_CYB_DEATH },       { SFX_BEAST_SIGHT, SFX_BEAST_DEATH },
        { SFX_DEMON_SIGHT, SFX_DEMON_DEATH },   { SFX_GOBLIN_SIGHT, SFX_GOBLIN_DEATH },
    };
    for (int i = 0; i < (int)(sizeof voices_of / sizeof voices_of[0]); i++)
        if (id >= voices_of[i][0] && id <= voices_of[i][1])
            return i;
    return -1;
}

static bool sound_needed(int id)
{
    const int m = monster_of(id);
    return m < 0 || (wanted_monsters & 1u << m);
}

/* The device in use mixes by itself and holds every sound. */
static bool device_has_room(void)
{
    if (!open_now || !voices)
        return false;
    uint32_t total = 0;
    int count = 0;
    for (int i = 1; i < NUM_SFX; i++) {
        char name[48];
        snprintf(name, sizeof name, "sounds/%s.snd", defs[i].name);
        int index = pak_find(name);
        if (index < 0)
            continue;
        uint8_t h[4];
        uint32_t size = pak_entry_size(index);
        if (size < 8 || !pak_read_part(index, 0, sizeof h, h))
            continue;
        uint32_t rate = (uint32_t)(h[0] | h[1] << 8), len = size - 8;
        total += rate > SMALL_RATE ? (uint32_t)((uint64_t)len * SMALL_RATE / rate) : len;
        count++;
    }
    return plat_sound_room(total, count);
}

static void load_samples(void)
{
    if (open_now && sound_device_tones()) {
        load_tunes();
        return;
    }
    bool hand_over = device_has_room();
    /* Out with the voices not needed first, so that their room can be used again.
       (A device that holds the sounds itself keeps them all.) */
    for (int i = 1; i < NUM_SFX && !hand_over; i++) {
        if (sound_needed(i) || !samples[i].data)
            continue;
        if (open_now) {
            plat_sound_lock();
            for (int c = 0; c < SOUND_CHANNELS_MAX; c++)
                if (channels[c].s == &samples[i])
                    silence(c);
            plat_sound_unlock();
        }
        free(samples[i].data);
        samples[i].data = NULL;
    }
    loaded_monsters = wanted_monsters;
    uint32_t biggest = 0;
    int index[NUM_SFX];
    for (int i = 1; i < NUM_SFX; i++) {
        char name[48];
        snprintf(name, sizeof name, "sounds/%s.snd", defs[i].name);
        index[i] = pak_find(name);
        /* (those to be left out, or already here, are not read) */
        if (on_device[i] || (!hand_over && (samples[i].data || !sound_needed(i))))
            index[i] = -1;
        if (index[i] >= 0 && pak_entry_size(index[i]) > biggest)
            biggest = pak_entry_size(index[i]);
    }
    if (!biggest)
        return;
    uint8_t *tmp = malloc(biggest);
    if (!tmp)
        return;
    for (int i = 1; i < NUM_SFX; i++) {
        if (index[i] < 0)
            continue;
        free(samples[i].data);
        samples[i].data = NULL;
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
        if (hand_over && plat_sound_keep(i, d + 8, n, samples[i].rate)) {
            on_device[i] = true;
            free(d);
            samples[i].data = NULL;
        } else {
            plat_sound_lock_memory(d, 8 + n);
        }
    }
    free(tmp);
}
#else
static void load_samples(void)
{
    if (open_now && sound_device_tones()) {
        load_tunes();
        return;
    }
    for (int i = 1; i < NUM_SFX; i++) {
        if (samples[i].data)
            continue;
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

void sound_forget_monsters(void)
{
#if FJ_LOW_MEMORY
    wanted_monsters = 0;
#endif
}

void sound_want_monster(int id)
{
#if FJ_LOW_MEMORY
    const int m = monster_of(id);
    if (m >= 0)
        wanted_monsters |= 1u << m;
#else
    (void)id;
#endif
}

void sound_load_monsters(void)
{
#if FJ_LOW_MEMORY
    if (sounds_wanted && wanted_monsters != loaded_monsters)
        load_samples();
#endif
}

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
        num_devices = plat_sound_detect(devices, SOUND_DEVICES_MAX);
    }
    current = device_index(wanted_id);
    if (!num_devices)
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
    if (open_now && (!on || (!voices && (rate != open_rate || stereo != open_stereo)) ||
                     devices[current].id != open_id))
        close_output();
    if (num_devices && devices[current].voices && nc > devices[current].voices)
        nc = devices[current].voices;
    if (open_now) {
        plat_sound_lock();
        for (int i = nc; i < SOUND_CHANNELS_MAX; i++)
            silence(i);
        num_channels = nc;
        plat_sound_unlock();
    } else {
        num_channels = nc;
    }
    if (open_now && voices) { /* neither matters to a device that mixes */
        open_rate = rate;
        open_stereo = stereo;
    }
    if (on && !open_now) {
        open_id = devices[current].id;
        open_now = plat_sound_open(open_id, rate, stereo);
        open_rate = rate;
        open_stereo = stereo;
        if (open_now) {
            voices = devices[current].voices;
            if (sounds_wanted)
                load_samples(); /* to the device, or back into RAM */
        }
    }
}

static void init_voice(void)
{
    for (int i = 0; i < pak_count(); i++)
        if (strstr(pak_name(i), "sounds/v") && pak_entry_size(i) > voice_size)
            voice_size = pak_entry_size(i);
    voice_buf = voice_size ? malloc(voice_size) : NULL;
    if (voice_buf)
        plat_sound_lock_memory(voice_buf, voice_size);
}

void sound_init(bool on, int rate, bool stereo, int channels_wanted, int volume)
{
    plat_sound_lock_memory(channels, sizeof channels);
    plat_sound_lock_memory(acc, sizeof acc);
    plat_sound_lock_memory(gain, sizeof gain);
    plat_sound_lock_memory(gain_vol, sizeof gain_vol);
    plat_sound_lock_memory(samples, sizeof samples);
    init_voice();
    /* The device first: one that keeps the sounds saves their memory. */
    sound_configure(on, rate, stereo, channels_wanted, volume);
    sounds_wanted = true;
    load_samples();
}

void sound_shutdown(void)
{
    close_output();
    sounds_wanted = false;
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
static bool heard_by(const mobj_t *l, int base, fixed_t x, fixed_t y, int *vl, int *vr)
{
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

static bool spatialize(int base, fixed_t x, fixed_t y, int *vl, int *vr)
{
#if FJ_SPLITSCREEN
    /* Several at one screen: as the one who hears it loudest does. */
    if (p_locals > 1) {
        bool heard = false;
        for (int i = 0; i < p_locals; i++) {
            int l = 0, r = 0;
            if (players[i].mo && heard_by(players[i].mo, base, x, y, &l, &r) && (!heard || l + r > *vl + *vr)) {
                *vl = l;
                *vr = r;
                heard = true;
            }
        }
        return heard;
    }
#endif
    return heard_by(VIEWPLAYER->mo, base, x, y, vl, vr);
}

static int base_volume(sfx_id id)
{
    return defs[id].volume * 2 * (id == SFX_VOICE ? voice_master : master) / SOUND_VOLUME_MAX;
}

static void start(const void *key, const mobj_t *origin, bool positional, fixed_t x, fixed_t y,
                  sfx_id id)
{
    if (!open_now || id <= SFX_NONE || id >= NUM_SFX || (!samples[id].data && !on_device[id]) ||
        master == 0)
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
    reap();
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
        if (voices)
            plat_sound_play(pick, id == SFX_VOICE ? 0 : (int)id, c->s->data ? c->s->data + 8 : NULL,
                            c->s->length, c->s->rate, vl, vr);
    }
    plat_sound_unlock();
}

void sound_start(const mobj_t *origin, sfx_id id)
{
    net_ev_sound(origin, (int)id);
    if (!origin) {
        start(NULL, NULL, false, 0, 0, id);
        return;
    }
    bool own = origin == VIEWPLAYER->mo;
#if FJ_SPLITSCREEN
    for (int i = 1; i < p_locals; i++)
        own = own || origin == players[i].mo;
#endif
    start(origin, own ? NULL : origin, !own, origin->x, origin->y, id);
}

void sound_start_at(const void *key, fixed_t x, fixed_t y, sfx_id id)
{
    net_ev_sound_at(x, y, (int)id);
    start(key, NULL, true, x, y, id);
}

void sound_say(const char *line)
{
    if (!open_now || !voice_buf || voice_master == 0 || sound_device_tones())
        return;
    char name[48];
    snprintf(name, sizeof name, "sounds/v%s.snd", line);
    int index = pak_find(name);
    if (index < 0 || pak_entry_size(index) < 8 || pak_entry_size(index) > voice_size)
        return;
    /* The mixer must not be playing the buffer while it is filled. */
    plat_sound_lock();
    for (int i = 0; i < SOUND_CHANNELS_MAX; i++)
        if (channels[i].s == &samples[SFX_VOICE])
            silence(i);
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
        if (channels[i].level && channels[i].s)
            silence(i);
    plat_sound_unlock();
}

void sound_update(void)
{
    if (!open_now)
        return;
    reap();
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
            if (voices && (c->vol_l != vl || c->vol_r != vr))
                plat_sound_volume(i, vl, vr);
            c->vol_l = vl;
            c->vol_r = vr;
        }
        plat_sound_unlock();
    }
}
