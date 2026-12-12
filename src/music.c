/* MIDI songs: parsing and sequencing (see music.h). */

#include "music.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pak.h"
#include "zone.h"
#include "platform.h"

typedef struct {
    uint32_t time; /* microseconds from the start of the song */
    uint8_t status, data1, data2, pad;
} mevent_t;

/* The song playing. Everything here is read by music_advance(), which can
   run on another thread or in an interrupt: change it only under
   plat_music_lock(). */
static mevent_t *events;
static uint32_t numevents, length_us;
static uint32_t pos, now_us;
static bool playing;
static uint8_t chvol[16];   /* channel volume as the song set it */
static uint8_t master = 12; /* MUSIC_VOLUME_MAX = full */

static char current[32];
static music_device chosen = MUS_AUTO, opened = MUS_NONE;

/* --- parsing ------------------------------------------------------------------------- */

/* A track being read: its next event, decoded. */
typedef struct {
    const uint8_t *q, *end;
    uint32_t tick;   /* when the next event happens; at the end, where the track ends */
    uint8_t running;
    bool done;
    uint8_t status, data1, data2;
    uint32_t tempo;  /* for tempo events (status 0xFF) */
} track_t;

#define MAX_TRACKS 64

static uint32_t read_var(const uint8_t **p, const uint8_t *end)
{
    uint32_t v = 0;
    for (int i = 0; i < 4 && *p < end; i++) {
        uint8_t b = *(*p)++;
        v = (v << 7) | (b & 0x7F);
        if (!(b & 0x80))
            break;
    }
    return v;
}

/* Reads on to the track's next event that matters; sets done if there is none. */
static void next_event(track_t *t)
{
    while (t->q < t->end) {
        t->tick += read_var(&t->q, t->end);
        if (t->q >= t->end)
            break;
        uint8_t st = *t->q;
        if (st & 0x80)
            t->q++;
        else
            st = t->running;
        t->status = st;
        t->data1 = t->data2 = 0;
        t->tempo = 0;
        if (st == 0xFF) {
            if (t->q >= t->end)
                break;
            uint8_t type = *t->q++;
            uint32_t n = read_var(&t->q, t->end);
            if (n > (uint32_t)(t->end - t->q))
                break;
            const uint8_t *body = t->q;
            t->q += n;
            if (type == 0x2F)
                break;
            if (type == 0x51 && n == 3) {
                t->tempo = (uint32_t)(body[0] << 16 | body[1] << 8 | body[2]);
                return;
            }
        } else if (st == 0xF0 || st == 0xF7) {
            uint32_t n = read_var(&t->q, t->end);
            t->q += n <= (uint32_t)(t->end - t->q) ? n : (uint32_t)(t->end - t->q);
        } else if (st >= 0x80) {
            t->running = st;
            unsigned kind = st & 0xF0;
            int n = (kind == 0xC0 || kind == 0xD0) ? 1 : 2;
            if (t->end - t->q < n)
                break;
            t->data1 = t->q[0] & 0x7F;
            t->data2 = n == 2 ? t->q[1] & 0x7F : 0;
            t->q += n;
            if (kind == 0xA0 || kind == 0xD0)
                continue; /* aftertouch: not used */
            if (kind == 0x90 && t->data2 == 0)
                t->status = (uint8_t)(0x80 | (st & 15)); /* note-on 0 = note-off */
            return;
        } else {
            break; /* running status without a status: broken */
        }
    }
    t->done = true;
}

/* Goes through the tracks' events in the order they are played: by time, and
   at the same time tempo changes first, then note-offs, then the rest, each in
   track order. Writes them to ev (if not NULL) and returns how many there are;
   *length is the song's, in microseconds. */
static uint32_t merge_tracks(const track_t *start, int ntracks, unsigned division, mevent_t *ev,
                             uint32_t *length)
{
    static track_t tr[MAX_TRACKS];
    memcpy(tr, start, (size_t)ntracks * sizeof *tr);
    uint32_t tempo = 500000, n = 0, prev_tick = 0;
    /* Time so far in microseconds times `division`: whole numbers, exact,
       and quick on a 386SX, which has no maths coprocessor. */
    uint64_t t_us = 0;
    for (;;) {
        uint32_t now = 0;
        bool more = false;
        for (int i = 0; i < ntracks; i++)
            if (!tr[i].done && (!more || tr[i].tick < now)) {
                now = tr[i].tick;
                more = true;
            }
        if (!more)
            break;
        for (int pass = 0; pass < 3; pass++)
            for (int i = 0; i < ntracks; i++)
                for (track_t t = tr[i]; !t.done && t.tick == now; next_event(&t)) {
                    int kind = t.status == 0xFF ? 0 : (t.status & 0xF0) == 0x80 ? 1 : 2;
                    if (kind != pass)
                        continue;
                    t_us += (uint64_t)(now - prev_tick) * tempo;
                    prev_tick = now;
                    if (t.status == 0xFF) {
                        tempo = t.tempo ? t.tempo : tempo;
                    } else {
                        if (ev)
                            ev[n] = (mevent_t){ (uint32_t)(t_us / division), t.status,
                                                t.data1, t.data2, 0 };
                        n++;
                    }
                }
        for (int i = 0; i < ntracks; i++)
            while (!tr[i].done && tr[i].tick == now)
                next_event(&tr[i]);
    }
    uint32_t last_tick = prev_tick;
    for (int i = 0; i < ntracks; i++)
        if (tr[i].tick > last_tick)
            last_tick = tr[i].tick;
    t_us += (uint64_t)(last_tick - prev_tick) * tempo;
    *length = (uint32_t)(t_us / division);
    return n;
}

/* Parses a Standard MIDI File (format 0 or 1) into events with times in
   microseconds. Returns false if it isn't one. */
static bool parse_midi(const uint8_t *data, uint32_t size, mevent_t **out, uint32_t *count,
                       uint32_t *length)
{
    const uint8_t *p = data, *end = data + size;
    if (size < 14 || memcmp(p, "MThd", 4) != 0)
        return false;
    unsigned ntracks = (unsigned)(p[10] << 8 | p[11]);
    unsigned division = (unsigned)(p[12] << 8 | p[13]);
    if (division == 0 || (division & 0x8000))
        return false; /* SMPTE time isn't used by any song here */
    uint32_t head = (uint32_t)p[4] << 24 | (uint32_t)p[5] << 16 | (uint32_t)p[6] << 8 | p[7];
    if (head > (uint32_t)(end - p) - 8)
        return false;
    p += 8 + head;

    static track_t tr[MAX_TRACKS];
    int used = 0;
    for (unsigned t = 0; t < ntracks && used < MAX_TRACKS && end - p >= 8; t++) {
        uint32_t len = (uint32_t)p[4] << 24 | (uint32_t)p[5] << 16 | (uint32_t)p[6] << 8 | p[7];
        bool is_track = memcmp(p, "MTrk", 4) == 0;
        p += 8;
        if (len > (uint32_t)(end - p))
            len = (uint32_t)(end - p);
        if (is_track) {
            tr[used] = (track_t){ .q = p, .end = p + len };
            next_event(&tr[used++]);
        }
        p += len;
    }

    /* Once to count them, then into an array of just that size. */
    uint32_t n = merge_tracks(tr, used, division, NULL, length);
    mevent_t *ev = z_malloc((n ? n : 1) * sizeof *ev);
    if (!ev)
        return false;
    merge_tracks(tr, used, division, ev, length);
    *out = ev;
    *count = n;
    return true;
}

/* --- sequencing ---------------------------------------------------------------------- */

static uint8_t scaled_volume(int ch)
{
    /* Roughly even steps in loudness. */
    static const uint8_t curve[MUSIC_VOLUME_MAX + 1] = {
        0, 20, 31, 41, 50, 58, 66, 73, 80, 87, 94, 100, 106, 112, 118, 127
    };
    return (uint8_t)(chvol[ch] * curve[master] / 127);
}

/* Silences everything and puts the channels back to their defaults. */
static void reset_channels(void)
{
    for (int ch = 0; ch < 16; ch++) {
        plat_music_send((uint8_t)(0xB0 | ch), 123, 0); /* all notes off */
        plat_music_send((uint8_t)(0xB0 | ch), 120, 0); /* all sound off */
        plat_music_send((uint8_t)(0xB0 | ch), 121, 0); /* reset controllers */
        plat_music_send((uint8_t)(0xE0 | ch), 0, 64);  /* pitch bend centred */
        plat_music_send((uint8_t)(0xB0 | ch), 10, 64);
        chvol[ch] = 100;
        plat_music_send((uint8_t)(0xB0 | ch), 7, scaled_volume(ch));
    }
}

static void send(const mevent_t *e)
{
    uint8_t kind = e->status & 0xF0, ch = e->status & 15;
    if (kind == 0xB0 && e->data1 == 7) {
        chvol[ch] = e->data2;
        plat_music_send(e->status, 7, scaled_volume(ch));
        return;
    }
    if (kind == 0x90 && master == 0)
        return;
    plat_music_send(e->status, e->data1, e->data2);
}

void music_advance(uint32_t us)
{
    if (!playing || !numevents)
        return;
    now_us += us;
    for (;;) {
        while (pos < numevents && events[pos].time <= now_us)
            send(&events[pos++]);
        if (now_us < length_us)
            break;
        /* The end: start again, carrying the time past the end over. */
        for (int ch = 0; ch < 16; ch++)
            plat_music_send((uint8_t)(0xB0 | ch), 123, 0);
        now_us -= length_us;
        pos = 0;
        if (length_us == 0)
            break;
    }
}

/* --- control ------------------------------------------------------------------------- */

static bool open_device(music_device d)
{
#if defined(__PSP__) || defined(__3DS__)
    /* Slow handhelds: one FM chip, mono. (None of the handhelds carries the
       SoundFont.) */
    static const music_device order[] = { MUS_OPL2, MUS_OPL3 };
#else
    static const music_device order[] = { MUS_AWE32, MUS_GUS, MUS_MIDI, MUS_SOUNDFONT, MUS_OPL3, MUS_OPL2 };
#endif
    opened = MUS_NONE;
    if (d == MUS_NONE)
        return false;
    if (d != MUS_AUTO) {
        if (plat_music_open(d))
            opened = d;
    } else {
        for (size_t i = 0; i < sizeof order / sizeof order[0] && opened == MUS_NONE; i++)
            if (plat_music_available(order[i]) && plat_music_open(order[i]))
                opened = order[i];
    }
    if (opened == MUS_NONE)
        return false;
    plat_music_lock();
    reset_channels();
    plat_music_unlock();
    return true;
}

void music_init(music_device device, int volume)
{
    master = (uint8_t)(volume < 0 ? 0 : volume > MUSIC_VOLUME_MAX ? MUSIC_VOLUME_MAX : volume);
    chosen = device;
    open_device(device);
    /* A song asked for before the device was open starts now. */
    if (current[0]) {
        char song[sizeof current];
        snprintf(song, sizeof song, "%s", current);
        current[0] = '\0';
        music_play(song);
    }
}

static void free_song(void)
{
    plat_music_lock();
    mevent_t *old = events;
    events = NULL;
    numevents = 0;
    playing = false;
    plat_music_unlock();
    z_free(old);
}

void music_shutdown(void)
{
    if (opened != MUS_NONE) {
        plat_music_lock();
        reset_channels();
        plat_music_unlock();
        plat_music_close();
    }
    opened = MUS_NONE;
    free_song();
    current[0] = '\0';
}

void music_set_device(music_device device)
{
    char song[sizeof current];
    snprintf(song, sizeof song, "%s", current);
    music_shutdown();
    chosen = device;
    open_device(device);
    if (song[0])
        music_play(song);
}

music_device music_device_chosen(void)
{
    return chosen;
}

music_device music_device_playing(void)
{
    return opened;
}

bool music_device_offered(music_device device)
{
    return device == MUS_AUTO || device == MUS_NONE || plat_music_available(device);
}

void music_play(const char *name)
{
    if (strcmp(name, current) == 0)
        return;
    snprintf(current, sizeof current, "%s", name);
    if (opened == MUS_NONE) {
        free_song();
        return;
    }
    char path[48];
    snprintf(path, sizeof path, "music/%s.mid", name);
    uint32_t size;
    uint8_t *data = pak_load(path, &size);
    mevent_t *ev = NULL;
    uint32_t n = 0, len = 0;
    bool ok = data && parse_midi(data, size, &ev, &n, &len);
    free(data);
    free_song();
    if (!ok)
        return; /* a missing or broken song: silence, not an error */
    plat_music_lock_memory(ev, n * sizeof *ev);
    plat_music_lock();
    reset_channels();
    events = ev;
    numevents = n;
    length_us = len;
    pos = 0;
    now_us = 0;
    playing = true;
    plat_music_unlock();
}

void music_stop(void)
{
    current[0] = '\0';
    free_song();
    if (opened != MUS_NONE) {
        plat_music_lock();
        reset_channels();
        plat_music_unlock();
    }
}

void music_set_volume(int volume)
{
    plat_music_lock();
    master = (uint8_t)(volume < 0 ? 0 : volume > MUSIC_VOLUME_MAX ? MUSIC_VOLUME_MAX : volume);
    if (opened != MUS_NONE)
        for (int ch = 0; ch < 16; ch++) {
            if (master == 0)
                plat_music_send((uint8_t)(0xB0 | ch), 123, 0);
            plat_music_send((uint8_t)(0xB0 | ch), 7, scaled_volume(ch));
        }
    plat_music_unlock();
}
